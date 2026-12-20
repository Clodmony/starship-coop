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
#define CALLBACK_GAME_LOBBY_JOIN_REQUESTED (300 + 33) // GameLobbyJoinRequested_t: friends list "Join game" or an invite
#define CALLBACK_LOBBY_ENTER (500 + 4)                // LobbyEnter_t: joined a lobby, or why not
#define CALLBACK_LOBBY_CREATED (500 + 13)             // LobbyCreated_t: result of CreateLobby
#define CALLBACK_API_CALL_COMPLETED (700 + 3)         // SteamAPICallCompleted_t: a SteamAPICall_t finished
#define RESULT_STEAM_OK 1                             // EResult k_EResultOK
#define CHAT_ROOM_ENTER_SUCCESS 1                     // EChatRoomEnterResponse k_EChatRoomEnterResponseSuccess
#define LOBBY_TYPE_FRIENDS_ONLY 1                     // ELobbyType k_ELobbyTypeFriendsOnly
#define LOBBY_MAX_MEMBERS 4                           // COOP_SESSION_PLAYERS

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
    bool lobbyWanted;    // a friends-only lobby was asked for (host)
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

static void Flat_GotLobbyCreated(Flat* f, int32_t result, uint64_t id) {
    if (!f->lobbyWanted || (f->lobbyId != 0) || f->lobbyFailed) {
        return;
    }
    f->createCall = 0;
    if ((result == RESULT_STEAM_OK) && (id != 0) && f->lobby.SetLobbyJoinable(f->lobby.matchmaking, id, true)) {
        f->lobbyId = id;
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
    f->joining = true;
    f->joinLobby = id;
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

static void Flat_GotJoinRequested(Flat* f, uint64_t id) {
    char error[192] = { 0 };

    if (id == 0) {
        return;
    }
    if (f->lobbyWanted || (f->lobbyId != 0) || f->joining) {
        // Hosting a lobby, or already on the way into one: a player can only sit in one regular lobby.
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

bool CoopSteamFlat_LobbyCreate(CoopSteamBackend* b, char* error, size_t errorSize) {
    Flat* f = (Flat*) b;

    if (!f->lobbyOps) {
        snprintf(error, errorSize, "this Steam library has no lobby support");
        return false;
    }
    if (f->lobbyWanted || (f->lobbyId != 0)) {
        return true;
    }
    if (f->lobbyFailed) {
        snprintf(error, errorSize, "Steam could not create a lobby");
        return false;
    }
    f->lobbyWanted = true;
    f->createCall = f->lobby.CreateLobby(f->lobby.matchmaking, LOBBY_TYPE_FRIENDS_ONLY, LOBBY_MAX_MEMBERS);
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
    if (!f->lobby.InviteUserToLobby(f->lobby.friends, f->lobbyId, friendId)) {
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
    *(void**) &l->InviteUserToLobby = SDL_LoadFunction(f->library, "SteamAPI_ISteamFriends_InviteUserToLobby");
    return (l->matchmakingIFace != NULL) && (l->friendsIFace != NULL) && (l->CreateLobby != NULL) &&
           (l->JoinLobby != NULL) && (l->LeaveLobby != NULL) && (l->SetLobbyJoinable != NULL) &&
           (l->GetLobbyOwner != NULL) && (l->SetLobbyData != NULL) && (l->ActivateGameOverlayInviteDialog != NULL) &&
           (l->GetAPICallResult != NULL) && (l->GetPersonaName != NULL) && (l->GetFriendPersonaName != NULL) &&
           (l->SetRichPresence != NULL) && (l->ClearRichPresence != NULL) && (l->GetFriendCount != NULL) &&
           (l->GetFriendByIndex != NULL) && (l->GetFriendPersonaState != NULL) &&
           (l->GetFriendRichPresence != NULL) && (l->GetLobbyData != NULL) && (l->InviteUserToLobby != NULL);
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
