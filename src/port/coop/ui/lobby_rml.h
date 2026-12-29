#pragma once

// The RmlUi view of the in-game co-op lobby. lobby.c is the view model and lobby_game.c owns the lobby
// state; this interface only draws the view and turns a click on a row into a row action. Without co-op
// networking this header is still present, but the game does not draw the lobby.

#include <stdbool.h>
#include <stdint.h>

#include "lobby.h"

#ifdef __cplusplus
extern "C" {
#endif

// One row was clicked: the game selects that row and confirms it. Set by the Co-op UI setup.
typedef void (*CoopLobbyRmlAction)(int32_t row);

// Once when the Co-op UI is set up: loads the document and installs the draw hook in the game window.
void CoopLobbyRml_Setup(void);
// Once when the Co-op UI is destroyed: removes the hook and frees the document.
void CoopLobbyRml_Shutdown(void);
void CoopLobbyRml_SetAction(CoopLobbyRmlAction action);
// Syncs the document with the view; a NULL view or an inactive view hides the lobby.
void CoopLobbyRml_Update(const CoopLobbyView* view);
// Mouse input in the lobby's 320x240 coordinates. inside false is a leave.
void CoopLobbyRml_MouseMove(int32_t x, int32_t y, bool inside);
void CoopLobbyRml_MouseButton(bool down);
// Layouts and draws the active document (no-op while hidden).
void CoopLobbyRml_Render(void);

#ifdef __cplusplus
}
#endif
