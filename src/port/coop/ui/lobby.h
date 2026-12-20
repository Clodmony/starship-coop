#pragma once

// The in-game co-op lobby: a waiting room drawn by the game itself while a session is open and no level has started.
// lobby.c is the logic, with no game headers (tools/coop/menutest drives it); lobby_game.c puts it on the game's title
// screen and reads the pads. The Co-op window stays for everything else: hosting, joining, names and settings.
//
// Every string here holds only what the game's small font draws: upper-case letters, digits, the space and - . ! :
// (sSmallChars, src/engine/fox_std_lib.c), wrapped to the screen width. The lobby changes nothing in the game state:
// it asks the menu for a pick, a start or a leave, the same calls the Co-op window makes.

#include <stdbool.h>
#include <stdint.h>

#include "port/coop/ui/menu.h"

#ifdef __cplusplus
extern "C" {
#endif

#define COOP_LOBBY_LINE_SIZE 96
#define COOP_LOBBY_LINES 3 // the most lines of status, players, hint or message shown
#define COOP_LOBBY_ROWS (COOP_MENU_CHOICES + 3)

typedef enum {
    COOP_LOBBY_ROW_CHOICE, // a wingman this player can pick (a client)
    COOP_LOBBY_ROW_START,  // host: start the level for everyone
    COOP_LOBBY_ROW_SHIP,   // cycle this player's ship color scheme (display only)
    COOP_LOBBY_ROW_LEAVE,  // close the session
} CoopLobbyRowKind;

typedef struct {
    CoopLobbyRowKind kind;
    uint8_t character; // a CoopCharacter, for COOP_LOBBY_ROW_CHOICE
    bool enabled;      // the row does something when chosen
    bool current;      // the local player holds this character
    char label[COOP_LOBBY_LINE_SIZE];
} CoopLobbyRow;

// What the lobby shows this frame, for lobby_game.c to draw.
typedef struct {
    bool active; // a session is open and no level has started: show the lobby
    bool host;   // this game hosts the session
    char title[COOP_LOBBY_LINE_SIZE];
    char status[COOP_LOBBY_LINES][COOP_LOBBY_LINE_SIZE];
    int32_t statusLines;
    char players[COOP_SESSION_PLAYERS][COOP_LOBBY_LINE_SIZE];
    uint8_t ships[COOP_SESSION_PLAYERS]; // each listed player's ship color scheme, for the lobby's color swatch
    uint8_t shipScheme;                  // this player's ship color scheme, for the preview beside the color name
    int32_t playerLines;
    bool showChoiceHeading; // a client choosing a wingman
    CoopLobbyRow rows[COOP_LOBBY_ROWS];
    int32_t rowCount;
    int32_t selected; // index in rows, -1 if none
    char hint[COOP_LOBBY_LINES][COOP_LOBBY_LINE_SIZE];
    int32_t hintLines;
    char message[COOP_LOBBY_LINES][COOP_LOBBY_LINE_SIZE];
    int32_t messageLines;
    char version[COOP_LOBBY_LINE_SIZE];    // build or release label, "" for none
    char updateHint[COOP_LOBBY_LINE_SIZE]; // how to check for updates, "" for none
    char radio[COOP_LOBBY_LINE_SIZE];      // private radio line (CoopVoice_RadioLine), "" for none
} CoopLobbyView;

typedef enum {
    COOP_LOBBY_UP,
    COOP_LOBBY_DOWN,
    COOP_LOBBY_LEFT,    // Ship color row: previous preset
    COOP_LOBBY_RIGHT,   // Ship color row: next preset
    COOP_LOBBY_CONFIRM, // A: choose the selected row
    COOP_LOBBY_START,   // Start: host starts the level when it can
} CoopLobbyKey;

// The lobby's own state: which row is selected. Display only, never in the game state.
typedef struct {
    int32_t selected;
} CoopLobby;

void CoopLobby_Reset(CoopLobby* lobby);
// The build line and the update hint shown at the bottom of the lobby, from the game's identity (identity_game.h).
// Call once at startup; with no call both lines stay empty.
void CoopLobby_SetVersion(const char* buildId, const char* releaseTag);
// The screen from the menu's view. active is false when no session is open or a level has started.
void CoopLobby_View(const CoopLobby* lobby, const CoopMenuView* menu, CoopLobbyView* out);
// One key from the player: moves the selection, cycles the ship color on the Ship color row (Left/Right), or asks
// the menu for the selected row's action.
void CoopLobby_Key(CoopLobby* lobby, CoopMenu* menu, CoopLobbyKey key);
// A row clicked in the lobby: selects that row, then confirms it when the row is enabled.
void CoopLobby_Choose(CoopLobby* lobby, CoopMenu* menu, int32_t row);

#ifdef __cplusplus
}
#endif
