// Display-only Arwing recolor for co-op ship colors, see ship_paint.h.
//
// The Arwing's blue trim comes from four RGBA16 textures. For a non-Standard scheme we build a tinted copy of each:
// blue/cyan texels get the hue of the scheme's preview color, keep their own saturation and brightness, and keep their
// 1-bit alpha; cream, yellow, grey, white and red texels stay as they are. The copies are registered as Fast3D blended
// textures (mask all opaque, so 100% of the replacement shows) for the length of the Arwing skeleton draw, then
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

constexpr int kTextureCount = 4;
const char* const kPaths[kTextureCount] = {
    "__OTR__ast_arwing/D_arwing_300D448", // blue hull strips
    "__OTR__ast_arwing/D_arwing_300F448", // blue part of the Fox emblem
    "__OTR__ast_arwing/D_arwing_30119F0", // blue panels
    "__OTR__ast_arwing/D_arwing_30129F0", // cockpit blue lights
};

struct PaintedTexture {
    std::vector<uint8_t> data;
    bool tried = false;
    bool built = false;
};

PaintedTexture sPainted[kTextureCount][COOP_SHIP_SCHEME_COUNT];
std::vector<uint8_t> sMasks[kTextureCount]; // one byte per texel, 0xFF selects the replacement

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
uint16_t RecolorTexel(uint16_t texel, float targetHue, float targetSat) {
    const uint16_t alpha = texel & 1u;
    const float r = (float) ((texel >> 11) & 31u) / 31.0f;
    const float g = (float) ((texel >> 6) & 31u) / 31.0f;
    const float b = (float) ((texel >> 1) & 31u) / 31.0f;
    float h, s, v;

    RgbToHsv(r, g, b, h, s, v);
    // Only the blue/cyan family (the ship's trim) changes; cream, yellow, grey, white and red keep their colors.
    if ((h < 160.0f) || (h > 280.0f) || (s < 0.22f) || (v < 0.12f)) {
        return texel;
    }
    const float newSat = (std::min)(1.0f, s * (targetSat / 0.75f));
    const float newVal = (std::min)(1.0f, v * 1.08f);
    float nr, ng, nb;

    HsvToRgb(targetHue, newSat, newVal, nr, ng, nb);
    return (uint16_t) (((uint16_t) Channel5(nr) << 11) | ((uint16_t) Channel5(ng) << 6) |
                       ((uint16_t) Channel5(nb) << 1) | alpha);
}

// Returns the replacement bytes for texture texIndex and scheme, building them on first use; nullptr when the texture
// cannot be loaded (for example when game data is not mounted).
const uint8_t* PaintedData(int texIndex, uint8_t scheme) {
    if ((texIndex < 0) || (texIndex >= kTextureCount) || (scheme == COOP_SHIP_SCHEME_DEFAULT) ||
        (scheme >= COOP_SHIP_SCHEME_COUNT)) {
        return nullptr;
    }
    PaintedTexture& entry = sPainted[texIndex][scheme];

    if (entry.tried) {
        return entry.built ? entry.data.data() : nullptr;
    }
    entry.tried = true;
    const uint8_t* rgb = CoopShipColor_Rgb(scheme);
    std::shared_ptr<Ship::Context> context = Ship::Context::GetInstance();
    std::shared_ptr<Ship::ResourceManager> manager = context ? context->GetResourceManager() : nullptr;

    if ((rgb == nullptr) || (manager == nullptr)) {
        return nullptr;
    }
    std::shared_ptr<Ship::IResource> resource = manager->LoadResourceProcess(kPaths[texIndex]);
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
        const uint16_t painted = RecolorTexel(texel, targetHue, targetSat);

        entry.data[2u * i] = (uint8_t) (painted >> 8);
        entry.data[2u * i + 1u] = (uint8_t) (painted & 0xFFu);
    }
    if (sMasks[texIndex].size() != count) {
        sMasks[texIndex].assign(count, 0xFFu);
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

bool CoopShipPaint_Begin(void* gfx, uint8_t scheme) {
    Gfx** list = (Gfx**) gfx; // gfx is &gMasterDisp: the address of the display list pointer
    bool any = false;

    if ((list == nullptr) || (*list == nullptr) || (scheme == COOP_SHIP_SCHEME_DEFAULT) ||
        (scheme >= COOP_SHIP_SCHEME_COUNT)) {
        return false;
    }
    Gfx* pkt = *list;

    for (int i = 0; i < kTextureCount; i++) {
        const uint8_t* data = PaintedData(i, scheme);

        if ((data == nullptr) || sMasks[i].empty()) {
            continue;
        }
        EmitBlendedTex(pkt, kPaths[i], sMasks[i].data(), data);
        any = true;
    }
    *list = pkt;
    return any;
}

void CoopShipPaint_End(void* gfx) {
    Gfx** list = (Gfx**) gfx; // gfx is &gMasterDisp, as in CoopShipPaint_Begin
    Gfx* pkt;

    if ((list == nullptr) || (*list == nullptr)) {
        return;
    }
    pkt = *list;
    for (int i = 0; i < kTextureCount; i++) {
        EmitBlendedTex(pkt, kPaths[i], nullptr, nullptr);
    }
    *list = pkt;
}

} // extern "C"
