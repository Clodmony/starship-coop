// Display-only vehicle recolor for co-op ship colors, see ship_paint.h.
//
// Each vehicle's blue parts come from a small set of RGBA16 textures. For a non-Standard scheme we build a tinted copy
// of each: blue/cyan texels get the hue of the scheme's preview color, keep their own saturation and shading (with a
// per-texture value gain: 1.08 for the Arwing, higher for the dark Landmaster/Blue Marine hulls so picked colors stay
// bright), and keep their 1-bit alpha; cream, yellow, grey, white and red texels stay as they are. The copies are registered as
// Fast3D blended textures (mask all opaque, so 100% of the replacement shows) for the length of the vehicle draw, then
// unregistered. This replaces the old light-color tint, which multiplied the whole ship and turned blue hulls muddy.

#include "ship_paint.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

#include <libultra/gbi.h>

#include "libultraship/src/Context.h"
#include "libultraship/src/resource/ResourceManager.h"
#include "libultraship/src/resource/type/Texture.h"
#include "port/coop/game/ship_color.h"

namespace {

constexpr int kVehicleCount = 3;
constexpr int kMaxTextureCount = 4;

struct TextureSpec {
    const char* path;
    float minSat;    // lowest HSV saturation that counts as a blue trim texel
    float valueGain; // brightness multiplier for the recolored texel (shading stays, dark hulls lift)
    bool accent;     // true: takes the accent color in a two-color scheme; false: the primary color
};

constexpr TextureSpec kArwingTextures[] = {
    // Blue hull strips (primary), blue part of the Fox emblem (accent), blue panels (primary), cockpit blue lights
    // (accent).
    { "__OTR__ast_arwing/D_arwing_300D448", 0.22f, 1.08f, false },
    { "__OTR__ast_arwing/D_arwing_300F448", 0.22f, 1.08f, true },
    { "__OTR__ast_arwing/D_arwing_30119F0", 0.22f, 1.08f, false },
    { "__OTR__ast_arwing/D_arwing_30129F0", 0.22f, 1.08f, true },
};

constexpr TextureSpec kLandmasterTextures[] = {
    // Dark navy hull panel (value about 0.26; lifted so Gold and Azure stay clear of Standard): primary.
    { "__OTR__ast_landmaster/D_landmaster_30054A8", 0.22f, 2.0f, false },
    // Cyan lamp/light on the hatch: accent.
    { "__OTR__ast_landmaster/D_landmaster_3001680", 0.22f, 1.08f, true },
};

constexpr TextureSpec kBlueMarineTextures[] = {
    // Dark blue hull (value about 0.26; lifted like the Landmaster hull): primary.
    { "__OTR__ast_blue_marine/D_blue_marine_3003980", 0.22f, 2.0f, false },
    // Dark blue stripe on a beige panel: accent.
    { "__OTR__ast_blue_marine/D_blue_marine_3002980", 0.22f, 1.8f, true },
    // Blue-purple hull stripes; lower saturation floor so light and dark stripe rows recolor together: primary.
    { "__OTR__ast_blue_marine/D_blue_marine_3004180", 0.15f, 1.15f, false },
};

struct VehicleSpec {
    const TextureSpec* textures;
    int count;
};

constexpr VehicleSpec kVehicles[kVehicleCount] = {
    { kArwingTextures, (int) (sizeof(kArwingTextures) / sizeof(kArwingTextures[0])) },
    { kLandmasterTextures, (int) (sizeof(kLandmasterTextures) / sizeof(kLandmasterTextures[0])) },
    { kBlueMarineTextures, (int) (sizeof(kBlueMarineTextures) / sizeof(kBlueMarineTextures[0])) },
};

struct PaintedTexture {
    uint32_t key = 0;
    std::vector<uint8_t> data;
    bool tried = false;
    bool built = false;
};

// One cache list per vehicle and texture, keyed by the 24-bit RGB the paint targets, so custom colors and presets share
// the same path. unique_ptr keeps earlier data pointers valid when a later color adds an entry.
std::vector<std::unique_ptr<PaintedTexture>> sPainted[kVehicleCount][kMaxTextureCount];
std::vector<uint8_t> sMasks[kVehicleCount][kMaxTextureCount]; // one byte per texel, 0xFF selects the replacement

bool ValidVehicle(CoopShipPaintVehicle vehicle) {
    const int index = static_cast<int>(vehicle);

    return (index >= 0) && (index < kVehicleCount);
}

void RgbToHsv(float r, float g, float b, float& h, float& s, float& v) {
    const float mx = (std::max)((std::max)(r, g), b); // parentheses: Windows headers define min and max as macros
    const float mn = (std::min)((std::min)(r, g), b);
    const float d = mx - mn;

    v = mx;
    s = (mx > 0.0f) ? (d / mx) : 0.0f;
    if (d <= 0.0f) {
        h = 0.0f;
        return;
    }
    if (mx == r) {
        h = 60.0f * std::fmod((g - b) / d, 6.0f);
    } else if (mx == g) {
        h = 60.0f * (((b - r) / d) + 2.0f);
    } else {
        h = 60.0f * (((r - g) / d) + 4.0f);
    }
    if (h < 0.0f) {
        h += 360.0f;
    }
}

void HsvToRgb(float h, float s, float v, float& r, float& g, float& b) {
    const float c = v * s;
    const float hp = h / 60.0f;
    const float x = c * (1.0f - std::fabs(std::fmod(hp, 2.0f) - 1.0f));
    const float m = v - c;
    float r1 = 0.0f, g1 = 0.0f, b1 = 0.0f;

    switch (((int) hp) % 6) {
        case 0: r1 = c; g1 = x; break;
        case 1: r1 = x; g1 = c; break;
        case 2: g1 = c; b1 = x; break;
        case 3: g1 = x; b1 = c; break;
        case 4: r1 = x; b1 = c; break;
        default: r1 = c; b1 = x; break;
    }
    r = r1 + m;
    g = g1 + m;
    b = b1 + m;
}

int Channel5(float c) {
    const int v = (int) std::lround(c * 31.0f);

    return (v < 0) ? 0 : ((v > 31) ? 31 : v);
}

// Recolors one big-endian RGBA16 texel for the target hue (in degrees); returns the new 16-bit value.
uint16_t RecolorTexel(uint16_t texel, float targetHue, float targetSat, float minSat, float valueGain) {
    const uint16_t alpha = texel & 1u;
    const float r = (float) ((texel >> 11) & 31u) / 31.0f;
    const float g = (float) ((texel >> 6) & 31u) / 31.0f;
    const float b = (float) ((texel >> 1) & 31u) / 31.0f;
    float h, s, v;

    RgbToHsv(r, g, b, h, s, v);
    // Only the blue/cyan family (the ship's trim) changes; cream, yellow, grey, white and red keep their colors.
    if ((h < 160.0f) || (h > 280.0f) || (s < minSat) || (v < 0.12f)) {
        return texel;
    }
    const float newSat = (std::min)(1.0f, s * (targetSat / 0.75f));
    const float newVal = (std::min)(1.0f, v * valueGain);
    float nr, ng, nb;

    HsvToRgb(targetHue, newSat, newVal, nr, ng, nb);
    return (uint16_t) (((uint16_t) Channel5(nr) << 11) | ((uint16_t) Channel5(ng) << 6) |
                       ((uint16_t) Channel5(nb) << 1) | alpha);
}

// Returns the replacement bytes for texture texIndex of vehicle and a target RGB (24-bit), building them on first use;
// nullptr when the texture cannot be loaded (for example when game data is not mounted).
const uint8_t* PaintedData(int vehicle, int texIndex, const uint8_t rgb[3]) {
    if ((vehicle < 0) || (vehicle >= kVehicleCount) || (texIndex < 0) || (texIndex >= kVehicles[vehicle].count) ||
        (rgb == nullptr)) {
        return nullptr;
    }
    const uint32_t key = ((uint32_t) rgb[0] << 16) | ((uint32_t) rgb[1] << 8) | (uint32_t) rgb[2];
    PaintedTexture* found = nullptr;

    for (const std::unique_ptr<PaintedTexture>& item : sPainted[vehicle][texIndex]) {
        if (item->key == key) {
            found = item.get();
            break;
        }
    }
    if (found == nullptr) {
        sPainted[vehicle][texIndex].push_back(std::make_unique<PaintedTexture>());
        found = sPainted[vehicle][texIndex].back().get();
        found->key = key;
    }
    PaintedTexture& entry = *found;

    if (entry.tried) {
        return entry.built ? entry.data.data() : nullptr;
    }
    entry.tried = true;
    std::shared_ptr<Ship::Context> context = Ship::Context::GetInstance();
    std::shared_ptr<Ship::ResourceManager> manager = context ? context->GetResourceManager() : nullptr;

    if (manager == nullptr) {
        return nullptr;
    }
    const TextureSpec& spec = kVehicles[vehicle].textures[texIndex];
    std::shared_ptr<Ship::IResource> resource = manager->LoadResourceProcess(spec.path);
    std::shared_ptr<Fast::Texture> texture = std::dynamic_pointer_cast<Fast::Texture>(resource);

    if ((texture == nullptr) || (texture->Type != Fast::TextureType::RGBA16bpp) || (texture->ImageData == nullptr) ||
        (texture->Width == 0) || (texture->Height == 0)) {
        return nullptr;
    }
    const uint32_t count = (uint32_t) texture->Width * (uint32_t) texture->Height;
    const uint32_t bytes = count * 2u;

    if (texture->ImageDataSize < bytes) {
        return nullptr;
    }
    float targetHue, targetSat, targetVal;

    RgbToHsv((float) rgb[0] / 255.0f, (float) rgb[1] / 255.0f, (float) rgb[2] / 255.0f, targetHue, targetSat, targetVal);
    (void) targetVal;
    entry.data.resize(bytes);
    for (uint32_t i = 0; i < count; i++) {
        const uint16_t texel = (uint16_t) (((uint16_t) texture->ImageData[2u * i] << 8) |
                                           (uint16_t) texture->ImageData[2u * i + 1u]);
        const uint16_t painted = RecolorTexel(texel, targetHue, targetSat, spec.minSat, spec.valueGain);

        entry.data[2u * i] = (uint8_t) (painted >> 8);
        entry.data[2u * i + 1u] = (uint8_t) (painted & 0xFFu);
    }
    if (sMasks[vehicle][texIndex].size() != count) {
        sMasks[vehicle][texIndex].assign(count, 0xFFu);
    }
    entry.built = true;
    return entry.data.data();
}

// Writes one G_REGBLENDEDTEX command: two Gfx entries, then advances pkt past both. The gSPRegisterBlendedTex
// macro in this tree writes both halves to the same entry, which leaves an opcode byte from a pointer, so the two
// entries are put down here as the Fast3D interpreter's handler reads them.
void EmitBlendedTex(Gfx*& pkt, const char* image, const uint8_t* mask, const uint8_t* replacement) {
    pkt[0].words.w0 = _SHIFTL(G_REGBLENDEDTEX, 24, 8);
    pkt[0].words.w1 = (uintptr_t) image;
    pkt[1].words.w0 = (uintptr_t) mask;
    pkt[1].words.w1 = (uintptr_t) replacement;
    pkt += 2;
}

} // namespace

extern "C" {

bool CoopShipPaint_Begin(void* gfx, int32_t player, uint8_t scheme, uint8_t accent, CoopShipPaintVehicle vehicle) {
    Gfx** list = (Gfx**) gfx; // gfx is &gMasterDisp: the address of the display list pointer

    if ((list == nullptr) || (*list == nullptr) || !ValidVehicle(vehicle)) {
        return false;
    }
    if (scheme >= COOP_SHIP_SCHEME_COUNT) {
        scheme = COOP_SHIP_SCHEME_DEFAULT;
    }
    if (accent >= COOP_SHIP_ACCENT_COUNT) {
        accent = COOP_SHIP_ACCENT_MATCH;
    }
    Gfx* pkt = *list;
    const int v = static_cast<int>(vehicle);
    const VehicleSpec& spec = kVehicles[v];
    const uint8_t* data[kMaxTextureCount] = {};

    // All or nothing: a partial override would recolor only some parts of the vehicle, and the trace mark would
    // still report the scheme. Check every texture that needs an override first, then emit them all. A texture whose
    // role is Standard needs none: with a Standard primary and a chosen accent, the primary textures stay upstream's.
    for (int i = 0; i < spec.count; i++) {
        const bool accentRole = spec.textures[i].accent;
        uint8_t targetScheme;
        uint8_t rgb[3];

        if (accentRole) {
            targetScheme = (accent == COOP_SHIP_ACCENT_MATCH)
                               ? scheme
                               : ((accent == COOP_SHIP_ACCENT_CUSTOM) ? COOP_SHIP_SCHEME_CUSTOM
                                                                      : (uint8_t) (accent - 1));
        } else {
            targetScheme = scheme;
        }
        if (targetScheme == COOP_SHIP_SCHEME_DEFAULT) {
            data[i] = nullptr;
            continue;
        }
        CoopShipColor_ResolveTarget(player, scheme, accent, accentRole, rgb);
        data[i] = PaintedData(v, i, rgb);
        if ((data[i] == nullptr) || sMasks[v][i].empty()) {
            return false;
        }
    }
    int emitted = 0;

    for (int i = 0; i < spec.count; i++) {
        if (data[i] != nullptr) {
            EmitBlendedTex(pkt, spec.textures[i].path, sMasks[v][i].data(), data[i]);
            emitted++;
        }
    }
    *list = pkt;
    return emitted > 0;
}

void CoopShipPaint_End(void* gfx, CoopShipPaintVehicle vehicle) {
    Gfx** list = (Gfx**) gfx; // gfx is &gMasterDisp, as in CoopShipPaint_Begin
    Gfx* pkt;

    if ((list == nullptr) || (*list == nullptr) || !ValidVehicle(vehicle)) {
        return;
    }
    pkt = *list;
    const int v = static_cast<int>(vehicle);
    const VehicleSpec& spec = kVehicles[v];

    for (int i = 0; i < spec.count; i++) {
        EmitBlendedTex(pkt, spec.textures[i].path, nullptr, nullptr);
    }
    *list = pkt;
}

} // extern "C"
