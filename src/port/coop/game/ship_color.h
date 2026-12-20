#ifndef COOP_GAME_SHIP_COLOR_H
#define COOP_GAME_SHIP_COLOR_H

// A player's ship color scheme: a preset look for that player's Arwing. Display only: nothing here is in the game state
// or the state hash, and the simulation never reads it. The session carries the scheme of every player
// (PROTOCOL.md, SESSION_SHIP); the menu hands the choices in here and the draw code (ship_paint.cpp) recolors the
// blue trim of that player's Arwing from the scheme's preview color.

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The presets, in the order of the picker: 0 is the ship's own colors, the others recolor the blue trim.
#define COOP_SHIP_SCHEME_COUNT 8
#define COOP_SHIP_SCHEME_DEFAULT 0

// Matches COOP_SESSION_PLAYERS: the host and up to three clients.
#define COOP_SHIP_COLOR_PLAYERS 4

int32_t CoopShipColor_Count(void);
// "Standard", "Crimson", ...; "" for a value that is no scheme.
const char* CoopShipColor_Name(uint8_t scheme);
// The preview color of a scheme as RGB, NULL for a value that is no scheme.
const uint8_t* CoopShipColor_Rgb(uint8_t scheme);

// A tiny front-view Arwing for the lobby row and the ship color picker: 13 by 9 pixels. Most of the hull is grey like
// the Arwing; only the trim, wing edges and emblem take the scheme color (ship_paint.cpp recolors the blue trim).
#define COOP_SHIP_PREVIEW_W 13
#define COOP_SHIP_PREVIEW_H 9
typedef enum {
    COOP_SHIP_PX_EMPTY = 0,
    COOP_SHIP_PX_BODY,
    COOP_SHIP_PX_DARK,
    COOP_SHIP_PX_GLASS,
    COOP_SHIP_PX_TRIM,
} CoopShipPx;

// The kind of preview pixel at (x, y), or COOP_SHIP_PX_EMPTY outside the grid.
CoopShipPx CoopShipPreview_At(int32_t x, int32_t y);
// The RGB of a preview pixel for a scheme (out[0..2]); (0, 0, 0) for an empty or unknown pixel.
void CoopShipPreview_Rgb(CoopShipPx kind, uint8_t scheme, uint8_t out[3]);
// The scheme player `index` picked, from the session. Display only; outside co-op every slot is Standard.
void CoopShipColor_Set(int32_t index, uint8_t scheme);
void CoopShipColor_ClearAll(void);
uint8_t CoopShipColor_Get(int32_t index);

// Test only, for src/port/coop/test/view_trace.c: the draw code notes each player's ship it drew this frame.
void CoopShipColor_BeginFrame(void);
void CoopShipColor_MarkDrawn(int32_t index, uint8_t scheme);
int32_t CoopShipColor_Drawn(int32_t index); // scheme drawn this frame, -1 for none

#ifdef __cplusplus
}
#endif

#endif
