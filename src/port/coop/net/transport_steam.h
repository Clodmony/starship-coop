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
// friends-only lobby (friends see "Join game" in their Steam friends list), LobbyInvite opens Steam's invite window
// for it, and a friend's join request comes through LobbyPump, which joins the friend's lobby, reads its owner (the
// host's Steam ID) and leaves the lobby again. These need the matchmaking and friends interfaces of the loaded Steam
// library; when the library has none of them (or an older version), they report that in error or return
// COOP_STEAM_LOBBY_NONE. The transport itself never needs them.
typedef enum {
    COOP_STEAM_LOBBY_NONE,  // nothing new
    COOP_STEAM_LOBBY_JOIN,  // a friend asked to play; *host is the Steam ID to join
    COOP_STEAM_LOBBY_ERROR, // a friend's join request could not be handled; error says why
} CoopSteamLobbyEvent;

// Host: ask Steam for a friends-only lobby (once; friends then see Join game in their friends list).
bool CoopSteamFlat_LobbyCreate(CoopSteamBackend* b, char* error, size_t errorSize);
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
