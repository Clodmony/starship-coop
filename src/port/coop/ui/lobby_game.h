#pragma once

// The in-game co-op lobby on the game's title screen: the pads choose the rows of lobby.c and the RmlUi view
// (lobby_rml.cpp) draws the CoopLobbyView over the game image. Driven from menu_game.c; off without USE_NETWORKING.

#include <stdbool.h>
#include <stdint.h>

#include "lobby.h"

#ifdef __cplusplus
extern "C" {
#endif

// Once at start: sets the build line shown in the lobby footer.
void CoopLobbyGame_Listen(void);
// Once per game frame from the menu's pre-update tick, after the session has been ticked: reads the pad while the
// lobby is on screen and takes that input from the game's own title screen.
void CoopLobbyGame_Tick(void);
// The lobby's current view for the RmlUi overlay. False when the lobby is not on screen.
bool CoopLobbyGame_View(CoopLobbyView* out);
// A row clicked in the RmlUi lobby: selects it, then confirms it when the row is enabled.
void CoopLobbyGame_ChooseRow(int32_t row);
// Host, with the lobby on screen and its Start row enabled: begins the 3 second start countdown and returns true.
// Returns false when the lobby cannot start a countdown, so the caller starts the level at once (the Co-op window's
// Start button calls this first, so the pad, a row click and that button all start the same way).
bool CoopLobbyGame_BeginStart(void);

#ifdef __cplusplus
}
#endif
