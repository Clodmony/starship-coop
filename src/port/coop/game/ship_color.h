#ifndef COOP_GAME_SHIP_COLOR_H
#define COOP_GAME_SHIP_COLOR_H

// A player's ship color scheme: a preset look for that player's Arwing, Landmaster and Blue Marine. Display only:
// nothing here is in the game state or the state hash, and the simulation never reads it. The session carries the
// scheme of every player (PROTOCOL.md, SESSION_SHIP); the menu hands the choices in here and the draw code
// (ship_paint.cpp) recolors the blue trim of that player's vehicle from the scheme's preview color.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The presets, in the order of the picker: 0 is the ship's own colors, the others recolor the blue trim. Index 8 is
// Custom: the player's own RGB from the full color picker.
#define COOP_SHIP_SCHEME_PRESETS 8
#define COOP_SHIP_SCHEME_CUSTOM 8
#define COOP_SHIP_SCHEME_COUNT 9
#define COOP_SHIP_SCHEME_DEFAULT 0
// Two-color vehicles: the accent choice is a second color for the accent textures of the vehicle (the Arwing emblem
// and cockpit lights, the Landmaster hatch light, the Blue Marine beige-panel stripe). 0 follows the primary scheme;
// 1 to 8 are the same presets as the primary color (1 is Standard, the vehicle's own blue); 9 is Custom accent RGB.
#define COOP_SHIP_ACCENT_MATCH 0
#define COOP_SHIP_ACCENT_CUSTOM 9
#define COOP_SHIP_ACCENT_COUNT 10
// A readable palette code for sharing: scheme and accent names with the custom colors as RRGGBB.
#define COOP_SHIP_PALETTE_CODE_SIZE 96

// Matches COOP_SESSION_PLAYERS: the host and up to three clients.
#define COOP_SHIP_COLOR_PLAYERS 4

int32_t CoopShipColor_Count(void);
// "Standard", "Crimson", ...; "" for a value that is no scheme.
const char* CoopShipColor_Name(uint8_t scheme);
// The preview color of a scheme as RGB, NULL for a value that is no scheme.
const uint8_t* CoopShipColor_Rgb(uint8_t scheme);
// The accent choices: "Match primary", then "Standard", "Crimson", ...; "" for a value that is no accent.
const char* CoopShipAccent_Name(uint8_t accent);
// The scheme index an accent choice paints with, given the primary scheme (0 to COOP_SHIP_SCHEME_COUNT - 1).
uint8_t CoopShipAccent_Resolve(uint8_t primary, uint8_t accent);

// A tiny front-view Arwing for the lobby row and the ship color picker: 13 by 9 pixels. Most of the hull is grey like
// the Arwing; only the trim, wing edges and emblem take the scheme color (ship_paint.cpp recolors the blue trim of the
// Arwing, Landmaster and Blue Marine).
#define COOP_SHIP_PREVIEW_W 13
#define COOP_SHIP_PREVIEW_H 9
typedef enum {
    COOP_SHIP_PX_EMPTY = 0,
    COOP_SHIP_PX_BODY,
    COOP_SHIP_PX_DARK,
    COOP_SHIP_PX_GLASS,
    COOP_SHIP_PX_TRIM,
    COOP_SHIP_PX_ACCENT,
} CoopShipPx;

// The kind of preview pixel at (x, y), or COOP_SHIP_PX_EMPTY outside the grid.
CoopShipPx CoopShipPreview_At(int32_t x, int32_t y);
// The RGB of a preview pixel for a scheme (out[0..2]); (0, 0, 0) for an empty or unknown pixel. The accent pixels use
// the scheme too, so a single-color preview looks as it did.
void CoopShipPreview_Rgb(CoopShipPx kind, uint8_t scheme, uint8_t out[3]);
// The RGB of a preview pixel with a primary scheme and an accent choice: trim uses the primary, accent the resolved
// accent (CoopShipAccent_Resolve).
void CoopShipPreview_RgbTwo(CoopShipPx kind, uint8_t scheme, uint8_t accent, uint8_t out[3]);
// The scheme player `index` picked, from the session. Display only; outside a session every slot is Standard.
void CoopShipColor_Set(int32_t index, uint8_t scheme);
void CoopShipColor_SetAccent(int32_t index, uint8_t accent);
void CoopShipColor_ClearAll(void);
uint8_t CoopShipColor_Get(int32_t index);
uint8_t CoopShipColor_GetAccent(int32_t index);
// The preview RGB of the scheme player `index` picked, for name tags, bars, labels and life counters; NULL for a
// slot with no color (outside 0 to 3). A Custom scheme uses that player's custom RGB.
const uint8_t* CoopShipColor_PlayerRgb(int32_t index);

// The default Custom RGB: used when a Custom scheme is chosen before any RGB is set.
const uint8_t* CoopShipColor_DefaultCustomRgb(void);
const uint8_t* CoopShipColor_DefaultAccentCustomRgb(void);
// Set and read the Custom RGB of a player's primary or accent color. Values outside a slot are ignored.
void CoopShipColor_SetCustom(int32_t index, const uint8_t rgb[3]);
void CoopShipColor_SetAccentCustom(int32_t index, const uint8_t rgb[3]);
void CoopShipColor_GetCustom(int32_t index, uint8_t out[3]);
void CoopShipColor_GetAccentCustom(int32_t index, uint8_t out[3]);
// Resolve a scheme with its custom RGB into an RGB (scheme < COOP_SHIP_SCHEME_COUNT; custom used for Custom).
void CoopShipColor_SchemeRgb(uint8_t scheme, const uint8_t custom[3], uint8_t out[3]);
// Resolve one player's primary and accent choice into RGB; used by the vehicle paint and previews.
void CoopShipColor_Resolve(int32_t index, uint8_t scheme, uint8_t accent, uint8_t primaryOut[3], uint8_t accentOut[3]);
// Resolve a vehicle paint target: accent 0 follows the primary, 1..8 are presets, 9 is the custom accent RGB.
void CoopShipColor_ResolveTarget(int32_t index, uint8_t scheme, uint8_t accent, bool accentRole, uint8_t out[3]);
// A tiny preview from explicit primary and accent RGB (any RGB, for the custom color picker).
void CoopShipPreview_RgbColors(CoopShipPx kind, const uint8_t primary[3], const uint8_t accent[3], uint8_t out[3]);

// Shareable palette codes: STARSHIP-COLOR-1|primary|accent|RRGGBB|RRGGBB. Format returns false if out is too small;
// Parse returns false with a short reason in why for malformed or out-of-range codes.
bool CoopShipColor_FormatPalette(uint8_t scheme, uint8_t accent, const uint8_t primaryRgb[3],
                                 const uint8_t accentRgb[3], char* out, size_t cap);
bool CoopShipColor_ParsePalette(const char* text, uint8_t* scheme, uint8_t* accent, uint8_t primaryRgb[3],
                                uint8_t accentRgb[3], char* why, size_t whyCap);

// Test only, for src/port/coop/test/view_trace.c: the draw code notes each player's ship it drew this frame.
void CoopShipColor_BeginFrame(void);
void CoopShipColor_MarkDrawn(int32_t index, uint8_t scheme);
void CoopShipColor_MarkDrawnTwo(int32_t index, uint8_t scheme, uint8_t accent);
int32_t CoopShipColor_Drawn(int32_t index); // scheme drawn this frame, -1 for none
int32_t CoopShipColor_DrawnAccent(int32_t index); // accent choice drawn this frame, -1 for none

#ifdef __cplusplus
}
#endif

#endif
