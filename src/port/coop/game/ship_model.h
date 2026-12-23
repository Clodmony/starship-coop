#ifndef COOP_GAME_SHIP_MODEL_H
#define COOP_GAME_SHIP_MODEL_H

// A player's ship model in co-op: one of the game's own ships in place of that player's Arwing. Display only: nothing
// here is in the game state or the state hash, and the simulation never reads it. The session carries the model id of
// every player (PROTOCOL.md, SESSION_SHIP); the menu hands the choices in here and the draw code draws the chosen ship
// with the display list, scale and offset of the table below. Id 0 is the Arwing: its draw stays the upstream one.
// Custom models stay local mod files (tools/coop/ship_swap.py); this table holds the game's own ships only.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The Arwing, the default. Every slot starts on it and an unknown id becomes it.
#define COOP_SHIP_MODEL_ARWING 0
// The choices: the Arwing (0), then the eight ships of SHIPS in tools/coop/ship_swap.py in the same order.
#define COOP_SHIP_MODEL_COUNT 9
// Matches COOP_SESSION_PLAYERS: the host and up to three clients.
#define COOP_SHIP_MODEL_PLAYERS 4

// One ship of the table. name is shown in the lobby and the picker. asset is the game's resource name of the ship's
// display list (the text the asset symbols in include/assets hold, "__OTR__" and the path in sf64.o2r), NULL for the
// Arwing. scale and offset (x right, y up, z forward) put a model of that ship where the Arwing body sits, with the
// Arwing body pose: the same values as SHIPS in tools/coop/ship_swap.py.
typedef struct {
    const char* name;
    const char* asset;
    float scale;
    float offset[3];
} CoopShipModelInfo;

int32_t CoopShipModel_Count(void);
// "Arwing", "Wolfen", ...; "" for a value that is no model.
const char* CoopShipModel_Name(uint8_t id);
// The table entry of a model; NULL for a value that is no model.
const CoopShipModelInfo* CoopShipModel_Info(uint8_t id);

// A small picture of each game ship for the lobby and the team preview: 13 x 9 cells like the Arwing preview
// (ship_color.h), drawn from the ship's own triangles in ship_swap.py, seen from above with its own hull colors.
// The Arwing (0) has no picture here: its preview uses the player's ship colors (CoopShipPreview_At).
#define COOP_SHIP_MODEL_PREVIEW_W 13
#define COOP_SHIP_MODEL_PREVIEW_H 9
// The RGB of cell (x, y) of a model's picture; false for an empty cell, the Arwing and a value that is no model.
bool CoopShipModelPreview_Rgb(uint8_t model, int32_t x, int32_t y, uint8_t rgb[3]);

// The Arwing's wing damage cues for a chosen ship model (the model has no separate wing meshes to flash or break):
// fills rgba with the prim color to draw the model in and returns true when a cue is active. flashEnabled is the
// game's D_display_800CA22C. A wing hit timer that is odd and 1000 or less flashes red (255, 0, 0, 255); a repair
// timer that is odd and over 1000 flashes blue (32, 32, 255, 255); red wins when both are odd. Otherwise a broken
// wing holds a steady dark red (176, 48, 48, 255). No cue returns false and leaves rgba alone.
bool CoopShipModel_DamageCue(bool flashEnabled, int32_t leftTimer, int32_t rightTimer, bool leftBroken, bool rightBroken,
                             uint8_t rgba[4]);

// The model player `index` picked, from the session. Display only; outside a session every slot is the Arwing. A value
// that is no model becomes the Arwing (0); a slot outside 0 to COOP_SHIP_MODEL_PLAYERS - 1 is ignored by Set and reads
// as the Arwing from Get.
void CoopShipModel_Set(int32_t index, uint8_t id);
uint8_t CoopShipModel_Get(int32_t index);
void CoopShipModel_ClearAll(void);

// Test only, for src/port/coop/test/view_trace.c: the draw code notes each player's ship model it drew this frame.
void CoopShipModel_BeginFrame(void);
void CoopShipModel_MarkDrawn(int32_t index, uint8_t id);
int32_t CoopShipModel_Drawn(int32_t index); // model id drawn this frame, -1 for none

#ifdef __cplusplus
}
#endif

#endif
