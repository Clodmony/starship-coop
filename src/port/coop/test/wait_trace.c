// What the wait line of a held frame draws, see wait_trace.h.

#include "wait_trace.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL2/SDL.h>

#include "global.h"
#include "sf64thread.h"

#include "port/coop/sync/lockstep_game.h"

// The small font of src/engine/fox_std_lib.c, as Graphics_DisplaySmallText reads it.
extern char sSmallChars[];
extern u8* sSmallCharTex[];

#define WAIT_ROWS 8
#define WAIT_ROW 64
#define WAIT_TEXT (WAIT_ROWS * (WAIT_ROW + 1))
#define WAIT_HEARTBEAT_MS 250
#define WAIT_MAX_DEPTH 4
// The lists hold the top byte of w0 as the opcode, and gbi.h's F3DEX opcodes are signed (G_ENDDL is G_IMMFIRST - 7).
#define WAIT_OP(code) ((u32) (u8) (code))

typedef struct {
    int y4;     // the row's top, in quarter pixels: the y gSPWideTextureRectangle is given
    int nextX4; // where the next glyph of the row is expected
    int length;
    char text[WAIT_ROW];
} WaitRow;

static WaitRow sRows[WAIT_ROWS];
static int sRowCount;
static FILE* sFile = NULL;
static char sLastText[WAIT_TEXT];
static bool sHaveLast = false;
static uint32_t sLastMs = 0;

// The small font's character of a texture, -1 if it is no glyph of the font. Index 0 is the space: no texture.
static int GlyphIndex(const u8* texture) {
    int i;
    int count = (int) strlen(sSmallChars);

    for (i = 1; i < count; i++) {
        if ((sSmallCharTex[i] != NULL) && (sSmallCharTex[i] == texture)) {
            return i;
        }
    }
    return -1;
}

// How far Graphics_DisplaySmallText moves x for the glyph at index, in pixels.
static int Advance(int index) {
    char c = sSmallChars[index];

    if ((c == '!') || (c == ':') || (c == 'I')) {
        return 4;
    }
    if (c == '-') {
        return 6;
    }
    return (index >= 30) ? 9 : 8; // the dot and the digits
}

// A signed 24-bit coordinate, as gSPWideTextureRectangle writes its x and y.
static int Signed24(u32 value) {
    value &= 0xFFFFFFu;
    return ((value & 0x800000u) != 0) ? (int) (value | 0xFF000000u) : (int) value;
}

// One glyph, its top left corner at x4, y4 in quarter pixels.
static void AddGlyph(int index, int x4, int y4) {
    WaitRow* row = NULL;
    int gap;
    int i;

    for (i = 0; i < sRowCount; i++) {
        if (sRows[i].y4 == y4) {
            row = &sRows[i];
            break;
        }
    }
    if (row == NULL) {
        if (sRowCount >= WAIT_ROWS) {
            return;
        }
        row = &sRows[sRowCount++];
        row->y4 = y4;
        row->nextX4 = x4;
        row->length = 0;
    }
    // A space is 8 pixels, 32 quarter pixels: what the gap the font leaves for it is.
    gap = x4 - row->nextX4;
    for (; (gap >= 32) && (row->length < WAIT_ROW - 1); gap -= 32) {
        row->text[row->length++] = '_';
    }
    if (row->length < WAIT_ROW - 1) {
        row->text[row->length++] = sSmallChars[index];
    }
    row->nextX4 = x4 + Advance(index) * 4;
}

static void Walk(const Gfx* list, size_t count, int depth);

// The pool's own list a gSPDisplayList points at, with its length in entries, or NULL for any other list.
static const Gfx* PoolList(const Gfx* target, size_t* count) {
    if (target == gGfxPool->unkDL1) {
        *count = ARRAY_COUNT(gGfxPool->unkDL1);
        return target;
    }
    if (target == gGfxPool->unkDL2) {
        *count = ARRAY_COUNT(gGfxPool->unkDL2);
        return target;
    }
    return NULL;
}

// Steps a display list as the renderer reads it (interpreter.cpp): most commands are one entry, but some carry
// arguments in the entries after them: G_TEXRECT, G_TEXRECTFLIP, G_TEXRECT_WIDE, G_IMAGERECT and G_SETTILESIZE_INTERP
// take three entries, G_FILLWIDERECT, G_READFB and G_REGBLENDEDTEX take two. An argument entry can begin with any
// byte, so a command left out here makes the walk read the rest of the list wrong. The game's drawing writes
// G_SETTILESIZE_INTERP itself (gDPSetTileSizeInterp, the scrolling ground of fox_bg.c).
static void Walk(const Gfx* list, size_t count, int depth) {
    size_t i = 0;
    const u8* pending = NULL; // the texture of the last gDPSetTextureImage, until the next command that draws

    while (i < count) {
        uint32_t op = ((uint32_t) list[i].words.w0) >> 24;
        size_t size = 1;

        if (op == WAIT_OP(G_ENDDL)) {
            break;
        }
        if (op == WAIT_OP(G_SETTIMG)) {
            pending = (const u8*) (uintptr_t) list[i].words.w1;
            i++;
            continue;
        }
        if (op == WAIT_OP(G_TEXRECT_WIDE)) {
            if ((i + 2 < count) && (pending != NULL)) {
                int index = GlyphIndex(pending);

                if (index >= 0) {
                    AddGlyph(index, Signed24((u32) list[i + 1].words.w0), Signed24((u32) list[i + 1].words.w1));
                }
            }
            pending = NULL;
            size = 3;
        } else if ((op == WAIT_OP(G_TEXRECT)) || (op == WAIT_OP(G_TEXRECTFLIP)) || (op == WAIT_OP(G_IMAGERECT))) {
            pending = NULL;
            size = 3;
        } else if (op == WAIT_OP(G_SETTILESIZE_INTERP)) {
            size = 3; // tile size, not a draw: the texture image stays
        } else if ((op == WAIT_OP(G_FILLWIDERECT)) || (op == WAIT_OP(G_READFB)) || (op == WAIT_OP(G_REGBLENDEDTEX))) {
            pending = NULL;
            size = 2;
        } else if (op == WAIT_OP(G_DL)) {
            const Gfx* target = (const Gfx*) (uintptr_t) list[i].words.w1;
            size_t n;

            pending = NULL;
            if (depth < WAIT_MAX_DEPTH) {
                target = PoolList(target, &n);
                if (target != NULL) {
                    Walk(target, n, depth + 1);
                }
            }
        }
        i += size;
    }
}

// The small-font text a master display list draws, or "-" for none.
static void Decode(const Gfx* masterDL, char* out, size_t cap) {
    size_t n = 0;
    int r;

    sRowCount = 0;
    Walk(masterDL, ARRAY_COUNT(gGfxPool->masterDL), 0);
    out[0] = '\0';
    for (r = 0; r < sRowCount; r++) {
        int written = snprintf(out + n, cap - n, "%s%s", (r > 0) ? "|" : "", sRows[r].text);

        if ((written < 0) || ((size_t) written >= cap - n)) {
            break;
        }
        n += (size_t) written;
    }
    if (n == 0) {
        snprintf(out, cap, "-");
    }
}

void CoopWaitTrace_Held(Gfx* masterDL) {
    char text[WAIT_TEXT];
    uint32_t now;

    if (sFile == NULL) {
        return;
    }
    Decode(masterDL, text, sizeof(text));
    now = SDL_GetTicks();
    if (sHaveLast && (strcmp(text, sLastText) == 0) && ((uint32_t) (now - sLastMs) < WAIT_HEARTBEAT_MS)) {
        return;
    }
    fprintf(sFile, "held ms=%u sys=%u lock=%d text=%s\n", (unsigned) now, (unsigned) gSysFrameCount,
            (int) CoopSyncGame_Frame(), text);
    fflush(sFile); // the test reads the trace while the game runs
    snprintf(sLastText, sizeof(sLastText), "%s", text);
    sHaveLast = true;
    sLastMs = now;
}

void CoopWaitTrace_Init(void) {
    const char* path = getenv("SF64_COOP_WAIT_TRACE");

    if ((path == NULL) || (path[0] == '\0')) {
        return;
    }
    sFile = fopen(path, "w");
}
