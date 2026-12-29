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

#include "port/coop/chat/chat.h"
#include "port/coop/ui/menu.h"

#ifdef __cplusplus
extern "C" {
#endif

#define COOP_LOBBY_LINE_SIZE 96
#define COOP_LOBBY_LINES 3       // the most lines of rules shown (a client: mode, level and rules)
#define COOP_LOBBY_SHORT_LINES 2 // the most lines of status, hint and message shown
#define COOP_LOBBY_ROWS (COOP_MENU_CHOICES + 5)
#define COOP_LOBBY_PIC 10       // player pictures are sampled to 10 x 10 pixels for the player list
#define COOP_LOBBY_LOG_MS 4000u // how long the event line (join, leave, pick, color) stays on screen

typedef enum {
    COOP_LOBBY_ROW_CHOICE, // a wingman this player can pick (a client)
    COOP_LOBBY_ROW_START,  // host: start the level for everyone
    COOP_LOBBY_ROW_MODE,   // host: cycle the game mode (the room API set by the game)
    COOP_LOBBY_ROW_LEVEL,  // host: cycle the start level (the room API set by the game)
    COOP_LOBBY_ROW_READY,  // client: toggle ready while the host's ready check is on
    COOP_LOBBY_ROW_SHIP_MODEL, // cycle this player's ship model (display only)
    COOP_LOBBY_ROW_SHIP_MODEL2, // split-screen pair: cycle the second local seat's ship model (display only)
    COOP_LOBBY_ROW_SHIP,   // cycle this player's ship color scheme (display only)
    COOP_LOBBY_ROW_LEAVE,  // close the session
} CoopLobbyRowKind;

// What the lobby needs from the game's room choices (game modes and start levels, menu_game.h). The game registers it
// once; without it the host's lobby has no Mode and Start level rows, so the pure tests need no game.
typedef struct {
    int32_t (*modeCount)(void);
    const char* (*modeName)(int32_t index);
    int32_t (*mode)(void);
    void (*setMode)(int32_t index);
    int32_t (*levelCount)(void);
    const char* (*levelName)(int32_t index);
    int32_t (*levelIndex)(void);
    void (*setLevel)(int32_t index);
} CoopLobbyRoomApi;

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
    uint8_t slots[COOP_SESSION_PLAYERS];    // session player slot of each listed line
    bool hasPicture[COOP_SESSION_PLAYERS];  // a picture was filled in by CoopLobby_SetPictures
    uint8_t pictures[COOP_SESSION_PLAYERS][COOP_LOBBY_PIC * COOP_LOBBY_PIC * 3]; // RGB, row by row
    uint8_t ships[COOP_SESSION_PLAYERS]; // each listed player's ship color scheme, for the lobby's color swatch
    uint8_t shipsModel[COOP_SESSION_PLAYERS]; // each listed player's ship model (ship_model.h)
    uint8_t shipsAccent[COOP_SESSION_PLAYERS]; // each listed player's accent choice
    uint8_t shipsCustom[COOP_SESSION_PLAYERS][3]; // each listed player's custom primary RGB
    uint8_t shipsAccentCustom[COOP_SESSION_PLAYERS][3]; // each listed player's custom accent RGB
    uint8_t shipModel;                   // this player's ship model (ship_model.h), 0 for the Arwing
    uint8_t shipModel2;                  // the second local seat's ship model, for a split-screen pair
    bool shipPair;                       // the local player holds two seats: the lobby shows both ship model rows
    uint8_t shipScheme;                  // this player's ship color scheme, for the preview beside the color name
    uint8_t shipAccent;                  // this player's accent choice, for the preview beside the color name
    uint8_t shipCustom[3];               // this player's custom primary RGB
    uint8_t shipAccentCustom[3];         // this player's custom accent RGB
    int32_t playerLines;
    CoopLobbyRow rows[COOP_LOBBY_ROWS];
    int32_t rowCount;
    int32_t selected; // index in rows, -1 if none
    char hint[COOP_LOBBY_LINES][COOP_LOBBY_LINE_SIZE];
    int32_t hintLines;
    char message[COOP_LOBBY_LINES][COOP_LOBBY_LINE_SIZE];
    int32_t messageLines;
    char rules[COOP_LOBBY_LINES][COOP_LOBBY_LINE_SIZE]; // the room's rules; on a client the host's mode and level first
    int32_t ruleLines;
    char log[COOP_LOBBY_LINE_SIZE]; // a short recent event line ("P2 JOINED AS FALCO"), "" for none
    char chat[COOP_LOBBY_LINE_SIZE]; // the newest chat or emote line, wrapped to one line, "" for none
    uint8_t countdown; // 3 to 1 while the host starts the level, 0 otherwise
    char version[COOP_LOBBY_LINE_SIZE];    // build or release label, "" for none
    char updateHint[COOP_LOBBY_LINE_SIZE]; // how to check for updates, "" for none
    char radio[COOP_LOBBY_LINE_SIZE];      // private radio line (CoopVoice_RadioLine), "" for none
} CoopLobbyView;

typedef enum {
    COOP_LOBBY_UP,
    COOP_LOBBY_DOWN,
    COOP_LOBBY_LEFT,    // Ship / P2 Ship row: previous model; Ship color row: previous preset; Mode or Start level row: previous choice
    COOP_LOBBY_RIGHT,   // Ship / P2 Ship row: next model; Ship color row: next preset; Mode or Start level row: next choice
    COOP_LOBBY_CONFIRM, // A: choose the selected row
    COOP_LOBBY_START,   // Start: host starts the level when it can
} CoopLobbyKey;

// Quick lobby emotes, sent as CHAT messages: CoopLobby_Emotes returns a mask of these.
typedef enum {
    COOP_LOBBY_EMOTE_HI = 1 << 0,        // "Hi!"
    COOP_LOBBY_EMOTE_GOOD_LUCK = 1 << 1, // "Good luck!"
    COOP_LOBBY_EMOTE_READY = 1 << 2,     // "Ready?"
} CoopLobbyEmote;

// The lobby's own state: which row is selected, and what the event line last saw. Display only, never in the game
// state.
typedef struct {
    int32_t selected;
    bool tracked;          // the snapshot below holds a frame already
    uint8_t presentMask;   // players present in that frame
    uint8_t character[COOP_SESSION_PLAYERS]; // their characters in that frame
    uint8_t ship[COOP_SESSION_PLAYERS];      // their ship color schemes in that frame
    uint8_t model[COOP_SESSION_PLAYERS];     // their ship models in that frame
    char log[COOP_LOBBY_LINE_SIZE];          // the event line being shown
    uint32_t logUntilMs;                     // when the event line goes away
    bool emoteB;                             // the letter B key was down last frame
    bool autoDone;                           // the host's auto start countdown ran for this all-ready state
} CoopLobby;

void CoopLobby_Reset(CoopLobby* lobby);
// The build line and the update hint shown at the bottom of the lobby, from the game's identity (identity_game.h).
// Call once at startup; with no call both lines stay empty.
void CoopLobby_SetVersion(const char* buildId, const char* releaseTag);
// The game's room choices (modes and start levels); NULL clears it.
void CoopLobby_SetRoomApi(const CoopLobbyRoomApi* api);
// The screen from the menu's view. active is false when no session is open or a level has started.
void CoopLobby_View(const CoopLobby* lobby, const CoopMenuView* menu, CoopLobbyView* out);
// Once per frame while the lobby is active, before CoopLobby_View: compares this frame's players with the last one and
// puts the first change (join, leave, character pick, ship model, ship color) on the event line for COOP_LOBBY_LOG_MS. A change
// seen on the first frame is not announced. menu->message stays separate, for failed actions.
void CoopLobby_Tick(CoopLobby* lobby, const CoopMenuView* menu, uint32_t nowMs);
// Fills each listed line's picture when the session holds one for that slot, sampled to COOP_LOBBY_PIC pixels square.
void CoopLobby_SetPictures(CoopLobbyView* out, const CoopSessionAvatars* avatars);
// Fills the chat line: the newest message sent or received less than COOP_CHAT_SHOW_MS ago, wrapped to one line.
void CoopLobby_SetChat(CoopLobbyView* out, const CoopChat* chat, uint32_t nowMs);
// The index of the lobby's enabled Start row, or -1.
int32_t CoopLobby_StartRow(const CoopLobbyView* view);
// One key from the player: moves the selection, cycles the ship model, ship color, mode or start level on their rows (Left/Right),
// or asks the menu for the selected row's action.
void CoopLobby_Key(CoopLobby* lobby, CoopMenu* menu, CoopLobbyKey key);
// The quick emotes this frame asks for, once per frame while the lobby is up: press holds the pad buttons in N64 layout
// (B 0x4000, Z 0x2000, R 0x0010: an Xbox-style pad's X, LB and RB, and keyboard Z and R by default), rawB the keyboard
// letter B key down now and blocked true when the Co-op window or a text field takes the keys (only the letter B is
// gated: the pad buttons still send, as the lobby owns the pad on the title screen). The default keyboard map puts the
// pad's B on C, so the letter B sends "Hi!" too. A held B sends once; nothing sends when active is false, and the key
// state follows rawB through the frames the lobby is closed.
uint8_t CoopLobby_Emotes(CoopLobby* lobby, bool active, uint16_t press, bool rawB, bool blocked);
// Host automatic start: returns true once when the ready check is on and every player in the room is ready, so the 3 s
// countdown begins without a button. eligible is "the lobby is active, this game hosts, the ready check is on, at
// least one other player is present and the Start row is enabled". A manual start (set autoDone) or a cancel keeps
// it off until eligible goes false and true again (a player readies again, joins or leaves).
bool CoopLobby_AutoStart(CoopLobby* lobby, bool eligible);
// A row clicked in the lobby: selects that row, then confirms it when the row is enabled.
void CoopLobby_Choose(CoopLobby* lobby, CoopMenu* menu, int32_t row);

#ifdef __cplusplus
}
#endif
