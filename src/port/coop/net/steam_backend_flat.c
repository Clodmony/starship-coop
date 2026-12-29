// The real backend of the Steam transport: Steam's flat C API, loaded at run time. No Steamworks header or library is
// needed to build this, and none is in this repository; the player's own copy of the library is loaded when asked for.
// As the hub's Steam page describes:
// https://github.com/cranebeaker/coop-anything/blob/main/playbook/networking-steam-spacewar.md
//
// Everything Steam-specific that a compiler cannot check is here. The open path (library load, SteamAPI_InitFlat,
// the interfaces, the SteamID), lobby creation and the invite call have run on real Steam; messages, callbacks and the
// field order below on the fake and the mock only (docs/coop/NOTES.md, 2026-12-18). The function names were compared
// with the export table of a shipped library; the numbers and the field order come from Valve's public headers and the
// hub's page.

#ifdef USE_STEAM_RELAY

#include "transport_steam.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL2/SDL.h>

#define APP_ID_FILE "steam_appid.txt"

#if defined(_WIN32)
#define LIBRARY_NAME "steam_api64.dll"
#elif defined(__APPLE__)
#define LIBRARY_NAME "libsteam_api.dylib"
#else
#define LIBRARY_NAME "libsteam_api.so"
#endif

#define INIT_OK 0
#define INIT_NO_STEAM_CLIENT 2
#define INIT_VERSION_MISMATCH 3

#define RESULT_OK 1
#define RESULT_NO_CONNECTION 3 // the session failed or the peer closed it

#define SEND_NO_NAGLE 1
#define SEND_RELIABLE 8

#define CALLBACK_SESSION_REQUEST 1251
#define CALLBACK_SESSION_FAILED 1252

// Steam callbacks and call results for friends and lobbies, from Valve's public headers (steam_api.h,
// isteammatchmaking.h, isteamfriends.h, isteamutils.h): the base ids are friends 300, matchmaking 500, utils 700.
#define CALLBACK_PERSONA_STATE_CHANGE (300 + 4)       // PersonaStateChange_t: a user's name or state changed
#define CALLBACK_GAME_LOBBY_JOIN_REQUESTED (300 + 33) // GameLobbyJoinRequested_t: friends list "Join game" or an invite
#define CALLBACK_LOBBY_ENTER (500 + 4)                // LobbyEnter_t: joined a lobby, or why not
#define CALLBACK_LOBBY_DATA_UPDATE (500 + 5)          // LobbyDataUpdate_t: lobby data a RequestLobbyData asked for
#define CALLBACK_LOBBY_CREATED (500 + 13)             // LobbyCreated_t: result of CreateLobby
#define CALLBACK_LOBBY_MATCH_LIST (500 + 10)          // LobbyMatchList_t: result of RequestLobbyList
#define CALLBACK_API_CALL_COMPLETED (700 + 3)         // SteamAPICallCompleted_t: a SteamAPICall_t finished
#define RESULT_STEAM_OK 1                             // EResult k_EResultOK
#define CHAT_ROOM_ENTER_SUCCESS 1                     // EChatRoomEnterResponse k_EChatRoomEnterResponseSuccess
#define LOBBY_TYPE_FRIENDS_ONLY 1                     // ELobbyType k_ELobbyTypeFriendsOnly: friends and invitees, no list
#define LOBBY_TYPE_PUBLIC 2                           // ELobbyType k_ELobbyTypePublic: friends and the lobby list see it
#define LOBBY_MAX_MEMBERS 4                           // COOP_SESSION_PLAYERS
#define LOBBY_FILTER_KEY "starship"                   // lobby data: marks a Starship Co-op lobby for FindByName
#define LOBBY_FILTER_VALUE "coop"
#define LOBBY_FILTER_OPENNET "opennet"                // lobby data: marks an Open Net public room published on Steam
#define LOBBY_NAME_KEY "hostname"                     // lobby data: the host's Steam name, for FindByName and the list
#define LOBBY_HOST_ID_KEY "hostid"                    // lobby data: the host's Steam ID, for the list (GetLobbyOwner
                                                      // works only for a lobby the player is a member of)
#define LOBBY_PLAYERS_KEY "players"                   // lobby data: players now and most ("2/4")
#define LOBBY_VERSION_KEY "version"                   // lobby data: the host's game version
#define LOBBY_VERSION_SIZE 32                         // room for a version label and more
#define LOBBY_LIST_MAX 16                             // COOP_MENU_PUBLIC_GAMES_MAX: public games kept in one list
#define LOBBY_SEARCH_MAX 50                           // lobbies asked for in one search
#define LOBBY_COMPARISON_EQUAL 0                      // ELobbyComparison k_ELobbyComparisonEqual
#define LOBBY_DISTANCE_WORLDWIDE 3                    // ELobbyDistanceFilter k_ELobbyDistanceFilterWorldwide
#define LOBBY_SEARCH_TIMEOUT_MS 8000                  // Steam has not answered the lobby search by then
#define LOBBY_WATCH_ASK_MS 2500                       // ask Steam for fresh data of the listed lobbies this often
#define LOBBY_FIND_WAIT_MS 5000                       // a lookup asks again this long for a just-made lobby
#define LOBBY_FIND_RETRY_MS 500                       // pause before a lookup asks Steam again
#define FIND_NAME_SIZE 65                             // COOP_MENU_STEAM_NAME_SIZE

#define CHANNEL 0 // one channel: order only holds within a channel, and control messages must keep their place

// SteamNetworkingIdentity is 136 bytes, used only through Steam's own functions. This has room to spare.
#define IDENTITY_WORDS 20

// SteamNetworkingMessage_t on 64-bit: void* data, int size, a connection handle, then the sender's identity.
#define MESSAGE_SIZE_OFFSET 8
#define MESSAGE_SENDER_OFFSET 16

// CallbackMsg_t
typedef struct {
    int32_t user;
    int32_t id;
    uint8_t* param;
    int32_t paramSize;
} SteamCallback;

// LobbyCreated_t: EResult at 0, the lobby's CSteamID at 8 (Valve's headers, packed to 8).
typedef struct {
    int32_t result;
    int32_t pad;
    uint64_t lobby;
} LobbyCreated;

// LobbyEnter_t: the lobby at 0, permissions at 8, locked at 12, the EChatRoomEnterResponse at 16.
typedef struct {
    uint64_t lobby;
    uint32_t permissions;
    uint8_t locked;
    uint8_t pad[3];
    uint32_t response;
} LobbyEnter;

// The matchmaking and friends exports, bound only when the loaded library has all of them: an older library still
// runs the transport, without friends invites.
typedef struct {
    void* (*matchmakingIFace)(void);
    void* (*friendsIFace)(void);
    uint64_t (*CreateLobby)(void* self, int lobbyType, int maxMembers);
    uint64_t (*JoinLobby)(void* self, uint64_t lobby);
    void (*LeaveLobby)(void* self, uint64_t lobby);
    bool (*SetLobbyJoinable)(void* self, uint64_t lobby, bool joinable);
    uint64_t (*GetLobbyOwner)(void* self, uint64_t lobby);
    bool (*SetLobbyData)(void* self, uint64_t lobby, const char* key, const char* value);
    void (*ActivateGameOverlayInviteDialog)(void* self, uint64_t lobby);
    bool (*GetAPICallResult)(int32_t pipe, uint64_t call, void* result, int size, int expected, bool* failed);
    const char* (*GetPersonaName)(void* self);
    const char* (*GetFriendPersonaName)(void* self, uint64_t id);
    bool (*SetRichPresence)(void* self, const char* key, const char* value);
    void (*ClearRichPresence)(void* self);
    int (*GetFriendCount)(void* self, int flags);
    uint64_t (*GetFriendByIndex)(void* self, int index, int flags);
    int (*GetFriendPersonaState)(void* self, uint64_t id);
    const char* (*GetFriendRichPresence)(void* self, uint64_t id, const char* key);
    const char* (*GetLobbyData)(void* self, uint64_t lobby, const char* key);
    bool (*InviteUserToLobby)(void* self, uint64_t lobby, uint64_t friendId);
    uint64_t (*RequestLobbyList)(void* self);
    void (*AddRequestLobbyListStringFilter)(void* self, const char* key, const char* value, int comparison);
    void (*AddRequestLobbyListDistanceFilter)(void* self, int filter);
    void (*AddRequestLobbyListResultCountFilter)(void* self, int max);
    uint64_t (*GetLobbyByIndex)(void* self, int index);
    bool (*RequestLobbyData)(void* self, uint64_t lobby);
    bool (*RequestUserInformation)(void* self, uint64_t id, bool nameOnly);
    void* matchmaking;
    void* friends;
} LobbyApi;

#define STEAM_EXPORTS(X)                                                                                               \
    X(int, SteamAPI_InitFlat, (char* error))                                                                           \
    X(void, SteamAPI_Shutdown, (void) )                                                                                \
    X(int32_t, SteamAPI_GetHSteamPipe, (void) )                                                                        \
    X(void, SteamAPI_ManualDispatch_Init, (void) )                                                                     \
    X(void, SteamAPI_ManualDispatch_RunFrame, (int32_t pipe))                                                          \
    X(bool, SteamAPI_ManualDispatch_GetNextCallback, (int32_t pipe, SteamCallback* out))                               \
    X(void, SteamAPI_ManualDispatch_FreeLastCallback, (int32_t pipe))                                                  \
    X(void*, SteamAPI_SteamUser_v023, (void) )                                                                         \
    X(uint64_t, SteamAPI_ISteamUser_GetSteamID, (void* self))                                                          \
    X(bool, SteamAPI_ISteamUser_BLoggedOn, (void* self))                                                               \
    X(void*, SteamAPI_SteamNetworkingMessages_SteamAPI_v002, (void) )                                                  \
    X(void*, SteamAPI_SteamNetworkingUtils_SteamAPI_v004, (void) )                                                     \
    X(void, SteamAPI_ISteamNetworkingUtils_InitRelayNetworkAccess, (void* self))                                       \
    X(int, SteamAPI_ISteamNetworkingMessages_SendMessageToUser,                                                        \
      (void* self, const void* identity, const void* data, uint32_t size, int flags, int channel))                     \
    X(int, SteamAPI_ISteamNetworkingMessages_ReceiveMessagesOnChannel, (void* self, int channel, void** out, int max)) \
    X(bool, SteamAPI_ISteamNetworkingMessages_AcceptSessionWithUser, (void* self, const void* identity))               \
    X(bool, SteamAPI_ISteamNetworkingMessages_CloseSessionWithUser, (void* self, const void* identity))                \
    X(void, SteamAPI_SteamNetworkingMessage_t_Release, (void* message))                                                \
    X(void, SteamAPI_SteamNetworkingIdentity_SetSteamID64, (void* self, uint64_t id))                                  \
    X(uint64_t, SteamAPI_SteamNetworkingIdentity_GetSteamID64, (void* self))

// Where a lobby search by host name (CoopSteamFlat_FindByName) stands.
enum {
    FIND_NONE,    // no search
    FIND_LIST,    // RequestLobbyList is on its way; Flat_FindAnswer picks the lobby
    FIND_PICKED,  // the list named a lobby; its join is about to start
    FIND_JOINING, // the lobby join is on its way; CoopSteamFlat_LobbyPump names the owner
    FIND_NOMATCH, // the list had no lobby with that host name
    FIND_FAILED,  // Steam's lobby search failed
};

// Where a public lobby list (CoopSteamFlat_ListLobbies) stands.
enum {
    LIST_NONE,         // no list
    LIST_WAIT_COOP,    // RequestLobbyList (starship=coop) is on its way; Flat_ListAnswer collects
    LIST_WAIT_OPENNET, // RequestLobbyList (starship=opennet) is on its way; Flat_ListAnswer collects
    LIST_DONE,         // the list is in; the next call hands it out
    LIST_FAILED,       // Steam's lobby search failed
};

typedef struct {
    CoopSteamBackend base;
    void* library;
    bool started;
#define X(ret, name, args) ret(*name) args;
    STEAM_EXPORTS(X)
#undef X
    int32_t pipe;
    void* messages;
    CoopSteamId self;
    bool dispatching;    // callbacks of this frame are being read
    bool lobbyOps;       // LobbyApi is filled and both interfaces were taken
    LobbyApi lobby;
    bool lobbyWanted;    // a public lobby was asked for (host)
    bool lobbyFriendsOnly; // the lobby asked for is friends-only: not in any lobby list, no starship marker
    uint64_t createCall; // CreateLobby's SteamAPICall_t
    uint64_t lobbyId;    // the lobby that was created, 0 until ready
    bool lobbyFailed;
    bool joining;        // a friend's join request or a +connect_lobby lobby is being joined
    uint64_t joinLobby;  // the lobby being joined, 0 if none
    uint64_t joinCall;   // JoinLobby's SteamAPICall_t
    CoopSteamId joinHost; // the lobby's owner, once joined
    char joinError[192];
    // Open Net handoff read from the joined lobby's data (keys opennet_server, opennet_port, opennet_room).
    char joinServer[128];
    uint16_t joinPort;
    char joinRoom[20];
    bool searchOps;        // the matchmaking exports for a lobby search by name are there
    bool watchOps;         // RequestLobbyData is there: the handed-out list can be kept up to date
    // FindByName: the host name asked for and the lobby the search picked, the list call and where the search stands.
    char findName[FIND_NAME_SIZE];
    char findMatched[FIND_NAME_SIZE]; // the host name the matched lobby carries
    uint64_t findCall;
    uint64_t findLobby;
    int findStage;
    uint32_t findStartedMs;
    uint32_t findRetryMs; // when the search asks Steam again after a list with no match
    // ListLobbies: the list request on its way, where it stands, and the open Starship lobbies it found.
    uint64_t listCall;
    int listStage;
    uint32_t listStartedMs;
    int listCount;
    CoopSteamLobbyInfo listLobbies[LOBBY_LIST_MAX];
    bool listWatch;          // the handed-out list is watched: Flat_ListDataUpdated keeps it up to date
    uint32_t listWatchAskMs; // when Steam is asked for fresh data of the listed lobbies again
    bool listWatchChanged;   // a watched entry changed; ListWatch hands the list out
    bool listSkipStandalone; // the list answer came as an API call result: its LobbyMatchList_t twin may follow
    uint64_t personaAsked[LOBBY_LIST_MAX]; // lobby owners RequestUserInformation was asked for
    int personaAskedCount;
} Flat;

typedef struct {
    uint64_t words[IDENTITY_WORDS];
} Identity;

static void Flat_Identity(Flat* f, Identity* out, CoopSteamId id) {
    memset(out, 0, sizeof(*out));
    f->SteamAPI_SteamNetworkingIdentity_SetSteamID64(out, id);
}

static CoopSteamId Flat_Self(CoopSteamBackend* b) {
    return ((Flat*) b)->self;
}

static uint32_t Flat_NowMs(CoopSteamBackend* b) {
    (void) b;
    return SDL_GetTicks();
}

static uint32_t Flat_Nonce(CoopSteamBackend* b) {
    (void) b;
    // Only has to differ from the last connection of this user, so a clock is enough.
    return (uint32_t) SDL_GetPerformanceCounter() * 2654435761u + SDL_GetTicks();
}

static CoopSteamSendResult Flat_Send(CoopSteamBackend* b, CoopSteamId to, const void* data, uint32_t size,
                                     CoopNetLane lane) {
    Flat* f = (Flat*) b;
    Identity identity;
    int flags = SEND_NO_NAGLE | (lane == COOP_NET_RELIABLE ? SEND_RELIABLE : 0);
    int result;

    Flat_Identity(f, &identity, to);
    result = f->SteamAPI_ISteamNetworkingMessages_SendMessageToUser(f->messages, &identity, data, size, flags, CHANNEL);
    return result == RESULT_OK ? COOP_STEAM_SENT : result == RESULT_NO_CONNECTION ? COOP_STEAM_BROKEN : COOP_STEAM_BUSY;
}

static bool Flat_Receive(CoopSteamBackend* b, CoopSteamMessage* out) {
    Flat* f = (Flat*) b;
    void* message = NULL;
    const uint8_t* raw;
    int32_t size;

    if (f->SteamAPI_ISteamNetworkingMessages_ReceiveMessagesOnChannel(f->messages, CHANNEL, &message, 1) < 1) {
        return false;
    }
    raw = message;
    memcpy(&size, raw + MESSAGE_SIZE_OFFSET, sizeof(size));
    memcpy(&out->data, raw, sizeof(out->data));
    out->size = size < 0 ? 0 : (uint32_t) size;
    out->from = f->SteamAPI_SteamNetworkingIdentity_GetSteamID64((void*) (raw + MESSAGE_SENDER_OFFSET));
    out->handle = message;
    return true;
}

static void Flat_Release(CoopSteamBackend* b, CoopSteamMessage* message) {
    ((Flat*) b)->SteamAPI_SteamNetworkingMessage_t_Release(message->handle);
    message->handle = NULL;
    message->data = NULL;
}

// Both callbacks start with the identity of the other side.
static bool Flat_ReadCallback(Flat* f, const SteamCallback* msg, CoopSteamEvent* out) {
    if (msg->id != CALLBACK_SESSION_REQUEST && msg->id != CALLBACK_SESSION_FAILED) {
        return false;
    }
    out->type = msg->id == CALLBACK_SESSION_REQUEST ? COOP_STEAM_SESSION_REQUEST : COOP_STEAM_SESSION_FAILED;
    out->peer = f->SteamAPI_SteamNetworkingIdentity_GetSteamID64(msg->param);
    return out->peer != 0;
}

static const char* Flat_EnterText(uint32_t response) {
    switch (response) {
        case 2:
            return "the lobby no longer exists";
        case 3:
            return "Steam did not allow the join";
        case 4:
            return "the lobby is full";
        case 5:
            return "the lobby is closed";
        case 6:
            return "the lobby did not let this player in";
        case 8:
            return "lobbies are turned off for this game";
        case 12:
            return "Steam asked to slow down the tries";
        default:
            return "Steam did not let the game join the lobby";
    }
}

// Copies a UTF-8 name, cutting at a character boundary when it does not fit (a persona name can be longer than the
// window's size).
static void Flat_CopyName(const char* name, char* out, size_t size) {
    size_t length = strlen(name);
    size_t cut;

    if (length >= size) {
        length = size - 1;
        cut = length;
        while ((cut > 0) && (((unsigned char) name[cut] & 0xC0) == 0x80)) {
            cut--; // back to the start of the character that did not fit
        }
        length = cut;
    }
    memcpy(out, name, length);
    out[length] = '\0';
}

// Drops a Public games list request or result that was not used (a session opened or closed, or a join by Steam name
// started): the menu dropped its list, so the next Refresh asks Steam again. A late answer to a dropped request is
// ignored (Flat_ListAnswer only takes an answer while a request waits).
static void Flat_ListReset(Flat* f) {
    f->listStage = LIST_NONE;
    f->listCall = 0;
    f->listCount = 0;
    f->listWatch = false;
    f->listWatchChanged = false;
    f->listSkipStandalone = false;
    f->personaAskedCount = 0;
}

static void Flat_GotLobbyCreated(Flat* f, int32_t result, uint64_t id) {
    if (!f->lobbyWanted || (f->lobbyId != 0) || f->lobbyFailed) {
        return;
    }
    f->createCall = 0;
    if ((result == RESULT_STEAM_OK) && (id != 0) && f->lobby.SetLobbyJoinable(f->lobby.matchmaking, id, true)) {
        const char* selfName = f->lobby.GetPersonaName(f->lobby.friends);

        f->lobbyId = id;
        // Hosting: a lookup of another host and a public games list that were on their way are over.
        f->findCall = 0;
        f->findLobby = 0;
        f->findStage = FIND_NONE;
        Flat_ListReset(f);
        // The marker and the host's Steam name, so FindByName finds a public lobby by the name the host's window
        // shows. A friends-only lobby is in no lobby list, so it carries no marker (friends join by invite or from
        // their Steam friends list).
        if (!f->lobbyFriendsOnly) {
            f->lobby.SetLobbyData(f->lobby.matchmaking, id, LOBBY_FILTER_KEY, LOBBY_FILTER_VALUE);
            if (f->self != 0) {
                // The list runs on other players' PCs: Steam's GetLobbyOwner is only good for members, so the host
                // publishes its own Steam ID (the row's join target and block list key).
                char idText[24];

                snprintf(idText, sizeof(idText), "%llu", (unsigned long long) f->self);
                f->lobby.SetLobbyData(f->lobby.matchmaking, id, LOBBY_HOST_ID_KEY, idText);
            }
        }
        if ((selfName != NULL) && (selfName[0] != '\0')) {
            char name[FIND_NAME_SIZE];

            Flat_CopyName(selfName, name, sizeof(name));
            f->lobby.SetLobbyData(f->lobby.matchmaking, id, LOBBY_NAME_KEY, name);
        }
    } else {
        f->lobbyFailed = true;
    }
}

static void Flat_GotLobbyEnter(Flat* f, uint64_t id, uint32_t response) {
    CoopSteamId owner;

    if (!f->joining) {
        return;
    }
    f->joining = false;
    f->joinLobby = 0;
    f->joinCall = 0;
    if ((response == CHAT_ROOM_ENTER_SUCCESS) && (id != 0)) {
        const char* handoffServer = f->lobby.GetLobbyData(f->lobby.matchmaking, id, "opennet_server");
        const char* handoffRoom = f->lobby.GetLobbyData(f->lobby.matchmaking, id, "opennet_room");
        const char* handoffPort = f->lobby.GetLobbyData(f->lobby.matchmaking, id, "opennet_port");

        owner = f->lobby.GetLobbyOwner(f->lobby.matchmaking, id);
        if ((handoffServer != NULL) && (handoffServer[0] != 0) && (handoffRoom != NULL) && (handoffRoom[0] != 0)) {
            snprintf(f->joinServer, sizeof(f->joinServer), "%s", handoffServer);
            snprintf(f->joinRoom, sizeof(f->joinRoom), "%s", handoffRoom);
            f->joinPort = (uint16_t) ((handoffPort != NULL) ? atoi(handoffPort) : 0);
        }
        f->lobby.LeaveLobby(f->lobby.matchmaking, id); // the owner is all this game needs from the friend's lobby
        if (owner != 0) {
            f->joinHost = owner;
            return;
        }
        snprintf(f->joinError, sizeof(f->joinError), "Steam did not say who hosts the lobby");
        return;
    }
    snprintf(f->joinError, sizeof(f->joinError), "%s (Steam code %u)", Flat_EnterText(response), (unsigned) response);
}

// Starts joining a lobby (a friend's request, or +connect_lobby). False with error set when it cannot start.
static bool Flat_StartJoin(Flat* f, uint64_t id, char* error, size_t errorSize) {
    if (!f->lobbyOps) {
        snprintf(error, errorSize, "this Steam library has no lobby support");
        return false;
    }
    if (id == 0) {
        snprintf(error, errorSize, "the lobby ID is not valid");
        return false;
    }
    if (f->joining) {
        if (f->joinLobby == id) {
            return true; // already on the way into this lobby
        }
        snprintf(error, errorSize, "Steam is already joining another lobby");
        return false;
    }
    if (f->lobbyWanted || (f->lobbyId != 0)) {
        snprintf(error, errorSize, "this game is hosting a lobby");
        return false;
    }
    Flat_ListReset(f); // a session is opening: a public games list on its way or not yet used is dropped
    f->joining = true;
    f->joinLobby = id;
    f->joinHost = 0;
    f->joinError[0] = '\0';
    f->joinServer[0] = 0;
    f->joinRoom[0] = 0;
    f->joinPort = 0;
    f->joinCall = f->lobby.JoinLobby(f->lobby.matchmaking, id);
    if (f->joinCall == 0) {
        f->joining = false;
        f->joinLobby = 0;
        snprintf(error, errorSize, "Steam refused to join the lobby");
        return false;
    }
    return true;
}

// Two Steam names: the same ASCII letters in any case, everything else byte for byte the same.
static bool Flat_NameEqual(const char* a, const char* b) {
    while ((*a != '\0') && (*b != '\0')) {
        if (tolower((unsigned char) *a) != tolower((unsigned char) *b)) {
            return false;
        }
        a++;
        b++;
    }
    return (*a == '\0') && (*b == '\0');
}

// True when the lobby's "players" data ("2/4") shows it full; false when the data is missing or it is not full.
static bool Flat_LobbyFull(const Flat* f, uint64_t lobby) {
    const char* players = f->lobby.GetLobbyData(f->lobby.matchmaking, lobby, "players");
    int current = 0;
    int most = 0;

    if ((players == NULL) || (sscanf(players, "%d/%d", &current, &most) != 2)) {
        return false;
    }
    return (most > 0) && (current >= most);
}

// A Steam ID written as decimal digits (no leading zero, fits 64 bits); 0 when text is not one.
static uint64_t Flat_ParseId(const char* text) {
    uint64_t id = 0;
    int i;

    if ((text == NULL) || (text[0] == '\0') || (text[0] == '0')) {
        return 0;
    }
    for (i = 0; text[i] != '\0'; i++) {
        uint64_t digit;

        if ((text[i] < '0') || (text[i] > '9') || (i >= 20)) {
            return 0;
        }
        digit = (uint64_t) (text[i] - '0');
        if (id > ((~(uint64_t) 0) - digit) / 10) {
            return 0;
        }
        id = (id * 10) + digit;
    }
    return id;
}

// The Steam ID of a lobby's host: from Steam when this player is in the lobby, else the ID the host publishes in its
// lobby data (Steam's GetLobbyOwner returns k_steamIDNil for a lobby the player is not a member of). 0 when neither
// has it.
static uint64_t Flat_LobbyOwner(Flat* f, uint64_t lobby) {
    uint64_t owner = f->lobby.GetLobbyOwner(f->lobby.matchmaking, lobby);

    if (owner == 0) {
        owner = Flat_ParseId(f->lobby.GetLobbyData(f->lobby.matchmaking, lobby, LOBBY_HOST_ID_KEY));
    }
    return owner;
}

// True when RequestUserInformation was already asked for this lobby owner since the list was reset.
static bool Flat_PersonaAsked(const Flat* f, uint64_t id) {
    int i;

    for (i = 0; i < f->personaAskedCount; i++) {
        if (f->personaAsked[i] == id) {
            return true;
        }
    }
    return false;
}

// Steam's answer to RequestLobbyList: picks the public lobby whose "hostname" data is the name asked for, a lobby
// with a free slot first, else the first match; sets the search's next stage. Once.
static void Flat_FindAnswer(Flat* f, uint32_t count, bool ok) {
    uint64_t first = 0;
    uint64_t pick = 0;
    char firstName[FIND_NAME_SIZE] = "";
    char pickName[FIND_NAME_SIZE] = "";
    uint32_t i;

    if (f->findStage != FIND_LIST) {
        return;
    }
    f->findCall = 0;
    f->findLobby = 0;
    if (!ok) {
        f->findStage = FIND_FAILED;
        return;
    }
    for (i = 0; (i < count) && (pick == 0); i++) {
        uint64_t lobby = f->lobby.GetLobbyByIndex(f->lobby.matchmaking, (int) i);
        const char* name;

        if (lobby == 0) {
            continue;
        }
        name = f->lobby.GetLobbyData(f->lobby.matchmaking, lobby, LOBBY_NAME_KEY);
        if ((name == NULL) || !Flat_NameEqual(name, f->findName)) {
            continue;
        }
        {
            uint64_t owner = Flat_LobbyOwner(f, lobby);
            char real[FIND_NAME_SIZE];

            // The lobby name is only the host's claim: a lobby whose owner has another known Steam name is skipped
            // (its host is passing itself off as the player whose name is typed).
            if ((owner != 0) && CoopSteamFlat_Name(&f->base, owner, real, sizeof(real)) &&
                !Flat_NameEqual(real, name)) {
                continue;
            }
        }
        if (Flat_LobbyFull(f, lobby)) {
            if (first == 0) {
                first = lobby;
                snprintf(firstName, sizeof(firstName), "%s", name);
            }
            continue;
        }
        pick = lobby;
        snprintf(pickName, sizeof(pickName), "%s", name);
    }
    if (pick != 0) {
        f->findLobby = pick;
        snprintf(f->findMatched, sizeof(f->findMatched), "%s", pickName);
        f->findStage = FIND_PICKED;
    } else if (first != 0) {
        f->findLobby = first;
        snprintf(f->findMatched, sizeof(f->findMatched), "%s", firstName);
        f->findStage = FIND_PICKED;
    } else if ((uint32_t) (SDL_GetTicks() - f->findStartedMs) < LOBBY_FIND_WAIT_MS) {
        // Steam can list a lobby a moment after it is made: ask again after a short pause before giving up.
        f->findRetryMs = SDL_GetTicks() + LOBBY_FIND_RETRY_MS;
    } else {
        f->findStage = FIND_NOMATCH;
    }
}

// True while a list request (either pass) is on its way.
static bool Flat_ListWaiting(const Flat* f) {
    return (f->listStage == LIST_WAIT_COOP) || (f->listStage == LIST_WAIT_OPENNET);
}

// Checks a lobby's "hostname" data against the lobby owner's Steam name when Steam has a name for the owner: a host
// cannot pass itself off as another player in the list. With a known owner name that differs, hostName becomes the
// owner's real Steam name and nameMismatch is set. When the name is not known yet, asks Steam for it
// (RequestUserInformation); the entry is checked again when PersonaStateChange_t arrives.
static void Flat_LobbyNameCheck(Flat* f, CoopSteamLobbyInfo* info) {
    char real[FIND_NAME_SIZE];

    info->nameMismatch = false;
    if ((info->owner != 0) && CoopSteamFlat_Name(&f->base, info->owner, real, sizeof(real))) {
        if ((info->hostName[0] != '\0') && !Flat_NameEqual(real, info->hostName)) {
            info->nameMismatch = true;
        }
        Flat_CopyName(real, info->hostName, sizeof(info->hostName));
        return;
    }
    if ((info->owner != 0) && (f->lobby.RequestUserInformation != NULL) && !Flat_PersonaAsked(f, info->owner)) {
        if (f->lobby.RequestUserInformation(f->lobby.friends, info->owner, true) &&
            (f->personaAskedCount < LOBBY_LIST_MAX)) {
            f->personaAsked[f->personaAskedCount++] = info->owner;
        }
    }
}

// Two entries hold the same game in the same state.
static bool Flat_LobbyInfoEqual(const CoopSteamLobbyInfo* a, const CoopSteamLobbyInfo* b) {
    return (a->lobbyId == b->lobbyId) && (a->owner == b->owner) && (a->openNet == b->openNet) &&
           (strcmp(a->hostName, b->hostName) == 0) && (a->nameMismatch == b->nameMismatch) &&
           (a->players == b->players) && (a->maxPlayers == b->maxPlayers) &&
           (strcmp(a->version, b->version) == 0) && (strcmp(a->openNetServer, b->openNetServer) == 0) &&
           (a->openNetPort == b->openNetPort) && (strcmp(a->openNetRoom, b->openNetRoom) == 0);
}

// Reads one lobby from Steam into info (zeroed first). False when the lobby is not an open Starship game: another
// kind than expectKind (when given), full, no owner, or an Open Net room without its server or room.
static bool Flat_ReadLobby(Flat* f, uint64_t lobby, CoopSteamLobbyInfo* info, const char* expectKind) {
    const char* kind;
    const char* hostName;
    const char* version;
    const char* playersText;
    uint64_t owner;
    bool openNet;
    int current = 0;
    int most = 0;

    memset(info, 0, sizeof(*info));
    kind = f->lobby.GetLobbyData(f->lobby.matchmaking, lobby, LOBBY_FILTER_KEY);
    if (kind == NULL) {
        return false;
    }
    openNet = strcmp(kind, LOBBY_FILTER_OPENNET) == 0;
    if (!openNet && (strcmp(kind, LOBBY_FILTER_VALUE) != 0)) {
        return false;
    }
    if ((expectKind != NULL) && (strcmp(kind, expectKind) != 0)) {
        return false;
    }
    if (Flat_LobbyFull(f, lobby)) {
        return false; // full: not open to join
    }
    owner = Flat_LobbyOwner(f, lobby);
    if (owner == 0) {
        return false;
    }
    info->lobbyId = lobby;
    info->owner = owner;
    info->openNet = openNet;
    hostName = f->lobby.GetLobbyData(f->lobby.matchmaking, lobby, LOBBY_NAME_KEY);
    if (hostName != NULL) {
        Flat_CopyName(hostName, info->hostName, sizeof(info->hostName));
    }
    version = f->lobby.GetLobbyData(f->lobby.matchmaking, lobby, LOBBY_VERSION_KEY);
    if (version != NULL) {
        Flat_CopyName(version, info->version, sizeof(info->version));
    }
    playersText = f->lobby.GetLobbyData(f->lobby.matchmaking, lobby, LOBBY_PLAYERS_KEY);
    info->players = 1;
    info->maxPlayers = LOBBY_MAX_MEMBERS;
    if ((playersText != NULL) && (sscanf(playersText, "%d/%d", &current, &most) == 2) && (current >= 0) &&
        (most > 0)) {
        info->players = (uint8_t) ((current > 255) ? 255 : current);
        info->maxPlayers = (uint8_t) ((most > 255) ? 255 : most);
    }
    if (openNet) {
        const char* server = f->lobby.GetLobbyData(f->lobby.matchmaking, lobby, "opennet_server");
        const char* port = f->lobby.GetLobbyData(f->lobby.matchmaking, lobby, "opennet_port");
        const char* room = f->lobby.GetLobbyData(f->lobby.matchmaking, lobby, "opennet_room");
        int portValue;

        if ((server == NULL) || (server[0] == '\0') || (room == NULL) || (room[0] == '\0')) {
            return false; // an Open Net room without its server or room cannot be joined
        }
        snprintf(info->openNetServer, sizeof(info->openNetServer), "%s", server);
        snprintf(info->openNetRoom, sizeof(info->openNetRoom), "%s", room);
        portValue = (port != NULL) ? atoi(port) : 0;
        info->openNetPort = ((portValue > 0) && (portValue <= 65535)) ? (uint16_t) portValue : 0;
    }
    Flat_LobbyNameCheck(f, info);
    return true;
}

// Starts a Steam lobby list request filtered to one kind of Starship lobby (starship=coop or starship=opennet): the
// public lobbies of this app, first 50, worldwide. False when Steam refuses the request.
static bool Flat_ListRequest(Flat* f, const char* kind) {
    f->lobby.AddRequestLobbyListStringFilter(f->lobby.matchmaking, LOBBY_FILTER_KEY, kind, LOBBY_COMPARISON_EQUAL);
    f->lobby.AddRequestLobbyListDistanceFilter(f->lobby.matchmaking, LOBBY_DISTANCE_WORLDWIDE);
    f->lobby.AddRequestLobbyListResultCountFilter(f->lobby.matchmaking, LOBBY_SEARCH_MAX);
    f->listCall = f->lobby.RequestLobbyList(f->lobby.matchmaking);
    return f->listCall != 0;
}

// Steam's answer to RequestLobbyList for one pass of the Public games list: keeps the open lobbies of the kind that
// pass asked for (starship=coop, or starship=opennet; Steam filters the list, the kind is checked again here), with
// their host name, player count, version and, for an Open Net room, its server, port and room. After the Steam Co-op
// pass, starts the Open Net pass while the list is not full; then the list is done. Once.
static void Flat_ListAnswer(Flat* f, uint32_t count, bool ok) {
    uint32_t i;
    const char* kind;
    bool openNet;

    if (!Flat_ListWaiting(f)) {
        return;
    }
    openNet = (f->listStage == LIST_WAIT_OPENNET);
    kind = openNet ? LOBBY_FILTER_OPENNET : LOBBY_FILTER_VALUE;
    f->listCall = 0;
    if (!ok) {
        if (openNet && (f->listCount > 0)) {
            f->listStage = LIST_DONE; // a failed Open Net pass keeps what the Steam Co-op pass found
        } else {
            f->listCount = 0;
            f->listStage = LIST_FAILED;
        }
        f->listSkipStandalone = false;
        return;
    }
    for (i = 0; (i < count) && (f->listCount < LOBBY_LIST_MAX); i++) {
        uint64_t lobby = f->lobby.GetLobbyByIndex(f->lobby.matchmaking, (int) i);
        CoopSteamLobbyInfo* info;

        if (lobby == 0) {
            continue;
        }
        info = &f->listLobbies[f->listCount];
        if (Flat_ReadLobby(f, lobby, info, kind)) {
            f->listCount++;
        }
    }
    if (!openNet && (f->listCount < LOBBY_LIST_MAX)) {
        // Steam has no OR filter: Open Net rooms are a second search, asked for only while there is room in the list.
        f->listStage = LIST_WAIT_OPENNET;
        f->listStartedMs = SDL_GetTicks();
        if (!Flat_ListRequest(f, LOBBY_FILTER_OPENNET)) {
            f->listCount = 0;
            f->listStage = LIST_FAILED;
        }
        return;
    }
    f->listStage = LIST_DONE;
    f->listSkipStandalone = false;
}

// Finds the watched list's entry for lobby, -1 for none.
static int Flat_ListIndex(const Flat* f, uint64_t lobby) {
    int i;

    for (i = 0; i < f->listCount; i++) {
        if (f->listLobbies[i].lobbyId == lobby) {
            return i;
        }
    }
    return -1;
}

// Steam's answer to RequestLobbyData for one lobby of the watched list: re-reads its data; a lobby that filled up,
// closed or is no longer an open Starship game leaves the list.
static void Flat_ListDataUpdated(Flat* f, uint64_t lobby, uint64_t member, bool ok) {
    int i;
    CoopSteamLobbyInfo info;

    if (!f->listWatch || (member != lobby)) {
        return; // not watching, or a member's data (the list shows only the lobby's own keys)
    }
    i = Flat_ListIndex(f, lobby);
    if (i < 0) {
        return;
    }
    if (ok && Flat_ReadLobby(f, lobby, &info, NULL)) {
        if (Flat_LobbyInfoEqual(&info, &f->listLobbies[i])) {
            return;
        }
        f->listLobbies[i] = info;
    } else {
        for (; (i + 1) < f->listCount; i++) {
            f->listLobbies[i] = f->listLobbies[i + 1];
        }
        f->listCount--;
        memset(&f->listLobbies[f->listCount], 0, sizeof(f->listLobbies[f->listCount]));
    }
    f->listWatchChanged = true;
}

// A user's Steam name arrived or changed: checks the list's entries owned by that user again; an entry whose lobby
// name differs from the owner's Steam name becomes a mismatch (or shows the owner's real name).
static void Flat_ListPersonaChanged(Flat* f, uint64_t id) {
    int i;
    bool changed = false;

    if ((f->listCount <= 0) || !(f->listWatch || Flat_ListWaiting(f) || (f->listStage == LIST_DONE))) {
        return;
    }
    for (i = 0; i < f->listCount; i++) {
        CoopSteamLobbyInfo info;

        if (f->listLobbies[i].owner != id) {
            continue;
        }
        info = f->listLobbies[i];
        Flat_LobbyNameCheck(f, &info);
        if (!Flat_LobbyInfoEqual(&info, &f->listLobbies[i])) {
            f->listLobbies[i] = info;
            changed = true;
        }
    }
    if (changed && f->listWatch) {
        f->listWatchChanged = true;
    }
}

static void Flat_GotJoinRequested(Flat* f, uint64_t id) {
    char error[192] = { 0 };

    if (id == 0) {
        return;
    }
    if (f->lobbyWanted || (f->lobbyId != 0) || f->joining) {
        // Hosting a lobby, or already on the way into one: a player can only sit in one regular lobby.
        return;
    }
    if (f->findStage != FIND_NONE) {
        // A join by Steam name is on its way: the player is busy with that.
        return;
    }
    if (!Flat_StartJoin(f, id, error, sizeof(error))) {
        snprintf(f->joinError, sizeof(f->joinError), "%s", error);
    }
}

// Lobby callbacks and call results. A callback shorter than the fields read is ignored.
static void Flat_LobbyCallback(Flat* f, const SteamCallback* msg) {
    if (!f->lobbyOps || (msg->param == NULL)) {
        return;
    }
    if (msg->id == CALLBACK_API_CALL_COMPLETED) {
        uint64_t call;

        if (msg->paramSize < 16) {
            return;
        }
        memcpy(&call, msg->param, sizeof(call));
        if ((call != 0) && (call == f->createCall)) {
            LobbyCreated created;
            bool failed = false;

            memset(&created, 0, sizeof(created));
            if (f->lobby.GetAPICallResult(f->pipe, call, &created, (int) sizeof(created), CALLBACK_LOBBY_CREATED,
                                          &failed) &&
                !failed) {
                Flat_GotLobbyCreated(f, created.result, created.lobby);
            } else {
                Flat_GotLobbyCreated(f, 0, 0);
            }
        } else if ((call != 0) && (call == f->joinCall)) {
            LobbyEnter enter;
            bool failed = false;

            memset(&enter, 0, sizeof(enter));
            if (f->lobby.GetAPICallResult(f->pipe, call, &enter, (int) sizeof(enter), CALLBACK_LOBBY_ENTER, &failed) &&
                !failed) {
                Flat_GotLobbyEnter(f, enter.lobby, enter.response);
            } else {
                Flat_GotLobbyEnter(f, 0, 0);
            }
        } else if ((call != 0) && (call == f->findCall)) {
            uint32_t count = 0;
            bool failed = false;

            if (f->lobby.GetAPICallResult(f->pipe, call, &count, (int) sizeof(count), CALLBACK_LOBBY_MATCH_LIST,
                                          &failed) &&
                !failed) {
                Flat_FindAnswer(f, count, true);
            } else {
                Flat_FindAnswer(f, 0, false);
            }
        } else if ((call != 0) && (call == f->listCall)) {
            uint32_t count = 0;
            bool failed = false;

            f->listSkipStandalone = true; // Steam may also post the LobbyMatchList_t twin of this call result
            if (f->lobby.GetAPICallResult(f->pipe, call, &count, (int) sizeof(count), CALLBACK_LOBBY_MATCH_LIST,
                                          &failed) &&
                !failed) {
                Flat_ListAnswer(f, count, true);
            } else {
                Flat_ListAnswer(f, 0, false);
            }
        }
    } else if ((msg->id == CALLBACK_LOBBY_CREATED) && (msg->paramSize >= 16)) {
        int32_t result;
        uint64_t id;

        memcpy(&result, msg->param, sizeof(result));
        memcpy(&id, msg->param + 8, sizeof(id));
        Flat_GotLobbyCreated(f, result, id);
    } else if ((msg->id == CALLBACK_LOBBY_ENTER) && (msg->paramSize >= 20)) {
        uint64_t id;
        uint32_t response;

        memcpy(&id, msg->param, sizeof(id));
        memcpy(&response, msg->param + 16, sizeof(response));
        Flat_GotLobbyEnter(f, id, response);
    } else if ((msg->id == CALLBACK_LOBBY_MATCH_LIST) && (msg->paramSize >= 4)) {
        uint32_t count;

        memcpy(&count, msg->param, sizeof(count));
        if (f->findStage == FIND_LIST) {
            Flat_FindAnswer(f, count, true);
        } else if (Flat_ListWaiting(f)) {
            if (f->listSkipStandalone) {
                f->listSkipStandalone = false; // the twin of the answer that already came as a call result
            } else {
                Flat_ListAnswer(f, count, true);
            }
        }
    } else if ((msg->id == CALLBACK_LOBBY_DATA_UPDATE) && (msg->paramSize >= 17)) {
        uint64_t lobby;
        uint64_t member;

        memcpy(&lobby, msg->param, sizeof(lobby));
        memcpy(&member, msg->param + 8, sizeof(member));
        Flat_ListDataUpdated(f, lobby, member, msg->param[16] != 0);
    } else if ((msg->id == CALLBACK_PERSONA_STATE_CHANGE) && (msg->paramSize >= 12)) {
        uint64_t id;

        memcpy(&id, msg->param, sizeof(id));
        Flat_ListPersonaChanged(f, id);
    } else if ((msg->id == CALLBACK_GAME_LOBBY_JOIN_REQUESTED) && (msg->paramSize >= 8)) {
        uint64_t id;

        memcpy(&id, msg->param, sizeof(id));
        Flat_GotJoinRequested(f, id);
    }
}

static bool Flat_Event(CoopSteamBackend* b, CoopSteamEvent* out) {
    Flat* f = (Flat*) b;
    SteamCallback msg;

    if (!f->dispatching) {
        f->SteamAPI_ManualDispatch_RunFrame(f->pipe);
        f->dispatching = true;
    }
    while (f->SteamAPI_ManualDispatch_GetNextCallback(f->pipe, &msg)) {
        bool wanted;

        Flat_LobbyCallback(f, &msg);
        wanted = Flat_ReadCallback(f, &msg, out);
        f->SteamAPI_ManualDispatch_FreeLastCallback(f->pipe);
        if (wanted) {
            return true;
        }
    }
    f->dispatching = false;
    return false;
}

// Runs a Steam callback frame on a backend that has no transport (the window's idle Steam connection) and handles
// every callback; transport events have nobody to go to here and are dropped.
static void Flat_Frame(Flat* f) {
    SteamCallback msg;
    CoopSteamEvent ignored;

    if (!f->dispatching) {
        f->SteamAPI_ManualDispatch_RunFrame(f->pipe);
        f->dispatching = true;
    }
    while (f->SteamAPI_ManualDispatch_GetNextCallback(f->pipe, &msg)) {
        Flat_LobbyCallback(f, &msg);
        Flat_ReadCallback(f, &msg, &ignored);
        f->SteamAPI_ManualDispatch_FreeLastCallback(f->pipe);
    }
    f->dispatching = false;
}

bool CoopSteamFlat_LobbyCreate(CoopSteamBackend* b, bool friendsOnly, char* error, size_t errorSize) {
    Flat* f = (Flat*) b;

    if (!f->lobbyOps) {
        snprintf(error, errorSize, "this Steam library has no lobby support");
        return false;
    }
    if (f->lobbyWanted || (f->lobbyId != 0)) {
        return true;
    }
    if (f->joining || (f->findStage == FIND_JOINING)) {
        snprintf(error, errorSize, "Steam is already joining a lobby");
        return false;
    }
    if (f->lobbyFailed) {
        snprintf(error, errorSize, "Steam could not create a lobby");
        return false;
    }
    f->lobbyFriendsOnly = friendsOnly;
    f->lobbyWanted = true;
    f->createCall = f->lobby.CreateLobby(f->lobby.matchmaking,
                                         friendsOnly ? LOBBY_TYPE_FRIENDS_ONLY : LOBBY_TYPE_PUBLIC,
                                         LOBBY_MAX_MEMBERS);
    if (f->createCall == 0) {
        f->lobbyWanted = false;
        f->lobbyFailed = true;
        snprintf(error, errorSize, "Steam could not create a lobby");
        return false;
    }
    return true;
}

bool CoopSteamFlat_LobbyReady(CoopSteamBackend* b, char* error, size_t errorSize) {
    Flat* f = (Flat*) b;

    if (!f->lobbyOps) {
        snprintf(error, errorSize, "this Steam library has no lobby support");
        return false;
    }
    Flat_Frame(f);
    if (f->lobbyId != 0) {
        return true;
    }
    if (f->lobbyFailed) {
        snprintf(error, errorSize, "Steam could not create a lobby");
        return false;
    }
    if (!f->lobbyWanted) {
        snprintf(error, errorSize, "no Steam lobby was started");
        return false;
    }
    snprintf(error, errorSize, "Steam has not answered about the lobby yet");
    return false;
}

uint64_t CoopSteamFlat_LobbyId(const CoopSteamBackend* b) {
    return ((const Flat*) b)->lobbyId;
}

bool CoopSteamFlat_LobbyInvite(CoopSteamBackend* b, char* error, size_t errorSize) {
    Flat* f = (Flat*) b;
    int tries;

    // Steam answers CreateLobby on a later frame: wait up to half a second for it, so a click on Invite friends right
    // after Host on Steam works.
    for (tries = 0; tries < 25; tries++) {
        if (CoopSteamFlat_LobbyReady(b, error, errorSize)) {
            f->lobby.ActivateGameOverlayInviteDialog(f->lobby.friends, f->lobbyId);
            return true;
        }
        if ((f->lobbyId != 0) || f->lobbyFailed || !f->lobbyWanted) {
            break;
        }
        SDL_Delay(20);
    }
    return false;
}

bool CoopSteamFlat_LobbyJoin(CoopSteamBackend* b, uint64_t lobby, char* error, size_t errorSize) {
    return Flat_StartJoin((Flat*) b, lobby, error, errorSize);
}

// A host name typed for FindByName: spaces and tabs around it removed; false when nothing is left, it is too long for
// a Steam name, or it holds a control character. Any other byte can be in a Steam name.
static bool Find_CleanName(const char* text, char out[FIND_NAME_SIZE]) {
    size_t length;
    size_t i;

    if (text == NULL) {
        return false;
    }
    while ((*text == ' ') || (*text == '	')) {
        text++;
    }
    length = strlen(text);
    while ((length > 0) && ((text[length - 1] == ' ') || (text[length - 1] == '	'))) {
        length--;
    }
    if ((length == 0) || (length >= FIND_NAME_SIZE)) {
        return false;
    }
    for (i = 0; i < length; i++) {
        if (((unsigned char) text[i] < 0x20) || ((unsigned char) text[i] == 0x7F)) {
            return false;
        }
    }
    memcpy(out, text, length);
    out[length] = '\0';
    return true;
}

// Starts a Steam lobby list request for the search's host name: the public Starship Co-op lobbies, first 50, worldwide.
// False when Steam refuses the request.
static bool Flat_FindRequest(Flat* f) {
    f->lobby.AddRequestLobbyListStringFilter(f->lobby.matchmaking, LOBBY_FILTER_KEY, LOBBY_FILTER_VALUE,
                                             LOBBY_COMPARISON_EQUAL);
    f->lobby.AddRequestLobbyListDistanceFilter(f->lobby.matchmaking, LOBBY_DISTANCE_WORLDWIDE);
    f->lobby.AddRequestLobbyListResultCountFilter(f->lobby.matchmaking, LOBBY_SEARCH_MAX);
    f->findCall = f->lobby.RequestLobbyList(f->lobby.matchmaking);
    return f->findCall != 0;
}

int CoopSteamFlat_FindByName(CoopSteamBackend* b, const char* hostName, CoopSteamId* host, char* name, size_t nameSize,
                             char* error, size_t errorSize) {
    Flat* f = (Flat*) b;
    char clean[FIND_NAME_SIZE];
    char pumpError[192] = "";
    CoopSteamId owner = 0;
    CoopSteamLobbyEvent ev;

    if ((name != NULL) && (nameSize > 0)) {
        name[0] = '\0';
    }
    if (host == NULL) {
        snprintf(error, errorSize, "no host to fill in");
        return 2;
    }
    if (!f->lobbyOps) {
        snprintf(error, errorSize, "this Steam library has no lobby support");
        return 2;
    }
    if (!f->searchOps) {
        snprintf(error, errorSize, "this Steam library cannot search lobbies");
        return 2;
    }
    if (!Find_CleanName(hostName, clean)) {
        snprintf(error, errorSize, "the host's Steam name is not valid");
        return 2;
    }
    if ((f->findStage != FIND_NONE) && (strcmp(clean, f->findName) != 0)) {
        // Another name than the search on its way: start again with the new name (a join already on its way stays).
        if (f->findStage == FIND_JOINING) {
            snprintf(error, errorSize, "Steam is already joining another lobby");
            return 2;
        }
        f->findStage = FIND_NONE;
        f->findCall = 0;
        f->findLobby = 0;
    }
    if (f->findStage == FIND_NONE) {
        if (f->joining) {
            snprintf(error, errorSize, "Steam is already joining another lobby");
            return 2;
        }
        if (f->lobbyWanted || (f->lobbyId != 0)) {
            snprintf(error, errorSize, "this game is hosting a lobby");
            return 2;
        }
        snprintf(f->findName, sizeof(f->findName), "%s", clean);
        f->findMatched[0] = '\0';
        f->findLobby = 0;
        // One lobby search runs at a time: a list request on its way, or a list not yet used, is dropped and the
        // list asks again later.
        Flat_ListReset(f);
        f->findStage = FIND_LIST;
        f->findStartedMs = SDL_GetTicks();
        if (!Flat_FindRequest(f)) {
            f->findStage = FIND_NONE;
            snprintf(error, errorSize, "Steam refused the lobby search");
            return 2;
        }
    }
    Flat_Frame(f);
    if ((f->findStage == FIND_LIST) && (f->findCall == 0) &&
        ((int32_t) (SDL_GetTicks() - f->findRetryMs) >= 0)) {
        if (!Flat_FindRequest(f)) {
            f->findStage = FIND_NONE;
            snprintf(error, errorSize, "Steam refused the lobby search");
            return 2;
        }
    }
    if (f->findStage == FIND_PICKED) {
        uint64_t lobby = f->findLobby;

        f->findStage = FIND_NONE;
        if (!Flat_StartJoin(f, lobby, error, errorSize)) {
            return 2;
        }
        f->findStage = FIND_JOINING;
    }
    if (f->findStage == FIND_NOMATCH) {
        f->findStage = FIND_NONE;
        snprintf(error, errorSize,
                 "no Steam game was found under the host name %s. Check the name, and that the host clicked Host on "
                 "Steam",
                 f->findName);
        return 2;
    }
    if (f->findStage == FIND_FAILED) {
        f->findStage = FIND_NONE;
        snprintf(error, errorSize, "Steam could not search for lobbies");
        return 2;
    }
    if (f->findStage == FIND_LIST) {
        if ((uint32_t) (SDL_GetTicks() - f->findStartedMs) > LOBBY_SEARCH_TIMEOUT_MS) {
            f->findStage = FIND_NONE;
            f->findCall = 0;
            snprintf(error, errorSize, "Steam did not answer the lobby search");
            return 2;
        }
        return 0;
    }
    ev = CoopSteamFlat_LobbyPump(b, &owner, pumpError, sizeof(pumpError));
    if (ev == COOP_STEAM_LOBBY_JOIN) {
        f->findStage = FIND_NONE;
        *host = owner;
        if ((name != NULL) && (nameSize > 0)) {
            snprintf(name, nameSize, "%s", f->findMatched);
        }
        return 1;
    }
    if (ev == COOP_STEAM_LOBBY_ERROR) {
        f->findStage = FIND_NONE;
        snprintf(error, errorSize, "%s",
                 (pumpError[0] != '\0') ? pumpError : "Steam did not let the game join the lobby");
        return 2;
    }
    return 0;
}

int CoopSteamFlat_ListLobbies(CoopSteamBackend* b, CoopSteamLobbyInfo* out, int max, int* count, char* error,
                              size_t errorSize) {
    Flat* f = (Flat*) b;
    int n;

    if (count != NULL) {
        *count = 0;
    }
    if ((error != NULL) && (errorSize > 0)) {
        error[0] = '\0';
    }
    if ((out == NULL) || (max <= 0)) {
        snprintf(error, errorSize, "no room for the lobby list");
        return 2;
    }
    if (!f->lobbyOps) {
        snprintf(error, errorSize, "this Steam library has no lobby support");
        return 2;
    }
    if (!f->searchOps) {
        snprintf(error, errorSize, "this Steam library cannot search lobbies");
        return 2;
    }
    if (f->listStage == LIST_NONE) {
        if (f->findStage == FIND_LIST) {
            return 0; // a name search is asking Steam now: the list starts when that search ends
        }
        Flat_ListReset(f); // a watched list or a query on its way is dropped: a new list is asked for
        f->listStage = LIST_WAIT_COOP;
        f->listStartedMs = SDL_GetTicks();
        if (!Flat_ListRequest(f, LOBBY_FILTER_VALUE)) {
            f->listStage = LIST_NONE;
            snprintf(error, errorSize, "Steam refused the lobby search");
            return 2;
        }
    }
    Flat_Frame(f);
    if (Flat_ListWaiting(f)) {
        if ((uint32_t) (SDL_GetTicks() - f->listStartedMs) > LOBBY_SEARCH_TIMEOUT_MS) {
            f->listStage = LIST_NONE;
            f->listCall = 0;
            snprintf(error, errorSize, "Steam did not answer the lobby search");
            return 2;
        }
        return 0;
    }
    if (f->listStage == LIST_DONE) {
        n = f->listCount;
        if (n > max) {
            n = max;
        }
        if (n > 0) {
            memcpy(out, f->listLobbies, (size_t) n * sizeof(*out));
        }
        if (count != NULL) {
            *count = n;
        }
        f->listStage = LIST_NONE;
        // Keep the list: ListWatch keeps it up to date until a new list is asked for, a session opens or closes, or a
        // join by name starts.
        f->listWatch = true;
        f->listWatchChanged = false;
        f->listWatchAskMs = SDL_GetTicks() + LOBBY_WATCH_ASK_MS;
        return 1;
    }
    if (f->listStage == LIST_FAILED) {
        f->listStage = LIST_NONE;
        snprintf(error, errorSize, "Steam could not search for lobbies");
        return 2;
    }
    return 0;
}

int CoopSteamFlat_ListWatch(CoopSteamBackend* b, CoopSteamLobbyInfo* out, int max, int* count, char* error,
                            size_t errorSize) {
    Flat* f = (Flat*) b;
    int i;
    int n;

    if (count != NULL) {
        *count = 0;
    }
    if ((error != NULL) && (errorSize > 0)) {
        error[0] = '\0';
    }
    if ((out == NULL) || (max <= 0)) {
        snprintf(error, errorSize, "no room for the lobby list");
        return 2;
    }
    if (!f->lobbyOps) {
        snprintf(error, errorSize, "this Steam library has no lobby support");
        return 2;
    }
    if (!f->listWatch) {
        return 0;
    }
    Flat_Frame(f); // LobbyDataUpdate_t and PersonaStateChange_t callbacks
    if (f->watchOps && ((int32_t) (SDL_GetTicks() - f->listWatchAskMs) >= 0)) {
        f->listWatchAskMs = SDL_GetTicks() + LOBBY_WATCH_ASK_MS;
        for (i = 0; i < f->listCount; i++) {
            // A lobby that is gone answers LobbyDataUpdate_t with m_bSuccess false (Flat_ListDataUpdated).
            (void) f->lobby.RequestLobbyData(f->lobby.matchmaking, f->listLobbies[i].lobbyId);
        }
    }
    if (!f->listWatchChanged) {
        return 0;
    }
    f->listWatchChanged = false;
    n = f->listCount;
    if (n > max) {
        n = max;
    }
    if (n > 0) {
        memcpy(out, f->listLobbies, (size_t) n * sizeof(*out));
    }
    if (count != NULL) {
        *count = n;
    }
    return 1;
}

bool CoopSteamFlat_Name(const CoopSteamBackend* b, uint64_t id, char* name, size_t size) {
    const Flat* f = (const Flat*) b;
    const char* found;

    if (size == 0) {
        return false;
    }
    name[0] = '\0';
    if (!f->lobbyOps || (id == 0)) {
        return false;
    }
    found = (id == f->self) ? f->lobby.GetPersonaName(f->lobby.friends)
                            : f->lobby.GetFriendPersonaName(f->lobby.friends, id);
    // Steam answers "[unknown]" for a user whose name it has not got yet.
    if ((found == NULL) || (found[0] == '\0') || (strcmp(found, "[unknown]") == 0)) {
        return false;
    }
    Flat_CopyName(found, name, size);
    return true;
}

bool CoopSteamFlat_LobbySetData(CoopSteamBackend* b, const char* key, const char* value) {
    Flat* f = (Flat*) b;

    if (!f->lobbyOps || (f->lobbyId == 0) || (key == NULL) || (value == NULL)) {
        return false;
    }
    return f->lobby.SetLobbyData(f->lobby.matchmaking, f->lobbyId, key, value);
}

bool CoopSteamFlat_SetPresence(CoopSteamBackend* b, const char* key, const char* value) {
    Flat* f = (Flat*) b;

    if (!f->lobbyOps || (key == NULL) || (value == NULL)) {
        return false;
    }
    return f->lobby.SetRichPresence(f->lobby.friends, key, value);
}

void CoopSteamFlat_ClearPresence(CoopSteamBackend* b) {
    Flat* f = (Flat*) b;

    if (f->lobbyOps) {
        f->lobby.ClearRichPresence(f->lobby.friends);
    }
}

int CoopSteamFlat_FriendCount(const CoopSteamBackend* b) {
    const Flat* f = (const Flat*) b;

    if (!f->lobbyOps) {
        return 0;
    }
    return f->lobby.GetFriendCount(f->lobby.friends, 0x04); // k_EFriendFlagImmediate
}

bool CoopSteamFlat_Friend(const CoopSteamBackend* b, int index, CoopSteamFriendInfo* out) {
    const Flat* f = (const Flat*) b;
    CoopSteamId id;
    const char* name;
    const char* lobby;
    const char* openNetServer;
    const char* openNetRoom;
    const char* openNetPort;

    if (!f->lobbyOps || (out == NULL) || (index < 0) || (index >= CoopSteamFlat_FriendCount(b))) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    id = f->lobby.GetFriendByIndex(f->lobby.friends, index, 0x04);
    if (id == 0) {
        return false;
    }
    out->id = id;
    name = f->lobby.GetFriendPersonaName(f->lobby.friends, id);
    if ((name != NULL) && (name[0] != 0)) {
        snprintf(out->name, sizeof(out->name), "%s", name);
    } else {
        snprintf(out->name, sizeof(out->name), "%llu", (unsigned long long) id);
    }
    out->online = f->lobby.GetFriendPersonaState(f->lobby.friends, id) > 0;
    lobby = f->lobby.GetFriendRichPresence(f->lobby.friends, id, "lobby");
    if ((lobby != NULL) && (lobby[0] != 0)) {
        snprintf(out->lobbyId, sizeof(out->lobbyId), "%s", lobby);
    }
    openNetServer = f->lobby.GetFriendRichPresence(f->lobby.friends, id, "opennet_server");
    openNetPort = f->lobby.GetFriendRichPresence(f->lobby.friends, id, "opennet_port");
    openNetRoom = f->lobby.GetFriendRichPresence(f->lobby.friends, id, "opennet_room");
    if ((openNetServer != NULL) && (openNetServer[0] != 0) && (openNetRoom != NULL) && (openNetRoom[0] != 0)) {
        out->hostingOpenNet = true;
        snprintf(out->openNetServer, sizeof(out->openNetServer), "%s", openNetServer);
        snprintf(out->openNetRoom, sizeof(out->openNetRoom), "%s", openNetRoom);
        out->openNetPort = (uint16_t) ((openNetPort != NULL) ? atoi(openNetPort) : 0);
    }
    out->hosting = out->hostingOpenNet || (out->lobbyId[0] != 0);
    return true;
}

bool CoopSteamFlat_InviteFriend(CoopSteamBackend* b, uint64_t friendId, char* error, size_t errorSize) {
    Flat* f = (Flat*) b;

    if (!f->lobbyOps) {
        snprintf(error, errorSize, "this Steam library has no friends or lobby support");
        return false;
    }
    if (friendId == 0) {
        snprintf(error, errorSize, "the friend's Steam ID is not valid");
        return false;
    }
    if (f->lobbyId == 0) {
        snprintf(error, errorSize, "the Steam lobby is not ready yet");
        return false;
    }
    if (!f->lobby.InviteUserToLobby(f->lobby.matchmaking, f->lobbyId, friendId)) {
        snprintf(error, errorSize, "Steam refused the invite");
        return false;
    }
    return true;
}

void CoopSteamFlat_LobbyClose(CoopSteamBackend* b) {
    Flat* f = (Flat*) b;

    if (f->lobbyOps && (f->lobbyId != 0)) {
        f->lobby.LeaveLobby(f->lobby.matchmaking, f->lobbyId);
    }
    f->lobbyWanted = false;
    f->lobbyFailed = false;
    f->lobbyId = 0;
    f->createCall = 0;
    Flat_ListReset(f);
}

bool CoopSteamFlat_Handoff(CoopSteamBackend* b, char* server, size_t serverSize, uint16_t* port, char* room,
                           size_t roomSize) {
    Flat* f = (Flat*) b;

    if ((f->joinServer[0] == 0) || (f->joinRoom[0] == 0)) {
        return false;
    }
    if (server != NULL && serverSize > 0) {
        snprintf(server, serverSize, "%s", f->joinServer);
    }
    if (room != NULL && roomSize > 0) {
        snprintf(room, roomSize, "%s", f->joinRoom);
    }
    if (port != NULL) {
        *port = f->joinPort;
    }
    f->joinServer[0] = 0;
    f->joinRoom[0] = 0;
    f->joinPort = 0;
    return true;
}

CoopSteamLobbyEvent CoopSteamFlat_LobbyPump(CoopSteamBackend* b, CoopSteamId* host, char* error, size_t errorSize) {
    Flat* f = (Flat*) b;

    if (!f->lobbyOps) {
        return COOP_STEAM_LOBBY_NONE;
    }
    Flat_Frame(f);
    if (f->joinHost != 0) {
        *host = f->joinHost;
        f->joinHost = 0;
        return COOP_STEAM_LOBBY_JOIN;
    }
    if (f->joinError[0] != '\0') {
        snprintf(error, errorSize, "%s", f->joinError);
        f->joinError[0] = '\0';
        return COOP_STEAM_LOBBY_ERROR;
    }
    return COOP_STEAM_LOBBY_NONE;
}

static void Flat_Accept(CoopSteamBackend* b, CoopSteamId peer) {
    Flat* f = (Flat*) b;
    Identity identity;

    Flat_Identity(f, &identity, peer);
    f->SteamAPI_ISteamNetworkingMessages_AcceptSessionWithUser(f->messages, &identity);
}

static void Flat_CloseSession(CoopSteamBackend* b, CoopSteamId peer) {
    Flat* f = (Flat*) b;
    Identity identity;

    Flat_Identity(f, &identity, peer);
    f->SteamAPI_ISteamNetworkingMessages_CloseSessionWithUser(f->messages, &identity);
}

// Steam's flat API is process-wide. Two backends can overlap: a client coming back over Steam opens its new transport
// before the old session is closed (menu.c, Menu_Rejoin). The first open starts Steam and only the last close shuts it
// down.
static int sStarted;

static void Flat_Destroy(CoopSteamBackend* b) {
    Flat* f = (Flat*) b;

    if (f->lobbyOps && (f->lobbyId != 0)) {
        f->lobby.LeaveLobby(f->lobby.matchmaking, f->lobbyId);
        f->lobbyId = 0;
    }
    if (f->started) {
        sStarted--;
        if (sStarted == 0) {
            if (f->lobbyOps) {
                f->lobby.ClearRichPresence(f->lobby.friends);
            }
            f->SteamAPI_Shutdown();
        }
    }
    if (f->library != NULL) {
        SDL_UnloadObject(f->library);
    }
    free(f);
}

static const CoopSteamBackendOps sFlatOps = {
    Flat_Self,    Flat_NowMs, Flat_Nonce,  Flat_Send,         Flat_Receive,
    Flat_Release, Flat_Event, Flat_Accept, Flat_CloseSession, Flat_Destroy,
};

// Steam takes the app id from this file in the working directory when it did not start the game itself. appId 0
// leaves the choice to Steam and writes nothing.
static void Flat_WriteAppId(uint32_t appId) {
    char text[16];
    char have[16] = { 0 };
    FILE* file;
    size_t length;

    if (appId == 0) {
        return;
    }
    snprintf(text, sizeof(text), "%u", (unsigned) appId);
    file = fopen(APP_ID_FILE, "r");
    if (file != NULL) {
        if (fgets(have, sizeof(have), file) != NULL) {
            length = strlen(have);
            while ((length > 0) && ((have[length - 1] == '\n') || (have[length - 1] == '\r') || (have[length - 1] == ' '))) {
                have[--length] = '\0';
            }
        }
        fclose(file);
        if (strcmp(have, text) == 0) {
            return;
        }
    }
    file = fopen(APP_ID_FILE, "w");
    if (file != NULL) {
        fputs(text, file);
        fclose(file);
    }
}

static void* Flat_LoadLibrary(const char* library) {
    char* base;
    void* loaded = NULL;

    if (library != NULL) {
        return SDL_LoadObject(library);
    }
    base = SDL_GetBasePath();
    if (base != NULL) {
        char path[1024];

        snprintf(path, sizeof(path), "%s%s", base, LIBRARY_NAME);
        SDL_free(base);
        loaded = SDL_LoadObject(path);
    }
    return loaded != NULL ? loaded : SDL_LoadObject(LIBRARY_NAME);
}

// The name of the first export the library does not have, or NULL.
static const char* Flat_Bind(Flat* f) {
#define X(ret, name, args)                                    \
    *(void**) &f->name = SDL_LoadFunction(f->library, #name); \
    if (f->name == NULL) {                                    \
        return #name;                                         \
    }
    STEAM_EXPORTS(X)
#undef X
    return NULL;
}

// The lobby exports are optional: an older library still runs the transport, without friends invites.
static bool Flat_BindLobby(Flat* f) {
    static const char* const matchmakingNames[] = { "SteamAPI_SteamMatchmaking_v009", "SteamAPI_SteamMatchmaking_v008",
                                                    NULL };
    static const char* const friendsNames[] = { "SteamAPI_SteamFriends_v018", "SteamAPI_SteamFriends_v017", NULL };
    LobbyApi* l = &f->lobby;
    size_t i;

    for (i = 0; matchmakingNames[i] != NULL; i++) {
        *(void**) &l->matchmakingIFace = SDL_LoadFunction(f->library, matchmakingNames[i]);
        if (l->matchmakingIFace != NULL) {
            break;
        }
    }
    for (i = 0; friendsNames[i] != NULL; i++) {
        *(void**) &l->friendsIFace = SDL_LoadFunction(f->library, friendsNames[i]);
        if (l->friendsIFace != NULL) {
            break;
        }
    }
    *(void**) &l->CreateLobby = SDL_LoadFunction(f->library, "SteamAPI_ISteamMatchmaking_CreateLobby");
    *(void**) &l->JoinLobby = SDL_LoadFunction(f->library, "SteamAPI_ISteamMatchmaking_JoinLobby");
    *(void**) &l->LeaveLobby = SDL_LoadFunction(f->library, "SteamAPI_ISteamMatchmaking_LeaveLobby");
    *(void**) &l->SetLobbyJoinable = SDL_LoadFunction(f->library, "SteamAPI_ISteamMatchmaking_SetLobbyJoinable");
    *(void**) &l->GetLobbyOwner = SDL_LoadFunction(f->library, "SteamAPI_ISteamMatchmaking_GetLobbyOwner");
    *(void**) &l->SetLobbyData = SDL_LoadFunction(f->library, "SteamAPI_ISteamMatchmaking_SetLobbyData");
    *(void**) &l->ActivateGameOverlayInviteDialog =
        SDL_LoadFunction(f->library, "SteamAPI_ISteamFriends_ActivateGameOverlayInviteDialog");
    *(void**) &l->GetAPICallResult = SDL_LoadFunction(f->library, "SteamAPI_ManualDispatch_GetAPICallResult");
    *(void**) &l->GetPersonaName = SDL_LoadFunction(f->library, "SteamAPI_ISteamFriends_GetPersonaName");
    *(void**) &l->GetFriendPersonaName = SDL_LoadFunction(f->library, "SteamAPI_ISteamFriends_GetFriendPersonaName");
    *(void**) &l->SetRichPresence = SDL_LoadFunction(f->library, "SteamAPI_ISteamFriends_SetRichPresence");
    *(void**) &l->ClearRichPresence = SDL_LoadFunction(f->library, "SteamAPI_ISteamFriends_ClearRichPresence");
    *(void**) &l->GetFriendCount = SDL_LoadFunction(f->library, "SteamAPI_ISteamFriends_GetFriendCount");
    *(void**) &l->GetFriendByIndex = SDL_LoadFunction(f->library, "SteamAPI_ISteamFriends_GetFriendByIndex");
    *(void**) &l->GetFriendPersonaState = SDL_LoadFunction(f->library, "SteamAPI_ISteamFriends_GetFriendPersonaState");
    *(void**) &l->GetFriendRichPresence = SDL_LoadFunction(f->library, "SteamAPI_ISteamFriends_GetFriendRichPresence");
    *(void**) &l->GetLobbyData = SDL_LoadFunction(f->library, "SteamAPI_ISteamMatchmaking_GetLobbyData");
    *(void**) &l->InviteUserToLobby = SDL_LoadFunction(f->library, "SteamAPI_ISteamMatchmaking_InviteUserToLobby");
    *(void**) &l->RequestLobbyList = SDL_LoadFunction(f->library, "SteamAPI_ISteamMatchmaking_RequestLobbyList");
    *(void**) &l->AddRequestLobbyListStringFilter =
        SDL_LoadFunction(f->library, "SteamAPI_ISteamMatchmaking_AddRequestLobbyListStringFilter");
    *(void**) &l->AddRequestLobbyListDistanceFilter =
        SDL_LoadFunction(f->library, "SteamAPI_ISteamMatchmaking_AddRequestLobbyListDistanceFilter");
    *(void**) &l->AddRequestLobbyListResultCountFilter =
        SDL_LoadFunction(f->library, "SteamAPI_ISteamMatchmaking_AddRequestLobbyListResultCountFilter");
    *(void**) &l->GetLobbyByIndex = SDL_LoadFunction(f->library, "SteamAPI_ISteamMatchmaking_GetLobbyByIndex");
    *(void**) &l->RequestLobbyData = SDL_LoadFunction(f->library, "SteamAPI_ISteamMatchmaking_RequestLobbyData");
    *(void**) &l->RequestUserInformation =
        SDL_LoadFunction(f->library, "SteamAPI_ISteamFriends_RequestUserInformation");
    if ((l->matchmakingIFace == NULL) || (l->friendsIFace == NULL) || (l->CreateLobby == NULL) ||
        (l->JoinLobby == NULL) || (l->LeaveLobby == NULL) || (l->SetLobbyJoinable == NULL) ||
        (l->GetLobbyOwner == NULL) || (l->SetLobbyData == NULL) || (l->ActivateGameOverlayInviteDialog == NULL) ||
        (l->GetAPICallResult == NULL) || (l->GetPersonaName == NULL) || (l->GetFriendPersonaName == NULL) ||
        (l->SetRichPresence == NULL) || (l->ClearRichPresence == NULL) || (l->GetFriendCount == NULL) ||
        (l->GetFriendByIndex == NULL) || (l->GetFriendPersonaState == NULL) || (l->GetFriendRichPresence == NULL) ||
        (l->GetLobbyData == NULL) || (l->InviteUserToLobby == NULL)) {
        return false;
    }
    // The lobby search by name (FindByName) is optional: a library without it still hosts, invites friends and joins
    // lobbies by ID and by friend requests.
    f->searchOps = (l->RequestLobbyList != NULL) && (l->AddRequestLobbyListStringFilter != NULL) &&
                   (l->AddRequestLobbyListDistanceFilter != NULL) && (l->AddRequestLobbyListResultCountFilter != NULL) &&
                   (l->GetLobbyByIndex != NULL);
    f->watchOps = (l->RequestLobbyData != NULL);
    return true;
}

static const char* Flat_InitText(int code) {
    switch (code) {
        case INIT_NO_STEAM_CLIENT:
            return "Steam is not running";
        case INIT_VERSION_MISMATCH:
            return "the Steam client and this library do not fit";
        default:
            return "Steam did not start";
    }
}

CoopSteamBackend* CoopSteamFlat_Open(const char* library, uint32_t appId, char* error, size_t errorSize,
                                     CoopSteamOpenResult* outResult) {
    char steamError[1024] = { 0 };
    const char* missing;
    Flat* f;
    void* user;
    void* utils;
    int code;

    if (outResult != NULL) {
        *outResult = COOP_STEAM_OPEN_FAILED;
    }
    if (sizeof(void*) != 8) {
        snprintf(error, errorSize, "the Steam transport needs a 64-bit build");
        return NULL;
    }
    f = calloc(1, sizeof(Flat));
    if (f == NULL) {
        snprintf(error, errorSize, "out of memory");
        return NULL;
    }
    f->base.ops = &sFlatOps;
    f->library = Flat_LoadLibrary(library);
    if (f->library == NULL) {
        if (outResult != NULL) {
            *outResult = COOP_STEAM_OPEN_NO_LIBRARY;
        }
        snprintf(error, errorSize, "cannot load the Steam library %s: %s", library ? library : LIBRARY_NAME,
                 SDL_GetError());
        Flat_Destroy(&f->base);
        return NULL;
    }
    missing = Flat_Bind(f);
    if (missing != NULL) {
        snprintf(error, errorSize, "the Steam library is too old: it has no %s", missing);
        Flat_Destroy(&f->base);
        return NULL;
    }

    f->lobbyOps = Flat_BindLobby(f);
    Flat_WriteAppId(appId);
    if (sStarted == 0) {
        code = f->SteamAPI_InitFlat(steamError);
        if (code != INIT_OK) {
            if (outResult != NULL && code == INIT_NO_STEAM_CLIENT) {
                *outResult = COOP_STEAM_OPEN_NOT_RUNNING;
            }
            snprintf(error, errorSize, "%s (code %d): %s", Flat_InitText(code), code, steamError);
            Flat_Destroy(&f->base);
            return NULL;
        }
    }
    sStarted++;
    f->started = true;
    f->SteamAPI_ManualDispatch_Init();
    f->pipe = f->SteamAPI_GetHSteamPipe();
    user = f->SteamAPI_SteamUser_v023();
    f->messages = f->SteamAPI_SteamNetworkingMessages_SteamAPI_v002();
    utils = f->SteamAPI_SteamNetworkingUtils_SteamAPI_v004();
    if (user == NULL || f->messages == NULL || utils == NULL) {
        snprintf(error, errorSize, "the Steam library gave no interface");
        Flat_Destroy(&f->base);
        return NULL;
    }
    if (f->lobbyOps) {
        f->lobby.matchmaking = f->lobby.matchmakingIFace();
        f->lobby.friends = f->lobby.friendsIFace();
        f->lobbyOps = (f->lobby.matchmaking != NULL) && (f->lobby.friends != NULL);
    }
    if (!f->SteamAPI_ISteamUser_BLoggedOn(user)) {
        if (outResult != NULL) {
            *outResult = COOP_STEAM_OPEN_NOT_RUNNING;
        }
        snprintf(error, errorSize, "Steam is not logged in");
        Flat_Destroy(&f->base);
        return NULL;
    }
    f->self = f->SteamAPI_ISteamUser_GetSteamID(user);
    // Finding a route takes seconds. Start now, not at the first message.
    f->SteamAPI_ISteamNetworkingUtils_InitRelayNetworkAccess(utils);
    if (outResult != NULL) {
        *outResult = COOP_STEAM_OPEN_OK;
    }
    return &f->base;
}

#endif
