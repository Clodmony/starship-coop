#pragma once

// The co-op menu in ImGui (WP-25): the "Co-op" entry in the menu bar and the window it opens. This file only draws;
// what the window can do and what it shows is in menu.h. Builds without networking get empty functions and no entry.

#include <stdbool.h>

#ifdef __cplusplus
namespace CoopUi {

// Steam's +connect_lobby argument from the command line: a lobby to join when the game starts (a friend's "Join game"
// while the game was not running). Call before Setup; the window comes up for the join or for why it failed.
void SetConnectLobby(const char* lobbyId);
// Once the gui exists: adds the window, closed unless the player left it open.
void Setup();
// Once the game's events exist, which is after Setup: from here on the session runs with the game's frames.
void Listen();
// Inside the menu bar.
void DrawMenuEntry();
// The Co-op window is open: the in-game lobby must not take mouse clicks under it.
bool WindowVisible();
// Closes the session, if there is one.
void Destroy();

} // namespace CoopUi
extern "C" {
#endif

// True while the Co-op window is visible or an ImGui text field is taking typing. Raw keyboard controls outside the
// window (the private radio keys) must ignore input then.
bool CoopUi_WindowOrTyping(void);
// Saves the local seats' ship choice (colors and model) to the config when it changed (called every game tick, menu
// window open or not, so choices made in the in-game lobby are remembered across restarts too).
void CoopUi_SaveShipColors(void);

#ifdef __cplusplus
}
#endif
