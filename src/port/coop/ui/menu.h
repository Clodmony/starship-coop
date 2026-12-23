#pragma once

// The co-op menu without ImGui (WP-25): what a player can do (host, join, pick a character, start the level, leave) and
// what the window shows (status, players, ping). menu_window.cpp draws a CoopMenuView and calls these functions;
// tools/coop/menutest runs them with no game and no window.
//
// Without a session nothing here does anything, except that CoopMenu_Tick asks Steam (once) and listens for a Steam
// friend's request to play: no socket is open.
//
// The host's Start asks the session, and the session tells every game, the host's too. So nobody enters a level from a
// click: every game enters it from the event, in CoopMenu_Tick.

#include <stdbool.h>
#include <stdint.h>

#include "port/coop/net/relay.h"
#include "port/coop/net/transport.h"
#include "port/coop/net/transport_open_net.h"
#include "port/coop/session/identity.h"
#include "port/coop/session/session.h"

#ifdef __cplusplus
extern "C" {
#endif

// What the port field starts with. Nothing depends on it: any free port works, on both sides.
#define COOP_MENU_DEFAULT_PORT 46464
#define COOP_MENU_ADDRESS_SIZE 128
#define COOP_MENU_RANK_ROW_SIZE 21 // 3 name bytes, route, lives, medal (2 bytes), 7 PlanetStats (2 bytes each)
#define COOP_MENU_LINE_SIZE 192
#define COOP_MENU_INVITE_SIZE 256
// How long a game hears nothing from another before it drops it. A game that loads a level hears nothing while it
// loads: the longest such stall measured was 167 ms (three games on one PC, #132, docs/coop/NOTES.md). Ten seconds
// leaves room for slower PCs and disks; a player who is really gone shows as gone after that long.
#define COOP_MENU_TIMEOUT_MS 10000
// Falco, Slippy, Peppy: what players 2 to 4 pick from (decision 0005).
#define COOP_MENU_CHOICES 3
// Steam relay (WP-26): a SteamID64 in text has 17 digits and the end of the string.
#define COOP_MENU_STEAM_ID_DIGITS 17
#define COOP_MENU_STEAM_ID_SIZE (COOP_MENU_STEAM_ID_DIGITS + 1)
// A Steam lobby ID in text (Steam's +connect_lobby argument): up to 20 digits and the end of the string.
#define COOP_MENU_STEAM_LOBBY_DIGITS 20
#define COOP_MENU_STEAM_LOBBY_SIZE (COOP_MENU_STEAM_LOBBY_DIGITS + 1)
// A Steam name (persona name, the name in the Steam friends list): up to 64 bytes and the end of the string.
#define COOP_MENU_STEAM_NAME_CHARS 64
#define COOP_MENU_STEAM_NAME_SIZE (COOP_MENU_STEAM_NAME_CHARS + 1)
// The Steam friends shown in the Co-op window, the public games in the Steam tab's Public games list, and the room text
// stored for an Open Net public room.
#define COOP_MENU_STEAM_FRIENDS_MAX 32
#define COOP_MENU_PUBLIC_GAMES_MAX 16
// The blocked players (Steam IDs) the Steam tab keeps: their public games are hidden and joining them is refused.
#define COOP_MENU_BLOCKED_MAX 16
// The Steam tab's Public games list refreshes itself this often while the tab stays open; the shown rows stay while
// the new list is on its way.
#define COOP_MENU_PUBLIC_GAMES_AUTO_MS 6000
#define COOP_MENU_OPENNET_ROOM_SIZE COOP_OPENNET_ROOM_TEXT_MAX

typedef enum {
    COOP_MENU_IDLE,       // no session
    COOP_MENU_HOSTING,    // we are the host
    COOP_MENU_CONNECTING, // client: on the way in, no answer from the host yet
    COOP_MENU_JOINED,     // client: the host let us in
} CoopMenuPhase;

// How Steam is, for the Steam controls of the Co-op window (transport_steam.h, WP-26): hosting or joining by Steam name
// or Steam ID through Steam's relay network, with no port forwarding and no relay server.
typedef enum {
    COOP_MENU_STEAM_UNCHECKED,   // Steam was not asked yet
    COOP_MENU_STEAM_OK,          // Steam is running and logged in; id holds this player's Steam ID
    COOP_MENU_STEAM_NO_LIBRARY,  // the Steam library (steam_api64.dll, libsteam_api.so) was not found
    COOP_MENU_STEAM_NOT_RUNNING, // Steam is not running, or nobody is logged in
    COOP_MENU_STEAM_FAILED,      // another reason; why holds the backend's own line
} CoopMenuSteamState;

// What the menu needs to know about Steam, from the backend.
typedef struct {
    int state;                                   // a CoopMenuSteamState; COOP_MENU_STEAM_UNCHECKED to start
    char id[COOP_MENU_STEAM_ID_SIZE];            // this player's Steam ID when OK, "" when not known
    char name[COOP_MENU_STEAM_NAME_SIZE];        // this player's Steam name when OK, "" when not known
    char hostName[COOP_MENU_STEAM_NAME_SIZE];    // steamConnect: the host's Steam name, "" when not known
    char why[COOP_MENU_LINE_SIZE];               // COOP_MENU_STEAM_FAILED: what the backend saw, "" for none
} CoopMenuSteamInfo;

// One Steam friend in the Co-op window (follow-up item 2): online state, the Steam name, and whether the friend hosts
// a Steam or Open Net game now. Join uses the friend's Steam ID, or the Open Net room details when hostingOpenNet.
typedef struct {
    char id[COOP_MENU_STEAM_ID_SIZE];
    char name[COOP_MENU_STEAM_NAME_SIZE];
    bool online;
    bool hosting;        // rich presence says the friend hosts a game (Steam or Open Net)
    bool hostingOpenNet; // hostingOpenNet is set: Join goes to the Open Net room
    char openNetServer[COOP_MENU_ADDRESS_SIZE];
    uint16_t openNetPort;
    char openNetRoom[COOP_MENU_OPENNET_ROOM_SIZE];
    char lobbyId[COOP_MENU_STEAM_LOBBY_SIZE];
} CoopMenuSteamFriend;

// One public game in the Steam tab's Public games list: an open Steam Co-op lobby, or an Open Net public room published
// on Steam (openNet is set: Join joins that Open Net room instead of the host over Steam).
typedef struct {
    bool openNet;                                  // an Open Net public room
    char hostId[COOP_MENU_STEAM_ID_SIZE];          // the host's Steam ID (the lobby owner)
    char hostName[COOP_MENU_STEAM_NAME_SIZE];      // the host's Steam name; "" when the lobby has none
    bool nameMismatch;                             // the lobby name differs from the owner's Steam name (hostName is the real name)
    uint8_t players;                               // players in the game now
    uint8_t maxPlayers;                            // most players it takes
    char version[32];                              // the game version the host runs; "" when not known
    char openNetServer[COOP_MENU_ADDRESS_SIZE];    // openNet: the Open Net server address without a port
    uint16_t openNetPort;                          // openNet: its port
    char openNetRoom[COOP_MENU_OPENNET_ROOM_SIZE]; // openNet: the public room ID
} CoopMenuPublicGame;

// What the menu needs from outside. The game passes the SDL2_net transport and CoopIdentity_FromGame; a test can pass
// anything else.
typedef struct {
    CoopTransport* (*host)(uint16_t port, const CoopNetConfig* config);
    CoopTransport* (*connect)(const char* host, uint16_t port, const CoopNetConfig* config);
    uint16_t (*port)(CoopTransport* t); // the port a host transport listens on
    void (*identity)(CoopIdentity* out);
    void (*levelStart)(CoopLevelStart* out);         // host: what to start, from this game as it is now
    void (*enterLevel)(const CoopLevelStart* start); // every game: go there; comes from inside CoopMenu_Tick
    void (*sessionEnded)(void);                      // the session is over, however it went
    void (*message)(int peer, uint16_t msgId, const uint8_t* data, uint16_t size); // above the session range
    uint32_t (*waiting)(int32_t* player); // how many ms the game has been waiting for that player, 0 if it is not
    // Optional, NULL for none: right before the session closes, while the players still connected can be reached (the
    // handover, #189). leaving: the player chose to leave. It may take a few seconds; the session stays the menu's.
    void (*handover)(CoopSession* s, bool leaving);
    // Optional, NULL for none: every player's name (#258), for what the game shows. Called for each player slot on
    // every tick of a session, and with "" for each when the session ends. Display only.
    void (*names)(int32_t player, const char* name);
    // The session survives (session.h, "Recovery"). Both optional, NULL for none.
    // A new session id for a session this game hosts (session_id.h). Without one nobody can come back to it.
    uint64_t (*sessionId)(void);
    // The level cannot go on as it is and the session will start it again, or this game lost its host and is trying to
    // come back: stop lockstep and keep the session's state until enterLevel or sessionEnded.
    void (*recover)(void);
    // Decision 0016 part A, both optional, NULL for none: whether a player whose connection is lost comes back into the
    // level where it was (the session keeps its slot for COOP_SESSION_RESUME_MS and nobody starts the level again
    // meanwhile; a game that lost its host keeps its lockstep standing instead of stopping it); and, on the host, the
    // player at `peer` came back in the slot it had: ask its game to go on. False: the level starts again.
    bool (*resumeOn)(void);
    bool (*resume)(int peer);
    // Relay server transport (relay.h). Both optional, NULL for none: without them the menu says this build has no
    // relay support. server is the relay host without a port; room is 8 upper-case letters or digits.
    CoopTransport* (*hostRelay)(const char* server, uint16_t port, const char* room, const CoopNetConfig* config);
    CoopTransport* (*connectRelay)(const char* server, uint16_t port, const char* room, const CoopNetConfig* config);
    // Optional, NULL for none (treated as ready): true once the relay server answered a relay host transport, so a host
    // shows that it is waiting for the relay server until then.
    bool (*relayReady)(const CoopTransport* t);
    // Optional, NULL for none: how a relay host registration or join went, as CoopRelayHostResult /
    // CoopRelayJoinResult (relay.h). 0 (PENDING) until the relay server answers.
    int (*relayHostState)(const CoopTransport* t);
    int (*relayJoinState)(const CoopTransport* t);
    // Steam relay (transport_steam.h, WP-26). All optional, NULL for none: without steamInfo, steamHost and steamConnect
    // the menu says this build has no Steam support. Steam IDs are text, 17 digits. steamInfo checks Steam and fills
    // out: OK and this player's Steam ID, or why Steam cannot be used. steamHost and steamConnect open a transport for
    // the session, which owns it from then on; on failure they return NULL and fill out the same way (never OK; when
    // Steam itself opened, id still holds this player's Steam ID, so the menu can name an own-ID refusal).
    void (*steamInfo)(CoopMenuSteamInfo* out);
    // friendsOnly: a public lobby, or a friends-only lobby (in no lobby list and found by no name).
    CoopTransport* (*steamHost)(CoopMenuSteamInfo* out, bool friendsOnly, const CoopNetConfig* config);
    CoopTransport* (*steamConnect)(const char* hostId, CoopMenuSteamInfo* out, const CoopNetConfig* config);
    // Steam friends (optional, NULL for none; with both steamInvite and steamJoinRequest the window offers Invite
    // friends and joins a friend's game from the Steam friends list). steamInvite opens Steam's invite window for a
    // session this player hosts over Steam; false with why set when it cannot. steamJoinRequest is polled on each
    // tick while no session is open and Steam is OK; the first such tick asks Steam first (steamInfo) when it was not
    // asked yet, so a game whose Co-op window was never opened still hears a friend (and opening the window asks Steam
    // again when the last answer was not OK): 0 no request, 1 hostId holds the host's Steam ID of a friend who asked to
    // play (a friend's "Join game" or an accepted invite; join it), 2 a request failed and why says why.
    bool (*steamInvite)(char* why, size_t whySize);
    int (*steamJoinRequest)(char* hostId, size_t hostIdSize, char* why, size_t whySize);
    // Optional, NULL for none: joins a Steam lobby by its ID (Steam's +connect_lobby argument: a friend's "Join game"
    // while the game was not running). Called on each idle tick while a lobby ID is pending and Steam is OK: 0 the
    // lobby join is on its way, 1 hostId holds the host's Steam ID, 2 it failed and why says why.
    int (*steamJoinLobby)(const char* lobbyId, char* hostId, size_t hostIdSize, char* why, size_t whySize);
    // Optional, NULL for none: tells Steam what friends see while a Steam session is open: the Steam friends list
    // (rich presence: hosting or not, the player count and the game version) and, on the host, the game's Steam
    // lobby data (player count and version). hosting: this game hosts the session; players: 1 to 4 players in it,
    // 0 while connecting or with no session (clears the rich presence). Called on every tick of a Steam session.
    void (*steamPresence)(bool hosting, int players);
    // Open Net room kit (transport_open_net.h). All optional, NULL for none: without all four the menu says this build
    // has no Open Net support. server is the open-net server host without a port, name is the player's name (may be
    // empty), room is 8 upper-case characters. hostOpenNet opens the host transport; connectOpenNet joins by room
    // code. openNetState reports a CoopOpenNetState; openNetRoom reports the host's invite code, "" until ready.
    CoopTransport* (*hostOpenNet)(const char* server, uint16_t port, const char* name, const CoopNetConfig* config);
    CoopTransport* (*connectOpenNet)(const char* server, uint16_t port, const char* name, const char* room,
                                     const CoopNetConfig* config);
    int (*openNetState)(const CoopTransport* t);
    const char* (*openNetRoom)(const CoopTransport* t);
    // Optional, appended after the original fields: voice speaking markers (bit mask of player slots speaking now).
    uint32_t (*voiceSpeaking)(void);
    // Open Net public rooms and the room browser (follow-up item 6). Optional; with all three the Open Net tab can
    // host a public room, list public rooms and join one by its room ID.
    CoopTransport* (*hostOpenNetPublic)(const char* server, uint16_t port, const char* name, const CoopNetConfig* config);
    CoopTransport* (*connectOpenNetRoom)(const char* server, uint16_t port, const char* name, const char* roomId,
                                         const CoopNetConfig* config);
    bool (*searchOpenNet)(const char* server, uint16_t port, const char* name, CoopOpenNetRoomList* out);
    // Steam friends list and invites (follow-up item 2). Optional, NULL for none: steamFriends fills up to max friends
    // and returns the count; steamInviteFriend invites one to the current Steam lobby; steamHandoff returns an Open
    // Net room held in the lobby just joined (so a Steam invite hands the friend to Open Net); steamOpenNetPresence
    // publishes a public Open Net room on Steam so friends see it and can join it, with the host's Steam name, the
    // player count (players, host included) and the game version in the Steam lobby so the Public games list shows it.
    int (*steamFriends)(CoopMenuSteamFriend* out, int max);
    bool (*steamInviteFriend)(uint64_t friendId, char* why, size_t whySize);
    bool (*steamHandoff)(char* server, size_t serverSize, uint16_t* port, char* room, size_t roomSize);
    void (*steamOpenNetPresence)(const char* server, uint16_t port, const char* room, int players);
    // Optional, appended after the original fields: one page of the public Open Net room search (start 0 is the first
    // page). Without it the room browser uses searchOpenNet for the first page and has no other pages.
    bool (*searchOpenNetPage)(const char* server, uint16_t port, const char* name, uint16_t start, CoopOpenNetRoomList* out);
    // Optional, appended after the original fields: finds a Steam lobby by its host's Steam name (CoopMenu_JoinSteam
    // with a name, instead of a Steam ID). name is the host's Steam name as typed. Called once when the player clicks
    // Join and then on each idle tick until it answers: 0 the search or the lobby join is on its way, 1 hostId holds
    // the host's Steam ID and hostName the host's Steam name ("" when not known), 2 it failed and why says why (a
    // line for the player, "" for none). Without it a Steam join takes only a 17-digit Steam ID.
    int (*steamFindHost)(const char* name, char* hostId, size_t hostIdSize, char* hostName, size_t hostNameSize,
                         char* why, size_t whySize);
    // Optional, appended after the original fields: the Steam tab's Public games list, the open Steam Co-op lobbies and
    // the Open Net public rooms published on Steam. Called when the player asks for the list (the window asks again
    // while the Steam tab stays open) and then on each idle tick while it returns 0: 0 the list request is on its way,
    // 1 done (count games in out, at most max), 2 failed and why says why (a line for the player, "" for none).
    // Without it the Steam tab cannot list public games.
    int (*steamLobbies)(CoopMenuPublicGame* out, int max, int* count, char* why, size_t whySize);
    // Optional, appended after the original fields: live updates of the list the last steamLobbies call handed out.
    // Called on the idle ticks while the list is shown: 0 nothing changed, 1 the list changed (count games in out, at
    // most max: a lobby filled up, closed or left, or its player count, version or host name changed), 2 failed and
    // why says why. Without it the list changes only when it is asked for again.
    int (*steamLobbiesWatch)(CoopMenuPublicGame* out, int max, int* count, char* why, size_t whySize);
} CoopMenuBackend;

typedef struct {
    const CoopMenuBackend* backend;
    CoopSession* session;
    CoopMenuPhase phase;
    uint16_t port; // the port we listen on, or the one we dialled
    char address[COOP_MENU_ADDRESS_SIZE];
    bool relay; // the session goes through a relay server; room, relayServer and relayPort are then set
    CoopTransport* relayTransport;            // relay transport while a session is open; NULL otherwise
    char relayServer[COOP_MENU_ADDRESS_SIZE]; // relay address without its port
    uint16_t relayPort;                       // relay UDP port
    char room[COOP_RELAY_CODE_LEN + 1];       // relay room code, 8 upper-case letters or digits
    bool openNet; // the session goes through Open Net; openNetRoom, openNetServer and openNetPort are then set
    bool openNetPublic; // host: a public room joined by room ID; false: invite-only room with a code
    CoopTransport* openNetTransport;          // Open Net transport while a session is open; NULL otherwise
    char openNetServer[COOP_MENU_ADDRESS_SIZE]; // Open Net server address without its port
    uint16_t openNetPort;                     // Open Net server TCP and UDP port
    char openNetRoom[COOP_MENU_OPENNET_ROOM_SIZE]; // invite code (8 symbols), or public room ID digits
    bool steam; // the session goes through Steam; steamHostId is then set
    char steamHostId[COOP_MENU_STEAM_ID_SIZE]; // client: the host's Steam ID
    char steamHostName[COOP_MENU_STEAM_NAME_SIZE]; // client: the host's Steam name when known, "" for none
    CoopMenuSteamInfo steamInfo;               // the last thing Steam said: own ID, or why it cannot be used
    char steamLobby[COOP_MENU_STEAM_LOBBY_SIZE]; // Steam's +connect_lobby argument: a lobby to join when Steam is OK
    bool steamLobbyShown; // the window came up once for the pending lobby with Steam not OK
    char steamFind[COOP_MENU_STEAM_NAME_SIZE]; // a Steam join by the host's Steam name is looking for the host; "" none
    uint8_t self;        // our player index (the first slot of a split-screen pair)
    uint8_t pendingPick; // the CoopCharacter we asked for and got no answer on, 0 if none
    bool splitJoin;      // follow-up item 8: join (and come back) as a local split-screen pair, two seats
    bool spectatorJoin;  // follow-up item 1: join the next session as a live spectator
    char lastRelayServer[COOP_RELAY_SERVER_MAX]; // follow-up item 2: last relay host, for taking over the room
    char lastRelayRoom[COOP_RELAY_CODE_LEN + 1]; // follow-up item 2: last relay room code
    uint8_t pendingPick2; // the second local seat's pending pick, 0 if none
    bool levelStarted;   // the session said so: nothing left to pick or start
    bool lost;           // a session ended in a level, and the player has not been shown why yet
    uint32_t lostAt;     // when the connection to the host was lost, for the tries to come back (decision 0016 part A)
    bool recovering;     // the level is going to start again (a RECOVER event), and has not yet
    bool rejoining;      // client: the connection was lost in a level, and this is the session that goes back
    bool eyes;           // something about a recovery has to be seen, and has not been shown yet
    bool balanceCoop;    // host: co-op balance is selected for the next level start (false: original balance)
    bool sharedLives;    // host: the team shares one pool of lives (default on); off gives every player its own
    uint8_t lives;       // host: COOP_RULES_LIVES_DEFAULT (0) keeps the game's own count; 1 to 9 sets it
    uint8_t friendlyFire; // host: COOP_RULES_FRIENDLY_FIRE_OFF, _HALF or _FULL
    uint8_t maxPlayers;  // host: room player limit, host included (COOP_SESSION_MIN_PLAYERS to COOP_SESSION_PLAYERS)
    bool lateJoin;       // host: new players may join after the level starts (on by default)
    bool roomClosed;     // host: the room is closed to new players
    CoopMenuSteamFriend steamFriends[COOP_MENU_STEAM_FRIENDS_MAX];
    int32_t steamFriendCount;
    uint32_t steamFriendsAt; // when the friend list was last refreshed
    // The Steam tab's Public games list: open Steam Co-op lobbies and Open Net rooms published on Steam.
    CoopMenuPublicGame publicGames[COOP_MENU_PUBLIC_GAMES_MAX];
    int32_t publicGameCount;
    bool publicGamesLooking;  // a list request is on its way, polled on the idle ticks
    bool publicGamesSearched; // the list was asked for; publicGamesError says why it failed, "" for none
    char publicGamesError[COOP_MENU_LINE_SIZE];
    uint32_t publicGamesAt; // nowMs of the last list answer (done or failed): the auto refresh counts from here
    bool steamFriendsOnly;  // host: a friends-only Steam lobby (not in any list, found by no name)
    // Blocked players (Steam IDs, 17 digits): their public games are hidden and joining them is refused.
    char blockedIds[COOP_MENU_BLOCKED_MAX][COOP_MENU_STEAM_ID_SIZE];
    int32_t blockedCount;
    uint8_t character;   // client: what we flew at the last level start (the first local seat), to come back as
    uint8_t character2;  // client: the second local seat's character at the last level start, 0 for one player
    CoopSessionEnd
        lostEnd;    // client, while rejoining: how the connection to the host went, to say if nothing comes of it
    uint32_t nowMs; // of the last tick
    char message[COOP_SESSION_TEXT];
    char joinCode[COOP_SESSION_JOIN_CODE_LEN + 1]; // follow-up item 5: private room join code, "" for open
    char name[COOP_NAME_MAX + 1]; // what this player calls itself (#258), "" for no name
    bool hasAvatar;               // this player's picture (COOP_AVATAR_BYTES of 48x48 RGB), no picture if false
    uint8_t avatar[COOP_AVATAR_BYTES];
    // Follow-up item 6: the second local seat's name and picture of a split-screen pair.
    char name2[COOP_NAME_MAX + 1];
    bool hasAvatar2;
    uint8_t avatar2[COOP_AVATAR_BYTES];
    // Follow-up item 9: host ready check, random pick seed, and room activity times for the AFK hint.
    bool readyCheck;
    uint32_t randomState;
    bool trackSeen[COOP_SESSION_PLAYERS];
    uint8_t trackCharacter[COOP_SESSION_PLAYERS];
    bool trackReady[COOP_SESSION_PLAYERS];
    char trackName[COOP_SESSION_PLAYERS][COOP_NAME_MAX + 1];
    uint32_t trackChangedAt[COOP_SESSION_PLAYERS];
    uint8_t shipScheme;           // this player's ship color scheme, COOP_SHIP_SCHEME_DEFAULT for Standard
    uint8_t shipScheme2;          // follow-up item 11: the second local seat's ship color scheme
    uint8_t shipAccent;           // two-color vehicles: this player's accent choice, COOP_SHIP_ACCENT_MATCH default
    uint8_t shipAccent2;          // the second local seat's accent choice
    uint8_t shipModel;            // this player's ship model, COOP_SHIP_MODEL_ARWING (0) for the Arwing
    uint8_t shipModel2;           // the second local seat's ship model
    uint8_t shipCustom[2][3];     // full color picker: custom primary RGB per local seat
    uint8_t shipAccentCustom[2][3]; // full color picker: custom accent RGB per local seat
    uint8_t preferredPick;        // profile: wingman to ask for on join, 0 for none
    uint8_t preferredPick2;       // profile: preferred wingman of the second local seat
} CoopMenu;

typedef struct {
    bool present;      // somebody is in this slot
    uint8_t character; // a CoopCharacter
    bool hasPing;      // the round trip to this player is known
    uint32_t pingMs;
    char name[COOP_NAME_MAX + 1]; // the player's name, "" for none (the in-game lobby shows it alone)
    uint8_t ship;              // the player's ship color scheme
    uint8_t model;             // the player's ship model (ship_model.h), 0 for the Arwing
    uint8_t accent;            // the player's accent choice
    uint8_t custom[3];         // custom primary RGB
    uint8_t accentCustom[3];   // custom accent RGB
    uint8_t rgb[3];            // resolved primary preview RGB
    bool speaking;             // voice chat hears this player now (lobby marker, follow-up item 8)
    // Follow-up item 9: ready flag, split-screen partner seat (-1 for none) and the AFK hint.
    bool ready;
    int8_t partner;
    bool afk;
    char text[COOP_MENU_LINE_SIZE]; // the whole line for the player to read
} CoopMenuPlayer;

typedef struct {
    uint8_t character; // a CoopCharacter
    bool enabled;      // the player can choose it right now
    char label[COOP_MENU_LINE_SIZE];
} CoopMenuChoice;

typedef struct {
    CoopMenuPhase phase;
    char status[COOP_MENU_LINE_SIZE];
    char message[COOP_SESSION_TEXT]; // why the last thing went wrong, or what just happened; "" if nothing
    bool relay;                      // the session goes through a relay server
    bool openNet;                    // the session goes through an Open Net room
    bool openNetPublic;              // host: the Open Net room is public (room holds the room ID)
    char room[COOP_MENU_OPENNET_ROOM_SIZE]; // relay code or Open Net code; public Open Net room ID; "" for none
    char invite[COOP_MENU_INVITE_SIZE]; // text to send to a friend for a relay room, an Open Net room or a Steam session; "" otherwise
    bool steam;          // the session goes through Steam
    bool steamSupport;   // this build has the Steam controls
    int steamState;      // CoopMenuSteamState of the last check
    char steamId[COOP_MENU_STEAM_ID_SIZE]; // this player's Steam ID, "" when not known
    char steamName[COOP_MENU_STEAM_NAME_SIZE]; // this player's Steam name, "" when not known
    char steamText[COOP_MENU_LINE_SIZE]; // the Steam line: this player's Steam name, or why Steam cannot be used
    bool steamFriends; // this build can invite Steam friends while hosting, and join a friend's game from Steam
    CoopMenuPlayer players[COOP_SESSION_PLAYERS];
    bool showChoices; // false on a host: player 1 is always Fox
    CoopMenuChoice choices[COOP_MENU_CHOICES];
    bool showStart; // a host until the level has started
    bool canStart;  // the host may start now
    bool balanceCoop; // host: co-op balance selected for the next level start
    bool sharedLives; // host: shared life pool selected (false: each player has its own lives)
    uint8_t lives; // host: life count rule (0 default, 1 to 9)
    uint8_t friendlyFire; // host: friendly fire off, half or full for the next level start
    uint8_t maxPlayers; // host: room player limit, host included
    bool lateJoin;    // host: new players may join after the level starts
    bool roomClosed;  // host: the room is closed to new players
    char startLabel[COOP_MENU_LINE_SIZE];
    char level[COOP_MENU_LINE_SIZE]; // where the level stands for this player; "" for a host that can still start
    bool inLobby; // a session is open and no level has started: the in-game lobby can show
    uint8_t self; // our player index
    uint8_t self2; // the second local seat of a split-screen pair, or -1
    bool splitJoin; // follow-up item 8: join as a local split-screen pair (set in the window)
    bool spectatorJoin; // follow-up item 1: join as a live spectator
    bool canRehost;     // follow-up item 2: the idle window can host the last relay room again
    char rehostRoom[COOP_RELAY_CODE_TEXT_SIZE]; // follow-up item 2: that room, XXXX-XXXX
    bool showChoices2; // the second local player of a split-screen pair chooses a character too
    CoopMenuChoice choices2[COOP_MENU_CHOICES];
    uint8_t shipScheme; // this player's ship color scheme
    uint8_t shipScheme2; // follow-up item 11: the second local seat's ship color scheme
    uint8_t shipAccent;  // two-color vehicles: this player's accent choice
    uint8_t shipAccent2; // the second local seat's accent choice
    uint8_t shipModel;   // this player's ship model (ship_model.h), 0 for the Arwing
    uint8_t shipModel2;  // the second local seat's ship model
    uint8_t shipCustom[3];       // custom primary RGB of the first local seat
    uint8_t shipAccentCustom[3]; // custom accent RGB of the first local seat
    uint8_t shipCustom2[3];      // custom primary RGB of the second local seat
    uint8_t shipAccentCustom2[3]; // custom accent RGB of the second local seat
    uint8_t preferredPick;       // wingman the profile asks for on join, 0 for none
    char joinCode[COOP_SESSION_JOIN_CODE_LEN + 1]; // follow-up item 5: private room join code, "" for open
    // Follow-up item 9: room flow.
    bool readyCheck;     // host's ready check is on
    bool selfReady;      // this local player (both seats of a pair) is ready
    // Host room info as a client last received it (SESSION_ROOM, protocol 25): the host's rules, mode, start level and
    // start countdown, for the in-game lobby. hostRoom is false on a host and before the first room info arrives.
    bool hostRoom;
    uint8_t hostBalanceCoop;
    uint8_t hostSharedLives;
    uint8_t hostLives;
    uint8_t hostFriendlyFire;
    uint8_t hostMaxPlayers;
    uint8_t hostLateJoin;
    uint8_t hostReadyCheck;
    uint8_t hostMode;
    char hostModeName[COOP_MENU_LINE_SIZE];
    uint8_t hostLevel;
    char hostLevelName[COOP_MENU_LINE_SIZE];
    uint8_t hostCountdown;
    bool canRandomPick;  // a random pick can be made now
    // Why the game waits, for the line on screen (status.h).
    bool waiting;            // the game waits for another player (lockstep)
    uint8_t waitingPlayer;   // 0-based player it waits for
    uint32_t waitingSeconds; // how long it has waited
    bool rejoining;          // client: coming back to the host after a lost connection
    uint32_t rejoinSecondsLeft; // seconds left of the try to come back
    bool recovering;         // the level is going to start again
    bool serverMode;         // Steam tab: the Steam friends list is available
    int32_t steamFriendCount;
    CoopMenuSteamFriend steamFriendList[COOP_MENU_STEAM_FRIENDS_MAX];
    bool steamLobbies; // this build can list public games on Steam
    CoopMenuPublicGame publicGameList[COOP_MENU_PUBLIC_GAMES_MAX];
    int32_t publicGameCount;
    bool publicGamesLooking;  // the list request is on its way
    bool publicGamesSearched; // the list was asked for; publicGamesError says why it failed, "" for none
    char publicGamesError[COOP_MENU_LINE_SIZE];
    bool steamFriendsOnly;    // host: a friends-only Steam lobby is chosen
    int32_t blockedCount;
    char blockedIds[COOP_MENU_BLOCKED_MAX][COOP_MENU_STEAM_ID_SIZE];
} CoopMenuView;

void CoopMenu_Init(CoopMenu* m, const CoopMenuBackend* backend);
// This player's name for the next Host or Join (#258), cleaned by CoopSession_CleanName; "" for none. A session that
// is open already keeps the name it started with.
void CoopMenu_SetName(CoopMenu* m, const char* name);
// Follow-up item 5: private room join code (1 to 8 letters or digits, case and dashes ignored; "" opens the room).
// False, with the message set, if the code is not valid.
bool CoopMenu_SetJoinCode(CoopMenu* m, const char* text);
// This player's picture for the session, COOP_AVATAR_BYTES of 48x48 RGB, or NULL to clear it. Kept between sessions. A
// session that is open gets the change at once (the host shares it; a client sends it to the host). Display only.
void CoopMenu_SetAvatar(CoopMenu* m, const uint8_t* rgb);
// Follow-up item 6: name and picture of local seat `local` (0 primary, 1 second seat of a split-screen pair).
void CoopMenu_SetSeatName(CoopMenu* m, int local, const char* name);
void CoopMenu_SetSeatAvatar(CoopMenu* m, int local, const uint8_t* rgb);
// Follow-up item 9: host ready check (off in tests, on by default in the co-op window), this client's ready toggle,
// and random picks for every unpicked local seat (on a host, for every unpicked client seat).
void CoopMenu_SetReadyCheck(CoopMenu* m, bool on);
bool CoopMenu_ReadyCheck(const CoopMenu* m);
bool CoopMenu_SetReady(CoopMenu* m, bool ready);
bool CoopMenu_IsReady(const CoopMenu* m);
bool CoopMenu_RandomPick(CoopMenu* m);
bool CoopMenu_RandomPickSeat(CoopMenu* m, int local);
// This player's ship color scheme (COOP_SHIP_SCHEME_DEFAULT to COOP_SHIP_SCHEME_COUNT - 1) for the session, kept between
// sessions. A session that is open gets the change at once. Display only.
void CoopMenu_SetShip(CoopMenu* m, uint8_t scheme);
// Follow-up item 11: one ship color scheme per local seat (0 primary, 1 second seat of a split-screen pair).
void CoopMenu_SetSeatShip(CoopMenu* m, int local, uint8_t scheme);
// Two-color vehicles: the accent choice per local seat (COOP_SHIP_ACCENT_MATCH follows the primary).
void CoopMenu_SetShipAccent(CoopMenu* m, uint8_t accent);
void CoopMenu_SetSeatShipAccent(CoopMenu* m, int local, uint8_t accent);
// Full color picker: the Custom RGB of one local seat's primary and accent colors.
void CoopMenu_SetSeatShipCustom(CoopMenu* m, int local, const uint8_t rgb[3]);
void CoopMenu_SetSeatShipAccentCustom(CoopMenu* m, int local, const uint8_t rgb[3]);
// Ship model per local seat: COOP_SHIP_MODEL_ARWING (0, the Arwing) to COOP_SHIP_MODEL_COUNT - 1, one of the game's own
// ships (ship_model.h). Kept between sessions. A session that is open gets the change at once. Display only.
void CoopMenu_SetSeatShipModel(CoopMenu* m, int local, uint8_t model);
// Remembered ship choice text of one local seat, as gCoopShip1/2 and the profile lines hold it:
// "scheme,accent,r,g,b,ar,ag,ab,model" (model: ship_model.h). Parse accepts the old 8-value text without a model and
// loads it as the Arwing (0); an unknown model also becomes the Arwing. False, with nothing written, for bad text.
bool CoopMenu_SeatShipFormat(const CoopMenu* m, int local, char* out, size_t cap);
bool CoopMenu_SeatShipParse(const char* text, uint8_t* scheme, uint8_t* accent, uint8_t custom[3],
                            uint8_t accentCustom[3], uint8_t* model);
// Profile: the wingman to ask for on join (a CoopCharacter, 0 for none); preferredPick2 is used by the second local
// seat of a split-screen pair. Applied when the host lets this player in, if that wingman is free.
void CoopMenu_SetPreferredPick(CoopMenu* m, uint8_t character);
void CoopMenu_SetPreferredPick2(CoopMenu* m, uint8_t character);
// Start hosting on portText, 0 for a free port. False if nothing started; the message says why.
bool CoopMenu_Host(CoopMenu* m, const char* portText);
// Start joining. A host name is resolved here, which can block on a DNS lookup (transport.h). False if nothing started;
// the message says why.
bool CoopMenu_Join(CoopMenu* m, const char* address, const char* portText, uint32_t nowMs);
// Start hosting through a relay server, so no player needs router port forwarding. serverText is host or host:port
// (COOP_RELAY_DEFAULT_PORT when no port is given). roomText is a room code: 8 letters or digits, dashes and spaces
// ignored, case does not matter. False if nothing started; the message says why.
bool CoopMenu_HostRelay(CoopMenu* m, const char* serverText, const char* roomText);
// Start joining through a relay server with a room code. A host name is resolved here, which can block on a DNS lookup.
// False if nothing started; the message says why.
bool CoopMenu_JoinRelay(CoopMenu* m, const char* serverText, const char* roomText, uint32_t nowMs);
// Open Net (transport_open_net.h): host an invite-only room on an open-net server, or join one by its 8-character room
// code. serverText is host or host:port (COOP_OPENNET_DEFAULT_PORT when no port is given). False if nothing started;
// the message says why.
bool CoopMenu_HostOpenNet(CoopMenu* m, const char* serverText);
bool CoopMenu_JoinOpenNet(CoopMenu* m, const char* serverText, const char* roomText, uint32_t nowMs);
// Steam relay (transport_steam.h, WP-26): host or join by Steam ID, without port forwarding and without a relay server.
// Steam must be running and logged in, and the player's own 64-bit Steam library (steam_api64.dll on Windows,
// libsteam_api.so on Linux) must be in the game's folder. Ask Steam whether it is ready and learn this player's Steam
// ID. True when Steam is ready; false when it is not, or this build has no Steam support. The view's steamText says why.
bool CoopMenu_CheckSteam(CoopMenu* m);
// Start hosting over Steam: a public Steam lobby carries the host's Steam name, so another player can join by typing it.
// False if nothing started; the message says why.
bool CoopMenu_HostSteam(CoopMenu* m);
// Start joining a host over Steam by the host's Steam name (the name in the host's Steam friends list, as the host's
// Co-op window shows it; case and spaces around it do not matter) or by its Steam ID (17 digits), with spaces around
// it ignored. A name looks for the host's lobby on Steam first, which takes a few ticks; the view's status says
// "Looking for <name> on Steam..." until the host is found or the message says why not. False if nothing started or
// the lookup failed at once; the message says why.
bool CoopMenu_JoinSteam(CoopMenu* m, const char* hostText, uint32_t nowMs);
// What the player reads about Steam from the last check (CoopMenuSteamInfo): this player's Steam name, or why Steam
// cannot be used; "" for none. CoopMenu_View's steamText holds the same line.
void CoopMenu_SteamInfoText(const CoopMenuSteamInfo* info, char* out, size_t size);
// Steam's +connect_lobby argument (a friend's "Join game" while the game was not running): a lobby to join on the
// idle ticks once Steam is OK, like a friend's request; the window comes up for the join or for why it failed. With
// Steam not OK the window comes up once to show why, and the lobby stays pending until Steam is OK. False if lobbyId
// is not 1 to 20 digits.
bool CoopMenu_JoinSteamLobby(CoopMenu* m, const char* lobbyId);
// Invite Steam friends to a session this player hosts over Steam: opens Steam's invite window for the game's lobby
// (friends then see Join game in their Steam friends list). False, with the message set, unless hosting over Steam
// and Steam opened the window. A friend's request to play arrives through CoopMenu_Tick while no session is open.
bool CoopMenu_InviteSteam(CoopMenu* m);
// Host: choose co-op balance (true) or the original balance (false) for the next level start (follow-up item 10).
void CoopMenu_SetBalance(CoopMenu* m, bool on);
// Host rules: shared lives across the team (true, the default) or separate lives (false); the life count (0 keeps
// the game's own count, 1 to 9 sets it); friendly fire level (COOP_RULES_FRIENDLY_FIRE_*). All travel in the level
// start values.
void CoopMenu_SetSharedLives(CoopMenu* m, bool on);
void CoopMenu_SetLives(CoopMenu* m, uint8_t lives);
void CoopMenu_SetFriendlyFire(CoopMenu* m, int32_t level);
// Saved room presets: a named copy of the host settings a player can load later. The window keeps up to
// COOP_ROOM_PRESET_COUNT presets in the game's config; these pure functions copy the settings in and out.
#define COOP_ROOM_PRESET_COUNT 4
#define COOP_ROOM_PRESET_NAME 24
#define COOP_ROOM_PRESET_CODE_SIZE 192
#define COOP_ROOM_PRESET_CODE_PREFIX "STARSHIP-ROOM-1"
#define COOP_MENU_START_LEVEL_COUNT 17
typedef struct {
    char name[COOP_ROOM_PRESET_NAME];
    bool used;
    bool balanceCoop;
    bool sharedLives;
    uint8_t lives;
    uint8_t friendlyFire;
    uint8_t maxPlayers;
    bool lateJoin;
    bool readyCheck;
} CoopRoomPreset;
void CoopMenu_PresetCapture(const CoopMenu* m, CoopRoomPreset* out);
bool CoopMenu_PresetApply(CoopMenu* m, const CoopRoomPreset* preset);
// A readable copy-paste code for a preset: STARSHIP-ROOM-1|name|balance|shared|friendly|max|late|ready|mode|level|lives.
// Format writes the code and the preset name with clean ASCII (printable, no |); Parse validates every field and
// accepts only this prefix (leading and trailing whitespace ignored). False, with why set, for a bad code.
bool CoopMenu_PresetFormat(const CoopRoomPreset* preset, int32_t mode, int32_t level, char* out, size_t cap);
bool CoopMenu_PresetParse(const char* text, CoopRoomPreset* out, int32_t* mode, int32_t* level, char* why,
                          size_t whySize);
// Host room controls (follow-up item 4). Only while hosting; false, and nothing changes, otherwise. SetMaxPlayers
// takes 2 to COOP_SESSION_PLAYERS (4), host included: new joins are refused when the room is that full. SetLateJoin
// accepts a new player after the level started (follow-up item 2; on by default in the menu). SetRoomClosed closes
// the room to new players while the players in it stay. RemovePlayer removes player slot 1 to 3 from the room.
bool CoopMenu_SetMaxPlayers(CoopMenu* m, uint8_t players);
bool CoopMenu_SetLateJoin(CoopMenu* m, bool on);
bool CoopMenu_SetRoomClosed(CoopMenu* m, bool closed);
bool CoopMenu_RemovePlayer(CoopMenu* m, int32_t player);
// Open Net public rooms (follow-up item 6): host a public room, join one by its decimal room ID, or join a friend's
// Open Net room from the Steam friends list. False if nothing started; the message says why.
bool CoopMenu_HostOpenNetPublic(CoopMenu* m, const char* serverText);
bool CoopMenu_JoinOpenNetRoom(CoopMenu* m, const char* serverText, const char* roomIdText, uint32_t nowMs);
// Join Open Net from one field that takes an invite code or a public room ID (follow-up item 6): an 8-symbol code
// or other non-decimal text goes to CoopMenu_JoinOpenNet; decimal digits that are not a code go to
// CoopMenu_JoinOpenNetRoom.
bool CoopMenu_JoinOpenNetAny(CoopMenu* m, const char* serverText, const char* roomText, uint32_t nowMs);
// Search the public Open Net rooms on serverText, one page from index start. out gets the joinable rooms, the total and
// whether another page follows (transport_open_net.h). False when the server address is bad or this build has no search;
// out->error says why.
bool CoopMenu_SearchOpenNetRooms(CoopMenu* m, const char* serverText, uint16_t start, CoopOpenNetRoomList* out);
// Refresh the Steam friends list from the backend now (also done about once a second while Steam is OK).
void CoopMenu_RefreshSteamFriends(CoopMenu* m);
// Invite friend index to the current Steam lobby, or join a friend's game (Steam or Open Net) as their rich presence
// shows. False if the friend index is out of range or the backend has no friends support; the message says why.
bool CoopMenu_InviteSteamFriend(CoopMenu* m, int32_t index);
bool CoopMenu_JoinSteamFriend(CoopMenu* m, int32_t index, uint32_t nowMs);
// The Steam tab's Public games list: ask the backend for the open Steam Co-op lobbies and Open Net public rooms
// published on Steam. The answer comes over the next ticks: the view shows publicGamesLooking while it is on its way,
// then publicGameCount and publicGameList (publicGamesError says why not when it failed). A fresh list drops the shown
// rows at once. False if a session is open or this build cannot list public games; the view says why.
bool CoopMenu_RefreshPublicGames(CoopMenu* m);
// The window calls this on every frame it draws the Steam tab with Steam OK (nowMs is the frame's time): the first
// call asks for the list, and the list is asked for again in the background (the shown rows stay meanwhile) when the
// last answer is COOP_MENU_PUBLIC_GAMES_AUTO_MS old. Does nothing when a session is open or Steam is not OK.
void CoopMenu_PublicGamesShown(CoopMenu* m, uint32_t nowMs);
// Host: a friends-only Steam lobby (true: Steam's friends-only lobby type; in no lobby list, found by no name; friends
// join from their Steam friends list or an invite) or a public one (false, the default).
void CoopMenu_SetSteamFriendsOnly(CoopMenu* m, bool on);
// Blocked players (Steam IDs, 17 digits): a blocked host's games are hidden from the Public games list (now and on
// every refresh) and joining that host (public game, Steam name or ID, friends list) is refused until unblocked. The
// block list is kept in the game's config by the window. BlockSteamId: false, with the message set, when the text is
// not a Steam ID or the list is full; true when the ID is blocked (also when it was blocked before).
bool CoopMenu_BlockSteamId(CoopMenu* m, const char* id);
bool CoopMenu_UnblockSteamId(CoopMenu* m, const char* id);
bool CoopMenu_IsBlockedSteamId(const CoopMenu* m, const char* id);
int32_t CoopMenu_BlockedCount(const CoopMenu* m);
const char* CoopMenu_BlockedId(const CoopMenu* m, int32_t index);
// Join public game index from the Public games list: a Steam Co-op lobby joins over Steam by its host's Steam ID, an
// Open Net room joins that room on its Open Net server. False if the index is out of range or the join failed at
// once; the message says why.
bool CoopMenu_JoinPublicGame(CoopMenu* m, int32_t index, uint32_t nowMs);
// Ask the host for a character. False, with nothing sent, unless it is one this player can choose right now, so a
// character someone holds cannot be chosen. Two players can still ask for one at the same moment: the host then
// refuses the slower one, which shows up in the message.
bool CoopMenu_Pick(CoopMenu* m, uint8_t character);
// Follow-up item 8: join a game (and come back to it) as a local split-screen pair in one client, with two seats.
// Set while idle; kept for the next join. A pair join asks the host for two free seats and wingmen, and the host
// refuses as full when it has not got them.
void CoopMenu_SetSplitJoin(CoopMenu* m, bool on);
bool CoopMenu_SplitJoin(const CoopMenu* m);
// Follow-up item 1: join the next session as a live spectator, with no player seat. Kept while idle; clears split join.
void CoopMenu_SetSpectatorJoin(CoopMenu* m, bool on);
bool CoopMenu_SpectatorJoin(const CoopMenu* m);
// Follow-up item 2: host migration by relay re-host. While idle, open the last relay room this game hosted or joined as
// host on the same relay server, so the players who are left come back to it. False if there is no such room, the
// menu is not idle, or the relay refused; the message says why. The old session is not carried over: players join again
// and the host starts the level from its own save.
bool CoopMenu_TakeOverHost(CoopMenu* m);
// Follow-up item 8: ask the host for a character for local seat `local` (0 primary, 1 second of a split pair).
bool CoopMenu_PickSeat(CoopMenu* m, int32_t local, uint8_t character);
// Host: start the level for everyone. False, with the game not even asked, unless the view says canStart.
bool CoopMenu_Start(CoopMenu* m);
// Close the session, if there is one.
void CoopMenu_Leave(CoopMenu* m);
// A level cannot go on as a session: close it, and show text to the player.
void CoopMenu_Fail(CoopMenu* m, const char* text);
// True when the player has to see this window now, with it closed too: the game waits, a session was lost in a level,
// or a Steam friend asked to play (the join may fail, and the message says why).
bool CoopMenu_WantsEyes(CoopMenu* m);
// Once per frame, whatever the window shows. The level start comes out of here, so call it where a game can enter one.
void CoopMenu_Tick(CoopMenu* m, uint32_t nowMs);
void CoopMenu_View(const CoopMenu* m, CoopMenuView* out);
// Follow-up item 6: one line for a co-op ranking row from the separate co-op ranking file (save.h): a name of 3
// characters, the route (planets played), lives left and the number of medals. False, with "" in out, for an empty row.
bool CoopMenu_RankLine(const uint8_t row[COOP_MENU_RANK_ROW_SIZE], char* out, size_t cap);

#ifdef __cplusplus
}
#endif
