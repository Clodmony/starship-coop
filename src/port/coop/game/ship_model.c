#include "ship_model.h"

#include <stddef.h>
#include <string.h>

// The models of the picker, in id order. The ships after the Arwing are the entries of SHIPS in tools/coop/ship_swap.py:
// the same display list, scale and offset. The asset text is the game's resource name, the same string the asset
// symbols in include/assets hold. Id 0 is the Arwing: no asset (the draw code keeps its own draw).
static const CoopShipModelInfo sModels[COOP_SHIP_MODEL_COUNT] = {
    { "Arwing", NULL, 1.0f, { 0.0f, 0.0f, 0.0f } },
    { "Wolfen", "__OTR__ast_star_wolf/aStarWolfStandardShipDL", 0.80f, { 0.0f, 6.0f, 12.0f } },
    { "Upgraded Wolfen", "__OTR__ast_star_wolf/aStarWolfUpgradedShipDL", 0.62f, { 0.0f, 5.0f, 10.0f } },
    { "Venom Fighter 1", "__OTR__ast_enmy_planet/aVenomFighter1DL", 0.80f, { 0.0f, 3.0f, 4.0f } },
    { "Venom Fighter 2", "__OTR__ast_enmy_planet/aVenomFighter2DL", 0.80f, { 0.0f, 0.0f, 6.0f } },
    { "Attacker 1", "__OTR__ast_enmy_space/aAttacker1DL", 0.75f, { 0.0f, 0.0f, 20.0f } },
    { "Bill's ship", "__OTR__ast_allies/aBillShipDL", 0.80f, { 0.0f, 3.0f, 4.0f } },
    { "Katt's ship", "__OTR__ast_allies/aKattShipDL", 0.95f, { 0.0f, 3.0f, 6.0f } },
    { "Versus Arwing", "__OTR__ast_versus/D_versus_300EE80", 0.85f, { 0.0f, 0.0f, -4.0f } },
};

// Top-view pictures of the game ships on the Arwing grid (13 x 9 cells): a cell is '.' empty or 1 to 4, a hull
// shade of sPreviewRgb (1 bright, 2 light, 3 dark, 4 darkest), lit from above and the left. They come from the placed
// triangles of each ship (tools/coop/ship_swap.py, --ship NAME --info) seen from above: screen x is ship x (right)
// and screen y is ship -z (forward up), each cell the shade of most samples and empty under 30 percent cover. The
// Arwing uses the color preview of ship_color.c instead.
static const char* const sPreview[COOP_SHIP_MODEL_COUNT][COOP_SHIP_MODEL_PREVIEW_H] = {
    { NULL }, // Arwing
    {
        ".............", "......1......", "......1......", "......1......", ".....113.....", "...3321211...",
        "....32121....", "......1......", ".............",
    }, // Wolfen
    {
        ".............", ".....1.3.....", "....41.32....", "...1241222...", "..122314222..", "..2..224..2..",
        ".....224.....", "......2......", ".............",
    }, // Upgraded Wolfen
    {
        ".....214.....", ".....214.....", ".....214.....", ".....114.....", ".....124.....", "...1112422...",
        ".11111222222.", "..111122222..", "....11222....",
    }, // Venom Fighter 1
    {
        "......1......", ".....112.....", ".....112.....", "....11122....", "....11122....", "...1111222...",
        "....33122....", "....44333....", ".....433.....",
    }, // Venom Fighter 2
    {
        ".............", "......1......", "....41122....", "....32244....", "......2......", "......2......",
        "......2......", "......2......", ".............",
    }, // Attacker 1
    {
        ".............", "......2......", "......2......", "......1......", "......1......", ".....124.....",
        "....13334....", "..3333.4443..", ".............",
    }, // Bill's ship
    {
        "......1......", "......1......", ".....112.....", ".....112.....", "....11122....", "...1111222...",
        "...1111222...", "....41.22....", "....1...2....",
    }, // Katt's ship
    {
        ".............", "......2......", "......2......", "......2......", ".....124.....", "....14144....",
        "...1141433...", "..11.434.22..", "......3......",
    }, // Versus Arwing
};

static const uint8_t sPreviewRgb[COOP_SHIP_MODEL_COUNT][4][3] = {
    { { 0, 0, 0 } }, // Arwing
    { { 214, 220, 232 }, { 160, 170, 190 }, { 112, 122, 146 }, { 72, 80, 102 } },   // Wolfen
    { { 222, 208, 200 }, { 168, 146, 144 }, { 114, 94, 100 }, { 70, 56, 66 } },    // Upgraded Wolfen
    { { 196, 184, 224 }, { 150, 138, 186 }, { 102, 92, 140 }, { 64, 56, 94 } },    // Venom Fighter 1
    { { 184, 190, 228 }, { 134, 142, 190 }, { 88, 96, 142 }, { 54, 60, 98 } },     // Venom Fighter 2
    { { 196, 208, 186 }, { 146, 160, 136 }, { 98, 112, 92 }, { 62, 74, 58 } },     // Attacker 1
    { { 214, 230, 250 }, { 150, 186, 234 }, { 96, 132, 190 }, { 58, 86, 136 } },   // Bill's ship
    { { 250, 214, 226 }, { 232, 158, 186 }, { 180, 106, 138 }, { 118, 66, 92 } },  // Katt's ship
    { { 206, 216, 234 }, { 150, 166, 196 }, { 98, 114, 148 }, { 60, 72, 100 } },   // Versus Arwing
};

static uint8_t sModel[COOP_SHIP_MODEL_PLAYERS];
static int32_t sDrawn[COOP_SHIP_MODEL_PLAYERS];

int32_t CoopShipModel_Count(void) {
    return COOP_SHIP_MODEL_COUNT;
}

const char* CoopShipModel_Name(uint8_t id) {
    return (id < COOP_SHIP_MODEL_COUNT) ? sModels[id].name : "";
}

const CoopShipModelInfo* CoopShipModel_Info(uint8_t id) {
    return (id < COOP_SHIP_MODEL_COUNT) ? &sModels[id] : NULL;
}

bool CoopShipModelPreview_Rgb(uint8_t model, int32_t x, int32_t y, uint8_t rgb[3]) {
    char cell;

    if ((rgb == NULL) || (model == COOP_SHIP_MODEL_ARWING) || (model >= COOP_SHIP_MODEL_COUNT) || (x < 0) ||
        (x >= COOP_SHIP_MODEL_PREVIEW_W) || (y < 0) || (y >= COOP_SHIP_MODEL_PREVIEW_H) ||
        (sPreview[model][y] == NULL)) {
        return false;
    }
    cell = sPreview[model][y][x];
    if ((cell < '1') || (cell > '4')) {
        return false;
    }
    memcpy(rgb, sPreviewRgb[model][cell - '1'], 3);
    return true;
}

bool CoopShipModel_DamageCue(bool flashEnabled, int32_t leftTimer, int32_t rightTimer, bool leftBroken, bool rightBroken,
                             uint8_t rgba[4]) {
    bool red = false;
    bool blue = false;

    if (rgba == NULL) {
        return false;
    }
    if (flashEnabled) {
        red = ((leftTimer <= 1000) && ((leftTimer % 2) != 0)) || ((rightTimer <= 1000) && ((rightTimer % 2) != 0));
        blue = ((leftTimer > 1000) && ((leftTimer % 2) != 0)) || ((rightTimer > 1000) && ((rightTimer % 2) != 0));
    }
    if (red) {
        rgba[0] = 255;
        rgba[1] = 0;
        rgba[2] = 0;
        rgba[3] = 255;
    } else if (blue) {
        rgba[0] = 32;
        rgba[1] = 32;
        rgba[2] = 255;
        rgba[3] = 255;
    } else if (leftBroken || rightBroken) {
        rgba[0] = 176;
        rgba[1] = 48;
        rgba[2] = 48;
        rgba[3] = 255;
    } else {
        return false;
    }
    return true;
}

void CoopShipModel_Set(int32_t index, uint8_t id) {
    if ((index < 0) || (index >= COOP_SHIP_MODEL_PLAYERS)) {
        return;
    }
    sModel[index] = (id < COOP_SHIP_MODEL_COUNT) ? id : COOP_SHIP_MODEL_ARWING;
}

void CoopShipModel_ClearAll(void) {
    memset(sModel, 0, sizeof(sModel));
}

uint8_t CoopShipModel_Get(int32_t index) {
    if ((index < 0) || (index >= COOP_SHIP_MODEL_PLAYERS)) {
        return COOP_SHIP_MODEL_ARWING;
    }
    return sModel[index];
}

void CoopShipModel_BeginFrame(void) {
    int i;

    for (i = 0; i < COOP_SHIP_MODEL_PLAYERS; i++) {
        sDrawn[i] = -1;
    }
}

void CoopShipModel_MarkDrawn(int32_t index, uint8_t id) {
    if ((index >= 0) && (index < COOP_SHIP_MODEL_PLAYERS)) {
        sDrawn[index] = id;
    }
}

int32_t CoopShipModel_Drawn(int32_t index) {
    if ((index < 0) || (index >= COOP_SHIP_MODEL_PLAYERS)) {
        return -1;
    }
    return sDrawn[index];
}
