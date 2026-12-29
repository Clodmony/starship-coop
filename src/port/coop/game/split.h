#pragma once

// Local split screen: two players on one PC, each in a view of its own (WP-13, WP-15).
//
// One process simulates both players (gCamCount stays 1; the co-op player code already runs two Player structs). The
// draw loop draws two views, one above the other, each looking through its own player: player 0 in the top view, and
// player 1 in the bottom view once it flies (a parked player 1 follows player 0). Each view has its own HUD.
//
// Co-op off (no split): nothing here does anything, and the game behaves as upstream.

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define COOP_SPLIT_VIEWS 2

// Nonzero while local split screen runs: from CoopSplit_Start (or the test switch) through the levels and the map
// between them, until the game leaves for another state (title, game over, ending) or Stop.
int32_t CoopSplit_Active(void);

// The player view `view` (0 top, 1 bottom) shows: 0 or 1. A parked player 1 follows player 0.
int32_t CoopSplit_ViewPlayer(int32_t view);

// The player of the view being drawn now, or -1 outside the split draw loop. While this is 0 or 1,
// CoopPlayers_ViewIndex, CoopPlayers_HudIndex and CoopPlayers_IsCurrentView follow that view's player.
int32_t CoopSplit_CurrentViewPlayer(void);
void CoopSplit_SetView(int32_t view);
void CoopSplit_ClearView(void);

// Nonzero on the first HUD draw of a split frame (the top view), and on the pause screen's HUD (drawn once, full
// screen). Zero on the bottom view's HUD. HUD state that must advance once a frame (the shield gauge timer, incoming
// calls, radio damage, the gold ring and bomb animations) runs only when this is nonzero (WP-15).
int32_t CoopSplit_HudFirst(void);

// Split-screen layout (CVars gCoopSplitLayout and gCoopSplitSwap):
//  - gCoopSplitLayout 0 (default): stacked, each view full width and half the height.
//  - gCoopSplitLayout 1: side by side, each view half the width and full the height.
//  - gCoopSplitSwap 0 (default): view 0 (top or left) shows player 1, view 1 shows player 2. 1 swaps them.
int32_t CoopSplit_Layout(void);
int32_t CoopSplit_Swap(void);

// The player who uses the one gamepad in split screen (CVar gCoopSplitPadPlayer): 1 or 2, 2 by default. The other
// player gets the keyboard and mouse. Two or more gamepads: gamepad 1 drives player 1, gamepad 2 drives player 2.
int32_t CoopSplit_SinglePadPlayer(void);

// The 2D HUD transform of the view drawn now: a logical 320x240 HUD point maps to screen pixels through
// CoopSplit_TextureX/Y. Stacked: offset x 0, y 0 or half the height, scale 1. Side by side: offset x 0 or half the
// width, y a quarter of the height (the HUD is half size, centred), scale 1/2.
void CoopSplit_SetTextureView(int32_t view);
float CoopSplit_TextureX(float x);
float CoopSplit_TextureY(float y);

// Calls CoopSplit_Start for the level and wingman given on the first title frame after boot; for tests
// (SF64_COOP_TEST_SPLIT=<level>[,<wingman>], src/port/coop/test/switches.h). A wingman below 0 keeps the default.
void CoopSplit_SetTestStart(int32_t level, int32_t wingman);

// Follow-up item 8: local split screen on a client that joined an online session as a pair. The two views and the two
// local controllers map to the session player slots seat0 and seat1 (CoopSession_SelfSeat 0 and 1), not always 0 and 1.
// Begin is called at each level start before the level is entered; Clear ends it when the session ends.
void CoopSplit_OnlineBegin(int32_t seat0, int32_t seat1);
void CoopSplit_OnlineClear(void);
int32_t CoopSplit_Online(void);

// Start local split from the menu: `level` (LevelId) and `wingman` (a CoopCharacter) as player 2. Player 1 is Fox.
// Starts in the level straight away, as the menu's own level start does. Refused before GSTATE_TITLE, while the game
// state is not set up yet. (The logo's one-second timer ends only the logo wait: Game_LogoWaitDone, fox_game.c.)
void CoopSplit_Start(int32_t mode, uint8_t level, uint8_t wingman);

// Stop local split and go back to the title screen (the menu's Stop button), from a level or from the map.
void CoopSplit_Stop(void);

// End local split now: back to one player per level, the pads as they were, no roster.
void CoopSplit_End(void);

// Every frame first, from GamePreUpdate: auto-start from the test switch, and end split when the game leaves the level
// and the map for another state (title, game over, ending).
void CoopSplit_Tick(void);

// The pads of the two local players (split_pads.cpp): with two gamepads, gamepad 0 drives port 0 and gamepad 1 port 1;
// with one, it drives the player picked by CoopSplit_SinglePadPlayer (port 0 or port 1) and the other player has the
// keyboard and mouse. Enable on Start, Disable when split ends.
void CoopSplitPads_Enable(void);
void CoopSplitPads_Disable(void);
// Follow-up item 5: re-hand the gamepads to the two local ports when one is plugged in or taken out.
void CoopSplitPads_Refresh(void);
// One line about the local pads from the last refresh: which player uses what, or what is missing.
const char* CoopSplitPads_Status(void);

#ifdef __cplusplus
}
#endif
