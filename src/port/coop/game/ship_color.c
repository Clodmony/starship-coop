#include "ship_color.h"

#include <ctype.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

static const char* const sNames[COOP_SHIP_SCHEME_PRESETS] = {
    "Standard", "Crimson", "Gold", "Emerald", "Azure", "Violet", "Teal", "Rose",
};
static const uint8_t sDefaultCustom[3] = { 255, 128, 0 };
static const uint8_t sDefaultAccentCustom[3] = { 0, 200, 255 };

// Preview colors for swatches and the target hue of the vehicle recolor (ship_paint.cpp); Standard is each vehicle's
// own blue and is never recolored.
static const uint8_t sPreview[COOP_SHIP_SCHEME_PRESETS][3] = {
    { 120, 170, 255 }, { 255, 65, 65 },  { 255, 205, 60 }, { 70, 225, 110 },
    { 70, 165, 255 },  { 195, 100, 255 }, { 60, 225, 210 }, { 255, 120, 185 },
};

// A front-view Arwing for a small preview: B light hull, D dark hull, G cockpit glass, X primary trim (wing edges),
// A accent trim (emblem), . empty.
static const char* const sPreviewRows[COOP_SHIP_PREVIEW_H] = {
    "......B......", ".....BBB.....", "....BBGBB....", "...BBDBDBB...", ".XXBBBABBBXX.",
    "XXBBBBABBBBXX", "XX..BBDBB..XX", "X....BBB....X", "......D......",
};

static const uint8_t sPreviewBody[3] = { 190, 202, 218 };
static const uint8_t sPreviewDark[3] = { 116, 130, 152 };
static const uint8_t sPreviewGlass[3] = { 10, 33, 72 };

static uint8_t sScheme[COOP_SHIP_COLOR_PLAYERS];
static uint8_t sAccent[COOP_SHIP_COLOR_PLAYERS]; // COOP_SHIP_ACCENT_MATCH by default
static uint8_t sCustom[COOP_SHIP_COLOR_PLAYERS][3];
static uint8_t sAccentCustom[COOP_SHIP_COLOR_PLAYERS][3];
static int32_t sDrawn[COOP_SHIP_COLOR_PLAYERS];
static int32_t sDrawnAccent[COOP_SHIP_COLOR_PLAYERS];

static bool ValidRgb(const uint8_t rgb[3]) {
    return (rgb != NULL) && ((rgb[0] | rgb[1] | rgb[2]) != 0);
}

int32_t CoopShipColor_Count(void) {
    return COOP_SHIP_SCHEME_COUNT;
}

const char* CoopShipColor_Name(uint8_t scheme) {
    if (scheme == COOP_SHIP_SCHEME_CUSTOM) {
        return "Custom";
    }
    return (scheme < COOP_SHIP_SCHEME_PRESETS) ? sNames[scheme] : "";
}

const uint8_t* CoopShipColor_Rgb(uint8_t scheme) {
    if (scheme == COOP_SHIP_SCHEME_CUSTOM) {
        return sDefaultCustom;
    }
    return (scheme < COOP_SHIP_SCHEME_PRESETS) ? sPreview[scheme] : NULL;
}

const uint8_t* CoopShipColor_DefaultCustomRgb(void) {
    return sDefaultCustom;
}

const uint8_t* CoopShipColor_DefaultAccentCustomRgb(void) {
    return sDefaultAccentCustom;
}

const char* CoopShipAccent_Name(uint8_t accent) {
    if (accent == COOP_SHIP_ACCENT_MATCH) {
        return "Match primary";
    }
    if (accent == COOP_SHIP_ACCENT_CUSTOM) {
        return "Custom";
    }
    if ((accent >= 1) && (accent <= COOP_SHIP_SCHEME_PRESETS)) {
        return sNames[accent - 1];
    }
    return "";
}

uint8_t CoopShipAccent_Resolve(uint8_t primary, uint8_t accent) {
    if (primary >= COOP_SHIP_SCHEME_COUNT) {
        primary = COOP_SHIP_SCHEME_DEFAULT;
    }
    if (accent == COOP_SHIP_ACCENT_MATCH) {
        return primary;
    }
    if (accent == COOP_SHIP_ACCENT_CUSTOM) {
        return COOP_SHIP_SCHEME_CUSTOM;
    }
    if ((accent >= 1) && (accent <= COOP_SHIP_SCHEME_PRESETS)) {
        return (uint8_t) (accent - 1);
    }
    return COOP_SHIP_SCHEME_DEFAULT;
}

void CoopShipColor_SchemeRgb(uint8_t scheme, const uint8_t custom[3], uint8_t out[3]) {
    const uint8_t* rgb;

    if (out == NULL) {
        return;
    }
    if (scheme == COOP_SHIP_SCHEME_CUSTOM) {
        rgb = ValidRgb(custom) ? custom : sDefaultCustom;
    } else if (scheme < COOP_SHIP_SCHEME_PRESETS) {
        rgb = sPreview[scheme];
    } else {
        rgb = sPreview[COOP_SHIP_SCHEME_DEFAULT];
    }
    out[0] = rgb[0];
    out[1] = rgb[1];
    out[2] = rgb[2];
}

void CoopShipColor_ResolveTarget(int32_t index, uint8_t scheme, uint8_t accent, bool accentRole, uint8_t out[3]) {
    uint8_t custom[3] = { 0, 0, 0 };
    uint8_t accentRgb[3] = { 0, 0, 0 };
    uint8_t targetScheme;

    if ((index >= 0) && (index < COOP_SHIP_COLOR_PLAYERS)) {
        memcpy(custom, sCustom[index], 3);
        memcpy(accentRgb, sAccentCustom[index], 3);
    }
    if (scheme >= COOP_SHIP_SCHEME_COUNT) {
        scheme = COOP_SHIP_SCHEME_DEFAULT;
    }
    if (accent >= COOP_SHIP_ACCENT_COUNT) {
        accent = COOP_SHIP_ACCENT_MATCH;
    }
    if (accentRole) {
        if (accent == COOP_SHIP_ACCENT_CUSTOM) {
            CoopShipColor_SchemeRgb(COOP_SHIP_SCHEME_CUSTOM, ValidRgb(accentRgb) ? accentRgb : sDefaultAccentCustom, out);
            return;
        }
        targetScheme = (accent == COOP_SHIP_ACCENT_MATCH) ? scheme : CoopShipAccent_Resolve(scheme, accent);
    } else {
        targetScheme = scheme;
    }
    CoopShipColor_SchemeRgb(targetScheme, custom, out);
}

void CoopShipColor_Resolve(int32_t index, uint8_t scheme, uint8_t accent, uint8_t primaryOut[3], uint8_t accentOut[3]) {
    CoopShipColor_ResolveTarget(index, scheme, accent, false, primaryOut);
    CoopShipColor_ResolveTarget(index, scheme, accent, true, accentOut);
}

CoopShipPx CoopShipPreview_At(int32_t x, int32_t y) {
    if ((x < 0) || (x >= COOP_SHIP_PREVIEW_W) || (y < 0) || (y >= COOP_SHIP_PREVIEW_H)) {
        return COOP_SHIP_PX_EMPTY;
    }
    switch (sPreviewRows[y][x]) {
        case 'B':
            return COOP_SHIP_PX_BODY;
        case 'D':
            return COOP_SHIP_PX_DARK;
        case 'G':
            return COOP_SHIP_PX_GLASS;
        case 'X':
            return COOP_SHIP_PX_TRIM;
        case 'A':
            return COOP_SHIP_PX_ACCENT;
        default:
            return COOP_SHIP_PX_EMPTY;
    }
}

void CoopShipPreview_RgbColors(CoopShipPx kind, const uint8_t primary[3], const uint8_t accent[3], uint8_t out[3]) {
    const uint8_t* rgb = NULL;

    if (out == NULL) {
        return;
    }
    switch (kind) {
        case COOP_SHIP_PX_BODY:
            rgb = sPreviewBody;
            break;
        case COOP_SHIP_PX_DARK:
            rgb = sPreviewDark;
            break;
        case COOP_SHIP_PX_GLASS:
            rgb = sPreviewGlass;
            break;
        case COOP_SHIP_PX_TRIM:
            rgb = primary;
            break;
        case COOP_SHIP_PX_ACCENT:
            rgb = accent;
            break;
        default:
            break;
    }
    out[0] = (rgb != NULL) ? rgb[0] : 0;
    out[1] = (rgb != NULL) ? rgb[1] : 0;
    out[2] = (rgb != NULL) ? rgb[2] : 0;
}

void CoopShipPreview_RgbTwo(CoopShipPx kind, uint8_t scheme, uint8_t accent, uint8_t out[3]) {
    uint8_t primary[3];
    uint8_t accentRgb[3];

    if (out == NULL) {
        return;
    }
    CoopShipColor_Resolve(-1, scheme, accent, primary, accentRgb);
    CoopShipPreview_RgbColors(kind, primary, accentRgb, out);
}

void CoopShipPreview_Rgb(CoopShipPx kind, uint8_t scheme, uint8_t out[3]) {
    CoopShipPreview_RgbTwo(kind, scheme, COOP_SHIP_ACCENT_MATCH, out);
}

void CoopShipColor_Set(int32_t index, uint8_t scheme) {
    if ((index < 0) || (index >= COOP_SHIP_COLOR_PLAYERS)) {
        return;
    }
    sScheme[index] = (scheme < COOP_SHIP_SCHEME_COUNT) ? scheme : COOP_SHIP_SCHEME_DEFAULT;
}

void CoopShipColor_SetAccent(int32_t index, uint8_t accent) {
    if ((index < 0) || (index >= COOP_SHIP_COLOR_PLAYERS)) {
        return;
    }
    sAccent[index] = (accent < COOP_SHIP_ACCENT_COUNT) ? accent : COOP_SHIP_ACCENT_MATCH;
}

void CoopShipColor_ClearAll(void) {
    memset(sScheme, 0, sizeof(sScheme));
    memset(sAccent, 0, sizeof(sAccent));
    memset(sCustom, 0, sizeof(sCustom));
    memset(sAccentCustom, 0, sizeof(sAccentCustom));
}

void CoopShipColor_SetCustom(int32_t index, const uint8_t rgb[3]) {
    if ((index < 0) || (index >= COOP_SHIP_COLOR_PLAYERS)) {
        return;
    }
    if (rgb != NULL) {
        memcpy(sCustom[index], rgb, 3);
    } else {
        memset(sCustom[index], 0, 3);
    }
}

void CoopShipColor_SetAccentCustom(int32_t index, const uint8_t rgb[3]) {
    if ((index < 0) || (index >= COOP_SHIP_COLOR_PLAYERS)) {
        return;
    }
    if (rgb != NULL) {
        memcpy(sAccentCustom[index], rgb, 3);
    } else {
        memset(sAccentCustom[index], 0, 3);
    }
}

void CoopShipColor_GetCustom(int32_t index, uint8_t out[3]) {
    const uint8_t* rgb = ValidRgb((index >= 0 && index < COOP_SHIP_COLOR_PLAYERS) ? sCustom[index] : NULL)
                             ? sCustom[index]
                             : sDefaultCustom;

    if (out != NULL) {
        memcpy(out, rgb, 3);
    }
}

void CoopShipColor_GetAccentCustom(int32_t index, uint8_t out[3]) {
    const uint8_t* rgb = ValidRgb((index >= 0 && index < COOP_SHIP_COLOR_PLAYERS) ? sAccentCustom[index] : NULL)
                             ? sAccentCustom[index]
                             : sDefaultAccentCustom;

    if (out != NULL) {
        memcpy(out, rgb, 3);
    }
}

uint8_t CoopShipColor_Get(int32_t index) {
    if ((index < 0) || (index >= COOP_SHIP_COLOR_PLAYERS)) {
        return COOP_SHIP_SCHEME_DEFAULT;
    }
    return sScheme[index];
}

uint8_t CoopShipColor_GetAccent(int32_t index) {
    if ((index < 0) || (index >= COOP_SHIP_COLOR_PLAYERS)) {
        return COOP_SHIP_ACCENT_MATCH;
    }
    return sAccent[index];
}

const uint8_t* CoopShipColor_PlayerRgb(int32_t index) {
    if ((index < 0) || (index >= COOP_SHIP_COLOR_PLAYERS)) {
        return NULL;
    }
    if (sScheme[index] == COOP_SHIP_SCHEME_CUSTOM) {
        return ValidRgb(sCustom[index]) ? sCustom[index] : sDefaultCustom;
    }
    return sPreview[(sScheme[index] < COOP_SHIP_SCHEME_PRESETS) ? sScheme[index] : COOP_SHIP_SCHEME_DEFAULT];
}

void CoopShipColor_BeginFrame(void) {
    int i;

    for (i = 0; i < COOP_SHIP_COLOR_PLAYERS; i++) {
        sDrawn[i] = -1;
        sDrawnAccent[i] = -1;
    }
}

void CoopShipColor_MarkDrawn(int32_t index, uint8_t scheme) {
    CoopShipColor_MarkDrawnTwo(index, scheme, COOP_SHIP_ACCENT_MATCH);
}

void CoopShipColor_MarkDrawnTwo(int32_t index, uint8_t scheme, uint8_t accent) {
    if ((index >= 0) && (index < COOP_SHIP_COLOR_PLAYERS)) {
        sDrawn[index] = scheme;
        sDrawnAccent[index] = accent;
    }
}

int32_t CoopShipColor_Drawn(int32_t index) {
    if ((index < 0) || (index >= COOP_SHIP_COLOR_PLAYERS)) {
        return -1;
    }
    return sDrawn[index];
}

int32_t CoopShipColor_DrawnAccent(int32_t index) {
    if ((index < 0) || (index >= COOP_SHIP_COLOR_PLAYERS)) {
        return -1;
    }
    return sDrawnAccent[index];
}

static bool SameText(const char* a, const char* b) {
    if ((a == NULL) || (b == NULL)) {
        return false;
    }
    while ((*a != '\0') && (*b != '\0')) {
        if (tolower((unsigned char) *a) != tolower((unsigned char) *b)) {
            return false;
        }
        a++;
        b++;
    }
    return (*a == '\0') && (*b == '\0');
}

static int HexDigit(char c) {
    if ((c >= '0') && (c <= '9')) {
        return c - '0';
    }
    if ((c >= 'a') && (c <= 'f')) {
        return c - 'a' + 10;
    }
    if ((c >= 'A') && (c <= 'F')) {
        return c - 'A' + 10;
    }
    return -1;
}

static bool ParseHexRgb(const char* text, uint8_t out[3]) {
    int d[6];
    int i;

    if (text == NULL) {
        return false;
    }
    for (i = 0; i < 6; i++) {
        d[i] = HexDigit(text[i]);
        if (d[i] < 0) {
            return false;
        }
    }
    if (text[6] != '\0') {
        return false;
    }
    out[0] = (uint8_t) ((d[0] << 4) | d[1]);
    out[1] = (uint8_t) ((d[2] << 4) | d[3]);
    out[2] = (uint8_t) ((d[4] << 4) | d[5]);
    return true;
}

bool CoopShipColor_FormatPalette(uint8_t scheme, uint8_t accent, const uint8_t primaryRgb[3],
                                 const uint8_t accentRgb[3], char* out, size_t cap) {
    uint8_t primary[3];
    uint8_t accentColor[3];
    const char* pName;
    const char* aName;
    int n;

    if ((out == NULL) || (cap == 0) || (scheme >= COOP_SHIP_SCHEME_COUNT) || (accent >= COOP_SHIP_ACCENT_COUNT)) {
        return false;
    }
    pName = CoopShipColor_Name(scheme);
    aName = CoopShipAccent_Name(accent);
    if ((pName[0] == '\0') || (aName[0] == '\0')) {
        return false;
    }
    CoopShipColor_SchemeRgb(scheme, ValidRgb(primaryRgb) ? primaryRgb : sDefaultCustom, primary);
    if (accent == COOP_SHIP_ACCENT_CUSTOM) {
        memset(accentColor, 0, sizeof(accentColor));
        accentColor[0] = 0;
        const uint8_t* chosen = ValidRgb(accentRgb) ? accentRgb : sDefaultAccentCustom;

        memcpy(accentColor, chosen, 3);
    } else {
        uint8_t dummy[3] = { 0, 0, 0 };

        CoopShipColor_Resolve(-1, scheme, accent, dummy, accentColor);
        if (ValidRgb(primaryRgb) && ((accent == COOP_SHIP_ACCENT_MATCH) ||
                                     (accent == (uint8_t) (scheme + 1)))) {
            CoopShipColor_SchemeRgb(scheme, primaryRgb, accentColor);
        }
    }
    n = snprintf(out, cap, "STARSHIP-COLOR-1|%s|%s|%02X%02X%02X|%02X%02X%02X", pName, aName, primary[0], primary[1],
                 primary[2], accentColor[0], accentColor[1], accentColor[2]);
    return (n > 0) && ((size_t) n < cap);
}

bool CoopShipColor_ParsePalette(const char* text, uint8_t* scheme, uint8_t* accent, uint8_t primaryRgb[3],
                                uint8_t accentRgb[3], char* why, size_t whyCap) {
    char copy[COOP_SHIP_PALETTE_CODE_SIZE * 2];
    char head[40];
    char pName[24];
    char aName[24];
    char pHex[16];
    char aHex[16];
    char extra[4];
    int fields;
    int pFound = -1;
    int aFound = -1;
    int i;
    uint8_t pRgb[3];
    uint8_t aRgb[3];

    if (why != NULL && whyCap > 0) {
        why[0] = '\0';
    }
    if ((text == NULL) || (text[0] == '\0')) {
        if (why != NULL) {
            snprintf(why, whyCap, "Paste a palette code first.");
        }
        return false;
    }
    if (strlen(text) >= sizeof(copy)) {
        if (why != NULL) {
            snprintf(why, whyCap, "The palette code is too long.");
        }
        return false;
    }
    snprintf(copy, sizeof(copy), "%s", text);
    fields = sscanf(copy, "%39[^|]|%23[^|]|%23[^|]|%15[^|]|%15[^|]|%3s", head, pName, aName, pHex, aHex, extra);
    if ((fields != 5) || !SameText(head, "STARSHIP-COLOR-1")) {
        if (why != NULL) {
            snprintf(why, whyCap, "That is not a Starship palette code (it starts STARSHIP-COLOR-1|).");
        }
        return false;
    }
    if ((pName[0] == ' ') || (pName[0] == '\0')) {
        if (why != NULL) {
            snprintf(why, whyCap, "The palette code has no primary color.");
        }
        return false;
    }
    for (i = 0; i < COOP_SHIP_SCHEME_COUNT; i++) {
        if (SameText(pName, CoopShipColor_Name((uint8_t) i))) {
            pFound = i;
            break;
        }
    }
    for (i = 0; i < COOP_SHIP_ACCENT_COUNT; i++) {
        if (SameText(aName, CoopShipAccent_Name((uint8_t) i))) {
            aFound = i;
            break;
        }
    }
    if ((pFound < 0) || (aFound < 0)) {
        if (why != NULL) {
            snprintf(why, whyCap, "The palette code names a color this build does not have.");
        }
        return false;
    }
    if (!ParseHexRgb(pHex, pRgb) || !ParseHexRgb(aHex, aRgb)) {
        if (why != NULL) {
            snprintf(why, whyCap, "The palette code needs two 6-digit hex colors (RRGGBB).");
        }
        return false;
    }
    if (scheme != NULL) {
        *scheme = (uint8_t) pFound;
    }
    if (accent != NULL) {
        *accent = (uint8_t) aFound;
    }
    if (primaryRgb != NULL) {
        memcpy(primaryRgb, pRgb, 3);
    }
    if (accentRgb != NULL) {
        memcpy(accentRgb, aRgb, 3);
    }
    return true;
}
