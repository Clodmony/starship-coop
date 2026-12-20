#include "ship_color.h"

#include <stddef.h>
#include <string.h>

static const char* const sNames[COOP_SHIP_SCHEME_COUNT] = {
    "Standard", "Crimson", "Gold", "Emerald", "Azure", "Violet", "Teal", "Rose",
};

// Preview colors for swatches and the target hue of the Arwing recolor (ship_paint.cpp); Standard is the Arwing's own
// blue and is never recolored.
static const uint8_t sPreview[COOP_SHIP_SCHEME_COUNT][3] = {
    { 120, 170, 255 }, { 255, 65, 65 },  { 255, 205, 60 }, { 70, 225, 110 },
    { 70, 165, 255 },  { 195, 100, 255 }, { 60, 225, 210 }, { 255, 120, 185 },
};

// A front-view Arwing for a small preview: B light hull, D dark hull, G cockpit glass, X scheme trim, . empty.
static const char* const sPreviewRows[COOP_SHIP_PREVIEW_H] = {
    "......B......", ".....BBB.....", "....BBGBB....", "...BBDBDBB...", ".XXBBBXBBBXX.",
    "XXBBBBXBBBBXX", "XX..BBDBB..XX", "X....BBB....X", "......D......",
};

static const uint8_t sPreviewBody[3] = { 190, 202, 218 };
static const uint8_t sPreviewDark[3] = { 116, 130, 152 };
static const uint8_t sPreviewGlass[3] = { 10, 33, 72 };

static uint8_t sScheme[COOP_SHIP_COLOR_PLAYERS];
static int32_t sDrawn[COOP_SHIP_COLOR_PLAYERS];

int32_t CoopShipColor_Count(void) {
    return COOP_SHIP_SCHEME_COUNT;
}

const char* CoopShipColor_Name(uint8_t scheme) {
    return (scheme < COOP_SHIP_SCHEME_COUNT) ? sNames[scheme] : "";
}

const uint8_t* CoopShipColor_Rgb(uint8_t scheme) {
    return (scheme < COOP_SHIP_SCHEME_COUNT) ? sPreview[scheme] : NULL;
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
        default:
            return COOP_SHIP_PX_EMPTY;
    }
}

void CoopShipPreview_Rgb(CoopShipPx kind, uint8_t scheme, uint8_t out[3]) {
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
            rgb = sPreview[(scheme < COOP_SHIP_SCHEME_COUNT) ? scheme : COOP_SHIP_SCHEME_DEFAULT];
            break;
        default:
            break;
    }
    out[0] = (rgb != NULL) ? rgb[0] : 0;
    out[1] = (rgb != NULL) ? rgb[1] : 0;
    out[2] = (rgb != NULL) ? rgb[2] : 0;
}

void CoopShipColor_Set(int32_t index, uint8_t scheme) {
    if ((index < 0) || (index >= COOP_SHIP_COLOR_PLAYERS)) {
        return;
    }
    sScheme[index] = (scheme < COOP_SHIP_SCHEME_COUNT) ? scheme : COOP_SHIP_SCHEME_DEFAULT;
}

void CoopShipColor_ClearAll(void) {
    memset(sScheme, 0, sizeof(sScheme));
}

uint8_t CoopShipColor_Get(int32_t index) {
    if ((index < 0) || (index >= COOP_SHIP_COLOR_PLAYERS)) {
        return COOP_SHIP_SCHEME_DEFAULT;
    }
    return sScheme[index];
}

void CoopShipColor_BeginFrame(void) {
    int i;

    for (i = 0; i < COOP_SHIP_COLOR_PLAYERS; i++) {
        sDrawn[i] = -1;
    }
}

void CoopShipColor_MarkDrawn(int32_t index, uint8_t scheme) {
    if ((index >= 0) && (index < COOP_SHIP_COLOR_PLAYERS)) {
        sDrawn[index] = scheme;
    }
}

int32_t CoopShipColor_Drawn(int32_t index) {
    if ((index < 0) || (index >= COOP_SHIP_COLOR_PLAYERS)) {
        return -1;
    }
    return sDrawn[index];
}
