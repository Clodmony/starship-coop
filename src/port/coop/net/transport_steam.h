#pragma once

// The co-op transport over Steam's relay network (decision 0004, WP-26): no IP addresses, no port forwarding. The same
// CoopTransport as UDP, on Steam's own reliability. Peers are SteamIDs; the wire form is in docs/coop/PROTOCOL.md.
//
// CoopSteamBackend is the seam: everything the transport needs from Steam, and nothing else. So the transport runs on
// the fake of tools/coop/steamtest as well as on the real library, and building it needs no Steamworks SDK.

#include <stddef.h>

#include "transport.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef uint64_t CoopSteamId; // a SteamID64

typedef enum {
    COOP_STEAM_SENT,
    COOP_STEAM_BUSY,   // the send queue is full, or the message was not taken for another reason: try again later
    COOP_STEAM_BROKEN, // the session failed or the peer closed it. It stays broken until closeSession.
} CoopSteamSendResult;

typedef enum {
    COOP_STEAM_SESSION_REQUEST, // someone we have no session with sent a message; it waits until we accept
    COOP_STEAM_SESSION_FAILED,  // the session broke. Steam says nothing when a peer closes on purpose.
} CoopSteamEventType;

typedef struct {
    CoopSteamEventType type;
    CoopSteamId peer;
} CoopSteamEvent;

typedef struct {
    CoopSteamId from;
    const uint8_t* data; // valid until release
    uint32_t size;
    void* handle; // the backend's
} CoopSteamMessage;

typedef struct CoopSteamBackend CoopSteamBackend;

typedef struct {
    CoopSteamId (*self)(CoopSteamBackend* b);
    uint32_t (*nowMs)(CoopSteamBackend* b);
    // A number that must not repeat between two connections from this user.
    uint32_t (*nonce)(CoopSteamBackend* b);
    // Opens the session if there is none, and accepts one the peer asked for.
    CoopSteamSendResult (*send)(CoopSteamBackend* b, CoopSteamId to, const void* data, uint32_t size, CoopNetLane lane);
    // The next message from anyone we have a session with. True if out was filled in; then release it.
    bool (*receive)(CoopSteamBackend* b, CoopSteamMessage* out);
    void (*release)(CoopSteamBackend* b, CoopSteamMessage* message);
    // True if out was filled in. Call until it returns false.
    bool (*event)(CoopSteamBackend* b, CoopSteamEvent* out);
    void (*accept)(CoopSteamBackend* b, CoopSteamId peer);
    // Frees a session at once, and what it has not sent yet. Required to get past a broken session.
    void (*closeSession)(CoopSteamBackend* b, CoopSteamId peer);
    void (*destroy)(CoopSteamBackend* b);
} CoopSteamBackendOps;

struct CoopSteamBackend {
    const CoopSteamBackendOps* ops;
};

// The transport takes over the backend and destroys it in close, or here on failure (NULL). Connect returns at once;
// poll gives the outcome. It fails on an empty SteamID and on our own: one user cannot talk to itself. Finding the
// host's SteamID is up to the caller; the Co-op window uses Steam lobbies for friends (below).
// A connection attempt lasts config->timeoutMs, or 20000 ms if that is 0: Steam needs time to find a route.
CoopTransport* CoopNetSteam_Host(CoopSteamBackend* backend, const CoopNetConfig* config);
CoopTransport* CoopNetSteam_Connect(CoopSteamBackend* backend, CoopSteamId host, const CoopNetConfig* config);

// Why CoopSteamFlat_Open returned NULL, for a message to the player.
typedef enum {
    COOP_STEAM_OPEN_OK,
    COOP_STEAM_OPEN_NO_LIBRARY,  // the Steam library was not found, or would not load
    COOP_STEAM_OPEN_NOT_RUNNING, // Steam is not running, or nobody is logged in
    COOP_STEAM_OPEN_FAILED,      // another reason; error says what
} CoopSteamOpenResult;

// The real backend: loads the Steam library at run time and starts Steam. appId is the Steam app ID to run as, or 0
// for Steam's own: nothing is written, so Steam uses the app that started the game (SteamAppId), or an existing
// steam_appid.txt. A non-zero appId is written to steam_appid.txt in the working directory. library is a path, or
// NULL for the usual name, first next to the program and then on the system's search path. NULL on failure, with the
// reason in error and, when outResult is not NULL, why in *outResult too (left at COOP_STEAM_OPEN_FAILED for reasons
// other than those listed). Steam must be running and logged in. 64-bit only. Steam is process-wide: two backends may
// overlap (the first starts Steam, the last to close shuts it down).
CoopSteamBackend* CoopSteamFlat_Open(const char* library, uint32_t appId, char* error, size_t errorSize,
                                     CoopSteamOpenResult* outResult);

// Friends and lobbies on the real backend. A Steam lobby lets friends join without typing an ID: the host creates a
// public lobby (friends see "Join game" in their Steam friends list, and FindByName finds it by the host's Steam
// name), LobbyInvite opens Steam's invite window for it, and a friend's join request comes through LobbyPump, which
// joins the friend's lobby, reads its owner (the host's Steam ID) and leaves the lobby again. These need the
// matchmaking and friends interfaces of the loaded Steam
// library; when the library has none of them (or an older version), they report that in error or return
// COOP_STEAM_LOBBY_NONE. The transport itself never needs them.
typedef enum {
    COOP_STEAM_LOBBY_NONE,  // nothing new
    COOP_STEAM_LOBBY_JOIN,  // a friend asked to play; *host is the Steam ID to join
    COOP_STEAM_LOBBY_ERROR, // a friend's join request could not be handled; error says why
} CoopSteamLobbyEvent;

// Host: ask Steam for a lobby (once). friendsOnly makes a friends-only lobby: friends see Join game in their Steam
// friends list and can be invited, but it appears in no lobby list, so neither FindByName nor the Public games list
// finds it, and it carries no starship marker. Otherwise the lobby is public: friends see Join game, and FindByName
// and the Public games list find it by the host's Steam name. When the lobby is ready it carries the data keys
// "starship" = "coop" (public only) and "hostname" = this player's Steam name; the presence call adds "players"
// ("2/4") and "version".
bool CoopSteamFlat_LobbyCreate(CoopSteamBackend* b, bool friendsOnly, char* error, size_t errorSize);
// Host: pump Steam callbacks and say whether the lobby exists yet; error says why not.
bool CoopSteamFlat_LobbyReady(CoopSteamBackend* b, char* error, size_t errorSize);
// Host: the lobby created, 0 until LobbyReady says it is ready.
uint64_t CoopSteamFlat_LobbyId(const CoopSteamBackend* b);
// Host: open Steam's invite window for the lobby (pumps Steam callbacks first, so a new lobby can be ready).
bool CoopSteamFlat_LobbyInvite(CoopSteamBackend* b, char* error, size_t errorSize);
// Pump Steam callbacks for a friend's join request (call while no session is open).
CoopSteamLobbyEvent CoopSteamFlat_LobbyPump(CoopSteamBackend* b, CoopSteamId* host, char* error, size_t errorSize);
// Join a lobby by its ID (Steam's +connect_lobby argument, from a friend's "Join game" while the game was not
// running) and read its owner, as LobbyPump does for a friend's join request: call once, then pump LobbyPump for the
// answer. False with error set when the library has no lobby support or Steam refused the join; calling it again
// while that join is on its way is fine.
bool CoopSteamFlat_LobbyJoin(CoopSteamBackend* b, uint64_t lobby, char* error, size_t errorSize);
// Join a public lobby by its host's Steam name (CoopMenu_JoinSteam with a name): hostName is the host's Steam name as
// the host's window shows it (spaces around it and case are ignored). Ask on each idle tick until it returns 0, 1 or
// 2: 0 the lobby search or the lobby join is on its way; 1 *host holds the lobby owner's Steam ID and name the host
// name the lobby carries; 2 it failed and error says why (no game under that name, Steam refused the search, no
// lobby support...). It searches public lobbies with the key "starship" = "coop" (worldwide, 50 at most) and joins
// the first one whose "hostname" data is the name and whose owner's known Steam name is that name too (a lobby that
// claims another user's name is skipped), a lobby with a free slot first. A list with no match is asked
// for again every 500 ms for 5 s (Steam can list a new lobby a moment after it is made); no answer at all fails
// after 8 s. Calling it with another name than the search on its way starts again with the new name (a lobby join
// already on its way is not taken back: that reports 2 until it ends).
int CoopSteamFlat_FindByName(CoopSteamBackend* b, const char* hostName, CoopSteamId* host, char* name, size_t nameSize,
                             char* error, size_t errorSize);
// One public lobby in Steam's lobby list, for the Steam tab's Public games list: a Steam Co-op lobby (starship=coop) or
// an Open Net public room published on Steam (starship=opennet; join that room instead of the host over Steam).
typedef struct {
    uint64_t lobbyId;            // the Steam lobby ID
    uint64_t owner;              // the host's Steam ID (the lobby owner)
    bool openNet;                // an Open Net public room: the Open Net server, port and room follow
    char hostName[65];           // COOP_MENU_STEAM_NAME_SIZE: the host's name, "" when it has none
    bool nameMismatch;           // the "hostname" data differs from the owner's known Steam name (hostName is then it)
    uint8_t players;             // players in the game now, from the "players" data ("2/4"); 1 when missing
    uint8_t maxPlayers;          // most players it takes; 4 when missing
    char version[32];            // the lobby's "version" data, "" when it has none
    char openNetServer[128];     // openNet: the Open Net server (COOP_OPENNET_SERVER_MAX)
    uint16_t openNetPort;        // openNet: its port
    char openNetRoom[20];        // openNet: the public room ID (COOP_OPENNET_ROOM_TEXT_MAX)
} CoopSteamLobbyInfo;
// The Steam tab's Public games list: asks Steam for the public Starship lobbies, in two filtered searches one after
// the other (starship=coop first, then starship=opennet while fewer than 16 open ones were found), so that other
// projects' public lobbies on the shared Spacewar app (480) cannot push Starship games out of the results. Within a
// search the open ones are kept (worldwide, 50 results at most, 16 in all, full lobbies left out; an owner's known
// Steam name replaces a "hostname" that differs, with nameMismatch set). Call on each tick from the first call until
// it returns 1 or 2: 0 the list request is on its way; 1 done, *count lobbies (at most max) are in out; 2 failed and
// error says why (no lobby support, Steam refused the search, no answer after 8 s...). A call after 1 or 2 starts a
// new list request. Needs the lobby search exports (the same as FindByName). One lobby search runs at a time: while a
// FindByName search waits for Steam's answer, the list waits too. The list that was handed out stays watched:
// CoopSteamFlat_ListWatch keeps it up to date until a new list is asked for, a session opens or closes, or a join by
// name starts.
int CoopSteamFlat_ListLobbies(CoopSteamBackend* b, CoopSteamLobbyInfo* out, int max, int* count, char* error,
                              size_t errorSize);
// Watches the list CoopSteamFlat_ListLobbies handed out: call on each tick while the list is shown. Asks Steam for
// fresh lobby data now and then (RequestLobbyData) and keeps the entries up to date from Steam's lobby data updates
// (LobbyDataUpdate_t): a lobby that filled up, closed or is no longer an open Starship game leaves the list, and a
// name that arrives from Steam is checked against the lobby's "hostname" data (nameMismatch, hostName). Returns 1
// when out and count hold the current list (after a change), 0 when nothing changed, 2 on an error (error says why).
int CoopSteamFlat_ListWatch(CoopSteamBackend* b, CoopSteamLobbyInfo* out, int max, int* count, char* error,
                            size_t errorSize);
// The Steam name (persona name, the name in the Steam friends list) of the user with this Steam ID, for id == self
// too. Always terminates name ("" when not known, including the "[unknown]" Steam gives for a user whose name it
// does not have yet); false when the library has no lobby/friends support or Steam has no name for the user.
bool CoopSteamFlat_Name(const CoopSteamBackend* b, uint64_t id, char* name, size_t size);
// Host: sets lobby data (key, value) on the lobby LobbyCreate made; false when there is no lobby yet, the library
// has no lobby support, or Steam refused (for example the key or value is too long: 255 bytes at most).
bool CoopSteamFlat_LobbySetData(CoopSteamBackend* b, const char* key, const char* value);
// Rich presence (ISteamFriends::SetRichPresence): what Steam friends see in their friends list. False when the
// library has no lobby/friends support or Steam refused.
bool CoopSteamFlat_SetPresence(CoopSteamBackend* b, const char* key, const char* value);
// Clears this user's rich presence (all keys); does nothing when the library has no lobby/friends support.
void CoopSteamFlat_ClearPresence(CoopSteamBackend* b);

// ---- Friends list and Open Net handoff (follow-up items 2 and 6) -------------------------------------------------
// One friend of this user, as the Co-op window shows it. Rich presence keys: "lobby" is the friend's Steam lobby,
// "opennet_server" / "opennet_port" / "opennet_room" are a public Open Net room the friend hosts.
typedef struct {
    CoopSteamId id;
    char name[65]; // COOP_MENU_STEAM_NAME_SIZE
    bool online; // persona state is not offline
    bool hosting; // rich presence says the friend hosts a Steam or Open Net game
    char lobbyId[21]; // COOP_MENU_STEAM_LOBBY_SIZE, "" for none
    bool hostingOpenNet;
    char openNetServer[128]; // COOP_OPENNET_SERVER_MAX
    uint16_t openNetPort;
    char openNetRoom[20]; // COOP_OPENNET_ROOM_TEXT_MAX
} CoopSteamFriendInfo;

// Number of Steam friends (immediate friends), 0 when the library has no friends support.
int CoopSteamFlat_FriendCount(const CoopSteamBackend* b);
// Fills out for friend index (0 to count - 1). False for a bad index or without friends support.
bool CoopSteamFlat_Friend(const CoopSteamBackend* b, int index, CoopSteamFriendInfo* out);
// Host: invites friendId to the lobby LobbyCreate made (InviteUserToLobby). False with error set when there is no
// lobby, the library has no support, or Steam refused.
bool CoopSteamFlat_InviteFriend(CoopSteamBackend* b, uint64_t friendId, char* error, size_t errorSize);
// Host: leaves the lobby and forgets it, so a later LobbyCreate makes a new one (ends an Open Net lobby).
void CoopSteamFlat_LobbyClose(CoopSteamBackend* b);
// After a lobby join (LobbyPump / LobbyJoin) that entered a lobby holding Open Net handoff keys, returns the server,
// port and room once; false when there are none.
bool CoopSteamFlat_Handoff(CoopSteamBackend* b, char* server, size_t serverSize, uint16_t* port, char* room,
                           size_t roomSize);

#ifdef __cplusplus
}
#endif
