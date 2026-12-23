// Test program for the co-op menu (WP-25). tools/coop/menu_test.py drives it; see docs/coop/QA.md.
//
//   coop_menu_test sim
//       The menu layer of src/port/coop/ui/menu.c on the real session and the real transport core, in a virtual
//       network with a fake clock: no sockets, no window, no game. Prints one line, exits 0 on PASS.
//   coop_menu_test udp
//       One host and two clients in this process, over real UDP on loopback, through the same transport the game uses,
//       up to the level start. Prints one line, exits 0 on PASS.
//   coop_menu_test relay <server[:port]>
//       The same run through a relay server (tools/coop/relay_server.py) with a room code. Exits 0 on PASS.

#define SDL_MAIN_HANDLED
#include <SDL2/SDL.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/coop/net/net_core.h"
#include "port/coop/net/protocol.h"
#include "port/coop/net/transport.h"
#include "port/coop/session/identity.h"
#include "port/coop/session/session.h"
#include "port/coop/chat/chat.h"
#include "port/coop/game/balance.h"
#include "port/coop/game/modes.h"
#include "port/coop/game/names.h"
#include "port/coop/game/rules.h"
#include "port/coop/game/ship_color.h"
#include "port/coop/game/ship_model.h"
#include "port/coop/session/sim_cvars.h"
#include "port/coop/ui/lobby.h"
#include "port/coop/ui/menu.h"
#include "port/coop/ui/status.h"

#define ROM_US10 0x76924CA9u

#define NO_PLAYER COOP_CHARACTER_NO_PLAYER
#define UNPICKED COOP_CHARACTER_UNPICKED
#define FOX COOP_CHARACTER_FOX
#define FALCO COOP_CHARACTER_FALCO
#define SLIPPY COOP_CHARACTER_SLIPPY
#define PEPPY COOP_CHARACTER_PEPPY

static const char* sScenario = "?";

static void Fail(const char* what) {
    printf("FAIL %s: %s\n", sScenario, what);
    exit(1);
}

static void FailText(const char* what, const char* text) {
    printf("FAIL %s: %s, got \"%s\"\n", sScenario, what, text);
    exit(1);
}

#define EXPECT(cond, what) \
    do {                   \
        if (!(cond)) {     \
            Fail(what);    \
        }                  \
    } while (0)

static void Expect_Has(const char* text, const char* needle, const char* what) {
    if (strstr(text, needle) == NULL) {
        FailText(what, text);
    }
}

static void Expect_Lacks(const char* text, const char* needle, const char* what) {
    if (strstr(text, needle) != NULL) {
        FailText(what, text);
    }
}

// ---- Identities ----

static int32_t Default_Int(const char* name, int32_t defaultValue) {
    (void) name;
    return defaultValue;
}

static float Default_Float(const char* name, float defaultValue) {
    (void) name;
    return defaultValue;
}

static const char* sBuild = "test-build";
static const char* sPlatform = NULL; // this machine's
static int sIdentityReads;

static void Id_Test(CoopIdentity* id) {
    memset(id, 0, sizeof(*id));
    snprintf(id->build, sizeof(id->build), "%s", sBuild);
    CoopIdentity_Platform(id->platform, sizeof(id->platform));
    if (sPlatform != NULL) {
        snprintf(id->platform, sizeof(id->platform), "%s", sPlatform);
    }
    id->romCount = 1;
    id->roms[0] = ROM_US10;
    id->cvarTable = CoopSimCvars_TableHash();
    id->cvarCount = CoopSimCvars_Count();
    CoopSimCvars_Read(id->cvars, Default_Int, Default_Float);
    sIdentityReads++;
}

// ---- The game, as far as the menu sees it ----

// The host and three clients. A fifth menu is for a player the host has no room for.
#define MENUS 5
#define NOT_TICKING (-1)

#define TEST_LEVEL 3
#define TEST_PHASE 1
#define TEST_VALUE_FIRST 7001
#define TEST_VALUE_LAST (-7002)

static int sTicking = NOT_TICKING; // the menu in CoopMenu_Tick
static bool sLevelTooHigh;         // the game names a level the session will not start
static int sLevelReads;
static int sEnters[MENUS];
static CoopLevelStart sEntered[MENUS];
static int sSessionsEnded;

static void Level_FromGame(CoopLevelStart* out) {
    memset(out, 0, sizeof(*out));
    out->level = sLevelTooHigh ? COOP_LEVEL_START_LEVELS : TEST_LEVEL;
    out->phase = TEST_PHASE;
    out->values[0] = TEST_VALUE_FIRST;
    out->values[COOP_LEVEL_START_VALUES - 1] = TEST_VALUE_LAST;
    sLevelReads++;
}

// A game can only enter a level from where it calls CoopMenu_Tick.
static void Level_Enter(const CoopLevelStart* start) {
    EXPECT(sTicking != NOT_TICKING, "a game entered a level outside CoopMenu_Tick");
    sEntered[sTicking] = *start;
    sEnters[sTicking]++;
}

static void Session_Ended(void) {
    sSessionsEnded++;
}

static void Level_Reset(void) {
    sLevelTooHigh = false;
    sLevelReads = 0;
    sSessionsEnded = 0;
    memset(sEnters, 0, sizeof(sEnters));
    memset(sEntered, 0, sizeof(sEntered));
}

// ---- Virtual network: the real transport core, a fake clock, a fixed delay ----

#define SIM_HOST 1
#define SIM_FIRST_CLIENT 2
#define SIM_NODES 6
#define SIM_MAX_PACKETS 8192
#define SIM_STEP_MS 5
#define SIM_PORT 40000
#define SIM_ADDRESS "sim"

typedef struct {
    uint32_t due;
    CoopNetAddr from;
    CoopNetAddr to;
    uint16_t size;
    uint8_t data[COOP_NET_MAX_DATAGRAM];
} SimPacket;

static struct {
    SimPacket* packets;
    uint32_t count;
    uint32_t now;
    uint32_t latencyMs;          // each way
    uint32_t extraMs[SIM_NODES]; // each way, on top, for packets to or from this node
    CoopNetCore* cores[SIM_NODES];
    int nextClient;
    bool failHost; // the port is taken
    int hostCalls;
    int connectCalls;
    uint16_t lastPort;
    uint32_t lastTimeoutMs; // what the menu gave the last transport it opened
    uint8_t lastMaxPeers;   // host: the peer limit the menu gave the last host transport
    uint32_t picksSent;
    bool failPicks; // the transport's window is full
    bool dropPongs; // nobody gets a round trip
    bool cut;       // nothing arrives anywhere: every connection goes quiet
} sNet;

static void Sim_Tx(void* user, CoopNetAddr to, const uint8_t* data, uint16_t size) {
    SimPacket* p;

    // The message id is at byte 8 of a datagram, see PROTOCOL.md.
    if (sNet.dropPongs && size >= 10 && (data[8] | (data[9] << 8)) == COOP_MSG_PONG) {
        return;
    }
    if (sNet.cut) {
        return;
    }
    if (sNet.count == SIM_MAX_PACKETS) {
        Fail("the virtual network ran out of room");
    }
    p = &sNet.packets[sNet.count++];
    p->from = (CoopNetAddr) (uintptr_t) user;
    p->due = sNet.now + sNet.latencyMs + (p->from < SIM_NODES ? sNet.extraMs[p->from] : 0) +
             (to < SIM_NODES ? sNet.extraMs[to] : 0);
    p->to = to;
    p->size = size;
    memcpy(p->data, data, size);
}

typedef struct {
    CoopTransport base;
    CoopNetCore* core;
    int addr;
} SimTransport;

static bool SimT_Send(CoopTransport* t, int peer, uint16_t msgId, const void* data, uint16_t size, CoopNetLane lane) {
    if (msgId == COOP_MSG_SESSION_PICK) {
        if (sNet.failPicks) {
            return false;
        }
        sNet.picksSent++;
    }
    return CoopNetCore_Send(((SimTransport*) t)->core, peer, msgId, data, size, lane, sNet.now);
}

static bool SimT_Poll(CoopTransport* t, CoopNetEvent* ev) {
    return CoopNetCore_Poll(((SimTransport*) t)->core, ev);
}

static void SimT_Disconnect(CoopTransport* t, int peer) {
    CoopNetCore_Disconnect(((SimTransport*) t)->core, peer);
}

static bool SimT_Stats(CoopTransport* t, int peer, CoopNetStats* out) {
    return CoopNetCore_Stats(((SimTransport*) t)->core, peer, out);
}

static void SimT_Close(CoopTransport* t) {
    SimTransport* st = (SimTransport*) t;

    CoopNetCore_Destroy(st->core);
    sNet.cores[st->addr] = NULL;
    free(st);
}

static const CoopTransportOps sSimOps = { SimT_Send, SimT_Poll, SimT_Disconnect, SimT_Stats, SimT_Close };

// The menu's own config, as the real transports would get it.
static CoopTransport* Sim_Transport(int addr, const CoopNetConfig* menuConfig) {
    CoopNetConfig config = { 0 };
    SimTransport* st = calloc(1, sizeof(*st));

    if (menuConfig != NULL) {
        config = *menuConfig;
    }

    st->base.ops = &sSimOps;
    st->addr = addr;
    if (addr == SIM_HOST) {
        st->core = CoopNetCore_CreateHost(&config, Sim_Tx, (void*) (uintptr_t) addr);
    } else {
        st->core = CoopNetCore_CreateClient(&config, Sim_Tx, (void*) (uintptr_t) addr, SIM_HOST,
                                            (uint32_t) (addr * 7919u + sNet.now + 1u), sNet.now);
    }
    sNet.cores[addr] = st->core;
    return &st->base;
}

static CoopTransport* Sim_Host(uint16_t port, const CoopNetConfig* config) {
    sNet.hostCalls++;
    sNet.lastPort = port;
    sNet.lastTimeoutMs = config != NULL ? config->timeoutMs : 0;
    sNet.lastMaxPeers = config != NULL ? config->maxPeers : 0;
    return sNet.failHost ? NULL : Sim_Transport(SIM_HOST, config);
}

// The node a client gets goes round, so a client that left can come back while others stay.
static CoopTransport* Sim_Connect(const char* host, uint16_t port, const CoopNetConfig* config) {
    int addr;

    sNet.connectCalls++;
    sNet.lastPort = port;
    sNet.lastTimeoutMs = config != NULL ? config->timeoutMs : 0;
    if (strcmp(host, SIM_ADDRESS) != 0) {
        return NULL;
    }
    for (addr = sNet.nextClient;; addr = addr + 1 == SIM_NODES ? SIM_FIRST_CLIENT : addr + 1) {
        if (sNet.cores[addr] == NULL) {
            sNet.nextClient = addr + 1 == SIM_NODES ? SIM_FIRST_CLIENT : addr + 1;
            return Sim_Transport(addr, config);
        }
    }
}

static uint16_t Sim_Port(CoopTransport* t) {
    (void) t;
    return sNet.lastPort != 0 ? sNet.lastPort : SIM_PORT;
}

static void Sync_Message(int peer, uint16_t msgId, const uint8_t* data, uint16_t size) {
    (void) peer;
    (void) msgId;
    (void) data;
    (void) size;
}

// In the game this says how long a frame has waited for a player. Here the tests decide.
static uint32_t sWaitingMs = 0;
static int32_t sWaitingFor = 0;

static uint32_t Sync_Waiting(int32_t* player) {
    *player = sWaitingFor;
    return sWaitingMs;
}

static CoopTransport* Sim_HostRelay(const char* server, uint16_t port, const char* room, const CoopNetConfig* config);
static CoopTransport* Sim_ConnectRelay(const char* server, uint16_t port, const char* room,
                                       const CoopNetConfig* config);
static bool Sim_RelayReady(const CoopTransport* t);
static int Sim_RelayHostState(const CoopTransport* t);
static int Sim_RelayJoinState(const CoopTransport* t);
static CoopTransport* Sim_HostOpenNet(const char* server, uint16_t port, const char* name, const CoopNetConfig* config);
static CoopTransport* Sim_ConnectOpenNet(const char* server, uint16_t port, const char* name, const char* room,
                                         const CoopNetConfig* config);
static int Sim_OpenNetState(const CoopTransport* t);
static const char* Sim_OpenNetRoom(const CoopTransport* t);

#define SIM_STEAM_SELF "76561190000000001"
#define SIM_STEAM_HOST "76561190000000002"

// The fake Steam backend: what the three Steam calls report. A transport it returns is the virtual network's, so host
// and client games play through the same menu and session code as with a direct or relay session.
static struct {
    int infoCalls;
    int hostCalls;
    int connectCalls;
    char infoId[COOP_MENU_STEAM_ID_SIZE]; // this player's own Steam ID, when Steam is OK
    int infoState;                        // what steamInfo reports
    char infoWhy[COOP_MENU_LINE_SIZE];
    int hostState; // what steamHost reports when it fails
    char hostWhy[COOP_MENU_LINE_SIZE];
    bool hostFriendsOnly; // the friendsOnly flag the last steamHost call was given
    int connectState; // what steamConnect reports when it fails
    char connectWhy[COOP_MENU_LINE_SIZE];
    char lastHostId[COOP_MENU_STEAM_ID_SIZE]; // the host ID steamConnect was given
    int inviteCalls;
    bool inviteOk; // what steamInvite reports
    char inviteWhy[COOP_MENU_LINE_SIZE];
    int joinRequestCalls;
    int joinRequestResult; // 0 none, 1 a friend's game, 2 failed: what steamJoinRequest reports once
    char joinRequestHost[COOP_MENU_STEAM_ID_SIZE];
    char joinRequestWhy[COOP_MENU_LINE_SIZE];
    int joinLobbyCalls;
    int joinLobbyResult; // 0 on its way, 1 the host's Steam ID, 2 failed: what steamJoinLobby reports
    char joinLobbyId[COOP_MENU_STEAM_LOBBY_SIZE]; // the last lobby ID steamJoinLobby was given
    char joinLobbyHost[COOP_MENU_STEAM_ID_SIZE];
    char joinLobbyWhy[COOP_MENU_LINE_SIZE];
    int findCalls;
    char findName[COOP_MENU_STEAM_NAME_SIZE]; // the last host name steamFindHost was given
    int findBusyCalls; // calls that report "still looking" before the answer
    int findResult; // 1 host found, 2 failed: what steamFindHost reports after the busy calls
    char findHostId[COOP_MENU_STEAM_ID_SIZE];
    char findHostName[COOP_MENU_STEAM_NAME_SIZE];
    char findWhy[COOP_MENU_LINE_SIZE];
    int lobbyListCalls;
    int lobbyListBusyCalls; // calls that report "still looking" before the answer
    int lobbyListResult; // 1 the list is in, 2 failed: what steamLobbies reports after the busy calls
    CoopMenuPublicGame lobbyGames[COOP_MENU_PUBLIC_GAMES_MAX];
    int lobbyGameCount;
    char lobbyListWhy[COOP_MENU_LINE_SIZE];
    int lobbyWatchCalls;
    int lobbyWatchResult; // 0 nothing, 1 changed (lobbyGames), 2 failed with lobbyWatchWhy: what steamLobbiesWatch reports
    char lobbyWatchWhy[COOP_MENU_LINE_SIZE];
    char infoName[COOP_MENU_STEAM_NAME_SIZE]; // this player's Steam name, when Steam is OK
    char hostName[COOP_MENU_STEAM_NAME_SIZE]; // the host's Steam name steamConnect reports
    int presenceCalls;
    bool presenceHosting; // what steamPresence was told last
    int presencePlayers;
    CoopMenuSteamFriend friends[COOP_MENU_STEAM_FRIENDS_MAX];
    int friendCount;
    int friendListCalls;
    uint64_t invitedFriendId;
    int inviteFriendCalls;
    bool inviteFriendOk;
    bool handoffOk;
    char handoffServer[COOP_MENU_ADDRESS_SIZE];
    uint16_t handoffPort;
    char handoffRoom[COOP_MENU_OPENNET_ROOM_SIZE];
    char presenceServer[COOP_MENU_ADDRESS_SIZE];
    uint16_t presencePort;
    char presenceRoom[COOP_MENU_OPENNET_ROOM_SIZE];
    int presenceRoomPlayers; // players steamOpenNetPresence was told
} sSteam;

static void Sim_FillSteam(CoopMenuSteamInfo* out, int state, const char* id, const char* why) {
    memset(out, 0, sizeof(*out));
    out->state = state;
    if (id != NULL) {
        snprintf(out->id, sizeof(out->id), "%s", id);
    }
    if (why != NULL) {
        snprintf(out->why, sizeof(out->why), "%s", why);
    }
    if (sSteam.infoName[0] != '\0') {
        snprintf(out->name, sizeof(out->name), "%s", sSteam.infoName);
    }
}

static void Sim_SteamInfo(CoopMenuSteamInfo* out) {
    sSteam.infoCalls++;
    Sim_FillSteam(out, sSteam.infoState, sSteam.infoState == COOP_MENU_STEAM_OK ? sSteam.infoId : "", sSteam.infoWhy);
}

static CoopTransport* Sim_SteamHost(CoopMenuSteamInfo* out, bool friendsOnly, const CoopNetConfig* config) {
    sSteam.hostCalls++;
    sSteam.hostFriendsOnly = friendsOnly;
    if (sSteam.hostState != COOP_MENU_STEAM_OK) {
        Sim_FillSteam(out, sSteam.hostState, "", sSteam.hostWhy);
        return NULL;
    }
    Sim_FillSteam(out, COOP_MENU_STEAM_OK, sSteam.infoId, "");
    return Sim_Host(SIM_PORT, config);
}

static CoopTransport* Sim_SteamConnect(const char* hostId, CoopMenuSteamInfo* out, const CoopNetConfig* config) {
    sSteam.connectCalls++;
    snprintf(sSteam.lastHostId, sizeof(sSteam.lastHostId), "%s", hostId != NULL ? hostId : "");
    if (sSteam.connectState != COOP_MENU_STEAM_OK) {
        Sim_FillSteam(out, sSteam.connectState, "", sSteam.connectWhy);
        return NULL;
    }
    if ((hostId != NULL) && (strcmp(hostId, sSteam.infoId) == 0)) {
        // As the real transport: one Steam user cannot talk to itself.
        Sim_FillSteam(out, COOP_MENU_STEAM_FAILED, sSteam.infoId, "that is your own Steam ID");
        return NULL;
    }
    Sim_FillSteam(out, COOP_MENU_STEAM_OK, sSteam.infoId, "");
    if (sSteam.hostName[0] != '\0') {
        snprintf(out->hostName, sizeof(out->hostName), "%s", sSteam.hostName);
    }
    return Sim_Connect(SIM_ADDRESS, SIM_PORT, config);
}

// Steam friends on the fake: opening the invite window, and a friend's join request that arrives once.
static bool Sim_SteamInvite(char* why, size_t whySize) {
    sSteam.inviteCalls++;
    if (!sSteam.inviteOk) {
        snprintf(why, whySize, "%s", sSteam.inviteWhy);
        return false;
    }
    why[0] = '\0';
    return true;
}

static int Sim_SteamJoinRequest(char* hostId, size_t hostIdSize, char* why, size_t whySize) {
    int result;

    sSteam.joinRequestCalls++;
    result = sSteam.joinRequestResult;
    sSteam.joinRequestResult = 0; // a friend's request is reported once, as Steam delivers it once
    hostId[0] = '\0';
    why[0] = '\0';
    if (result == 1) {
        snprintf(hostId, hostIdSize, "%s", sSteam.joinRequestHost);
    } else if (result == 2) {
        snprintf(why, whySize, "%s", sSteam.joinRequestWhy);
    }
    return result;
}

static int Sim_SteamJoinLobby(const char* lobbyId, char* hostId, size_t hostIdSize, char* why, size_t whySize) {
    sSteam.joinLobbyCalls++;
    snprintf(sSteam.joinLobbyId, sizeof(sSteam.joinLobbyId), "%s", lobbyId != NULL ? lobbyId : "");
    hostId[0] = '\0';
    why[0] = '\0';
    if (sSteam.joinLobbyResult == 1) {
        snprintf(hostId, hostIdSize, "%s", sSteam.joinLobbyHost);
    } else if (sSteam.joinLobbyResult == 2) {
        snprintf(why, whySize, "%s", sSteam.joinLobbyWhy);
    }
    return sSteam.joinLobbyResult;
}

// Steam setup lookup by host name: 0 while findBusyCalls lasts, then findResult (1 host named, 2 failed with findWhy).
static int Sim_SteamFindHost(const char* name, char* hostId, size_t hostIdSize, char* hostName, size_t hostNameSize,
                             char* why, size_t whySize) {
    sSteam.findCalls++;
    snprintf(sSteam.findName, sizeof(sSteam.findName), "%s", name != NULL ? name : "");
    if ((hostId != NULL) && (hostIdSize > 0)) {
        hostId[0] = '\0';
    }
    if ((hostName != NULL) && (hostNameSize > 0)) {
        hostName[0] = '\0';
    }
    if (whySize > 0) {
        why[0] = '\0';
    }
    if (sSteam.findBusyCalls > 0) {
        sSteam.findBusyCalls--;
        return 0;
    }
    if (sSteam.findResult == 1) {
        snprintf(hostId, hostIdSize, "%s", sSteam.findHostId);
        if (hostNameSize > 0) {
            snprintf(hostName, hostNameSize, "%s", sSteam.findHostName);
        }
    } else if (sSteam.findResult == 2) {
        snprintf(why, whySize, "%s", sSteam.findWhy);
    }
    return sSteam.findResult;
}

// The public games list: 0 while lobbyListBusyCalls lasts, then lobbyListResult (1 the list is in with lobbyGameCount
// games, 2 failed with lobbyListWhy).
static int Sim_SteamLobbies(CoopMenuPublicGame* out, int max, int* count, char* why, size_t whySize) {
    int n;

    sSteam.lobbyListCalls++;
    if (count != NULL) {
        *count = 0;
    }
    if ((why != NULL) && (whySize > 0)) {
        why[0] = '\0';
    }
    if (sSteam.lobbyListBusyCalls > 0) {
        sSteam.lobbyListBusyCalls--;
        return 0;
    }
    if (sSteam.lobbyListResult == 1) {
        n = (sSteam.lobbyGameCount < max) ? sSteam.lobbyGameCount : max;
        if ((out != NULL) && (n > 0)) {
            memcpy(out, sSteam.lobbyGames, (size_t) n * sizeof(*out));
        }
        if (count != NULL) {
            *count = n;
        }
    } else if (sSteam.lobbyListResult == 2) {
        if (whySize > 0) {
            snprintf(why, whySize, "%s", sSteam.lobbyListWhy);
        }
    }
    return sSteam.lobbyListResult;
}

// Live updates of the public games list: lobbyWatchResult (0 nothing, 1 the list changed with lobbyGameCount games
// in lobbyGames, 2 failed with lobbyWatchWhy).
static int Sim_SteamLobbiesWatch(CoopMenuPublicGame* out, int max, int* count, char* why, size_t whySize) {
    int n;

    sSteam.lobbyWatchCalls++;
    if (count != NULL) {
        *count = 0;
    }
    if ((why != NULL) && (whySize > 0)) {
        why[0] = '\0';
    }
    if (sSteam.lobbyWatchResult == 1) {
        n = (sSteam.lobbyGameCount < max) ? sSteam.lobbyGameCount : max;
        if ((out != NULL) && (n > 0)) {
            memcpy(out, sSteam.lobbyGames, (size_t) n * sizeof(*out));
        }
        if (count != NULL) {
            *count = n;
        }
    } else if (sSteam.lobbyWatchResult == 2) {
        if (whySize > 0) {
            snprintf(why, whySize, "%s", sSteam.lobbyWatchWhy);
        }
    }
    return sSteam.lobbyWatchResult;
}

// What the menu tells Steam about the session for the friends list and lobby data: who hosts, and how many players.
static void Sim_SteamPresence(bool hosting, int players) {
    sSteam.presenceCalls++;
    sSteam.presenceHosting = hosting;
    sSteam.presencePlayers = players;
}

static int Sim_SteamFriends(CoopMenuSteamFriend* out, int max) {
    int n;

    sSteam.friendListCalls++;
    n = (sSteam.friendCount < max) ? sSteam.friendCount : max;
    if ((out != NULL) && (n > 0)) {
        memcpy(out, sSteam.friends, (size_t) n * sizeof(*out));
    }
    return n;
}

static bool Sim_SteamInviteFriend(uint64_t friendId, char* why, size_t whySize) {
    sSteam.inviteFriendCalls++;
    sSteam.invitedFriendId = friendId;
    if (!sSteam.inviteFriendOk) {
        snprintf(why, whySize, "%s", "test invite failure");
        return false;
    }
    return true;
}

static bool Sim_SteamHandoff(char* server, size_t serverSize, uint16_t* port, char* room, size_t roomSize) {
    if (!sSteam.handoffOk) {
        return false;
    }
    snprintf(server, serverSize, "%s", sSteam.handoffServer);
    *port = sSteam.handoffPort;
    snprintf(room, roomSize, "%s", sSteam.handoffRoom);
    return true;
}

static void Sim_SteamOpenNetPresence(const char* server, uint16_t port, const char* room, int players) {
    sSteam.presenceCalls++;
    sSteam.presenceRoomPlayers = players;
    if ((server == NULL) || (room == NULL) || (room[0] == 0)) {
        sSteam.presenceServer[0] = 0;
        sSteam.presencePort = 0;
        sSteam.presenceRoom[0] = 0;
        return;
    }
    snprintf(sSteam.presenceServer, sizeof(sSteam.presenceServer), "%s", server);
    sSteam.presencePort = port;
    snprintf(sSteam.presenceRoom, sizeof(sSteam.presenceRoom), "%s", room);
}

static const CoopMenuBackend sSimBackend = { Sim_Host,       Sim_Connect,          Sim_Port,     Id_Test,
                                             Level_FromGame, Level_Enter,          Session_Ended, Sync_Message,
                                             Sync_Waiting,   NULL,                 NULL,         NULL,
                                             NULL,           NULL,                 NULL,         Sim_HostRelay,
                                             Sim_ConnectRelay, Sim_RelayReady, Sim_RelayHostState,
                                             Sim_RelayJoinState, Sim_SteamInfo, Sim_SteamHost, Sim_SteamConnect,
                                             Sim_SteamInvite, Sim_SteamJoinRequest, Sim_SteamJoinLobby,
                                             Sim_SteamPresence, Sim_HostOpenNet, Sim_ConnectOpenNet,
                                             Sim_OpenNetState, Sim_OpenNetRoom, NULL,
                                             NULL, NULL, NULL, NULL,
                                             NULL, NULL, NULL, NULL, Sim_SteamFindHost, Sim_SteamLobbies,
                                             Sim_SteamLobbiesWatch };

// A backend with the Steam controls but without the Steam friends calls: no Invite friends, no polling, no lobby join.
static const CoopMenuBackend sNoSteamFriendsBackend = { Sim_Host,           Sim_Connect,        Sim_Port,
                                                        Id_Test,           Level_FromGame,     Level_Enter,
                                                        Session_Ended,     Sync_Message,       Sync_Waiting,
                                                        NULL,              NULL,               NULL,
                                                        NULL,              NULL,               NULL,
                                                        Sim_HostRelay,     Sim_ConnectRelay,   Sim_RelayReady,
                                                        Sim_RelayHostState, Sim_RelayJoinState, Sim_SteamInfo,
                                                        Sim_SteamHost,     Sim_SteamConnect,   NULL,
                                                        NULL,              NULL,               NULL };

// The same with a session id and a game that hears of a recovery, as the real game's backend has them: a session
// someone can come back to. The id is fixed, and the tests count what the game is told.
#define TEST_SESSION_ID 0x1122334455667788ull

static int sRecovers[MENUS];

static uint64_t Session_Id(void) {
    return TEST_SESSION_ID;
}

static void Game_Recover(void) {
    EXPECT(sTicking != NOT_TICKING, "a game was told of a recovery outside CoopMenu_Tick");
    sRecovers[sTicking]++;
}

static const CoopMenuBackend sSurviveBackend = { Sim_Host,       Sim_Connect, Sim_Port,      Id_Test,
                                                 Level_FromGame, Level_Enter, Session_Ended, Sync_Message,
                                                 Sync_Waiting,   NULL,        NULL,          Session_Id,
                                                 Game_Recover };

// Decision 0016 part A: a game that resumes, and what the host's game was asked to resume.
static int sResumeCalls;
static int sResumePeer;
static bool sResumeAnswer;

static bool Game_ResumeOn(void) {
    return true;
}

static bool Game_Resume(int peer) {
    sResumeCalls++;
    sResumePeer = peer;
    return sResumeAnswer;
}

static const CoopMenuBackend sResumeBackend = { Sim_Host,       Sim_Connect, Sim_Port,      Id_Test,
                                                Level_FromGame, Level_Enter, Session_Ended, Sync_Message,
                                                Sync_Waiting,   NULL,        NULL,          Session_Id,
                                                Game_Recover,   Game_ResumeOn, Game_Resume,
                                                Sim_HostRelay,  Sim_ConnectRelay, Sim_RelayReady,
                                                Sim_RelayHostState, Sim_RelayJoinState, Sim_SteamInfo, Sim_SteamHost,
                                                Sim_SteamConnect, Sim_SteamInvite, Sim_SteamJoinRequest,
                                                NULL, NULL, Sim_HostOpenNet, Sim_ConnectOpenNet, Sim_OpenNetState,
                                                Sim_OpenNetRoom };

#define SIM_RELAY_SERVER "relay.sim"

// What the relay host and join calls were given: the menu has to parse the server and normalize the room code before
// they reach the transport.
static struct {
    int hostCalls;
    int connectCalls;
    char hostServer[COOP_MENU_ADDRESS_SIZE];
    uint16_t hostPort;
    char hostRoom[COOP_RELAY_CODE_LEN + 1];
    char connectServer[COOP_MENU_ADDRESS_SIZE];
    uint16_t connectPort;
    char connectRoom[COOP_RELAY_CODE_LEN + 1];
    bool failHost;
    bool failConnect;
    bool ready; // what the fake relayReady reports for a host transport
    int hostState; // what the fake relayHostState reports
    int joinState; // what the fake relayJoinState reports
} sRelay;

static CoopTransport* Sim_HostRelay(const char* server, uint16_t port, const char* room,
                                    const CoopNetConfig* config) {
    sRelay.hostCalls++;
    snprintf(sRelay.hostServer, sizeof(sRelay.hostServer), "%s", server != NULL ? server : "");
    sRelay.hostPort = port;
    snprintf(sRelay.hostRoom, sizeof(sRelay.hostRoom), "%s", room != NULL ? room : "");
    if (sRelay.failHost) {
        return NULL;
    }
    return Sim_Host(port, config);
}

static CoopTransport* Sim_ConnectRelay(const char* server, uint16_t port, const char* room,
                                       const CoopNetConfig* config) {
    sRelay.connectCalls++;
    snprintf(sRelay.connectServer, sizeof(sRelay.connectServer), "%s", server != NULL ? server : "");
    sRelay.connectPort = port;
    snprintf(sRelay.connectRoom, sizeof(sRelay.connectRoom), "%s", room != NULL ? room : "");
    if (sRelay.failConnect) {
        return NULL;
    }
    // The virtual network has one host address; the menu's server and room were captured above.
    return Sim_Connect(SIM_ADDRESS, port, config);
}

static bool Sim_RelayReady(const CoopTransport* t) {
    (void) t;
    return sRelay.ready;
}

static int Sim_RelayHostState(const CoopTransport* t) {
    (void) t;
    return sRelay.hostState;
}

static int Sim_RelayJoinState(const CoopTransport* t) {
    (void) t;
    return sRelay.joinState;
}

#define SIM_OPENNET_SERVER "open.sim"

// The fake Open Net backend: a transport it returns is the virtual network's, so host and client games play through the
// same menu and session code as with a direct, relay or Steam session. The room state is kept per side, as the room kit
// keeps it per room.
static struct {
    int hostCalls;
    int connectCalls;
    char hostServer[COOP_MENU_ADDRESS_SIZE];
    uint16_t hostPort;
    char hostName[COOP_OPENNET_NAME_MAX + 1];
    char connectServer[COOP_MENU_ADDRESS_SIZE];
    uint16_t connectPort;
    char connectName[COOP_OPENNET_NAME_MAX + 1];
    char connectRoom[COOP_OPENNET_CODE_LEN + 1];
    bool failHost;
    bool failConnect;
    int hostState; // what openNetState reports for the host transport
    int joinState; // what openNetState reports for the client transport
    char hostRoom[COOP_OPENNET_ROOM_TEXT_MAX]; // the host's invite code or public room ID
    CoopTransport* hostTransport;
    CoopTransport* connectTransport;
    int hostPublicCalls;
    int connectRoomCalls;
    char connectRoomId[COOP_OPENNET_ROOM_TEXT_MAX];
    int searchCalls;
    int searchPageCalls;
    uint16_t searchStart;
    char searchServer[COOP_MENU_ADDRESS_SIZE];
    uint16_t searchPort;
    CoopOpenNetRoomList searchResult;
    bool failSearch;
} sOpenNet;

static CoopTransport* Sim_HostOpenNet(const char* server, uint16_t port, const char* name, const CoopNetConfig* config) {
    CoopTransport* t;

    sOpenNet.hostCalls++;
    snprintf(sOpenNet.hostServer, sizeof(sOpenNet.hostServer), "%s", server != NULL ? server : "");
    sOpenNet.hostPort = port;
    snprintf(sOpenNet.hostName, sizeof(sOpenNet.hostName), "%s", name != NULL ? name : "");
    if (sOpenNet.failHost) {
        return NULL;
    }
    t = Sim_Host(port, config);
    sOpenNet.hostTransport = t;
    return t;
}

static CoopTransport* Sim_ConnectOpenNet(const char* server, uint16_t port, const char* name, const char* room,
                                         const CoopNetConfig* config) {
    CoopTransport* t;

    sOpenNet.connectCalls++;
    snprintf(sOpenNet.connectServer, sizeof(sOpenNet.connectServer), "%s", server != NULL ? server : "");
    sOpenNet.connectPort = port;
    snprintf(sOpenNet.connectName, sizeof(sOpenNet.connectName), "%s", name != NULL ? name : "");
    snprintf(sOpenNet.connectRoom, sizeof(sOpenNet.connectRoom), "%s", room != NULL ? room : "");
    if (sOpenNet.failConnect) {
        return NULL;
    }
    t = Sim_Connect(SIM_ADDRESS, port, config);
    sOpenNet.connectTransport = t;
    return t;
}

static int Sim_OpenNetState(const CoopTransport* t) {
    if (t == sOpenNet.hostTransport) {
        return sOpenNet.hostState;
    }
    if (t == sOpenNet.connectTransport) {
        return sOpenNet.joinState;
    }
    return COOP_OPENNET_PENDING;
}

static const char* Sim_OpenNetRoom(const CoopTransport* t) {
    return t == sOpenNet.hostTransport ? sOpenNet.hostRoom : "";
}

static CoopTransport* Sim_HostOpenNetPublic(const char* server, uint16_t port, const char* name,
                                            const CoopNetConfig* config) {
    sOpenNet.hostPublicCalls++;
    return Sim_HostOpenNet(server, port, name, config);
}

static CoopTransport* Sim_ConnectOpenNetRoom(const char* server, uint16_t port, const char* name, const char* roomId,
                                             const CoopNetConfig* config) {
    sOpenNet.connectRoomCalls++;
    snprintf(sOpenNet.connectRoomId, sizeof(sOpenNet.connectRoomId), "%s", roomId != NULL ? roomId : "");
    return Sim_ConnectOpenNet(server, port, name, "ROOMID99", config);
}

static bool Sim_SearchOpenNet(const char* server, uint16_t port, const char* name, CoopOpenNetRoomList* out) {
    (void) name;
    sOpenNet.searchCalls++;
    snprintf(sOpenNet.searchServer, sizeof(sOpenNet.searchServer), "%s", server != NULL ? server : "");
    sOpenNet.searchPort = port;
    if (out == NULL) {
        return false;
    }
    if (sOpenNet.failSearch) {
        memset(out, 0, sizeof(*out));
        snprintf(out->error, sizeof(out->error), "test search failure");
        return false;
    }
    *out = sOpenNet.searchResult;
    return out->ok;
}

// Two pages of public rooms: Alice's on page 0 (total 20, 16 fetched, more follows) and Bob's on the next page.
static bool Sim_SearchOpenNetPage(const char* server, uint16_t port, const char* name, uint16_t start,
                                  CoopOpenNetRoomList* out) {
    (void) name;
    sOpenNet.searchPageCalls++;
    sOpenNet.searchStart = start;
    snprintf(sOpenNet.searchServer, sizeof(sOpenNet.searchServer), "%s", server != NULL ? server : "");
    sOpenNet.searchPort = port;
    if (out == NULL) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    if (sOpenNet.failSearch) {
        snprintf(out->error, sizeof(out->error), "test search failure");
        return false;
    }
    out->ok = true;
    out->start = start;
    out->total = 20;
    if (start == 0) {
        out->fetched = 16;
        out->more = true;
        out->count = 1;
        snprintf(out->rooms[0].id, sizeof(out->rooms[0].id), "%s", "111");
        snprintf(out->rooms[0].owner, sizeof(out->rooms[0].owner), "%s", "Alice");
        out->rooms[0].cur = 1;
        out->rooms[0].max = 4;
    } else {
        out->fetched = 4;
        out->more = false;
        out->count = 1;
        snprintf(out->rooms[0].id, sizeof(out->rooms[0].id), "%s", "222");
        snprintf(out->rooms[0].owner, sizeof(out->rooms[0].owner), "%s", "Bob");
        out->rooms[0].cur = 2;
        out->rooms[0].max = 4;
    }
    return true;
}

static void Sim_Reset(uint32_t latencyMs) {
    int n;

    if (sNet.packets == NULL) {
        sNet.packets = malloc(sizeof(SimPacket) * SIM_MAX_PACKETS);
    }
    for (n = 0; n < SIM_NODES; n++) {
        EXPECT(sNet.cores[n] == NULL, "the last scenario left a transport open");
    }
    sNet.count = 0;
    sNet.now = 0xFFFFF000u; // the clock wraps a few seconds in
    sNet.latencyMs = latencyMs;
    sNet.nextClient = SIM_FIRST_CLIENT;
    sNet.failHost = false;
    sNet.hostCalls = 0;
    sNet.connectCalls = 0;
    sNet.lastPort = 0;
    sNet.lastMaxPeers = 0;
    sNet.picksSent = 0;
    sNet.failPicks = false;
    sNet.dropPongs = false;
    sNet.cut = false;
    memset(&sRelay, 0, sizeof(sRelay));
    sRelay.ready = true;
    memset(&sOpenNet, 0, sizeof(sOpenNet));
    sOpenNet.hostState = COOP_OPENNET_READY;
    sOpenNet.joinState = COOP_OPENNET_READY;
    snprintf(sOpenNet.hostRoom, sizeof(sOpenNet.hostRoom), "%s", "WXYZ2345");
    memset(&sSteam, 0, sizeof(sSteam));
    snprintf(sSteam.infoId, sizeof(sSteam.infoId), "%s", SIM_STEAM_SELF);
    snprintf(sSteam.infoName, sizeof(sSteam.infoName), "%s", "Sim Fox");
    snprintf(sSteam.hostName, sizeof(sSteam.hostName), "%s", "Sim Falco");
    sSteam.infoState = COOP_MENU_STEAM_OK;
    sSteam.hostState = COOP_MENU_STEAM_OK;
    sSteam.connectState = COOP_MENU_STEAM_OK;
    memset(sRecovers, 0, sizeof(sRecovers));
    memset(sNet.extraMs, 0, sizeof(sNet.extraMs));
    sIdentityReads = 0;
    sBuild = "test-build";
    sPlatform = NULL;
    Level_Reset();
}

static void Sim_Step(void) {
    uint32_t i = 0;
    int n;

    sNet.now += SIM_STEP_MS;
    while (i < sNet.count) {
        SimPacket* p = &sNet.packets[i];

        if ((int32_t) (sNet.now - p->due) < 0) {
            i++;
            continue;
        }
        if (p->to < SIM_NODES && sNet.cores[p->to] != NULL) {
            CoopNetCore_Receive(sNet.cores[p->to], p->from, p->data, p->size, sNet.now);
        }
        *p = sNet.packets[--sNet.count];
    }
    for (n = 0; n < SIM_NODES; n++) {
        if (sNet.cores[n] != NULL) {
            CoopNetCore_Update(sNet.cores[n], sNet.now);
        }
    }
}

// ---- Menus on the virtual network ----

static CoopMenu sMenus[MENUS];
#define HOST (&sMenus[0])
#define A (&sMenus[1])
#define B (&sMenus[2])
#define C (&sMenus[3])
#define D (&sMenus[4])

static void Menus_Init(uint32_t latencyMs) {
    int i;

    Sim_Reset(latencyMs);
    for (i = 0; i < MENUS; i++) {
        CoopMenu_Init(&sMenus[i], &sSimBackend);
    }
}

static void Menus_Close(void) {
    int i;

    for (i = 0; i < MENUS; i++) {
        CoopMenu_Leave(&sMenus[i]);
    }
}

static void Run(uint32_t ms) {
    uint32_t t;
    int i;

    for (t = 0; t < ms; t += SIM_STEP_MS) {
        Sim_Step();
        for (i = 0; i < MENUS; i++) {
            sTicking = i;
            CoopMenu_Tick(&sMenus[i], sNet.now);
            sTicking = NOT_TICKING;
        }
    }
}

static const CoopMenuView* View(const CoopMenu* m) {
    static CoopMenuView views[4];
    static int next;
    CoopMenuView* v = &views[next];

    next = (next + 1) % 4;
    CoopMenu_View(m, v);
    return v;
}

static const CoopMenuChoice* Choice(const CoopMenuView* v, uint8_t character) {
    int i;

    for (i = 0; i < COOP_MENU_CHOICES; i++) {
        if (v->choices[i].character == character) {
            return &v->choices[i];
        }
    }
    Fail("a wingman is missing from the choices");
    return NULL;
}

static const CoopMenuChoice* Choice2(const CoopMenuView* v, uint8_t character) {
    int i;

    for (i = 0; i < COOP_MENU_CHOICES; i++) {
        if (v->choices2[i].character == character) {
            return &v->choices2[i];
        }
    }
    Fail("a wingman is missing from the second player's choices");
    return NULL;
}

static void Start_Host(void) {
    EXPECT(CoopMenu_Host(HOST, "45000"), "hosting did not start");
}

static void Join(CoopMenu* m) {
    EXPECT(CoopMenu_Join(m, SIM_ADDRESS, "45000", sNet.now), "joining did not start");
    Run(500);
    EXPECT(View(m)->phase == COOP_MENU_JOINED, "the client did not get in");
}

// A host and clients A, B and C in the session.
static void Start_Full(void) {
    Start_Host();
    Join(A);
    Join(B);
    Join(C);
}

static void Pick(CoopMenu* m, uint8_t character) {
    EXPECT(CoopMenu_Pick(m, character), "a free character could not be picked");
    Run(500);
}

// ---- Scenarios ----

static void Test_Idle(void) {
    const CoopMenuView* v;
    int i;

    sScenario = "idle";
    Menus_Init(0);
    Run(1000);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_IDLE, "a new menu is not idle");
    Expect_Has(v->status, "Not in a session", "the status does not say so");
    EXPECT(v->message[0] == '\0', "a new menu has something to say");
    EXPECT(!v->showChoices, "a new menu offers characters");
    for (i = 0; i < COOP_SESSION_PLAYERS; i++) {
        EXPECT(!v->players[i].present, "a new menu lists a player");
    }
    EXPECT(!CoopMenu_Pick(A, FALCO), "a pick went through without a session");
    CoopMenu_Leave(A);
    EXPECT(sRelay.hostCalls == 0 && sRelay.connectCalls == 0, "without a session the menu opened a relay transport");
    EXPECT(sNet.hostCalls == 0 && sNet.connectCalls == 0 && sIdentityReads == 0,
           "without a session the menu opened a transport or read the identity");
    EXPECT(!v->showStart && !v->canStart && v->level[0] == '\0', "a new menu speaks of a level");
    EXPECT(!CoopMenu_Start(A), "a level started without a session");
    EXPECT(sLevelReads == 0 && sSessionsEnded == 0, "without a session the menu touched the game");
}

static void Bad_Join(const char* address, const char* port, const char* needle) {
    int calls = sNet.connectCalls;

    EXPECT(!CoopMenu_Join(A, address, port, sNet.now), "a bad address or port was taken");
    EXPECT(sNet.connectCalls == calls, "a bad address or port reached the transport");
    EXPECT(View(A)->phase == COOP_MENU_IDLE, "a bad address or port left the idle phase");
    Expect_Has(View(A)->message, needle, "the message does not say what is wrong");
}

static void Test_BadInput(void) {
    static const char* const badPorts[] = { "", "abc", "12x", "-1", "+1", " 1", "65536", "99999999999999999999" };
    size_t i;

    sScenario = "bad_input";
    Menus_Init(0);
    for (i = 0; i < sizeof(badPorts) / sizeof(badPorts[0]); i++) {
        EXPECT(!CoopMenu_Host(HOST, badPorts[i]), "a bad port was taken");
        Expect_Has(View(HOST)->message, "port", "the message does not name the port");
        Bad_Join(SIM_ADDRESS, badPorts[i], "port");
    }
    EXPECT(sNet.hostCalls == 0, "a bad port reached the transport");
    Bad_Join(SIM_ADDRESS, "0", "port"); // a host can take any free port, a client has to name one
    Bad_Join("", "45000", "address");
    Bad_Join(NULL, "45000", "address");

    // The wrong input leaves nothing behind.
    EXPECT(CoopMenu_Host(HOST, "65535"), "the top port was refused");
    EXPECT(sNet.lastPort == 65535, "the port did not reach the transport");
    // A level load stalls the game, and the transport's 5 s default is not the menu's choice (#132).
    EXPECT(sNet.lastTimeoutMs == COOP_MENU_TIMEOUT_MS, "the host's transport did not get the menu's time-out");
    EXPECT(View(HOST)->message[0] == '\0', "the old message stayed");
    sNet.lastTimeoutMs = 0;
    EXPECT(CoopMenu_Join(A, SIM_ADDRESS, "45000", sNet.now), "joining did not start");
    EXPECT(sNet.lastTimeoutMs == COOP_MENU_TIMEOUT_MS, "the client's transport did not get the menu's time-out");
    EXPECT(View(A)->message[0] == '\0', "the old message stayed");
    Menus_Close();
}

static void Test_TransportFails(void) {
    sScenario = "transport_fails";
    Menus_Init(0);
    sNet.failHost = true;
    EXPECT(!CoopMenu_Host(HOST, "45000"), "hosting reported success with no transport");
    EXPECT(View(HOST)->phase == COOP_MENU_IDLE, "no transport left the idle phase");
    Expect_Has(View(HOST)->message, "45000", "the message does not name the port");

    EXPECT(!CoopMenu_Join(A, "nowhere.invalid", "45000", sNet.now), "joining reported success with no transport");
    EXPECT(View(A)->phase == COOP_MENU_IDLE, "no transport left the idle phase");
    Expect_Has(View(A)->message, "nowhere.invalid", "the message does not name the address");

    sNet.failHost = false;
    Start_Host();
    Menus_Close();
}

static void Test_HostAlone(void) {
    const CoopMenuView* v;

    sScenario = "host_alone";
    Menus_Init(0);
    EXPECT(CoopMenu_Host(HOST, "0"), "hosting on a free port did not start");
    v = View(HOST);
    EXPECT(v->phase == COOP_MENU_HOSTING, "the phase is not hosting");
    Expect_Has(v->status, "40000", "the status does not name the port the transport chose");
    Expect_Has(v->status, "1 of 4", "the status does not count the players");
    EXPECT(v->players[0].present && v->players[0].character == FOX, "the host is not Fox");
    Expect_Has(v->players[0].text, "Player 1 (you)", "the host's line does not name it");
    Expect_Has(v->players[0].text, "Fox", "the host's line does not say Fox");
    Expect_Lacks(v->players[0].text, "ms", "the host shows a ping to itself");
    EXPECT(!v->players[0].hasPing, "the host has a ping to itself");
    EXPECT(!v->players[1].present, "an empty slot shows a player");
    EXPECT(!v->showChoices, "the host is offered characters");
    EXPECT(!CoopMenu_Pick(HOST, FALCO), "the host picked a wingman");
    EXPECT(sNet.picksSent == 0, "a host's pick went out");
    EXPECT(View(HOST)->message[0] == '\0', "the menu asked the session for a host's pick");

    EXPECT(!CoopMenu_Host(HOST, "0"), "a second session started");
    EXPECT(!CoopMenu_Join(HOST, SIM_ADDRESS, "45000", sNet.now), "a host joined something");
    EXPECT(sNet.hostCalls == 1 && sNet.connectCalls == 0, "a second transport was opened");
    Menus_Close();
    EXPECT(View(HOST)->phase == COOP_MENU_IDLE, "leaving did not end hosting");
}

static void Test_Join(void) {
    const CoopMenuView* v;
    int i;

    sScenario = "join";
    Menus_Init(0);
    Start_Host();
    EXPECT(CoopMenu_Join(A, SIM_ADDRESS, "45000", sNet.now), "joining did not start");
    v = View(A);
    EXPECT(v->phase == COOP_MENU_CONNECTING, "the phase is not connecting");
    Expect_Has(v->status, "sim:45000", "the status does not say where to");
    EXPECT(!v->showChoices, "characters on offer before the welcome");
    EXPECT(!CoopMenu_Pick(A, FALCO), "a pick went through before the welcome");
    EXPECT(sNet.picksSent == 0, "a pick went out before the welcome");

    Run(500);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_JOINED, "the client did not get in");
    Expect_Has(v->status, "player 2", "the status does not say which player we are");
    EXPECT(v->message[0] == '\0', "a clean join has something to say");
    EXPECT(v->players[0].character == FOX, "the host is not Fox on the client");
    Expect_Has(v->players[0].text, "Player 1:", "the host's line is wrong on the client");
    EXPECT(v->players[1].present && v->players[1].character == UNPICKED, "the client holds something at the start");
    Expect_Has(v->players[1].text, "Player 2 (you)", "the client's line does not name it");
    Expect_Has(v->players[1].text, "no character", "the client's line does not say it holds nothing");
    EXPECT(!v->players[2].present, "an empty slot shows a player");
    EXPECT(v->showChoices, "no characters on offer");
    for (i = 0; i < COOP_MENU_CHOICES; i++) {
        EXPECT(v->choices[i].enabled, "a free character is not on offer");
    }
    Expect_Has(Choice(v, FALCO)->label, "Falco", "a choice has the wrong name");
    Expect_Has(Choice(v, SLIPPY)->label, "Slippy", "a choice has the wrong name");
    Expect_Has(Choice(v, PEPPY)->label, "Peppy", "a choice has the wrong name");
    EXPECT(!CoopMenu_Pick(A, FOX), "Fox was picked");
    EXPECT(!CoopMenu_Pick(A, UNPICKED), "holding nothing was picked");
    EXPECT(!CoopMenu_Pick(A, COOP_CHARACTER_COUNT), "a value that is no character was picked");
    EXPECT(sNet.picksSent == 0, "a pick out of range went out");
    EXPECT(View(A)->message[0] == '\0', "the menu asked the session for something that is no choice");

    v = View(HOST);
    Expect_Has(v->status, "2 of 4", "the host does not count the client");
    EXPECT(v->players[1].present && v->players[1].character == UNPICKED, "the host does not list the client");
    Expect_Has(v->players[1].text, "Player 2:", "the client's line is wrong on the host");
    Expect_Has(v->message, "Player 2 joined", "the host is not told");
    Menus_Close();
    EXPECT(View(HOST)->message[0] == '\0', "leaving on purpose left the old message");
}

static void Test_TakenCannotBeChosen(void) {
    const CoopMenuView* v;
    uint32_t sent;

    sScenario = "taken";
    Menus_Init(0);
    Start_Full();

    // While the answer is under way nothing else can be chosen.
    EXPECT(CoopMenu_Pick(A, FALCO), "a free character could not be picked");
    v = View(A);
    EXPECT(!Choice(v, FALCO)->enabled && !Choice(v, SLIPPY)->enabled && !Choice(v, PEPPY)->enabled,
           "something can be chosen while a pick is under way");
    Expect_Has(Choice(v, FALCO)->label, "asking", "the choice does not say a pick is under way");
    sent = sNet.picksSent;
    EXPECT(!CoopMenu_Pick(A, SLIPPY), "a second pick went through while one was under way");
    EXPECT(sNet.picksSent == sent, "a second pick went out");
    Run(500);

    v = View(A);
    EXPECT(v->players[1].character == FALCO, "the pick did not reach the roster");
    EXPECT(!Choice(v, FALCO)->enabled, "our own character can be chosen again");
    Expect_Has(Choice(v, FALCO)->label, "you", "our own character is not marked");
    EXPECT(Choice(v, SLIPPY)->enabled && Choice(v, PEPPY)->enabled, "the free characters are not on offer");

    // Falco is taken, for everyone else, and nothing goes out for it.
    v = View(B);
    EXPECT(v->players[1].character == FALCO, "player 3 does not see the pick");
    EXPECT(!Choice(v, FALCO)->enabled, "a taken character can be chosen");
    Expect_Has(Choice(v, FALCO)->label, "player 2", "the choice does not say who holds it");
    EXPECT(Choice(v, SLIPPY)->enabled && Choice(v, PEPPY)->enabled, "the free characters are not on offer");
    sent = sNet.picksSent;
    EXPECT(!CoopMenu_Pick(B, FALCO), "a taken character was chosen");
    EXPECT(!CoopMenu_Pick(A, FALCO), "picking what we hold was taken");
    EXPECT(sNet.picksSent == sent, "a pick for a taken character went out");
    Run(500);
    EXPECT(View(B)->players[2].character == UNPICKED, "a refused player holds something");
    EXPECT(View(HOST)->players[1].character == FALCO, "the holder lost the character");
    Expect_Lacks(View(HOST)->message, "taken", "the host saw a pick that should not have gone out");

    // The last one left.
    Pick(B, SLIPPY);
    v = View(C);
    EXPECT(!Choice(v, FALCO)->enabled && !Choice(v, SLIPPY)->enabled, "a taken character can be chosen");
    EXPECT(Choice(v, PEPPY)->enabled, "the last free character is not on offer");
    Pick(C, PEPPY);
    v = View(HOST);
    EXPECT(v->players[0].character == FOX && v->players[1].character == FALCO && v->players[2].character == SLIPPY &&
               v->players[3].character == PEPPY,
           "the host's roster is wrong");
    Expect_Has(v->status, "4 of 4", "the host does not count four");
    Menus_Close();
}

// Both see Slippy free and ask in the same frame, so the menu cannot stop it: the host has to.
static void Test_Race(void) {
    const CoopMenuView* vb;
    const CoopMenuView* vc;
    const CoopMenuView* loser;
    CoopMenu* loserMenu;

    sScenario = "race";
    Menus_Init(20);
    Start_Full();
    EXPECT(CoopMenu_Pick(B, SLIPPY) && CoopMenu_Pick(C, SLIPPY), "a free character could not be picked");
    Run(500);
    vb = View(B);
    vc = View(C);
    EXPECT((vb->players[2].character == SLIPPY) != (vc->players[3].character == SLIPPY), "not exactly one won");
    EXPECT(vb->players[2].character == vc->players[2].character && vb->players[3].character == vc->players[3].character,
           "the two disagree on who won");
    loserMenu = vb->players[2].character == SLIPPY ? C : B;
    loser = View(loserMenu);
    Expect_Has(loser->message, "Slippy is already taken", "the loser is not told");
    EXPECT(!Choice(loser, SLIPPY)->enabled, "the lost character can be chosen");
    EXPECT(Choice(loser, FALCO)->enabled && Choice(loser, PEPPY)->enabled, "the loser cannot pick again");
    Expect_Has(View(HOST)->message, "already taken", "the host is not told");
    Pick(loserMenu, PEPPY);
    EXPECT(View(loserMenu)->players[loserMenu == B ? 2 : 3].character == PEPPY, "the loser could not pick again");
    Menus_Close();
}

// Another player's pick reaches us while our own is under way: that is not our answer.
static void Test_OtherRoster(void) {
    const CoopMenuView* v;

    sScenario = "other_roster";
    Menus_Init(20);
    Start_Host();
    Join(A);
    Join(B);
    EXPECT(CoopMenu_Pick(B, SLIPPY), "a free character could not be picked");
    Run(30); // at the host, on its way back
    EXPECT(View(A)->players[2].character == UNPICKED, "the roster came back sooner than this test needs");
    EXPECT(CoopMenu_Pick(A, FALCO), "a free character could not be picked");
    Run(15);
    v = View(A);
    EXPECT(v->players[2].character == SLIPPY, "the other player's pick did not arrive");
    EXPECT(v->players[1].character == UNPICKED, "our own answer came sooner than this test needs");
    EXPECT(!Choice(v, PEPPY)->enabled, "another player's pick ended ours");
    Expect_Has(Choice(v, FALCO)->label, "asking", "another player's pick ended ours");
    Run(500);
    EXPECT(View(A)->players[1].character == FALCO, "the pick did not arrive");
    EXPECT(Choice(View(A), PEPPY)->enabled, "the pick stayed under way");
    Menus_Close();
}

static void Test_PickNotSent(void) {
    const CoopMenuView* v;

    sScenario = "pick_not_sent";
    Menus_Init(0);
    Start_Host();
    Join(A);
    sNet.failPicks = true;
    EXPECT(!CoopMenu_Pick(A, FALCO), "a pick that could not go out reported success");
    v = View(A);
    Expect_Has(v->message, "Try again", "the player is not told");
    EXPECT(Choice(v, FALCO)->enabled, "a pick that did not go out counts as under way");
    sNet.failPicks = false;
    Pick(A, FALCO);
    EXPECT(View(HOST)->players[1].character == FALCO, "the next try did not arrive");
    EXPECT(View(A)->message[0] == '\0', "the old message stayed");
    Menus_Close();
}

static void Test_ChangePick(void) {
    const CoopMenuView* v;

    sScenario = "change_pick";
    Menus_Init(0);
    Start_Host();
    Join(A);
    Join(B);
    Pick(A, FALCO);
    EXPECT(!Choice(View(B), FALCO)->enabled, "a taken character can be chosen");
    Pick(A, PEPPY);
    v = View(B);
    EXPECT(v->players[1].character == PEPPY, "the change did not arrive");
    EXPECT(Choice(v, FALCO)->enabled, "a character that was let go is still taken");
    EXPECT(!Choice(v, PEPPY)->enabled, "the new pick can be chosen");
    Pick(B, FALCO);
    EXPECT(View(HOST)->players[2].character == FALCO, "a character that was let go could not be picked");
    Menus_Close();
}

static void Test_Leave(void) {
    const CoopMenuView* v;

    sScenario = "leave";
    Menus_Init(0);
    Start_Host();
    Join(A);
    Join(B);
    Pick(A, FALCO);
    CoopMenu_Leave(A);
    EXPECT(View(A)->phase == COOP_MENU_IDLE, "leaving did not end the session");
    EXPECT(View(A)->message[0] == '\0', "leaving on purpose has something to say");
    Run(500);
    v = View(HOST);
    Expect_Has(v->status, "2 of 4", "the host still counts the one who left");
    EXPECT(!v->players[1].present, "the host still lists the one who left");
    Expect_Has(v->message, "Player 2 left", "the host is not told");
    v = View(B);
    EXPECT(!v->players[1].present, "player 3 still lists the one who left");
    EXPECT(Choice(v, FALCO)->enabled, "the character of a player who left is still taken");

    // The same menu can go back in, with nothing left over.
    Join(A);
    v = View(A);
    EXPECT(v->players[1].character == UNPICKED, "a player came back holding something");
    Pick(A, SLIPPY);
    EXPECT(View(HOST)->players[1].character == SLIPPY, "a player who came back could not pick");
    Menus_Close();
}

static void Test_HostCloses(void) {
    const CoopMenuView* v;

    sScenario = "host_closes";
    Menus_Init(0);
    Start_Host();
    Join(A);
    EXPECT(CoopMenu_Pick(A, FALCO), "a free character could not be picked"); // under way when the host goes
    CoopMenu_Leave(HOST);
    Run(500);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_IDLE, "the client did not end with the host");
    Expect_Has(v->status, "Not in a session", "the status does not say so");
    Expect_Has(v->message, "closed the connection", "the client is not told why");
    EXPECT(!v->players[0].present && !v->showChoices, "the session stayed on the screen");

    // A new session starts clean: the old pick is not still under way, and the old message is gone.
    Start_Host();
    Join(A);
    v = View(A);
    EXPECT(v->message[0] == '\0', "the old message stayed");
    EXPECT(Choice(v, FALCO)->enabled, "the old pick is still under way");
    Menus_Close();
}

static void Test_Refused(void) {
    const CoopMenuView* v;

    sScenario = "refused";
    Menus_Init(0);
    Start_Host();
    sBuild = "other-build";
    EXPECT(CoopMenu_Join(A, SIM_ADDRESS, "45000", sNet.now), "joining did not start");
    Run(500);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_IDLE, "a refused client stayed");
    Expect_Has(v->message, "other-build", "the client is not told what differs");
    Expect_Has(v->message, "test-build", "the client is not told what differs");
    v = View(HOST);
    EXPECT(v->phase == COOP_MENU_HOSTING, "a refusal ended hosting");
    Expect_Has(v->status, "1 of 4", "the host counts the refused player");
    Expect_Has(v->message, "other-build", "the host is not told what differs");
    Menus_Close();
}

// A different platform gets in with a warning on both sides (decision 0010).
static void Test_WarnedPlatform(void) {
    const CoopMenuView* v;

    sScenario = "warned_platform";
    Menus_Init(0);
    Start_Host();
    sPlatform = "Other platform";
    EXPECT(CoopMenu_Join(A, SIM_ADDRESS, "45000", sNet.now), "joining did not start");
    Run(500);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_JOINED, "a client of another platform was not let in");
    Expect_Has(v->message, "Different platforms: host ", "the client is not told what differs");
    Expect_Has(v->message, "joining player Other platform", "the client is not told what differs");
    v = View(HOST);
    Expect_Has(v->status, "2 of 4", "the host does not count the player");
    Expect_Has(v->message, "Player 2 joined.", "the host is not told");
    Expect_Has(v->message, "joining player Other platform", "the host is not told what differs");
    Menus_Close();
}

static void Test_NoHost(void) {
    const CoopMenuView* v;

    sScenario = "no_host";
    Menus_Init(0);
    EXPECT(CoopMenu_Join(A, SIM_ADDRESS, "45000", sNet.now), "joining did not start");
    Run(COOP_MENU_TIMEOUT_MS - 1000);
    EXPECT(View(A)->phase == COOP_MENU_CONNECTING, "gave up too early");
    Run(2000);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_IDLE, "still connecting to nobody");
    Expect_Has(v->message, "timed out", "the client is not told why");
    Menus_Close();
}

static void Test_HostFull(void) {
    sScenario = "host_full";
    Menus_Init(0);
    Start_Full();
    EXPECT(CoopMenu_Join(D, SIM_ADDRESS, "45000", sNet.now), "joining did not start");
    Run(500);
    EXPECT(View(D)->phase == COOP_MENU_IDLE, "a fifth player stayed");
    Expect_Has(View(D)->message, "full", "the client is not told why");
    Expect_Has(View(HOST)->status, "4 of 4", "the fifth player changed the count");
    Menus_Close();
}

// A long frame: everything that piled up goes in one Tick.
static void Test_OneTick(void) {
    uint32_t t;

    sScenario = "one_tick";
    Menus_Init(0);
    Start_Host();
    EXPECT(CoopMenu_Join(A, SIM_ADDRESS, "45000", sNet.now), "joining did not start");
    EXPECT(CoopMenu_Join(B, SIM_ADDRESS, "45000", sNet.now), "joining did not start");
    EXPECT(CoopMenu_Join(C, SIM_ADDRESS, "45000", sNet.now), "joining did not start");
    for (t = 0; t < 300; t += SIM_STEP_MS) {
        Sim_Step();
        CoopMenu_Tick(A, sNet.now);
        CoopMenu_Tick(B, sNet.now);
        CoopMenu_Tick(C, sNet.now);
    }
    Expect_Has(View(HOST)->status, "1 of 4", "the test needs the host to have read nothing yet");
    CoopMenu_Tick(HOST, sNet.now);
    Expect_Has(View(HOST)->status, "4 of 4", "one Tick left events waiting");
    Menus_Close();
}

static void Expect_Ping(const CoopMenuPlayer* p, uint32_t truth, uint32_t lowest, uint32_t highest) {
    char want[32];

    EXPECT(p->hasPing, "no ping after a second of pings");
    if (p->pingMs != truth) {
        printf("FAIL %s: ping shows %u, the transport says %u\n", sScenario, (unsigned) p->pingMs, (unsigned) truth);
        exit(1);
    }
    if (p->pingMs < lowest || p->pingMs > highest) {
        printf("FAIL %s: ping %u, want %u to %u\n", sScenario, (unsigned) p->pingMs, (unsigned) lowest,
               (unsigned) highest);
        exit(1);
    }
    snprintf(want, sizeof(want), "%u ms", (unsigned) p->pingMs);
    Expect_Has(p->text, want, "the line does not show the ping");
}

static void Test_Ping(void) {
    const CoopMenuView* v;
    CoopNetStats stats;

    sScenario = "ping";
    Menus_Init(40);
    sNet.extraMs[SIM_FIRST_CLIENT + 1] = 30; // client B's link is slower, so the two pings differ
    Start_Host();
    EXPECT(CoopMenu_Join(A, SIM_ADDRESS, "45000", sNet.now), "joining did not start");

    // Before the first pong there is no number to show, and it must not read as 0 ms. The transport pings as soon as it
    // connects, so on a good link that is over before the welcome: this needs the pongs held back.
    sNet.dropPongs = true;
    Run(1000);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_JOINED, "the client did not get in");
    EXPECT(!v->players[0].hasPing, "a ping before the first pong");
    Expect_Has(v->players[0].text, "not measured", "the client's line does not say the ping is unknown");
    Expect_Lacks(v->players[0].text, " ms", "the client's line shows a number it does not have");
    v = View(HOST);
    EXPECT(!v->players[1].hasPing, "a ping before the first pong");
    Expect_Has(v->players[1].text, "not measured", "the host's line does not say the ping is unknown");
    sNet.dropPongs = false;
    Run(1000);
    Join(B);
    Run(1000);

    v = View(A);
    EXPECT(CoopNetCore_Stats(sNet.cores[SIM_FIRST_CLIENT], 0, &stats), "client has no link to the host");
    Expect_Ping(&v->players[0], stats.rttMs, 80, 95);
    EXPECT(!v->players[1].hasPing, "a client shows a ping to itself");
    Expect_Lacks(v->players[1].text, " ms", "a client shows a ping to itself");
    EXPECT(!v->players[2].hasPing, "a client shows a ping to another client");
    Expect_Lacks(v->players[2].text, " ms", "a client shows a ping to another client");

    v = View(HOST);
    EXPECT(!v->players[0].hasPing, "the host shows a ping to itself");
    EXPECT(CoopNetCore_Stats(sNet.cores[SIM_HOST], 0, &stats), "host has no link to client 1");
    Expect_Ping(&v->players[1], stats.rttMs, 80, 95);
    EXPECT(CoopNetCore_Stats(sNet.cores[SIM_HOST], 1, &stats), "host has no link to client 2");
    Expect_Ping(&v->players[2], stats.rttMs, 140, 155);

    // A worse link shows.
    sNet.latencyMs = 100;
    Run(4000);
    v = View(A);
    if (v->players[0].pingMs < 180 || v->players[0].pingMs > 215) {
        printf("FAIL %s: ping %u on a link with a round trip of 200 ms\n", sScenario, (unsigned) v->players[0].pingMs);
        exit(1);
    }
    Menus_Close();
}

// A game message reaches the menu's poll. Nothing reads them yet, so it must pass by and change nothing.
static void Test_GameMessage(void) {
    static const uint8_t data[4] = { 1, 2, 3, 4 };
    const CoopMenuView* v;

    sScenario = "game_message";
    Menus_Init(0);
    Start_Host();
    Join(A);
    EXPECT(CoopSession_Send(HOST->session, 0, COOP_MSG_SESSION_END, data, sizeof(data), COOP_NET_RELIABLE),
           "the test message did not go out");
    EXPECT(CoopSession_Send(A->session, 0, COOP_MSG_SESSION_END, data, sizeof(data), COOP_NET_RELIABLE),
           "the test message did not go out");
    Run(500);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_JOINED && v->message[0] == '\0', "a game message changed the client's menu");
    v = View(HOST);
    EXPECT(v->phase == COOP_MENU_HOSTING, "a game message changed the host's menu");
    Menus_Close();
}

static void Expect_NoEntry(void) {
    int i;

    EXPECT(sLevelReads == 0, "the game was asked for a level no one can start");
    for (i = 0; i < MENUS; i++) {
        EXPECT(sEnters[i] == 0, "a game entered a level no one started");
    }
}

// Start is the host's, and it stays grey while the session would turn it down.
static void Test_StartButton(void) {
    const CoopMenuView* v;

    sScenario = "start_button";
    Menus_Init(20);
    Start_Host();
    v = View(HOST);
    EXPECT(v->showStart && v->canStart, "a host alone cannot start");
    EXPECT(v->level[0] == '\0', "a host that can start is told to wait");
    Expect_Lacks(v->startLabel, "choose", "the button says to wait while it can be pressed");
    EXPECT(v->startLabel[0] != '\0', "the button has no label");

    Join(A);
    v = View(HOST);
    EXPECT(v->showStart && !v->canStart, "Start is lit with a client that holds nothing");
    Expect_Has(v->startLabel, "choose", "the grey button does not say what it waits for");
    EXPECT(!CoopMenu_Start(HOST), "a click went through with a client that holds nothing");
    v = View(A);
    EXPECT(!v->showStart && !v->canStart, "a client has a Start button");
    Expect_Has(v->level, "Waiting for the host", "a client is not told who starts");
    EXPECT(!CoopMenu_Start(A), "a client started the level");

    Pick(A, FALCO);
    EXPECT(View(HOST)->canStart, "Start stays grey with everyone holding a character");
    Join(B);
    EXPECT(!View(HOST)->canStart, "Start stays lit with a new client that holds nothing");
    EXPECT(!CoopMenu_Start(HOST), "a click went through with the last client holding nothing");
    CoopMenu_Leave(B);
    Run(500);
    EXPECT(View(HOST)->canStart, "a client who left holding nothing holds the start up");

    // A client on its way in may not be seen in the roster yet, and it holds nothing either.
    EXPECT(CoopMenu_Join(B, SIM_ADDRESS, "45000", sNet.now), "joining did not start");
    while (View(HOST)->canStart) {
        Run(SIM_STEP_MS);
        EXPECT(View(B)->phase == COOP_MENU_CONNECTING, "the host never saw the client coming");
    }
    EXPECT(!View(HOST)->players[2].present, "this client is in the roster, so this proves nothing");
    EXPECT(!CoopMenu_Start(HOST), "a click went through with a client in the handshake");
    Run(500);
    Pick(B, SLIPPY);
    EXPECT(View(HOST)->canStart, "Start stays grey with everyone holding a character");
    Expect_NoEntry();

    // The session has the last word, and a start it turns down leaves the lobby open.
    sLevelTooHigh = true;
    EXPECT(!CoopMenu_Start(HOST), "a level that cannot be started went through");
    Expect_Has(View(HOST)->message, "Could not start", "the host is not told");
    EXPECT(View(HOST)->canStart && View(HOST)->showStart, "a start that was turned down closed the lobby");
    Menus_Close();
}

static void Expect_Entered(int menu, const uint8_t* roster) {
    const CoopLevelStart* start = &sEntered[menu];

    EXPECT(sEnters[menu] == 1, "a game did not enter the level, or did twice");
    EXPECT(start->level == TEST_LEVEL && start->phase == TEST_PHASE, "a game entered another level");
    EXPECT(start->values[0] == TEST_VALUE_FIRST, "a game entered with other values");
    EXPECT(start->values[COOP_LEVEL_START_VALUES - 1] == TEST_VALUE_LAST, "a game entered with other values");
    EXPECT(memcmp(start->roster, roster, COOP_SESSION_PLAYERS) == 0, "a game entered with another roster");
}

// The host and two clients, each with a character.
static void Start_Three(void) {
    Start_Host();
    Join(A);
    Join(B);
    Pick(A, FALCO);
    Pick(B, SLIPPY);
}

// One click: every game enters the level once, from the session and not from the click, and that closes the lobby.
static void Test_LevelStart(void) {
    static const uint8_t roster[COOP_SESSION_PLAYERS] = { FOX, FALCO, SLIPPY, NO_PLAYER };
    const CoopMenuView* v;
    uint32_t picks;
    int i;

    sScenario = "level_start";
    Menus_Init(20);
    Start_Three();
    picks = sNet.picksSent;
    Expect_Has(View(HOST)->message, "joined", "this test needs an old message to see it go");
    EXPECT(CoopMenu_Start(HOST), "Start did nothing");
    EXPECT(View(HOST)->message[0] == '\0', "the old message stayed");
    EXPECT(sLevelReads == 1, "the game was not asked what to start, or twice");
    EXPECT(!CoopMenu_Start(HOST), "a second click went through");
    EXPECT(sLevelReads == 1, "a second click asked the game");
    EXPECT(sEnters[0] == 0, "the host entered from the click, ahead of the session");
    Run(500);
    for (i = 0; i < 3; i++) {
        Expect_Entered(i, roster);
    }
    EXPECT(sEnters[3] == 0 && sEnters[4] == 0, "a menu with no session entered the level");
    EXPECT(sSessionsEnded == 0, "the level start ended a session");

    v = View(HOST);
    EXPECT(v->phase == COOP_MENU_HOSTING && !v->showStart && !v->canStart, "the host can still start");
    Expect_Has(v->level, "The level has started", "the host is not told");
    Expect_Has(v->players[1].text, "Falco", "the level start changed the host's list");
    for (i = 1; i < 3; i++) {
        v = View(&sMenus[i]);
        EXPECT(v->phase == COOP_MENU_JOINED && !v->showStart, "the level start changed a client's session");
        EXPECT(!v->showChoices, "a client is offered characters in the level");
        Expect_Has(v->level, "The level has started", "a client is not told");
        EXPECT(!CoopMenu_Pick(&sMenus[i], PEPPY), "a pick went through in the level");
        EXPECT(View(&sMenus[i])->message[0] == '\0', "a pick in the level left an error to read");
    }
    EXPECT(sNet.picksSent == picks, "a pick reached the host in the level");
    Run(1000);
    EXPECT(sEnters[0] == 1 && sEnters[1] == 1 && sEnters[2] == 1, "a game entered the level again");
    Menus_Close();
    EXPECT(sSessionsEnded == 3, "not every session end reached the game");
}

// A pick still on its way when the host starts is dropped; the level start says what the client holds.
static void Test_LevelPickInFlight(void) {
    static const uint8_t roster[COOP_SESSION_PLAYERS] = { FOX, FALCO, SLIPPY, NO_PLAYER };
    const CoopMenuView* v;

    sScenario = "level_pick_in_flight";
    Menus_Init(50);
    Start_Three();
    EXPECT(CoopMenu_Pick(B, PEPPY), "a free character could not be picked");
    EXPECT(CoopMenu_Start(HOST), "Start did nothing");
    Run(1000);
    Expect_Entered(2, roster);
    Expect_Entered(1, roster);
    Expect_Entered(0, roster);
    v = View(B);
    EXPECT(B->pendingPick == 0, "a dropped pick is still waited for");
    EXPECT(v->message[0] == '\0', "a dropped pick reads as an error");
    Expect_Has(v->players[2].text, "Slippy", "the client shows what it asked for, not what it holds");
    Menus_Close();
}

// Every frame needs every player, so one who goes takes the session along, and the window has to say so by itself.
static void Test_LevelLost(void) {
    const CoopMenuView* v;

    sScenario = "level_lost";
    Menus_Init(20);
    Start_Three();
    EXPECT(!CoopMenu_WantsEyes(HOST), "the window wants the player's eyes before anything happened");
    EXPECT(CoopMenu_Start(HOST), "Start did nothing");
    Run(500);
    EXPECT(!CoopMenu_WantsEyes(HOST), "the window wants the player's eyes in a level that runs");

    sWaitingFor = 2;
    sWaitingMs = 3400;
    Expect_Has(View(HOST)->level, "Waiting for player 3 (3 s)", "a long wait says nothing");
    EXPECT(CoopMenu_WantsEyes(HOST), "the window stays away while the game waits");
    sWaitingMs = 0;
    Expect_Has(View(HOST)->level, "The level has started", "the wait is still shown");
    EXPECT(!CoopMenu_WantsEyes(HOST), "the window wants the player's eyes after the wait");

    // One of two clients leaves: the session goes on, and the level starts again for the two who stay (the session
    // survives). Each is told in one line, and the window comes up once to show it.
    CoopMenu_Leave(B);
    EXPECT(sSessionsEnded == 1, "the one who left did not end its own session");
    EXPECT(!CoopMenu_WantsEyes(B), "leaving on purpose brings the window up");
    Run(500);
    EXPECT(sSessionsEnded == 1, "the session of those who stayed ended with the one who left");
    v = View(HOST);
    EXPECT(v->phase == COOP_MENU_HOSTING, "the host lost its session");
    Expect_Has(v->message, "Player 3 left. Starting the level again together.", "the host is not told");
    Expect_Has(v->level, "The level has started", "the host's level line is stuck in the recovery");
    v = View(A);
    EXPECT(v->phase == COOP_MENU_JOINED, "the client lost its session");
    Expect_Has(v->message, "Player 3 left. Starting the level again together.", "the other client is not told");
    EXPECT(sEnters[0] == 2 && sEnters[1] == 2 && sEnters[2] == 1,
           "the level did not start again for the two who stayed");
    EXPECT(sEntered[0].run == 2 && sEntered[1].run == 2 && sEntered[0].roster[2] == NO_PLAYER &&
               sEntered[1].roster[1] == FALCO && sEntered[1].values[0] == TEST_VALUE_FIRST,
           "the second level start is not the host's level again, without the player who left");
    EXPECT(CoopMenu_WantsEyes(HOST) && !CoopMenu_WantsEyes(HOST), "the host's window does not come up, once");
    EXPECT(CoopMenu_WantsEyes(A) && !CoopMenu_WantsEyes(A), "the client's window does not come up, once");

    // The last client leaves: nothing is left to start again, and the session is over as it always was.
    CoopMenu_Leave(A);
    Run(500);
    EXPECT(sSessionsEnded == 3, "a level went on as a session without a player");
    v = View(HOST);
    EXPECT(v->phase == COOP_MENU_IDLE, "the host still holds a session");
    Expect_Has(v->message, "Player 2 left, so the session is over", "the host is not told");
    EXPECT(CoopMenu_WantsEyes(HOST) && !CoopMenu_WantsEyes(HOST), "the host's window does not come up, once");
    EXPECT(sEnters[0] == 2, "a host left alone started the level again");
    Menus_Close();

    // The host leaves: every client's session is over, with two of them too.
    Menus_Init(20);
    Start_Three();
    EXPECT(CoopMenu_Start(HOST), "Start did nothing");
    Run(500);
    CoopMenu_Leave(HOST);
    Run(500);
    EXPECT(sSessionsEnded == 3, "a client's session outlived its host");
    v = View(A);
    EXPECT(v->phase == COOP_MENU_IDLE, "the client still holds a session");
    Expect_Has(v->message, "closed the connection", "the client is not told");
    EXPECT(CoopMenu_WantsEyes(A) && !CoopMenu_WantsEyes(A), "the client's window does not come up, once");
    Menus_Close();

    // CoopMenu_Fail is what sync calls when a player stops sending, and it needs no event from the session.
    Menus_Init(20);
    Start_Host();
    Join(A);
    Pick(A, FALCO);
    EXPECT(CoopMenu_Start(HOST), "Start did nothing");
    Run(500);
    CoopMenu_Fail(A, "Player 1 stopped sending input, so the session is over.");
    Expect_Has(View(A)->message, "stopped sending input", "the client is not told");
    EXPECT(CoopMenu_WantsEyes(A), "the window does not come up");
    Run(500);
    EXPECT(View(HOST)->phase == COOP_MENU_IDLE, "the host still holds a session");
    CoopMenu_Fail(HOST, "no session here");
    EXPECT(View(HOST)->message[0] != 'n', "a menu without a session took a failure");
    Menus_Close();
}

// Whoever ends a session, the game hears it once, and the next session starts from nothing.
static void Test_LevelEnds(void) {
    const CoopMenuView* v;

    sScenario = "level_ends";
    Menus_Init(20);
    Start_Host();
    Join(A);
    CoopMenu_Leave(A);
    EXPECT(sSessionsEnded == 1, "a client that left before a level did not end its session");
    Run(500);
    Join(A);
    Pick(A, FALCO);
    EXPECT(CoopMenu_Start(HOST), "Start did nothing");
    Run(500);
    EXPECT(sSessionsEnded == 1, "the level start ended a session");

    CoopMenu_Leave(HOST);
    EXPECT(sSessionsEnded == 2, "the host's own end did not reach its game");
    Run(500);
    EXPECT(sSessionsEnded == 3, "the host's end did not reach the client's game");
    v = View(A);
    EXPECT(v->phase == COOP_MENU_IDLE && v->level[0] == '\0', "a level outlives its session in the menu");
    Expect_Has(v->message, "closed the connection", "the client is not told why");
    v = View(HOST);
    EXPECT(!v->showStart && v->level[0] == '\0', "a level outlives its session in the menu");

    // A new session has a Start button again and enters its own level.
    Start_Host();
    v = View(HOST);
    EXPECT(v->showStart && v->canStart && v->level[0] == '\0', "the last level shows in a new session");
    EXPECT(CoopMenu_Start(HOST), "a new session could not start");
    Run(500);
    EXPECT(sEnters[0] == 2, "a new session did not enter its level");
    Menus_Close();
}

// Text chat: the backend hands a CHAT message to the CoopChat of the menu that received it, as the game's glue does.
static CoopChat sChats[MENUS];

static void Chat_Got(int peer, uint16_t msgId, const uint8_t* data, uint16_t size) {
    if (msgId == COOP_MSG_CHAT) {
        if (sTicking != NOT_TICKING) {
            CoopChat_Message(&sChats[sTicking], sMenus[sTicking].session, peer, data, size, sNet.now);
        }
        return;
    }
    if (msgId == COOP_MSG_CALLOUT) {
        if (sTicking != NOT_TICKING) {
            CoopChat_CalloutMessage(&sChats[sTicking], sMenus[sTicking].session, peer, data, size, sNet.now);
        }
        return;
    }
    Sync_Message(peer, msgId, data, size);
}

static const CoopMenuBackend sChatBackend = { Sim_Host,       Sim_Connect, Sim_Port,          Id_Test,
                                              Level_FromGame, Level_Enter, Session_Ended,     Chat_Got,
                                              Sync_Waiting,   NULL,        NULL,              NULL,
                                              NULL,           NULL,        NULL,              Sim_HostRelay,
                                              Sim_ConnectRelay, Sim_RelayReady, Sim_RelayHostState, Sim_RelayJoinState,
                                              Sim_SteamInfo,  Sim_SteamHost, Sim_SteamConnect, Sim_SteamInvite,
                                              Sim_SteamJoinRequest, Sim_SteamJoinLobby, Sim_SteamPresence };

static bool Chat_Has(const CoopChat* chat, uint8_t sender, const char* text) {
    int32_t i;

    for (i = 0; i < CoopChat_Count(chat); i++) {
        const CoopChatLine* line = CoopChat_At(chat, i);

        if ((line != NULL) && (line->sender == sender) && (strcmp(line->text, text) == 0)) {
            return true;
        }
    }
    return false;
}

static void Test_Chat(void) {
    CoopChat* hostChat = &sChats[0];
    CoopChat* aChat = &sChats[1];
    CoopChat* bChat = &sChats[2];
    uint8_t packet[COOP_CHAT_PACKET_SIZE];
    uint16_t size;
    uint8_t sender = 0;
    char clean[COOP_CHAT_TEXT_SIZE];
    char text[COOP_CHAT_TEXT_SIZE];
    char who[COOP_NAME_MAX + 1];
    char longText[256];
    char stamp[8];
    CoopChatScreenLine lines[COOP_CHAT_SCREEN_LINES];
    uint32_t t0;
    int32_t i;
    int32_t n;

    sScenario = "chat";
    Menus_Init(0);
    for (i = 0; i < MENUS; i++) {
        CoopMenu_Init(&sMenus[i], &sChatBackend);
        CoopChat_Reset(&sChats[i]);
    }
    CoopMenu_SetName(HOST, "Captain Fox"); // 8 at most: CAPTAIN
    CoopMenu_SetName(A, "sam!");
    CoopMenu_SetName(B, "");
    Start_Host();
    Join(A);
    Join(B);
    Run(500);

    // One width rule for drawing and wrapping: ROM widths, the extra glyphs' 8 px, 0 for a character neither draws.
    EXPECT((CoopText_Advance('A') == 8) && (CoopText_Advance('I') == 4) && (CoopText_Advance('!') == 4) &&
               (CoopText_Advance('-') == 6) && (CoopText_Advance('.') == 9) && (CoopText_Advance('7') == 9) &&
               (CoopText_Advance('a') == 8) && (CoopText_Advance(0x00E9) == 8) && (CoopText_Advance(0x2603) == 0),
           "the small font advances are wrong");
    EXPECT(!CoopExtraFont_Enabled(), "the extra chat font starts on");
    CoopExtraFont_SetEnabled(true);
    EXPECT(CoopExtraFont_Enabled(), "the extra chat font could not be turned on");
    CoopExtraFont_SetEnabled(false);
    EXPECT(!CoopExtraFont_Enabled(), "the extra chat font could not be turned off");

    // Cleaning: keeps case, punctuation and accents, drops what chat cannot show, one space between words, at most
    // COOP_CHAT_MAX characters.
    CoopChat_Clean("  hi @ there!  ", clean);
    EXPECT(strcmp(clean, "hi @ there!") == 0, "cleaning did not trim or keep lower case and punctuation");
    CoopChat_Clean("abc\tdef", clean);
    EXPECT(strcmp(clean, "abc def") == 0, "cleaning did not turn a tab into one space between words");
    CoopChat_Clean("Caf\xC3\xA9 se\xC3\xB1or, \xC2\xBFqu\xC3\xA9 tal?", clean);
    EXPECT(strcmp(clean, "Caf\xC3\xA9 se\xC3\xB1or, \xC2\xBFqu\xC3\xA9 tal?") == 0,
           "cleaning dropped an accented letter or inverted punctuation");
    memset(longText, 'A', 60);
    longText[60] = '\0';
    CoopChat_Clean(longText, clean);
    EXPECT(strlen(clean) == COOP_CHAT_MAX, "cleaning did not keep at most COOP_CHAT_MAX characters");
    {
        int a;

        for (a = 0; a < 60; a++) {
            longText[a * 2] = (char) 0xC3; // é in UTF-8
            longText[a * 2 + 1] = (char) 0xA9;
        }
        longText[120] = '\0';
        CoopChat_Clean(longText, clean);
        EXPECT(strlen(clean) == COOP_CHAT_MAX * 2, "cleaning did not keep at most COOP_CHAT_MAX accented letters");
        memset(longText, 0, sizeof(longText));
        for (a = 0; a < COOP_CHAT_MAX - 1; a++) {
            longText[a * 2] = (char) 0xC3;
            longText[a * 2 + 1] = (char) 0xA9;
        }
        longText[(COOP_CHAT_MAX - 1) * 2] = ' ';
        longText[(COOP_CHAT_MAX - 1) * 2 + 1] = (char) 0xC3;
        longText[(COOP_CHAT_MAX - 1) * 2 + 2] = (char) 0xA9;
        longText[(COOP_CHAT_MAX - 1) * 2 + 3] = '\0';
        CoopChat_Clean(longText, clean);
        EXPECT(strlen(clean) == (COOP_CHAT_MAX - 1) * 2, "cleaning left a space before an accented letter that did not fit");
    }
    snprintf(longText, sizeof(longText), "%s", "123456789 123456789 123456789 123456789 123456789");
    CoopChat_Clean(longText, clean);
    EXPECT((strlen(clean) == COOP_CHAT_MAX) && (clean[COOP_CHAT_MAX - 1] == '8'),
           "a cut at COOP_CHAT_MAX did not keep the first characters of the last word");

    // The packet: a sender slot, a byte length, the UTF-8 text; never anything that chat cannot show.
    size = CoopChat_PacketWrite(packet, 2, "Hi there!");
    EXPECT(size == 11, "the packet size is not a header and the text");
    EXPECT(CoopChat_PacketRead(packet, size, &sender, text) && (sender == 2) && (strcmp(text, "Hi there!") == 0),
           "a good packet was not read");
    EXPECT(CoopChat_PacketWrite(packet, 4, "HI") == 0, "a packet for a sender above 3 was written");
    EXPECT(CoopChat_PacketWrite(packet, 0, "BAD\x01") == 0, "a packet with a control character was written");
    size = CoopChat_PacketWrite(packet, 1, "Caf\xC3\xA9 \xC3\xB1!");
    EXPECT(size == 11, "a packet with accents has the wrong byte size");
    EXPECT(CoopChat_PacketRead(packet, size, &sender, text) && (sender == 1) &&
               (strcmp(text, "Caf\xC3\xA9 \xC3\xB1!") == 0),
           "a packet with accents was not read");
    EXPECT(CoopChat_PacketWrite(packet, 0, " TWO") == 0, "a packet with a space at the start was written");
    EXPECT(CoopChat_PacketWrite(packet, 0, "TWO ") == 0, "a packet with a space at the end was written");
    EXPECT(CoopChat_PacketWrite(packet, 0, "A  B") == 0, "a packet with two spaces between words was written");
    packet[0] = 0;
    packet[1] = 2;
    packet[2] = 'H';
    packet[3] = 'I';
    EXPECT(!CoopChat_PacketRead(packet, 3, &sender, text), "a packet one byte short was read");
    EXPECT(!CoopChat_PacketRead(packet, 5, &sender, text), "a packet with a byte left over was read");
    packet[1] = 0;
    EXPECT(!CoopChat_PacketRead(packet, 2, &sender, text), "an empty message was read");
    packet[1] = 3;
    packet[2] = ' ';
    packet[3] = 'A';
    packet[4] = 'B';
    EXPECT(!CoopChat_PacketRead(packet, 5, &sender, text), "a leading space was read");
    packet[1] = 2;
    packet[2] = 'H';
    packet[3] = 'I';
    packet[0] = 4;
    EXPECT(!CoopChat_PacketRead(packet, 4, &sender, text), "a packet with sender above 3 was read");
    packet[0] = 0;
    packet[1] = 3;
    packet[2] = 'H';
    packet[3] = '\0';
    packet[4] = 'I';
    EXPECT(!CoopChat_PacketRead(packet, 5, &sender, text), "a packet with a zero byte in the text was read");

    // Host to all, a client to the host and through it to the other client; the sender's own line is stored once.
    EXPECT(!CoopChat_Send(hostChat, HOST->session, "   ", sNet.now), "spaces were sent");
    EXPECT(!CoopChat_Send(hostChat, NULL, "HI", sNet.now), "a message was sent with no session");
    EXPECT(CoopChat_Count(hostChat) == 0, "a message that was not sent made a line");
    EXPECT(CoopChat_Send(hostChat, HOST->session, " Hello fox! ", sNet.now), "the host could not send");
    Run(500);
    EXPECT(CoopChat_Count(hostChat) == 1 && Chat_Has(hostChat, 0, "Hello fox!"), "the host's own line is wrong");
    EXPECT(CoopChat_Count(aChat) == 1 && Chat_Has(aChat, 0, "Hello fox!"), "the host's message did not reach player 2");
    EXPECT(CoopChat_Count(bChat) == 1 && Chat_Has(bChat, 0, "Hello fox!"), "the host's message did not reach player 3");
    CoopChat_TimeText(CoopChat_At(hostChat, 0), stamp, sizeof(stamp));
    EXPECT((strlen(stamp) == 5) && (stamp[2] == ':'), "a chat line has no clock time");
    {
        uint8_t r1;
        uint8_t g1;
        uint8_t b1;
        uint8_t r2;
        uint8_t g2;
        uint8_t b2;

        CoopChat_PlayerColor(0, &r1, &g1, &b1);
        CoopChat_PlayerColor(1, &r2, &g2, &b2);
        EXPECT((r1 != r2) || (g1 != g2) || (b1 != b2), "two players have the same chat color");
        CoopChat_PlayerColor(0, &r2, &g2, &b2);
        EXPECT((r1 == r2) && (g1 == g2) && (b1 == b2), "a player's chat color is not stable");
    }
    EXPECT(CoopChat_Send(aChat, A->session, "hi there", sNet.now), "player 2 could not send");
    Run(500);
    EXPECT(CoopChat_Count(aChat) == 2 && Chat_Has(aChat, 1, "hi there"), "player 2's own line is wrong");
    EXPECT(CoopChat_Count(hostChat) == 2 && Chat_Has(hostChat, 1, "hi there"), "the host did not get player 2's message");
    EXPECT(CoopChat_Count(bChat) == 2 && Chat_Has(bChat, 1, "hi there"),
           "the host did not pass player 2's message to player 3");
    EXPECT(CoopChat_Send(bChat, B->session, "from b", sNet.now), "player 3 could not send");
    Run(500);
    EXPECT(CoopChat_Count(hostChat) == 3 && Chat_Has(hostChat, 2, "from b"), "the host did not get player 3's message");
    EXPECT(CoopChat_Count(aChat) == 3 && Chat_Has(aChat, 2, "from b"),
           "the host did not pass player 3's message to player 2");
    EXPECT(CoopChat_Count(bChat) == 3 && Chat_Has(bChat, 2, "from b"), "player 3's own line is wrong");

    // Speakers: the session's name, else the player slot.
    CoopChat_Speaker(HOST->session, 0, who, sizeof(who));
    EXPECT(strcmp(who, "CAPTAIN") == 0, "the host's name is not its speaker label");
    CoopChat_Speaker(A->session, 1, who, sizeof(who));
    EXPECT(strcmp(who, "SAM!") == 0, "player 2's name is not its speaker label");
    CoopChat_Speaker(B->session, 2, who, sizeof(who));
    EXPECT(strcmp(who, "P3") == 0, "a player with no name is not P3");
    EXPECT(strcmp(CoopChat_At(hostChat, 0)->speaker, "CAPTAIN") == 0 &&
               strcmp(CoopChat_At(hostChat, 1)->speaker, "SAM!") == 0 &&
               strcmp(CoopChat_At(hostChat, 2)->speaker, "P3") == 0,
           "the speaker is not stored with the line");

    // What does not fit: on the host a client's message with another slot as sender.
    size = CoopChat_PacketWrite(packet, 2, "FORGED");
    CoopChat_Message(hostChat, HOST->session, 0, packet, size, sNet.now); // peer 0 is slot 1, not 2
    EXPECT(CoopChat_Count(hostChat) == 3, "the host took a client's message with another slot as sender");
    size = CoopChat_PacketWrite(packet, 0, "from host");
    CoopChat_Message(&sChats[1], A->session, 0, packet, size, sNet.now);
    EXPECT(CoopChat_Count(aChat) == 4 && Chat_Has(aChat, 0, "from host"), "a client did not take the host's message");
    size = CoopChat_PacketWrite(packet, 1, "ECHO");
    CoopChat_Message(&sChats[1], A->session, 0, packet, size, sNet.now); // A's own slot
    CoopChat_Message(&sChats[1], A->session, 1, packet, size, sNet.now); // not from the host
    EXPECT(CoopChat_Count(aChat) == 4, "a client took its own slot or a message not from the host");
    size = CoopChat_PacketWrite(packet, 0, "NOT FROM HOST");
    CoopChat_Message(&sChats[1], A->session, 1, packet, size, sNet.now);
    EXPECT(CoopChat_Count(aChat) == 4, "a client took a message from a peer that is not the host");
    CoopMenu_Leave(A);
    Run(500);
    EXPECT(strcmp(CoopChat_At(hostChat, 1)->speaker, "SAM!") == 0, "a line lost its speaker when its player left");

    // The history keeps the newest COOP_CHAT_HISTORY lines.
    CoopChat_Reset(hostChat);
    t0 = sNet.now;
    for (i = 0; i < COOP_CHAT_HISTORY + 2; i++) {
        char message[16];

        snprintf(message, sizeof(message), "LINE %d", (int) i);
        EXPECT(CoopChat_Send(hostChat, HOST->session, message, t0 + (uint32_t) i), "a line could not be sent");
    }
    EXPECT(CoopChat_Count(hostChat) == COOP_CHAT_HISTORY, "the history did not stop at COOP_CHAT_HISTORY lines");
    EXPECT(strcmp(CoopChat_At(hostChat, 0)->text, "LINE 2") == 0, "the oldest line kept is wrong");
    EXPECT(strcmp(CoopChat_At(hostChat, COOP_CHAT_HISTORY - 1)->text, "LINE 9") == 0, "the newest line is wrong");

    // The game's screen: the last two messages, wrapped to the text width, for COOP_CHAT_SHOW_MS. The first line of a
    // message carries its speaker slot and the byte count of "NAME: " for the speaker's color.
    CoopChat_Reset(hostChat);
    t0 = 1000;
    CoopChat_Send(hostChat, HOST->session, "First", t0);
    CoopChat_Send(hostChat, HOST->session, "Second", t0 + 1000);
    n = CoopChat_ScreenLines(hostChat, t0 + 2000, lines, COOP_CHAT_SCREEN_LINES);
    EXPECT(n == 2 && strcmp(lines[0].text, "CAPTAIN: First") == 0 &&
               strcmp(lines[1].text, "CAPTAIN: Second") == 0,
           "the screen lines are not the two messages with their speaker");
    EXPECT((lines[0].sender == 0) && (lines[0].speakerBytes == strlen("CAPTAIN") + 2) &&
               (lines[1].sender == 0) && (lines[1].speakerBytes == strlen("CAPTAIN") + 2),
           "the screen line does not carry its speaker color span");
    CoopChat_Send(hostChat, HOST->session, "Third", t0 + 2000);
    n = CoopChat_ScreenLines(hostChat, t0 + 2100, lines, COOP_CHAT_SCREEN_LINES);
    EXPECT(n == 2 && strcmp(lines[0].text, "CAPTAIN: Second") == 0 &&
               strcmp(lines[1].text, "CAPTAIN: Third") == 0,
           "the screen shows more than the last two messages");
    n = CoopChat_ScreenLines(hostChat, t0 + COOP_CHAT_SHOW_MS + 500, lines, COOP_CHAT_SCREEN_LINES);
    EXPECT(n == 2 && strcmp(lines[0].text, "CAPTAIN: Second") == 0 &&
               strcmp(lines[1].text, "CAPTAIN: Third") == 0,
           "an old message stayed or a new one went");
    n = CoopChat_ScreenLines(hostChat, t0 + 1000 + COOP_CHAT_SHOW_MS + 1, lines, COOP_CHAT_SCREEN_LINES);
    EXPECT(n == 1 && strcmp(lines[0].text, "CAPTAIN: Third") == 0, "the second message left too soon");
    n = CoopChat_ScreenLines(hostChat, t0 + 2000 + COOP_CHAT_SHOW_MS + 1, lines, COOP_CHAT_SCREEN_LINES);
    EXPECT(n == 0, "a message stayed past COOP_CHAT_SHOW_MS");
    CoopChat_Reset(hostChat);
    CoopChat_Send(hostChat, HOST->session, "123456789012345678901234567890123456789012345678", t0);
    n = CoopChat_ScreenLines(hostChat, t0 + 100, lines, COOP_CHAT_SCREEN_LINES);
    EXPECT(n == 2 && (lines[0].text[0] != '\0') && (lines[1].text[0] != '\0'),
           "a message as long as COOP_CHAT_MAX did not wrap into two lines");
    EXPECT(strstr(lines[0].text, "CAPTAIN: 1234567890") == lines[0].text, "the first wrapped line is wrong");
    EXPECT((lines[0].speakerBytes == strlen("CAPTAIN") + 2) && (lines[1].speakerBytes == 0),
           "the wrapped continuation line has a speaker span or the first line lost it");
    CoopChat_Reset(hostChat);
    CoopChat_Send(hostChat, HOST->session, "Caf\xC3\xA9 se\xC3\xB1or, \xC2\xBFqu\xC3\xA9 tal?", t0);
    n = CoopChat_ScreenLines(hostChat, t0 + 100, lines, COOP_CHAT_SCREEN_LINES);
    EXPECT((n == 1) && (strcmp(lines[0].text, "CAPTAIN: Caf\xC3\xA9 se\xC3\xB1or, \xC2\xBFqu\xC3\xA9 tal?") == 0),
           "accented letters did not stay whole in the screen lines");

    // A long message with two digit groups and a wide 8-letter name fits in two lines without losing text.
    Menus_Close();
    Menus_Init(0);
    CoopMenu_Init(&sMenus[0], &sChatBackend);
    CoopChat_Reset(&sChats[0]);
    CoopMenu_SetName(HOST, "wwwwwwww");
    Start_Host();
    CoopChat_Send(hostChat, HOST->session, "12345678901234567890123456 123456789012345678901", t0);
    n = CoopChat_ScreenLines(hostChat, t0 + 100, lines, COOP_CHAT_SCREEN_LINES);
    EXPECT(n == 2 && strcmp(lines[0].text, "WWWWWWWW: 1234567890123456789012345") == 0 &&
               strcmp(lines[1].text, "6 123456789012345678901") == 0,
           "a long message with two digit groups lost text or wrapped wrong");

    CoopChat_Reset(hostChat);
    EXPECT(CoopChat_Count(hostChat) == 0, "Reset left lines behind");
    Menus_Close();

    // Shared target callout (follow-up item 6): packet, host relay, notice line, stored target, expiry and forged
    // messages.
    {
        uint8_t actor = 0xFF;
        uint8_t packetCallout[COOP_CHAT_CALLOUT_PACKET_SIZE];
        uint16_t csize;
        uint32_t tHost;
        uint32_t tA;

        Menus_Init(0);
        for (i = 0; i < MENUS; i++) {
            CoopMenu_Init(&sMenus[i], &sChatBackend);
            CoopChat_Reset(&sChats[i]);
        }
        Start_Host();
        Join(A);
        Join(B);
        Run(500);
        EXPECT(CoopChat_CalloutPacketWrite(packetCallout, 0, 59) == COOP_CHAT_CALLOUT_PACKET_SIZE,
               "a callout packet was not written");
        EXPECT(CoopChat_CalloutPacketRead(packetCallout, COOP_CHAT_CALLOUT_PACKET_SIZE, &sender, &actor) &&
                   (sender == 0) && (actor == 59),
               "a callout packet was not read");
        EXPECT(CoopChat_CalloutPacketWrite(packetCallout, 4, 0) == 0 &&
                   CoopChat_CalloutPacketWrite(packetCallout, 0, 60) == 0,
               "a bad callout packet was written");
        packetCallout[0] = 0;
        packetCallout[1] = 60;
        EXPECT(!CoopChat_CalloutPacketRead(packetCallout, 2, &sender, &actor),
               "a callout packet with actor 60 was read");
        packetCallout[1] = 5;
        EXPECT(!CoopChat_CalloutPacketRead(packetCallout, 1, &sender, &actor),
               "a short callout packet was read");
        EXPECT(!CoopChat_SendCallout(hostChat, NULL, 5, sNet.now), "a callout was sent with no session");
        EXPECT(!CoopChat_SendCallout(hostChat, HOST->session, 60, sNet.now),
               "a callout for an actor past gActors was sent");
        EXPECT(CoopChat_Count(hostChat) == 0, "a callout that was not sent made a line");
        tHost = sNet.now;
        EXPECT(CoopChat_SendCallout(hostChat, HOST->session, 7, tHost), "the host could not call out");
        Run(500);
        EXPECT(Chat_Has(hostChat, 0, COOP_CHAT_CALLOUT_TEXT) && Chat_Has(aChat, 0, COOP_CHAT_CALLOUT_TEXT) &&
                   Chat_Has(bChat, 0, COOP_CHAT_CALLOUT_TEXT),
               "the host's callout did not reach everyone");
        EXPECT(CoopChat_CalloutIsActor(hostChat, 7, 0) && CoopChat_CalloutIsActor(aChat, 7, 0) &&
                   CoopChat_CalloutIsActor(bChat, 7, 0),
               "the host's callout did not mark actor 7");
        EXPECT(!CoopChat_CalloutIsActor(hostChat, 7, 1) && !CoopChat_CalloutIsActor(hostChat, 8, 0),
               "a callout matched the wrong sender or actor");
        tA = sNet.now;
        EXPECT(CoopChat_SendCallout(aChat, A->session, 12, tA), "player 2 could not call out");
        Run(500);
        EXPECT(Chat_Has(hostChat, 1, COOP_CHAT_CALLOUT_TEXT) && Chat_Has(aChat, 1, COOP_CHAT_CALLOUT_TEXT) &&
                   Chat_Has(bChat, 1, COOP_CHAT_CALLOUT_TEXT),
               "player 2's callout did not reach everyone");
        EXPECT(CoopChat_CalloutForSender(hostChat, 1, &actor) && (actor == 12) &&
                   CoopChat_CalloutForSender(bChat, 1, &actor) && (actor == 12),
               "player 2's callout is not stored");
        EXPECT(!CoopChat_CalloutForSender(hostChat, 2, &actor), "an idle sender has a callout");
        CoopChat_TickCallouts(hostChat, tHost + COOP_CHAT_CALLOUT_SHOW_MS - 1);
        EXPECT(CoopChat_CalloutIsActor(hostChat, 7, 0), "a callout ended early");
        CoopChat_TickCallouts(hostChat, sNet.now + COOP_CHAT_CALLOUT_SHOW_MS);
        EXPECT(!CoopChat_CalloutIsActor(hostChat, 7, 0) && !CoopChat_CalloutForSender(hostChat, 1, &actor),
               "a callout stayed past its time");
        {
            int32_t before = CoopChat_Count(hostChat);

            csize = CoopChat_CalloutPacketWrite(packetCallout, 3, 4);
            CoopChat_CalloutMessage(hostChat, HOST->session, 0, packetCallout, csize, sNet.now);
            EXPECT(CoopChat_Count(hostChat) == before && !CoopChat_CalloutForSender(hostChat, 3, &actor),
                   "the host took a forged callout");
        }
        CoopChat_Reset(aChat);
        {
            int32_t before = CoopChat_Count(aChat);

            csize = CoopChat_CalloutPacketWrite(packetCallout, 1, 4);
            CoopChat_CalloutMessage(aChat, A->session, 0, packetCallout, csize, sNet.now);
            CoopChat_CalloutMessage(aChat, A->session, 1, packetCallout, csize, sNet.now);
            EXPECT(CoopChat_Count(aChat) == before && !CoopChat_CalloutForSender(aChat, 1, &actor),
                   "a client took its own forged callout or one not from the host");
        }
        Menus_Close();
    }
}

// #258: what the game was handed as each player's name, by the menu that ticked; a call outside a tick (a session
// ending in Leave) counts as handed to sPlayerNamesOutside.
static char sPlayerNamesGot[MENUS][COOP_SESSION_PLAYERS][COOP_NAME_MAX + 1];
static uint32_t sPlayerNamesOutside;

static void PlayerNames_Got(int32_t player, const char* name) {
    EXPECT(player >= 0 && player < COOP_SESSION_PLAYERS, "names handed for a player slot that cannot be");
    EXPECT(name != NULL && strlen(name) <= COOP_NAME_MAX, "a name handed that is too long");
    if (sTicking == NOT_TICKING) {
        sPlayerNamesOutside++;
        EXPECT(name[0] == '\0', "a name handed outside a tick");
        return;
    }
    snprintf(sPlayerNamesGot[sTicking][player], sizeof(sPlayerNamesGot[sTicking][player]), "%s", name);
}

static const CoopMenuBackend sPlayerNamesBackend = { Sim_Host,       Sim_Connect, Sim_Port,       Id_Test,
                                                     Level_FromGame, Level_Enter, Session_Ended,  Sync_Message,
                                                     Sync_Waiting,   NULL,        PlayerNames_Got };

static void Test_PlayerNames(void) {
    const CoopMenuView* v;
    int i;

    sScenario = "names";
    Menus_Init(0);
    for (i = 0; i < MENUS; i++) {
        CoopMenu_Init(&sMenus[i], &sPlayerNamesBackend);
    }
    memset(sPlayerNamesGot, 0, sizeof(sPlayerNamesGot));
    sPlayerNamesOutside = 0;
    CoopMenu_SetName(HOST, " Captain Fox");
    CoopMenu_SetName(A, "sam!");
    CoopMenu_SetName(B, "");
    Start_Host();
    Join(A);
    Join(B);
    Run(500);
    for (i = 0; i < 3; i++) {
        EXPECT(strcmp(sPlayerNamesGot[i][0], "CAPTAIN") == 0, "a game was not handed the host's name");
        EXPECT(strcmp(sPlayerNamesGot[i][1], "SAM!") == 0, "a game was not handed player 2's name");
        EXPECT(sPlayerNamesGot[i][2][0] == '\0' && sPlayerNamesGot[i][3][0] == '\0',
               "a game was handed a name nobody typed");
    }
    v = View(B);
    Expect_Has(v->players[0].text, "Player 1: CAPTAIN, Fox", "the host's line does not carry its name");
    Expect_Has(v->players[1].text, "Player 2: SAM!, no character", "player 2's line does not carry its name");
    Expect_Has(v->players[2].text, "Player 3 (you): no character", "a line without a name changed");
    v = View(HOST);
    Expect_Has(v->players[1].text, "Player 2: SAM!", "the host does not show player 2's name");

    // A name set during a session is for the next one.
    CoopMenu_SetName(A, "other");
    Run(500);
    EXPECT(strcmp(sPlayerNamesGot[0][1], "SAM!") == 0, "a name changed in the middle of a session");

    // Gone with its player, and with the session.
    CoopMenu_Leave(A);
    Run(500);
    EXPECT(sPlayerNamesGot[0][1][0] == '\0' && sPlayerNamesGot[2][1][0] == '\0', "a name stayed after its player left");
    EXPECT(sPlayerNamesOutside == COOP_SESSION_PLAYERS, "leaving did not hand the game empty names");
    Menus_Close();
    EXPECT(sPlayerNamesOutside == 3 * COOP_SESSION_PLAYERS, "the session's end did not hand the game empty names");
}

static void Survive_Init(void) {
    int i;

    Menus_Init(20);
    for (i = 0; i < MENUS; i++) {
        CoopMenu_Init(&sMenus[i], &sSurviveBackend);
    }
}

// The session survives: a desync, a connection that drops and comes back, and one that stays away.
static void Test_Survive(void) {
    const CoopMenuView* v;

    sScenario = "survive";

    // The games parted (what sync tells the session): one line on both, the window once, the game told to stop its
    // lockstep, and the level again from the host's level start.
    Survive_Init();
    Start_Host();
    Join(A);
    Pick(A, FALCO);
    EXPECT(CoopMenu_Start(HOST), "Start did nothing");
    Run(500);
    EXPECT(CoopSession_Id(HOST->session) == TEST_SESSION_ID && CoopSession_Id(A->session) == TEST_SESSION_ID,
           "the session has no id, or the client did not get it");
    EXPECT(CoopSession_Recover(HOST->session, COOP_RECOVER_DESYNC, sNet.now), "the session would not recover");
    sTicking = 0;
    CoopMenu_Tick(HOST, sNet.now);
    sTicking = NOT_TICKING;
    v = View(HOST);
    Expect_Has(v->message, "The games parted. Starting the level again together.", "the host is not told");
    EXPECT(sRecovers[0] == 1, "the host's game was not told to stop");
    Run(500);
    v = View(A);
    Expect_Has(v->message, "The games parted. Starting the level again together.", "the client is not told");
    Expect_Has(v->level, "The level has started", "the client's level line is stuck in the recovery");
    EXPECT(sRecovers[1] == 1 && sEnters[0] == 2 && sEnters[1] == 2 && sEntered[1].run == 2 && sSessionsEnded == 0,
           "the level did not start again on both");
    EXPECT(CoopMenu_WantsEyes(HOST) && !CoopMenu_WantsEyes(HOST) && CoopMenu_WantsEyes(A) && !CoopMenu_WantsEyes(A),
           "the windows did not come up, once");
    EXPECT(View(HOST)->phase == COOP_MENU_HOSTING && View(A)->phase == COOP_MENU_JOINED, "a session ended");

    // The connection drops for longer than the time-out and comes back: the host keeps the player's slot and says
    // so, the client goes back by itself with the session id, and the level starts again.
    sNet.cut = true;
    Run(COOP_MENU_TIMEOUT_MS + 1000);
    v = View(HOST);
    EXPECT(v->phase == COOP_MENU_HOSTING && sSessionsEnded == 0, "the host ended its session over a lost connection");
    Expect_Has(v->message, "Player 2 lost the connection. Waiting for it to come back (15 s)", "the host is not told");
    Expect_Has(v->level, "Waiting for the level to start again", "the host's level line does not say so");
    Expect_Has(v->players[1].text, "Falco", "the lost player's character was not kept");
    v = View(A);
    EXPECT(v->phase == COOP_MENU_CONNECTING, "the client did not try to come back");
    Expect_Has(v->status, "Coming back to sim:45000", "the client's status does not say so");
    Expect_Has(v->message, "The connection to the host was lost. Trying to come back", "the client is not told");
    EXPECT(sRecovers[0] == 2 && sRecovers[1] == 2, "a game was not told to stop its lockstep");
    EXPECT(CoopMenu_WantsEyes(HOST) && CoopMenu_WantsEyes(A), "the windows did not come up");
    sNet.cut = false;
    Run(1500);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_JOINED && sSessionsEnded == 0, "the client did not get back in");
    Expect_Has(v->status, "as player 2", "the client is not the player it was");
    Expect_Has(v->level, "The level has started", "the client's level line is stuck");
    EXPECT(sEnters[0] == 3 && sEnters[1] == 3 && sEntered[0].run == 3 && sEntered[1].run == 3 &&
               sEntered[1].roster[1] == FALCO,
           "the level did not start again for the player who came back");
    EXPECT(View(HOST)->phase == COOP_MENU_HOSTING, "the host lost its session");

    // The connection drops and stays away: the client gives up when it reaches nobody, the host when the wait is
    // over, and each says how it lost the other, as before.
    sNet.cut = true;
    Run(COOP_MENU_TIMEOUT_MS + 1000);
    EXPECT(View(A)->phase == COOP_MENU_CONNECTING && View(HOST)->phase == COOP_MENU_HOSTING, "nobody waited");
    Run(COOP_MENU_TIMEOUT_MS + 500);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_IDLE, "the client still tries to come back");
    Expect_Has(v->message, "timed out", "the client does not say how it lost the host");
    Run(COOP_SESSION_REJOIN_MS);
    v = View(HOST);
    EXPECT(v->phase == COOP_MENU_IDLE, "the host still waits");
    Expect_Has(v->message, "Player 2 left, so the session is over", "the host is not told");
    EXPECT(sSessionsEnded == 2 && sEnters[0] == 3, "the sessions did not end once each, or a level started for nobody");
    sNet.cut = false;
    Menus_Close();

    // The host goes without a word in a level (no handover here): the client tries to come back, reaches nobody,
    // and says that the host closed. Leave works while it tries.
    Survive_Init();
    Start_Host();
    Join(A);
    Pick(A, FALCO);
    EXPECT(CoopMenu_Start(HOST), "Start did nothing");
    Run(500);
    CoopMenu_Leave(HOST);
    Run(500);
    EXPECT(View(A)->phase == COOP_MENU_CONNECTING && sSessionsEnded == 1, "the client did not try to come back");
    CoopMenu_Leave(A);
    EXPECT(View(A)->phase == COOP_MENU_IDLE && sSessionsEnded == 2, "Leave did not end the try");
    Menus_Close();
    Survive_Init();
    Start_Host();
    Join(A);
    Pick(A, FALCO);
    EXPECT(CoopMenu_Start(HOST), "Start did nothing");
    Run(500);
    CoopMenu_Leave(HOST);
    Run(COOP_MENU_TIMEOUT_MS + 1000);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_IDLE && sSessionsEnded == 2, "the client still tries to come back");
    Expect_Has(v->message, "closed the connection", "the client does not say how it lost the host");
    Menus_Close();

    // Before the level nobody comes back: a client that loses its host there is out.
    Survive_Init();
    Start_Host();
    Join(A);
    sNet.cut = true;
    Run(COOP_MENU_TIMEOUT_MS + 1000);
    EXPECT(View(A)->phase == COOP_MENU_IDLE && View(HOST)->phase == COOP_MENU_HOSTING, "a lobby tried to recover");
    EXPECT(sRecovers[0] == 0 && sRecovers[1] == 0, "a game was told of a recovery in the lobby");
    sNet.cut = false;
    Menus_Close();
}

// A connection that drops for longer than the time-out in a game that resumes: the host keeps the slot and starts nothing
// again, the client's game keeps its lockstep standing while it comes back, and the host's game is asked to go on.
static void Test_Resume(void) {
    const CoopMenuView* v;
    int i;

    sScenario = "resume";
    Menus_Init(20);
    for (i = 0; i < MENUS; i++) {
        CoopMenu_Init(&sMenus[i], &sResumeBackend);
    }
    sResumeCalls = 0;
    sResumeAnswer = true;
    Start_Host();
    Join(A);
    Pick(A, FALCO);
    EXPECT(CoopMenu_Start(HOST), "Start did nothing");
    Run(500);
    sNet.cut = true;
    Run(COOP_MENU_TIMEOUT_MS + 1000);
    v = View(HOST);
    EXPECT(v->phase == COOP_MENU_HOSTING && sSessionsEnded == 0, "the host ended its session over a lost connection");
    Expect_Has(v->message, "Player 2 lost the connection. Waiting for it to come back (30 s).", "the host is not told");
    Expect_Has(v->players[1].text, "Falco", "the lost player's character was not kept");
    EXPECT(sRecovers[0] == 0 && sRecovers[1] == 0 && sEnters[0] == 1, "something stopped or started again at the loss");
    v = View(A);
    EXPECT(v->phase == COOP_MENU_CONNECTING, "the client did not try to come back");
    Expect_Has(v->message, "The connection to the host was lost. Trying to come back", "the client is not told");
    sNet.cut = false;
    Run(1500);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_JOINED && sSessionsEnded == 0, "the client did not get back in");
    Expect_Has(v->status, "as player 2", "the client is not the player it was");
    EXPECT(sResumeCalls == 1 && sResumePeer == 0, "the host's game was not asked to go on, once");
    EXPECT(sRecovers[0] == 0 && sRecovers[1] == 0 && sEnters[0] == 1 && sEnters[1] == 1,
           "a game stopped lockstep, or the level started again, though the player came back into it");
    Expect_Has(View(HOST)->message, "Player 2 is back", "the host is not told that the player is back");
    // An outage of twice the time-out: the first try to come back reaches nobody and ends, and the client tries again
    // while the host keeps the slot (30 s), instead of giving up after one.
    sNet.cut = true;
    Run(2 * COOP_MENU_TIMEOUT_MS + 2000);
    EXPECT(View(A)->phase == COOP_MENU_CONNECTING && sSessionsEnded == 0, "the client gave up after one try");
    sNet.cut = false;
    Run(2500);
    EXPECT(View(A)->phase == COOP_MENU_JOINED && sSessionsEnded == 0 && sResumeCalls == 2,
           "the client did not get back in on its second try");
    // A game that cannot go on where it was: the level starts again, from the host's state.
    sResumeAnswer = false;
    sNet.cut = true;
    Run(COOP_MENU_TIMEOUT_MS + 1000);
    sNet.cut = false;
    Run(2500);
    EXPECT(sResumeCalls == 3 && sEnters[0] == 2 && sEnters[1] == 2 && sSessionsEnded == 0,
           "the level did not start again when the game could not go on");
    Expect_Has(View(A)->message, "could not go on where it was", "the client is told of a player nobody is");
    // The wait ends: nobody is left, and the session is over, as before.
    sNet.cut = true;
    Run(COOP_MENU_TIMEOUT_MS + 1000);
    Run(COOP_SESSION_RESUME_MS);
    v = View(HOST);
    EXPECT(v->phase == COOP_MENU_IDLE, "the host still waits");
    Expect_Has(v->message, "Player 2 left, so the session is over", "the host is not told");
    sNet.cut = false;
    Menus_Close();
}

static void Bad_HostRelay(const char* server, const char* room, const char* needle) {
    int calls = sRelay.hostCalls;

    EXPECT(!CoopMenu_HostRelay(HOST, server, room), "a bad relay host input was taken");
    EXPECT(sRelay.hostCalls == calls, "a bad relay host input reached the transport");
    EXPECT(View(HOST)->phase == COOP_MENU_IDLE, "a bad relay host input left the idle phase");
    Expect_Has(View(HOST)->message, needle, "the message does not say what is wrong");
}

static void Bad_JoinRelay(const char* server, const char* room, const char* needle) {
    int calls = sRelay.connectCalls;

    EXPECT(!CoopMenu_JoinRelay(A, server, room, sNet.now), "a bad relay join input was taken");
    EXPECT(sRelay.connectCalls == calls, "a bad relay join input reached the transport");
    EXPECT(View(A)->phase == COOP_MENU_IDLE, "a bad relay join input left the idle phase");
    Expect_Has(View(A)->message, needle, "the message does not say what is wrong");
}

static void Test_RelayBadInput(void) {
    static const char* const badServers[] = { "", NULL, "   ", ":", "relay.sim:", ":46464", "relay.sim:0",
                                              "relay.sim:65536", "relay.sim:abc", "relay.sim:1:2",
                                              "two words:46464", "relay.sim:99999999999999999999" };
    static const char* const badRooms[] = { "", NULL, "ABC", "ABCDEFG", "ABCDEFGHI", "ABCDEFG!", "ABCDEFG_",
                                            "ABCDEFG-" };
    size_t i;

    sScenario = "relay_bad_input";
    Menus_Init(0);
    for (i = 0; i < sizeof(badServers) / sizeof(badServers[0]); i++) {
        Bad_HostRelay(badServers[i], "ABCD2345", "relay server");
        Bad_JoinRelay(badServers[i], "ABCD2345", "relay server");
    }
    for (i = 0; i < sizeof(badRooms) / sizeof(badRooms[0]); i++) {
        Bad_HostRelay(SIM_RELAY_SERVER, badRooms[i], "room code");
        Bad_JoinRelay(SIM_RELAY_SERVER, badRooms[i], "room code");
    }

    sRelay.failHost = true;
    EXPECT(!CoopMenu_HostRelay(HOST, SIM_RELAY_SERVER, "ABCD2345"), "relay hosting reported success with no transport");
    EXPECT(View(HOST)->phase == COOP_MENU_IDLE, "no relay transport left the idle phase");
    Expect_Has(View(HOST)->message, "relay.sim:46464", "the message does not name the relay server");
    sRelay.failHost = false;

    sRelay.failConnect = true;
    EXPECT(!CoopMenu_JoinRelay(A, SIM_RELAY_SERVER, "ABCD2345", sNet.now),
           "relay joining reported success with no transport");
    EXPECT(View(A)->phase == COOP_MENU_IDLE, "no relay transport left the idle phase");
    Expect_Has(View(A)->message, "relay.sim:46464", "the message does not name the relay server");
    sRelay.failConnect = false;

    {
        CoopMenu m;

        CoopMenu_Init(&m, &sSurviveBackend); // no relay functions in this backend
        EXPECT(!CoopMenu_HostRelay(&m, SIM_RELAY_SERVER, "ABCD2345"), "hosting started with no relay backend");
        Expect_Has(View(&m)->message, "no relay support", "the menu does not say the build has no relay support");
        EXPECT(!CoopMenu_JoinRelay(&m, SIM_RELAY_SERVER, "ABCD2345", sNet.now),
               "joining started with no relay backend");
        Expect_Has(View(&m)->message, "no relay support", "the menu does not say the build has no relay support");
    }
}

static void Test_RelayHostJoin(void) {
    const CoopMenuView* v;

    sScenario = "relay_host_join";
    Menus_Init(0);
    EXPECT(CoopMenu_HostRelay(HOST, "  relay.sim  ", "abcd-2345"), "relay hosting did not start");
    EXPECT(sRelay.hostCalls == 1 && strcmp(sRelay.hostServer, SIM_RELAY_SERVER) == 0 &&
               sRelay.hostPort == COOP_RELAY_DEFAULT_PORT && strcmp(sRelay.hostRoom, "ABCD2345") == 0,
           "the relay host input did not reach the transport parsed and normalized");
    EXPECT(sNet.lastTimeoutMs == COOP_MENU_TIMEOUT_MS, "the host's relay transport did not get the menu's time-out");
    v = View(HOST);
    EXPECT(v->phase == COOP_MENU_HOSTING && v->relay, "the host is not hosting through a relay");
    Expect_Has(v->status, "Hosting room ABCD-2345 via relay relay.sim:46464, 1 of 4 players.",
               "the relay host status is wrong");
    EXPECT(strcmp(v->room, "ABCD-2345") == 0, "the host view does not show the room code");
    sRelay.ready = false;
    v = View(HOST);
    Expect_Has(v->status, "Waiting for the relay server relay.sim:46464 to answer (room ABCD-2345)...",
               "the host does not say that it waits for the relay server");
    EXPECT(strcmp(v->room, "ABCD-2345") == 0, "the waiting host does not show the room code");
    sRelay.ready = true;

    EXPECT(CoopMenu_JoinRelay(A, "relay.sim:46001", "ABCD 2345", sNet.now), "relay joining did not start");
    EXPECT(sRelay.connectCalls == 1 && strcmp(sRelay.connectServer, SIM_RELAY_SERVER) == 0 &&
               sRelay.connectPort == 46001 && strcmp(sRelay.connectRoom, "ABCD2345") == 0,
           "the relay join input did not reach the transport parsed and normalized");
    EXPECT(sNet.lastTimeoutMs == COOP_MENU_TIMEOUT_MS, "the client's relay transport did not get the menu's time-out");
    v = View(A);
    EXPECT(v->phase == COOP_MENU_CONNECTING && v->relay, "the client is not connecting through a relay");
    Expect_Has(v->status, "Connecting to room ABCD-2345 via relay relay.sim:46001...",
               "the relay connecting status is wrong");
    EXPECT(strcmp(v->room, "ABCD-2345") == 0, "the client view does not show the room code");

    Run(500);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_JOINED, "the relay client did not get in");
    Expect_Has(v->status, "In the session via relay relay.sim:46001 as player 2 (room ABCD-2345).",
               "the relay joined status is wrong");
    Expect_Has(v->invite, "Join my Starship Co-op room ABCD-2345 on relay relay.sim:46001",
               "the client's invite text is wrong");
    Expect_Has(View(HOST)->invite, "Join my Starship Co-op room ABCD-2345 on relay relay.sim:46464",
               "the host's invite text is wrong");
    Expect_Has(View(HOST)->status, "2 of 4 players.", "the relay host does not count the client");

    CoopMenu_Leave(HOST);
    v = View(HOST);
    EXPECT(v->phase == COOP_MENU_IDLE && !v->relay && v->room[0] == '\0', "leaving did not clear the relay state");
    Expect_Has(v->status, "Not in a session.", "the status after a relay session is wrong");
    // Follow-up item 2: after the host left, the client can take the same relay room over as host.
    Run(500);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_IDLE && v->canRehost && strcmp(v->rehostRoom, "ABCD-2345") == 0,
           "the idle client cannot take over the relay room");
    EXPECT(CoopMenu_TakeOverHost(A), "taking over the relay room did not start");
    EXPECT(sRelay.hostCalls == 2 && strcmp(sRelay.hostRoom, "ABCD2345") == 0,
           "the takeover did not host the same room on the relay");
    v = View(A);
    EXPECT(v->phase == COOP_MENU_HOSTING && v->relay && strcmp(v->room, "ABCD-2345") == 0,
           "the client is not hosting the taken-over room");
    EXPECT(!CoopMenu_TakeOverHost(A), "a session that is not idle took over a room");
    CoopMenu_Leave(A);
    Menus_Close();
}

static void Test_RelayRejoin(void) {
    const CoopMenuView* v;
    int i;

    sScenario = "relay_rejoin";
    Menus_Init(20);
    for (i = 0; i < MENUS; i++) {
        CoopMenu_Init(&sMenus[i], &sResumeBackend);
    }
    sResumeCalls = 0;
    sResumeAnswer = true;
    EXPECT(CoopMenu_HostRelay(HOST, SIM_RELAY_SERVER, "FLYRNET1"), "relay hosting did not start");
    EXPECT(CoopMenu_JoinRelay(A, SIM_RELAY_SERVER, "FLYRNET1", sNet.now), "relay joining did not start");
    Run(500);
    Pick(A, FALCO);
    EXPECT(CoopMenu_Start(HOST), "Start did nothing");
    Run(500);
    sNet.cut = true;
    Run(COOP_MENU_TIMEOUT_MS + 1000);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_CONNECTING, "the relay client did not try to come back");
    Expect_Has(v->status, "Coming back to room FLYR-NET1 via relay relay.sim:46464...",
               "the relay coming back status is wrong");
    EXPECT(sRelay.connectCalls == 2 && strcmp(sRelay.connectServer, SIM_RELAY_SERVER) == 0 &&
               sRelay.connectPort == COOP_RELAY_DEFAULT_PORT && strcmp(sRelay.connectRoom, "FLYRNET1") == 0,
           "the relay rejoin did not use the saved server, port and room");
    // A relay that restarted or a host that has not sent its next HOST_REGISTER yet: NO_ROOM while coming back is
    // retried until the wait ends, not treated as the end of the session.
    sRelay.joinState = COOP_RELAY_JOIN_NO_ROOM;
    Run(COOP_MENU_TIMEOUT_MS + 1000);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_CONNECTING && sSessionsEnded == 0, "a missing room ended the rejoin at once");
    Expect_Has(v->message, "Room FLYR-NET1 is not open yet", "the waiting client is not told why");
    EXPECT(sRelay.connectCalls >= 3, "the client did not try to connect again");
    sRelay.joinState = COOP_RELAY_JOIN_PENDING;
    sNet.cut = false;
    Run(2500);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_JOINED && sSessionsEnded == 0, "the relay client did not get back in");
    Expect_Has(v->status, "In the session via relay relay.sim:46464 as player 2 (room FLYR-NET1).",
               "the relay status after coming back is wrong");
    EXPECT(sResumeCalls == 1, "the host's game was not asked to go on after a relay rejoin");
    // The host stays away longer than the wait: the client gives up with the room named and says what happened.
    sNet.cut = true;
    Run(COOP_MENU_TIMEOUT_MS + 1000);
    Run(COOP_SESSION_RESUME_MS + COOP_MENU_TIMEOUT_MS + 3000);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_IDLE, "the relay client still tries to come back");
    Expect_Has(v->message, "Could not come back to room FLYR-NET1", "the relay rejoin failure does not name the room");
    Expect_Has(v->message, "timed out", "the relay rejoin failure does not say why");
    Expect_Has(v->message, "Host this room", "the relay rejoin failure does not offer a takeover");
    sNet.cut = false;
    Menus_Close();
}

static void Test_RelayErrors(void) {
    const CoopMenuView* v;

    sScenario = "relay_errors";
    Menus_Init(0);
    sRelay.joinState = COOP_RELAY_JOIN_NO_ROOM;
    EXPECT(CoopMenu_JoinRelay(A, "relay.sim:46003", "wxyz 2345", sNet.now), "relay joining did not start");
    Run(10);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_IDLE && !v->relay && v->room[0] == '\0', "a missing room left a session");
    Expect_Has(v->message, "Room WXYZ-2345 was not found on relay relay.sim:46003",
               "the missing room error does not name the room and relay");
    Expect_Has(v->message, "Check the room code", "the missing room error does not say what to check");
    Menus_Close();

    Menus_Init(0);
    sRelay.joinState = COOP_RELAY_JOIN_FULL;
    EXPECT(CoopMenu_JoinRelay(A, SIM_RELAY_SERVER, "ABCD2345", sNet.now), "relay joining did not start");
    Run(10);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_IDLE, "a full room left a session");
    Expect_Has(v->message, "Room ABCD-2345 is full on relay relay.sim:46464", "the full room error is wrong");
    Expect_Has(v->message, "Try again when a player leaves", "the full room error does not say what to do");
    Menus_Close();

    Menus_Init(0);
    sRelay.hostState = COOP_RELAY_HOST_ROOM_IN_USE;
    EXPECT(CoopMenu_HostRelay(HOST, SIM_RELAY_SERVER, "ABCD2345"), "relay hosting did not start");
    Run(10);
    v = View(HOST);
    EXPECT(v->phase == COOP_MENU_IDLE, "a room already in use left a session");
    Expect_Has(v->message, "Room ABCD-2345 is already in use on relay relay.sim:46464",
               "the room-in-use error does not name the room and relay");
    Expect_Has(v->message, "pick a new room code", "the room-in-use error does not say what to do");
    Menus_Close();

    Menus_Init(0);
    sRelay.hostState = COOP_RELAY_HOST_FULL;
    EXPECT(CoopMenu_HostRelay(HOST, SIM_RELAY_SERVER, "ABCD2345"), "relay hosting did not start");
    Run(10);
    v = View(HOST);
    EXPECT(v->phase == COOP_MENU_IDLE, "a full relay left a session");
    Expect_Has(v->message, "The relay relay.sim:46464 is full", "the full relay error is wrong");
    Menus_Close();

    Menus_Init(0);
    sRelay.hostState = COOP_RELAY_HOST_BLOCKED;
    EXPECT(CoopMenu_HostRelay(HOST, SIM_RELAY_SERVER, "ABCD2345"), "relay hosting did not start");
    Run(10);
    v = View(HOST);
    EXPECT(v->phase == COOP_MENU_IDLE, "a blocked room left a session");
    Expect_Has(v->message, "Room ABCD-2345 is blocked on relay relay.sim:46464",
               "the blocked room error does not name the room and relay");
    Expect_Has(v->message, "Pick a new room code", "the blocked room error does not say what to do");
    Menus_Close();

    // A client in the lobby: the host closes the room, and the client sees it at once with the takeover hint.
    Menus_Init(0);
    EXPECT(CoopMenu_HostRelay(HOST, SIM_RELAY_SERVER, "ABCD2345"), "relay hosting did not start");
    EXPECT(CoopMenu_JoinRelay(A, SIM_RELAY_SERVER, "ABCD2345", sNet.now), "relay joining did not start");
    Run(500);
    EXPECT(View(A)->phase == COOP_MENU_JOINED, "the relay client did not get in");
    sRelay.joinState = COOP_RELAY_JOIN_CLOSED;
    Run(10);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_IDLE && sSessionsEnded == 1, "a closed room left the client in the session");
    Expect_Has(v->message, "The host closed room ABCD-2345", "the closed room error does not name the room");
    Expect_Has(v->message, "Host this room", "the closed room error does not offer a takeover");
    EXPECT(View(HOST)->phase == COOP_MENU_HOSTING, "the host lost its session");
    CoopMenu_Leave(HOST);
    Menus_Close();

    // The relay restarted or lost the room: a joined client ends with a clear message instead of waiting.
    Menus_Init(0);
    EXPECT(CoopMenu_HostRelay(HOST, SIM_RELAY_SERVER, "WXYZ2345"), "relay hosting did not start");
    EXPECT(CoopMenu_JoinRelay(A, "relay.sim:46003", "WXYZ2345", sNet.now), "relay joining did not start");
    Run(500);
    sRelay.joinState = COOP_RELAY_JOIN_NO_ROOM;
    Run(10);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_IDLE, "a vanished room left the client in the session");
    Expect_Has(v->message, "Room WXYZ-2345 is no longer on relay relay.sim:46003",
               "the vanished room error does not name the room and relay");
    Expect_Has(v->message, "The host may have left", "the vanished room error does not say why");
    EXPECT(View(HOST)->phase == COOP_MENU_HOSTING, "the host lost its session");
    CoopMenu_Leave(HOST);
    Menus_Close();

    // Host takeover: after the first host closes, another player opens the same room code for a new session.
    Menus_Init(0);
    EXPECT(CoopMenu_HostRelay(HOST, SIM_RELAY_SERVER, "FLYRNET1"), "relay hosting did not start");
    EXPECT(CoopMenu_JoinRelay(A, SIM_RELAY_SERVER, "FLYRNET1", sNet.now), "relay joining did not start");
    Run(500);
    CoopMenu_Leave(HOST);
    CoopMenu_Leave(A);
    EXPECT(CoopMenu_HostRelay(A, SIM_RELAY_SERVER, "FLYRNET1"), "the client could not take the room over");
    v = View(A);
    EXPECT(v->phase == COOP_MENU_HOSTING && v->relay, "the takeover host is not hosting");
    Expect_Has(v->status, "Hosting room FLYR-NET1 via relay relay.sim:46464, 1 of 4 players.",
               "the takeover host status is wrong");
    EXPECT(sRelay.hostCalls == 2 && strcmp(sRelay.hostRoom, "FLYRNET1") == 0,
           "the takeover did not send the same room code to the relay");
    Menus_Close();
}

static void Test_RelayTimeout(void) {
    const CoopMenuView* v;

    sScenario = "relay_timeout";
    Menus_Init(0);
    sNet.cut = true; // nothing reaches the host: a wrong room code or no host answers the relay join
    EXPECT(CoopMenu_JoinRelay(A, "relay.sim:46003", "wxyz 2345", sNet.now), "relay joining did not start");
    Run(COOP_MENU_TIMEOUT_MS + 1000);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_IDLE && !v->relay && v->room[0] == '\0', "a relay timeout left a session");
    Expect_Has(v->message, "The relay server relay.sim:46003 did not answer (room WXYZ-2345)",
               "the relay timeout does not name the room and relay server");
    Expect_Has(v->message, "Check the relay server address and that it is running",
               "the relay timeout does not say what to check");
    sNet.cut = false;
    Menus_Close();

    // The relay answered that the room exists, but the host did not answer the handshake: name the host, not the relay.
    Menus_Init(0);
    sNet.cut = true;
    sRelay.joinState = COOP_RELAY_JOIN_ACCEPTED;
    EXPECT(CoopMenu_JoinRelay(A, "relay.sim:46003", "wxyz 2345", sNet.now), "relay joining did not start");
    Run(COOP_MENU_TIMEOUT_MS + 1000);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_IDLE, "a silent host left a session");
    Expect_Has(v->message, "The relay accepted room WXYZ-2345, but the host did not answer through relay.sim:46003",
               "the silent-host timeout does not name the room and relay");
    Expect_Has(v->message, "Ask the host to check", "the silent-host timeout does not point at the host");
    sNet.cut = false;
    Menus_Close();
}

static void Bad_HostOpenNet(const char* server, const char* needle) {
    int calls = sOpenNet.hostCalls;

    EXPECT(!CoopMenu_HostOpenNet(HOST, server), "a bad Open Net host input was taken");
    EXPECT(sOpenNet.hostCalls == calls, "a bad Open Net host input reached the transport");
    EXPECT(View(HOST)->phase == COOP_MENU_IDLE, "a bad Open Net host input left the idle phase");
    Expect_Has(View(HOST)->message, needle, "the message does not say what is wrong");
}

static void Bad_JoinOpenNet(const char* server, const char* room, const char* needle) {
    int calls = sOpenNet.connectCalls;

    EXPECT(!CoopMenu_JoinOpenNet(A, server, room, sNet.now), "a bad Open Net join input was taken");
    EXPECT(sOpenNet.connectCalls == calls, "a bad Open Net join input reached the transport");
    EXPECT(View(A)->phase == COOP_MENU_IDLE, "a bad Open Net join input left the idle phase");
    Expect_Has(View(A)->message, needle, "the message does not say what is wrong");
}

static void Test_OpenNetBadInput(void) {
    static const char* const badServers[] = { "", NULL, "   ", ":", "open.sim:", ":36100", "open.sim:0",
                                              "open.sim:65536", "open.sim:abc", "open.sim:1:2",
                                              "two words:36100", "open.sim:99999999999999999999" };
    static const char* const badRooms[] = { "", NULL, "ABC", "ABCDEFG", "ABCDEFGHI", "ABCDEFG!", "ABCDEFG_",
                                            "ABCDEFG-", "ABCDEFGU" };
    size_t i;

    sScenario = "open_net_bad_input";
    Menus_Init(0);
    for (i = 0; i < sizeof(badServers) / sizeof(badServers[0]); i++) {
        Bad_HostOpenNet(badServers[i], "Open Net server");
        Bad_JoinOpenNet(badServers[i], "ABCD2345", "Open Net server");
    }
    for (i = 0; i < sizeof(badRooms) / sizeof(badRooms[0]); i++) {
        Bad_JoinOpenNet(SIM_OPENNET_SERVER, badRooms[i], "room code");
    }
    // Hosting takes no room code: the open-net server makes one for the invite-only room.
    sOpenNet.failHost = true;
    EXPECT(!CoopMenu_HostOpenNet(HOST, SIM_OPENNET_SERVER), "Open Net hosting reported success with no transport");
    EXPECT(View(HOST)->phase == COOP_MENU_IDLE, "no Open Net transport left the idle phase");
    Expect_Has(View(HOST)->message, "Open Net server open.sim:36100", "the message does not name the Open Net server");
    sOpenNet.failHost = false;

    sOpenNet.failConnect = true;
    EXPECT(!CoopMenu_JoinOpenNet(A, SIM_OPENNET_SERVER, "ABCD2345", sNet.now),
           "Open Net joining reported success with no transport");
    EXPECT(View(A)->phase == COOP_MENU_IDLE, "no Open Net transport left the idle phase");
    Expect_Has(View(A)->message, "Open Net server open.sim:36100", "the message does not name the Open Net server");
    sOpenNet.failConnect = false;

    {
        CoopMenu m;

        CoopMenu_Init(&m, &sSurviveBackend); // no Open Net functions in this backend
        EXPECT(!CoopMenu_HostOpenNet(&m, SIM_OPENNET_SERVER), "hosting started with no Open Net backend");
        Expect_Has(View(&m)->message, "no Open Net support", "the menu does not say the build has no Open Net support");
        EXPECT(!CoopMenu_JoinOpenNet(&m, SIM_OPENNET_SERVER, "ABCD2345", sNet.now),
               "joining started with no Open Net backend");
        Expect_Has(View(&m)->message, "no Open Net support", "the menu does not say the build has no Open Net support");
    }
    {
        CoopTransport other;

        memset(&other, 0, sizeof(other));
        EXPECT(CoopNetOpenNet_State(&other) == COOP_OPENNET_PENDING,
               "a transport that is not Open Net did not report PENDING");
        EXPECT(strcmp(CoopNetOpenNet_Room(&other), "") == 0,
               "a transport that is not Open Net gave a room code");
        EXPECT(CoopNetOpenNet_State(NULL) == COOP_OPENNET_PENDING, "a NULL transport did not report PENDING");
        EXPECT(strcmp(CoopNetOpenNet_Room(NULL), "") == 0, "a NULL transport gave a room code");
    }
}

static void Test_OpenNetHostJoin(void) {
    const CoopMenuView* v;

    sScenario = "open_net_host_join";
    Menus_Init(0);
    sOpenNet.hostState = COOP_OPENNET_PENDING;
    snprintf(sOpenNet.hostRoom, sizeof(sOpenNet.hostRoom), "%s", "ABCD2345");
    CoopMenu_SetName(HOST, "Captain Fox");
    EXPECT(CoopMenu_HostOpenNet(HOST, "  open.sim  "), "Open Net hosting did not start");
    EXPECT(sOpenNet.hostCalls == 1 && strcmp(sOpenNet.hostServer, SIM_OPENNET_SERVER) == 0 &&
               sOpenNet.hostPort == COOP_OPENNET_DEFAULT_PORT && strcmp(sOpenNet.hostName, "CAPTAIN") == 0,
           "the Open Net host input did not reach the transport parsed and with the player name");
    EXPECT(sNet.lastTimeoutMs == COOP_MENU_TIMEOUT_MS, "the host's Open Net transport did not get the menu's time-out");
    v = View(HOST);
    EXPECT(v->phase == COOP_MENU_HOSTING && v->openNet && !v->relay, "the host is not hosting through Open Net");
    Expect_Has(v->status, "Waiting for Open Net server open.sim:36100 to create the room...",
               "the Open Net host status is wrong while pending");
    EXPECT(v->room[0] == '\0', "the pending host shows a room code");
    Run(1);
    v = View(HOST);
    EXPECT(v->phase == COOP_MENU_HOSTING && v->room[0] == '\0', "a pending room gave a room code");
    sOpenNet.hostState = COOP_OPENNET_READY;
    Run(1);
    v = View(HOST);
    Expect_Has(v->status, "Hosting room ABCD-2345 via Open Net server open.sim:36100, 1 of 4 players.",
               "the Open Net host status is wrong");
    EXPECT(strcmp(v->room, "ABCD-2345") == 0, "the host view does not show the room code");
    Expect_Has(v->invite, "Join my Starship Co-op room ABCD-2345 on Open Net server open.sim:36100",
               "the Open Net host invite text is wrong");

    CoopMenu_SetName(A, "sam!");
    EXPECT(CoopMenu_JoinOpenNet(A, "open.sim:36200", "abcd-2345", sNet.now), "Open Net joining did not start");
    EXPECT(sOpenNet.connectCalls == 1 && strcmp(sOpenNet.connectServer, SIM_OPENNET_SERVER) == 0 &&
               sOpenNet.connectPort == 36200 && strcmp(sOpenNet.connectName, "SAM!") == 0 &&
               strcmp(sOpenNet.connectRoom, "ABCD2345") == 0,
           "the Open Net join input did not reach the transport parsed and normalized");
    EXPECT(sNet.lastTimeoutMs == COOP_MENU_TIMEOUT_MS, "the client's Open Net transport did not get the menu's time-out");
    v = View(A);
    EXPECT(v->phase == COOP_MENU_CONNECTING && v->openNet, "the client is not connecting through Open Net");
    Expect_Has(v->status, "Connecting to room ABCD-2345 via Open Net server open.sim:36200...",
               "the Open Net connecting status is wrong");
    EXPECT(strcmp(v->room, "ABCD-2345") == 0, "the client view does not show the room code");
    Expect_Has(v->invite, "Join my Starship Co-op room ABCD-2345 on Open Net server open.sim:36200",
               "the client's Open Net invite text is wrong");

    Run(500);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_JOINED, "the Open Net client did not get in");
    Expect_Has(v->status, "In the session via Open Net server open.sim:36200 as player 2 (room ABCD-2345).",
               "the Open Net joined status is wrong");
    Expect_Has(View(HOST)->status, "2 of 4 players.", "the Open Net host does not count the client");

    CoopMenu_Leave(HOST);
    v = View(HOST);
    EXPECT(v->phase == COOP_MENU_IDLE && !v->openNet && v->room[0] == '\0',
           "leaving did not clear the Open Net state");
    Expect_Has(v->status, "Not in a session.", "the status after an Open Net session is wrong");
    Menus_Close();

    // Room code aliases: dashes, spaces, case and the room kit's O, I and L look-alikes.
    Menus_Init(0);
    EXPECT(CoopMenu_JoinOpenNet(A, "open.sim:36200", "o1il 2345", sNet.now),
           "the alias room code was refused");
    EXPECT(sOpenNet.connectCalls == 1 && strcmp(sOpenNet.connectRoom, "01112345") == 0,
           "the room code aliases did not normalize");
    EXPECT(strcmp(View(A)->room, "0111-2345") == 0, "the normalized room code is not shown as XXXX-XXXX");
    CoopMenu_Leave(A);
    Menus_Close();
}

static void Test_OpenNetRejoin(void) {
    const CoopMenuView* v;
    int i;

    sScenario = "open_net_rejoin";
    Menus_Init(20);
    for (i = 0; i < MENUS; i++) {
        CoopMenu_Init(&sMenus[i], &sResumeBackend);
    }
    sResumeCalls = 0;
    sResumeAnswer = true;
    CoopMenu_SetName(A, "sam!");
    EXPECT(CoopMenu_HostOpenNet(HOST, SIM_OPENNET_SERVER), "Open Net hosting did not start");
    Run(1);
    EXPECT(CoopMenu_JoinOpenNet(A, "open.sim:46001", "sky rnet1", sNet.now), "Open Net joining did not start");
    Run(500);
    Pick(A, FALCO);
    EXPECT(CoopMenu_Start(HOST), "Start did nothing");
    Run(500);
    sNet.cut = true;
    Run(COOP_MENU_TIMEOUT_MS + 1000);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_CONNECTING, "the Open Net client did not try to come back");
    Expect_Has(v->status, "Coming back to room SKYR-NET1 via Open Net server open.sim:46001...",
               "the Open Net coming back status is wrong");
    EXPECT(sOpenNet.connectCalls == 2 && strcmp(sOpenNet.connectServer, SIM_OPENNET_SERVER) == 0 &&
               sOpenNet.connectPort == 46001 && strcmp(sOpenNet.connectName, "SAM!") == 0 &&
               strcmp(sOpenNet.connectRoom, "SKYRNET1") == 0,
           "the Open Net rejoin did not use the saved server, port, name and room");
    sOpenNet.joinState = COOP_OPENNET_NOT_FOUND;
    Run(10);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_CONNECTING && sSessionsEnded == 0, "a missing Open Net room ended the rejoin at once");
    Expect_Has(v->message, "Room SKYR-NET1 is not open on Open Net server open.sim:46001 yet",
               "the waiting client is not told why");
    sOpenNet.joinState = COOP_OPENNET_NAME_TAKEN;
    Run(10);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_CONNECTING && sSessionsEnded == 0, "a taken name ended the rejoin at once");
    Expect_Has(v->message, "Your player name is still in use on Open Net server open.sim:46001",
               "the waiting client is not told that its name is still in use");
    sOpenNet.joinState = COOP_OPENNET_READY;
    sNet.cut = false;
    Run(2500);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_JOINED && sSessionsEnded == 0, "the Open Net client did not get back in");
    Expect_Has(v->status, "In the session via Open Net server open.sim:46001 as player 2 (room SKYR-NET1).",
               "the Open Net status after coming back is wrong");
    EXPECT(sResumeCalls == 1, "the host's game was not asked to go on after an Open Net rejoin");
    // The host stays away longer than the wait: the client gives up with the room and server named.
    sNet.cut = true;
    Run(COOP_MENU_TIMEOUT_MS + 1000);
    Run(COOP_SESSION_RESUME_MS + COOP_MENU_TIMEOUT_MS + 3000);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_IDLE, "the Open Net client still tries to come back");
    Expect_Has(v->message, "Could not come back to room SKYR-NET1 on Open Net server open.sim:46001",
               "the Open Net rejoin failure does not name the room and server");
    Expect_Has(v->message, "timed out", "the Open Net rejoin failure does not say why");
    sNet.cut = false;
    Menus_Close();
}

static void Test_OpenNetErrors(void) {
    const CoopMenuView* v;

    sScenario = "open_net_errors";
    Menus_Init(0);
    sOpenNet.hostRoom[0] = '\0';
    EXPECT(CoopMenu_HostOpenNet(HOST, SIM_OPENNET_SERVER), "Open Net hosting did not start");
    Run(10);
    v = View(HOST);
    EXPECT(v->phase == COOP_MENU_IDLE && !v->openNet && v->room[0] == '\0', "a room with no code left a session");
    Expect_Has(v->message, "did not give the room an invite code", "the missing code error does not say what happened");
    Expect_Has(v->message, "started with -relay", "the missing code error does not say what server to use");
    Menus_Close();

    Menus_Init(0);
    sOpenNet.joinState = COOP_OPENNET_NOT_FOUND;
    EXPECT(CoopMenu_JoinOpenNet(A, "open.sim:46003", "wxyz 2345", sNet.now), "Open Net joining did not start");
    Run(10);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_IDLE && !v->openNet && v->room[0] == '\0', "a missing Open Net room left a session");
    Expect_Has(v->message, "Room WXYZ-2345 was not found on Open Net server open.sim:46003",
               "the missing room error does not name the room and server");
    Expect_Has(v->message, "Check the room code", "the missing room error does not say what to check");
    Menus_Close();

    Menus_Init(0);
    sOpenNet.joinState = COOP_OPENNET_FULL;
    EXPECT(CoopMenu_JoinOpenNet(A, "open.sim:46003", "ABCD2345", sNet.now), "Open Net joining did not start");
    Run(10);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_IDLE, "a full Open Net room left a session");
    Expect_Has(v->message, "Room ABCD-2345 is full on Open Net server open.sim:46003",
               "the full room error is wrong");
    Expect_Has(v->message, "Try again when a player leaves", "the full room error does not say what to do");
    Menus_Close();

    Menus_Init(0);
    sOpenNet.joinState = COOP_OPENNET_KICKED;
    EXPECT(CoopMenu_JoinOpenNet(A, SIM_OPENNET_SERVER, "ABCD2345", sNet.now), "Open Net joining did not start");
    Run(10);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_IDLE, "a kick left a session");
    Expect_Has(v->message, "You were removed from Open Net room ABCD-2345", "the kicked error is wrong");
    Menus_Close();

    Menus_Init(0);
    sOpenNet.joinState = COOP_OPENNET_INCOMPATIBLE;
    EXPECT(CoopMenu_JoinOpenNet(A, SIM_OPENNET_SERVER, "ABCD2345", sNet.now), "Open Net joining did not start");
    Run(10);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_IDLE, "an incompatible room left a session");
    Expect_Has(v->message, "incompatible with this build", "the incompatible room error is wrong");
    Menus_Close();

    Menus_Init(0);
    sOpenNet.hostState = COOP_OPENNET_NAME_TAKEN;
    EXPECT(CoopMenu_HostOpenNet(HOST, SIM_OPENNET_SERVER), "Open Net hosting did not start");
    Run(10);
    v = View(HOST);
    EXPECT(v->phase == COOP_MENU_IDLE, "a taken name left a session");
    Expect_Has(v->message, "player name is already in use on the Open Net server",
               "the taken name error does not say what is wrong");
    Menus_Close();

    Menus_Init(0);
    sOpenNet.hostState = COOP_OPENNET_SERVER;
    EXPECT(CoopMenu_HostOpenNet(HOST, SIM_OPENNET_SERVER), "Open Net hosting did not start");
    Run(10);
    v = View(HOST);
    EXPECT(v->phase == COOP_MENU_IDLE, "an unreachable server left a session");
    Expect_Has(v->message, "Could not connect to Open Net server open.sim:36100",
               "the server error does not name the server");
    Menus_Close();

    Menus_Init(0);
    sOpenNet.hostState = COOP_OPENNET_NO_RELAY;
    EXPECT(CoopMenu_HostOpenNet(HOST, SIM_OPENNET_SERVER), "Open Net hosting did not start");
    Run(10);
    v = View(HOST);
    EXPECT(v->phase == COOP_MENU_IDLE, "a server with no relay left a session");
    Expect_Has(v->message, "has no relay", "the no-relay error is wrong");
    Expect_Has(v->message, "-relay", "the no-relay error does not say how to start the server");
    Menus_Close();

    // A client in the lobby: the host leaves the room; the client sees it at once, the host stays in its session.
    Menus_Init(0);
    EXPECT(CoopMenu_HostOpenNet(HOST, SIM_OPENNET_SERVER), "Open Net hosting did not start");
    EXPECT(CoopMenu_JoinOpenNet(A, "open.sim:46003", "ABCD2345", sNet.now), "Open Net joining did not start");
    Run(500);
    EXPECT(View(A)->phase == COOP_MENU_JOINED, "the Open Net client did not get in");
    sOpenNet.joinState = COOP_OPENNET_CLOSED;
    Run(10);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_IDLE && sSessionsEnded == 1, "a closed room left the client in the session");
    Expect_Has(v->message, "The host closed Open Net room ABCD-2345", "the closed room error does not name the room");
    EXPECT(View(HOST)->phase == COOP_MENU_HOSTING, "the host lost its session");
    CoopMenu_Leave(HOST);
    Menus_Close();

    // The server was lost after joining, in the lobby: a clear line instead of waiting for the session time-out.
    Menus_Init(0);
    EXPECT(CoopMenu_HostOpenNet(HOST, SIM_OPENNET_SERVER), "Open Net hosting did not start");
    EXPECT(CoopMenu_JoinOpenNet(A, "open.sim:46003", "ABCD2345", sNet.now), "Open Net joining did not start");
    Run(500);
    sOpenNet.joinState = COOP_OPENNET_SERVER;
    Run(10);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_IDLE, "a lost server left the client in the lobby session");
    Expect_Has(v->message, "Could not connect to Open Net server open.sim:46003",
               "the lost server error does not name the server");
    CoopMenu_Leave(HOST);
    Menus_Close();
}

// ---- In-game lobby ----

static CoopLobby sLobbies[MENUS];

static void Lobby_See(const CoopLobby* lobby, const CoopMenu* m, CoopLobbyView* out) {
    static CoopMenuView menuView; // static: Test_Lobby inlines this call site, so a stack copy would be taken many times

    CoopMenu_View(m, &menuView);
    CoopLobby_View(lobby, &menuView, out);
}

static int32_t Lobby_Width(const char* text) {
    int32_t width = 0;

    for (; *text != '\0'; text++) {
        if ((*text == '!') || (*text == ':') || (*text == 'I')) {
            width += 4;
        } else if (*text == '-') {
            width += 6;
        } else if ((*text == '.') || ((*text >= '0') && (*text <= '9'))) {
            width += 9;
        } else {
            width += 8;
        }
    }
    return width;
}

static void Lobby_TextOk(const char* text, const char* what) {
    const char* p;

    for (p = text; *p != '\0'; p++) {
        if (strchr(COOP_NAME_CHARS, *p) == NULL) {
            FailText(what, text);
        }
    }
    if (Lobby_Width(text) > 288) {
        FailText(what, text);
    }
}

static bool Lobby_Lines_Have(char lines[][COOP_LOBBY_LINE_SIZE], int32_t count, const char* needle) {
    int32_t i;

    for (i = 0; i < count; i++) {
        if (strstr(lines[i], needle) != NULL) {
            return true;
        }
    }
    return false;
}

static void Lobby_JoinLines(char lines[][COOP_LOBBY_LINE_SIZE], int32_t count, char* out, size_t cap) {
    int32_t i;
    size_t n = 0;

    out[0] = '\0';
    for (i = 0; i < count; i++) {
        int32_t wrote = snprintf(out + n, cap - n, "%s%s", (i == 0) ? "" : " ", lines[i]);

        if ((wrote < 0) || ((size_t) wrote >= (cap - n))) {
            break;
        }
        n += (size_t) wrote;
    }
}

static void Lobby_Check(const CoopLobbyView* lv) {
    int32_t i;

    EXPECT(lv->active, "the lobby is not active");
    Lobby_TextOk(lv->title, "a title the small font cannot draw in one line");
    for (i = 0; i < lv->statusLines; i++) {
        Lobby_TextOk(lv->status[i], "a status line the small font cannot draw in one line");
    }
    for (i = 0; i < lv->playerLines; i++) {
        Lobby_TextOk(lv->players[i], "a player line the small font cannot draw in one line");
    }
    for (i = 0; i < lv->rowCount; i++) {
        Lobby_TextOk(lv->rows[i].label, "a row label the small font cannot draw in one line");
    }
    for (i = 0; i < lv->hintLines; i++) {
        Lobby_TextOk(lv->hint[i], "a hint line the small font cannot draw in one line");
    }
    for (i = 0; i < lv->messageLines; i++) {
        Lobby_TextOk(lv->message[i], "a message line the small font cannot draw in one line");
    }
    if (lv->version[0] != '\0') {
        Lobby_TextOk(lv->version, "a version line the small font cannot draw in one line");
    }
    if (lv->updateHint[0] != '\0') {
        Lobby_TextOk(lv->updateHint, "an update hint the small font cannot draw in one line");
    }
}

// The lobby's view of the same session the Co-op window shows, and the keys it reads: rows, picks, start and leave.
static void Test_Lobby(void) {
    CoopLobbyView lv;
    char joined[COOP_SESSION_TEXT];
    int i;

    sScenario = "lobby";
    Menus_Init(20);
    for (i = 0; i < MENUS; i++) {
        CoopLobby_Reset(&sLobbies[i]);
    }
    Lobby_See(&sLobbies[0], HOST, &lv);
    EXPECT(!lv.active, "the lobby shows with no session");
    CoopLobby_Key(&sLobbies[0], HOST, COOP_LOBBY_CONFIRM);
    EXPECT(sSessionsEnded == 0, "a lobby key with no session did something");
    CoopLobby_Choose(&sLobbies[0], HOST, 0);
    EXPECT(sSessionsEnded == 0, "a lobby row click with no session did something");

    CoopMenu_SetName(HOST, "Captain");
    CoopMenu_SetName(A, "sam!");
    CoopMenu_SetName(B, "Buzz");
    Start_Host();
    Run(100);
    CoopLobby_SetVersion("abcdef123456", NULL);
    Lobby_See(&sLobbies[0], HOST, &lv);
    Lobby_Check(&lv);
    EXPECT(strcmp(lv.version, "CO-OP ABCDEF12") == 0, "the lobby's build line");
    EXPECT(strcmp(lv.updateHint, "F1: UPDATES") == 0, "the lobby's update hint");
    CoopLobby_SetVersion("abcdef123456", "v0.1.0-coop-alpha1");
    Lobby_See(&sLobbies[0], HOST, &lv);
    EXPECT(strcmp(lv.version, "CO-OP V0.1.0-A1") == 0, "the lobby's release line");
    CoopLobby_SetVersion("abcdef123456", NULL);
    Lobby_See(&sLobbies[0], HOST, &lv);
    EXPECT(lv.host, "the host is not named host");
    EXPECT(lv.playerLines == 1, "the host alone does not show one player");
    Expect_Has(lv.players[0], "P1 YOU HOST: CAPTAIN-FOX-ARW-STD", "the host's player line");
    Lobby_JoinLines(lv.status, lv.statusLines, joined, sizeof(joined));
    EXPECT(strcmp(joined, "HOSTING ON PORT 45000 1 OF 4 PLAYERS.") == 0,
           "the host's status wrapped with split words");
    EXPECT(lv.rowCount == 4, "the host alone has no Start, Ship, Ship color and Leave rows");
    EXPECT(lv.rows[0].kind == COOP_LOBBY_ROW_START && lv.rows[0].enabled, "the host alone cannot start");
    EXPECT(CoopLobby_StartRow(&lv) == 0, "the host's enabled Start row is not found");
    EXPECT(strcmp(lv.rows[0].label, "START THE LEVEL") == 0, "the Start row label");
    EXPECT(lv.rows[1].kind == COOP_LOBBY_ROW_SHIP_MODEL && strcmp(lv.rows[1].label, "SHIP: ARWING") == 0,
           "the host's ship row");
    EXPECT(lv.rows[2].kind == COOP_LOBBY_ROW_SHIP && strcmp(lv.rows[2].label, "SHIP COLOR: STANDARD") == 0,
           "the host's ship color row");
    EXPECT(lv.rows[3].kind == COOP_LOBBY_ROW_LEAVE && lv.rows[3].enabled, "the host has no Leave row");
    EXPECT(lv.selected == 0, "the host starts on another row");

    // A row click selects the row and confirms it, like Down or the mouse on the RmlUi lobby.
    CoopLobby_Choose(&sLobbies[0], HOST, 2);
    Run(500);
    CoopLobby_Choose(&sLobbies[0], HOST, 99);
    Lobby_See(&sLobbies[0], HOST, &lv);
    EXPECT(lv.selected == 2 && strcmp(lv.rows[2].label, "SHIP COLOR: CRIMSON") == 0,
           "Choose on Ship color did not select and cycle the scheme");
    CoopLobby_Choose(&sLobbies[0], HOST, 2);
    Run(500);
    Lobby_See(&sLobbies[0], HOST, &lv);
    EXPECT(lv.selected == 2 && strcmp(lv.rows[2].label, "SHIP COLOR: GOLD") == 0,
           "the second Choose on Ship color did not move to the next scheme");
    CoopMenu_SetShip(HOST, COOP_SHIP_SCHEME_DEFAULT);
    Run(500);
    Lobby_See(&sLobbies[0], HOST, &lv);
    EXPECT(strcmp(lv.rows[2].label, "SHIP COLOR: STANDARD") == 0, "the host's ship color did not reset");
    CoopLobby_Key(&sLobbies[0], HOST, COOP_LOBBY_UP);
    Lobby_See(&sLobbies[0], HOST, &lv);
    EXPECT(lv.selected == 1, "Up after Choose did not return to Ship");
    CoopLobby_Key(&sLobbies[0], HOST, COOP_LOBBY_UP);
    CoopLobby_Key(&sLobbies[0], HOST, COOP_LOBBY_LEFT);
    CoopLobby_Key(&sLobbies[0], HOST, COOP_LOBBY_RIGHT);
    Lobby_See(&sLobbies[0], HOST, &lv);
    EXPECT(lv.selected == 0 && strcmp(lv.rows[2].label, "SHIP COLOR: STANDARD") == 0,
           "Left or Right changed the ship color while Start was selected");

    // A client on the way in: status and Leave only.
    EXPECT(CoopMenu_Join(A, SIM_ADDRESS, "45000", sNet.now), "joining did not start");
    Lobby_See(&sLobbies[1], A, &lv);
    Lobby_Check(&lv);
    EXPECT(!lv.host, "a connecting client is named host");
    EXPECT(lv.rowCount == 3 && lv.rows[0].kind == COOP_LOBBY_ROW_SHIP_MODEL &&
               lv.rows[1].kind == COOP_LOBBY_ROW_SHIP && lv.rows[2].kind == COOP_LOBBY_ROW_LEAVE,
           "a connecting client gets more than Ship, Ship color and Leave");
    EXPECT(Lobby_Lines_Have(lv.status, lv.statusLines, "CONNECTING"), "a connecting client does not show the status");
    Run(500);
    EXPECT(View(A)->phase == COOP_MENU_JOINED, "the client did not get in");
    EXPECT(CoopMenu_Join(B, SIM_ADDRESS, "45000", sNet.now), "joining did not start");
    Run(500);
    EXPECT(View(B)->phase == COOP_MENU_JOINED, "the second client did not get in");

    // Two clients with no character: Start is off and the host hint says why.
    // Ship colors: the clients and the host see every player's pick in the lobby and the Co-op window.
    CoopMenu_SetShip(A, 2);
    CoopMenu_SetShip(HOST, 4);
    Run(500);
    Lobby_See(&sLobbies[0], HOST, &lv);
    EXPECT(lv.ships[0] == 4 && lv.ships[1] == 2 && lv.ships[2] == 0,
           "the lobby view does not carry each player's ship color");
    EXPECT(strcmp(lv.rows[2].label, "SHIP COLOR: AZURE") == 0, "the host's own ship color row");
    Expect_Has(lv.players[0], "P1 YOU HOST: CAPTAIN-FOX-ARW-AZR", "the host's player line with a ship color");
    EXPECT(View(HOST)->players[1].ship == 2 && View(HOST)->shipScheme == 4, "the host does not see the ships");
    Lobby_See(&sLobbies[1], A, &lv);
    Expect_Has(lv.players[0], "P1 HOST: CAPTAIN-FOX-ARW-AZR", "player 2's line for the host");
    EXPECT(View(A)->players[0].ship == 4 && View(A)->players[1].ship == 2 && View(A)->shipScheme == 2,
           "player 2 does not see the ships");

    Lobby_See(&sLobbies[0], HOST, &lv);
    Lobby_Check(&lv);
    EXPECT(lv.playerLines == 3, "the host does not show three players");
    Expect_Has(lv.players[1], "P2: SAM! - NONE - ARW - GLD", "player 2's short line before a pick");
    Expect_Has(lv.players[2], "P3: BUZZ - NONE - ARW - STD", "player 3's short line before a pick");
    EXPECT(!lv.rows[0].enabled, "the host can start while players have no character");
    Lobby_JoinLines(lv.hint, lv.hintLines, joined, sizeof(joined));
    EXPECT(strcmp(joined, "CHOOSE A CHARACTER FIRST.") == 0,
           "the host hint about unpicked players wrapped with split words");
    CoopLobby_Key(&sLobbies[0], HOST, COOP_LOBBY_CONFIRM); // on the disabled Start row
    CoopLobby_Choose(&sLobbies[0], HOST, 0);
    CoopLobby_Key(&sLobbies[0], HOST, COOP_LOBBY_START);
    Run(100);
    EXPECT(sEnters[0] == 0 && View(HOST)->phase == COOP_MENU_HOSTING, "a disabled Start started the level");
    Lobby_See(&sLobbies[0], HOST, &lv);
    EXPECT(lv.selected == 0, "Choose on the disabled Start row did not select it");

    // A client's rows: three wingmen, Ship, Ship color and Leave. Up and Down stop at the ends.
    Lobby_See(&sLobbies[1], A, &lv);
    Lobby_Check(&lv);
    EXPECT(lv.rowCount == 6, "the client has no three choices, Ship, Ship color and Leave");
    EXPECT(CoopLobby_StartRow(&lv) == -1, "a client's lobby has a Start row");
    EXPECT(lv.rows[0].kind == COOP_LOBBY_ROW_CHOICE && lv.rows[0].character == FALCO, "the Falco row");
    EXPECT(lv.rows[0].enabled && !lv.rows[0].current, "the free Falco row is not free");
    EXPECT(strcmp(lv.rows[0].label, "FALCO") == 0, "the Falco row label");
    EXPECT(lv.rows[1].character == SLIPPY && lv.rows[2].character == PEPPY, "the other wingmen rows");
    EXPECT(lv.rows[3].kind == COOP_LOBBY_ROW_SHIP_MODEL && strcmp(lv.rows[3].label, "SHIP: ARWING") == 0,
           "the client's ship row");
    EXPECT(lv.rows[4].kind == COOP_LOBBY_ROW_SHIP && strcmp(lv.rows[4].label, "SHIP COLOR: GOLD") == 0,
           "the client's ship color row");
    EXPECT(lv.rows[5].kind == COOP_LOBBY_ROW_LEAVE && lv.rows[5].enabled, "the client has no Leave row");
    Lobby_JoinLines(lv.hint, lv.hintLines, joined, sizeof(joined));
    EXPECT(strcmp(joined, "WAITING FOR THE HOST TO START THE LEVEL.") == 0, "the client hint wrapped with split words");
    EXPECT(lv.selected == 0, "the client starts on another row");

    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_UP);
    Lobby_See(&sLobbies[1], A, &lv);
    EXPECT(lv.selected == 0, "Up moved off the top row");
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_DOWN);
    Lobby_See(&sLobbies[1], A, &lv);
    EXPECT(lv.selected == 1 && lv.rows[1].character == SLIPPY, "Down did not move to Slippy");
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_DOWN);
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_DOWN);
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_DOWN);
    Lobby_See(&sLobbies[1], A, &lv);
    EXPECT(lv.selected == 4 && lv.rows[4].kind == COOP_LOBBY_ROW_SHIP, "Down did not reach Ship color");
    // A on Ship color cycles to the next preset and every game sees it.
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_CONFIRM);
    Run(500);
    Lobby_See(&sLobbies[1], A, &lv);
    EXPECT(lv.rows[4].kind == COOP_LOBBY_ROW_SHIP && strcmp(lv.rows[4].label, "SHIP COLOR: EMERALD") == 0,
           "A did not cycle the ship color");
    // Left and Right cycle the Ship color row backward and forward, wrapping at Standard; they do nothing elsewhere.
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_LEFT);
    Lobby_See(&sLobbies[1], A, &lv);
    EXPECT(strcmp(lv.rows[4].label, "SHIP COLOR: GOLD") == 0, "Left did not move Emerald to Gold");
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_LEFT);
    Lobby_See(&sLobbies[1], A, &lv);
    EXPECT(strcmp(lv.rows[4].label, "SHIP COLOR: CRIMSON") == 0, "Left did not move Gold to Crimson");
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_LEFT);
    Lobby_See(&sLobbies[1], A, &lv);
    EXPECT(strcmp(lv.rows[4].label, "SHIP COLOR: STANDARD") == 0, "Left did not move Crimson to Standard");
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_LEFT);
    Lobby_See(&sLobbies[1], A, &lv);
    EXPECT(strcmp(lv.rows[4].label, "SHIP COLOR: ROSE") == 0, "Left did not wrap Standard to Rose");
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_LEFT);
    Lobby_See(&sLobbies[1], A, &lv);
    EXPECT(strcmp(lv.rows[4].label, "SHIP COLOR: TEAL") == 0, "Left did not move Rose to Teal");
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_RIGHT);
    Lobby_See(&sLobbies[1], A, &lv);
    EXPECT(strcmp(lv.rows[4].label, "SHIP COLOR: ROSE") == 0, "Right did not move Teal to Rose");
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_RIGHT);
    Lobby_See(&sLobbies[1], A, &lv);
    EXPECT(strcmp(lv.rows[4].label, "SHIP COLOR: STANDARD") == 0, "Right did not wrap Rose to Standard");
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_RIGHT);
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_RIGHT);
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_RIGHT);
    Run(500);
    Lobby_See(&sLobbies[1], A, &lv);
    EXPECT(strcmp(lv.rows[4].label, "SHIP COLOR: EMERALD") == 0,
           "Right did not move Standard to Crimson, Gold and Emerald");
    Lobby_See(&sLobbies[0], HOST, &lv);
    Expect_Has(lv.players[1], "P2: SAM! - NONE - ARW - EMR", "the host did not see player 2's new color");
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_DOWN);
    Lobby_See(&sLobbies[1], A, &lv);
    EXPECT(lv.selected == 5 && lv.rows[5].kind == COOP_LOBBY_ROW_LEAVE, "Down did not reach Leave");
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_DOWN);
    Lobby_See(&sLobbies[1], A, &lv);
    EXPECT(lv.selected == 5, "Down moved past the last row");
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_UP);
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_UP);
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_UP);
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_UP);
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_UP);
    Lobby_See(&sLobbies[1], A, &lv);
    EXPECT(lv.selected == 0, "Up did not come back to Falco");

    // A on Falco asks the host; the same calls the Co-op window's button makes.
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_CONFIRM);
    Run(500);
    Lobby_See(&sLobbies[1], A, &lv);
    Lobby_Check(&lv);
    EXPECT(lv.rows[0].current && !lv.rows[0].enabled, "the picked character is not marked as ours and disabled");
    EXPECT(strcmp(lv.rows[0].label, "FALCO YOU") == 0, "our picked row label");
    Expect_Has(lv.players[1], "P2 YOU: SAM! - FALCO - ARWING - EMR", "the client's own line with a character");
    EXPECT(lv.rows[1].enabled && lv.rows[2].enabled, "another wingman was disabled by our pick");
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_START);
    Run(100);
    EXPECT(sEnters[1] == 0 && View(A)->phase == COOP_MENU_JOINED, "a client's Start changed the session");

    // Player 3 sees Falco held, and picks Slippy.
    Lobby_See(&sLobbies[2], B, &lv);
    Lobby_Check(&lv);
    EXPECT(!lv.rows[0].enabled && !lv.rows[0].current, "player 3 can pick the Falco player 2 holds");
    EXPECT(strcmp(lv.rows[0].label, "FALCO PLAYER 2") == 0, "the taken row does not name who holds it");
    EXPECT(lv.rows[1].enabled && lv.rows[2].enabled, "the free wingmen are not free for player 3");
    CoopLobby_Key(&sLobbies[2], B, COOP_LOBBY_DOWN);
    CoopLobby_Key(&sLobbies[2], B, COOP_LOBBY_CONFIRM);
    Run(500);
    Lobby_See(&sLobbies[2], B, &lv);
    EXPECT(lv.rows[1].current && strcmp(lv.rows[1].label, "SLIPPY YOU") == 0, "player 3's pick is not Slippy");

    // Every player has a character: Start is on, the hint is gone, and the host starts with A on Start.
    Lobby_See(&sLobbies[0], HOST, &lv);
    Lobby_Check(&lv);
    EXPECT(lv.rows[0].enabled, "the host cannot start with every player picked");
    EXPECT(lv.hintLines == 0, "the host still shows a hint with every player picked");
    Expect_Has(lv.players[1], "FALCO", "the host's line for player 2");
    Expect_Has(lv.players[2], "SLIPPY", "the host's line for player 3");
    CoopLobby_Key(&sLobbies[0], HOST, COOP_LOBBY_CONFIRM);
    Run(500);
    EXPECT(sEnters[0] == 1 && sEnters[1] == 1 && sEnters[2] == 1, "Start from the lobby did not take every game to the level");
    EXPECT(sEntered[0].roster[0] == FOX && sEntered[0].roster[1] == FALCO &&
               sEntered[0].roster[2] == SLIPPY && sEntered[0].roster[3] == NO_PLAYER,
           "the level did not start with Fox, Falco, Slippy and an empty slot");
    Lobby_See(&sLobbies[0], HOST, &lv);
    EXPECT(!lv.active, "the lobby stays after the level started");
    CoopLobby_Key(&sLobbies[0], HOST, COOP_LOBBY_CONFIRM);
    EXPECT(sSessionsEnded == 0, "a lobby key after the level started ended the session");
    Menus_Close();

    // The Leave row ends the session; the state goes back to the top row.
    Menus_Init(20);
    for (i = 0; i < MENUS; i++) {
        CoopLobby_Reset(&sLobbies[i]);
    }
    Start_Host();
    Join(A);
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_DOWN);
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_DOWN);
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_DOWN);
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_DOWN);
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_DOWN);
    Lobby_See(&sLobbies[1], A, &lv);
    EXPECT(lv.selected == 5 && lv.rows[5].kind == COOP_LOBBY_ROW_LEAVE, "Leave is not the last row");
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_CONFIRM);
    EXPECT(sLobbies[1].selected == 0, "Leave did not put the selection back to the top");
    Run(500);
    EXPECT(View(A)->phase == COOP_MENU_IDLE, "Leave on the lobby row did not end the session");
    Lobby_See(&sLobbies[1], A, &lv);
    EXPECT(!lv.active, "the lobby stays after Leave");
    Lobby_See(&sLobbies[0], HOST, &lv);
    Lobby_Check(&lv);
    EXPECT(lv.playerLines == 1, "the host does not see player 2 gone");
    EXPECT(Lobby_Lines_Have(lv.message, lv.messageLines, "PLAYER 2 LEFT"), "the host is not told why player 2 left");

    // The host's Leave row ends hosting.
    CoopLobby_Key(&sLobbies[0], HOST, COOP_LOBBY_DOWN);
    CoopLobby_Key(&sLobbies[0], HOST, COOP_LOBBY_DOWN);
    CoopLobby_Key(&sLobbies[0], HOST, COOP_LOBBY_DOWN);
    Lobby_See(&sLobbies[0], HOST, &lv);
    EXPECT(lv.selected == 3 && lv.rows[3].kind == COOP_LOBBY_ROW_LEAVE, "the host's last row is not Leave");
    CoopLobby_Key(&sLobbies[0], HOST, COOP_LOBBY_CONFIRM);
    EXPECT(View(HOST)->phase == COOP_MENU_IDLE, "the host's Leave row did not end hosting");
    Menus_Close();
}

// ---- Lobby extras: room rows, rules, ready check, room info, event line, pictures and chat ----

static int32_t sFakeMode;
static int32_t sFakeLevel;

static int32_t Fake_ModeCount(void) {
    return 3;
}

static const char* Fake_ModeName(int32_t index) {
    static const char* const names[3] = { "Campaign", "Endless survival", "Boss Rush" };

    return ((index >= 0) && (index < 3)) ? names[index] : "";
}

static int32_t Fake_Mode(void) {
    return sFakeMode;
}

static void Fake_SetMode(int32_t index) {
    if ((index >= 0) && (index < 3)) {
        sFakeMode = index;
    }
}

static int32_t Fake_LevelCount(void) {
    return 3;
}

static const char* Fake_LevelName(int32_t index) {
    static const char* const names[3] = { "Corneria", "Aquas", "Venom 2" };

    return ((index >= 0) && (index < 3)) ? names[index] : "";
}

static int32_t Fake_LevelIndex(void) {
    return sFakeLevel;
}

static void Fake_SetLevel(int32_t index) {
    if ((index >= 0) && (index < 3)) {
        sFakeLevel = index;
    }
}

static const CoopLobbyRoomApi sFakeRoomApi = { Fake_ModeCount, Fake_ModeName,   Fake_Mode,       Fake_SetMode,
                                               Fake_LevelCount, Fake_LevelName, Fake_LevelIndex, Fake_SetLevel };

static void Test_LobbyExtras(void) {
    CoopLobbyView lv;
    CoopMenuView mv;
    CoopRoomInfo info;
    CoopRoomInfo got;
    CoopChat chat;
    char joined[COOP_SESSION_TEXT];
    uint32_t now;
    int i;

    sScenario = "lobby_extras";
    sFakeMode = 0;
    sFakeLevel = 0;
    Menus_Init(20);
    for (i = 0; i < MENUS; i++) {
        CoopLobby_Reset(&sLobbies[i]);
    }
    CoopLobby_SetRoomApi(&sFakeRoomApi);

    // Host alone: Start, Mode, Start level, Ship, Ship color and Leave; the rules line; its own line says HOST.
    CoopMenu_SetName(HOST, "Captain");
    Start_Host();
    Run(500);
    Lobby_See(&sLobbies[0], HOST, &lv);
    Lobby_Check(&lv);
    EXPECT(lv.rowCount == 6, "the host's lobby with room choices does not have six rows");
    EXPECT(lv.rows[0].kind == COOP_LOBBY_ROW_START && lv.rows[1].kind == COOP_LOBBY_ROW_MODE &&
               lv.rows[2].kind == COOP_LOBBY_ROW_LEVEL && lv.rows[3].kind == COOP_LOBBY_ROW_SHIP_MODEL &&
               lv.rows[4].kind == COOP_LOBBY_ROW_SHIP && lv.rows[5].kind == COOP_LOBBY_ROW_LEAVE,
           "the host's room rows are not Start, Mode, Start level, Ship, Ship color and Leave");
    EXPECT(strcmp(lv.rows[1].label, "MODE: CAMPAIGN") == 0, "the Mode row label");
    EXPECT(strcmp(lv.rows[2].label, "START LEVEL: CORNERIA") == 0, "the Start level row label");
    EXPECT(lv.ruleLines > 0, "the host's lobby shows no rules");
    Lobby_JoinLines(lv.rules, lv.ruleLines, joined, sizeof(joined));
    Expect_Has(joined, "ORIGINAL - SHARED LIVES - FRIENDLY OFF - READY OFF - MAX 4 - LATE JOIN", "the host's rules line");

    // Left and Right cycle the Mode and Start level rows; A moves each to its next choice.
    CoopLobby_Key(&sLobbies[0], HOST, COOP_LOBBY_DOWN);
    Lobby_See(&sLobbies[0], HOST, &lv);
    EXPECT(lv.selected == 1 && lv.rows[1].kind == COOP_LOBBY_ROW_MODE, "Down did not reach the Mode row");
    CoopLobby_Key(&sLobbies[0], HOST, COOP_LOBBY_RIGHT);
    Lobby_See(&sLobbies[0], HOST, &lv);
    EXPECT(sFakeMode == 1 && strcmp(lv.rows[1].label, "MODE: ENDLESS SURVIVAL") == 0,
           "Right did not move the mode to Endless survival");
    CoopLobby_Key(&sLobbies[0], HOST, COOP_LOBBY_LEFT);
    CoopLobby_Key(&sLobbies[0], HOST, COOP_LOBBY_LEFT);
    Lobby_See(&sLobbies[0], HOST, &lv);
    EXPECT(sFakeMode == 2 && strcmp(lv.rows[1].label, "MODE: BOSS RUSH") == 0,
           "Left did not wrap the mode from Endless survival to Boss Rush");
    CoopLobby_Key(&sLobbies[0], HOST, COOP_LOBBY_CONFIRM);
    Lobby_See(&sLobbies[0], HOST, &lv);
    EXPECT(sFakeMode == 0 && strcmp(lv.rows[1].label, "MODE: CAMPAIGN") == 0, "A on the Mode row did not move to the next mode");
    CoopLobby_Key(&sLobbies[0], HOST, COOP_LOBBY_DOWN);
    Lobby_See(&sLobbies[0], HOST, &lv);
    EXPECT(lv.selected == 2 && lv.rows[2].kind == COOP_LOBBY_ROW_LEVEL, "Down did not reach the Start level row");
    CoopLobby_Key(&sLobbies[0], HOST, COOP_LOBBY_RIGHT);
    Lobby_See(&sLobbies[0], HOST, &lv);
    EXPECT(sFakeLevel == 1 && strcmp(lv.rows[2].label, "START LEVEL: AQUAS") == 0,
           "Right did not move the start level to Aquas");
    CoopLobby_Key(&sLobbies[0], HOST, COOP_LOBBY_LEFT);
    Lobby_See(&sLobbies[0], HOST, &lv);
    EXPECT(sFakeLevel == 0 && strcmp(lv.rows[2].label, "START LEVEL: CORNERIA") == 0,
           "Left did not move the start level back to Corneria");
    CoopLobby_SetRoomApi(NULL);
    Lobby_See(&sLobbies[0], HOST, &lv);
    EXPECT(lv.rowCount == 4 && lv.rows[1].kind == COOP_LOBBY_ROW_SHIP_MODEL && lv.rows[2].kind == COOP_LOBBY_ROW_SHIP,
           "the room rows stay without the room API");
    CoopLobby_SetRoomApi(&sFakeRoomApi);
    CoopMenu_Leave(HOST);
    Run(500);

    // Ready check on: the client gets a Ready row and NOT READY in its line; the host's hint names player 2.
    Menus_Init(20);
    for (i = 0; i < MENUS; i++) {
        CoopLobby_Reset(&sLobbies[i]);
    }
    CoopMenu_SetName(HOST, "Captain");
    CoopMenu_SetName(A, "Sam");
    CoopMenu_SetReadyCheck(HOST, true);
    Start_Host();
    Run(100);
    Join(A);
    Pick(A, FALCO);
    Run(500);
    Lobby_See(&sLobbies[1], A, &lv);
    Lobby_Check(&lv);
    EXPECT(lv.rowCount == 7 && lv.rows[3].kind == COOP_LOBBY_ROW_SHIP_MODEL && lv.rows[4].kind == COOP_LOBBY_ROW_SHIP &&
               lv.rows[5].kind == COOP_LOBBY_ROW_READY && lv.rows[5].enabled && lv.rows[6].kind == COOP_LOBBY_ROW_LEAVE,
           "the client's rows with the ready check are not three choices, Ship, Ship color, Ready and Leave");
    EXPECT(strcmp(lv.rows[5].label, "READY") == 0, "the Ready row label with the client not ready");
    Expect_Has(lv.players[1], "NOT READY", "the client's line does not say not ready");
    Expect_Has(lv.players[0], "P1 HOST: CAPTAIN", "the host's line on the client does not say HOST");
    Lobby_See(&sLobbies[0], HOST, &lv);
    Lobby_Check(&lv);
    EXPECT(lv.hintLines > 0, "the host shows no hint with player 2 not ready");
    Lobby_JoinLines(lv.hint, lv.hintLines, joined, sizeof(joined));
    EXPECT(strcmp(joined, "WAITING FOR P2 TO GET READY.") == 0, "the host hint does not name player 2 not ready");
    Expect_Has(lv.players[1], "NOT READY", "the host's line for player 2 does not say not ready");
    Expect_Has(lv.players[0], " OK", "the host's own line does not say ready");
    EXPECT(!lv.rows[0].enabled, "the host can start while player 2 is not ready");
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_DOWN);
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_DOWN);
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_DOWN);
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_DOWN);
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_DOWN);
    Lobby_See(&sLobbies[1], A, &lv);
    EXPECT(lv.selected == 5, "Down did not reach the Ready row");
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_CONFIRM);
    Run(500);
    Lobby_See(&sLobbies[1], A, &lv);
    EXPECT(strcmp(lv.rows[5].label, "CANCEL READY") == 0, "A on the Ready row did not set ready");
    Expect_Has(lv.players[1], " READY", "the client's line does not say ready after Ready");
    Lobby_See(&sLobbies[0], HOST, &lv);
    Lobby_Check(&lv);
    EXPECT(lv.hintLines == 0 && lv.rows[0].enabled, "the host still waits when player 2 is ready");
    Expect_Has(lv.players[1], " READY", "the host's line for player 2 does not say ready");
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_CONFIRM);
    Run(500);
    Lobby_See(&sLobbies[0], HOST, &lv);
    EXPECT(!lv.rows[0].enabled, "the host can start after player 2 cancelled ready");
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_CONFIRM);
    Run(500);

    // Host room info: the client sees the host's rules, mode, start level and countdown; a client cannot set it.
    memset(&info, 0, sizeof(info));
    info.valid = true;
    info.balance = 1;
    info.sharedLives = 1;
    info.lives = 5;
    info.friendlyFire = 1;
    info.maxPlayers = 3;
    info.lateJoin = 0;
    info.readyCheck = 1;
    info.mode = 1;
    info.level = 1;
    info.countdown = 3;
    snprintf(info.modeName, sizeof(info.modeName), "Endless survival");
    snprintf(info.levelName, sizeof(info.levelName), "Aquas");
    EXPECT(CoopSession_SetRoomInfo(sMenus[0].session, &info), "the host could not set the room info");
    Run(500);
    {
        const CoopMenuView* v = View(A);

        EXPECT(v->hostRoom && v->hostBalanceCoop == 1 && v->hostSharedLives == 1 && v->hostLives == 5 &&
                   v->hostFriendlyFire == 1 && v->hostMaxPlayers == 3 && v->hostLateJoin == 0 &&
                   v->hostReadyCheck == 1 && v->hostCountdown == 3 && strcmp(v->hostModeName, "Endless survival") == 0 &&
                   strcmp(v->hostLevelName, "Aquas") == 0,
               "the client did not get the host's room info");
    }
    Lobby_See(&sLobbies[1], A, &lv);
    Lobby_Check(&lv);
    Lobby_JoinLines(lv.rules, lv.ruleLines, joined, sizeof(joined));
    Expect_Has(joined, "MODE: ENDLESS SURVIVAL - LEVEL: AQUAS - CO-OP - SHARED LIVES 5", "the client's rules do not start with the host's mode and level");
    Expect_Has(joined, "FRIENDLY HALF - READY ON - MAX 3", "the client's rules do not carry the host's rules");
    EXPECT(strstr(joined, "..") == NULL, "the client's rules were cut short");
    EXPECT(strstr(joined, "LATE JOIN") == NULL, "the client's rules show late join while the host has it off");
    EXPECT(lv.countdown == 3, "the client's lobby does not show the host's start countdown");
    info.countdown = 0;
    EXPECT(CoopSession_SetRoomInfo(sMenus[0].session, &info), "the host could not clear the countdown");
    Run(500);
    Lobby_See(&sLobbies[1], A, &lv);
    EXPECT(lv.countdown == 0, "the client's countdown stays after the host cleared it");
    EXPECT(!CoopSession_SetRoomInfo(sMenus[1].session, &info), "a client set room info");
    EXPECT(CoopSession_RoomInfo(sMenus[0].session, &got) && got.valid && got.lives == 5 && got.countdown == 0,
           "the host's room info is not kept");
    EXPECT(CoopSession_RoomInfo(sMenus[1].session, &got) && got.valid && got.maxPlayers == 3,
           "the client's room info is not kept");
    Menus_Close();
    Run(200);

    // The event line: nothing on the first tick, then a pick, a ship color, a join and a leave; it expires.
    Menus_Init(20);
    for (i = 0; i < MENUS; i++) {
        CoopLobby_Reset(&sLobbies[i]);
    }
    CoopLobby_SetRoomApi(NULL);
    CoopMenu_SetName(HOST, "Captain");
    CoopMenu_SetName(A, "Sam");
    Start_Host();
    Join(A);
    now = 1000;
    CoopMenu_View(HOST, &mv);
    CoopLobby_Tick(&sLobbies[0], &mv, now);
    CoopMenu_View(A, &mv);
    CoopLobby_Tick(&sLobbies[1], &mv, now);
    Lobby_See(&sLobbies[0], HOST, &lv);
    EXPECT(lv.log[0] == '\0', "the first lobby tick announced something");
    Pick(A, FALCO);
    Run(500);
    now += 100;
    CoopMenu_View(HOST, &mv);
    CoopLobby_Tick(&sLobbies[0], &mv, now);
    Lobby_See(&sLobbies[0], HOST, &lv);
    Lobby_TextOk(lv.log, "the event line for a character pick");
    EXPECT(strcmp(lv.log, "P2 CHOSE FALCO") == 0, "the event line does not name the character pick");
    CoopMenu_SetShip(HOST, 2);
    Run(500);
    now += 100;
    CoopMenu_View(HOST, &mv);
    CoopLobby_Tick(&sLobbies[0], &mv, now);
    Lobby_See(&sLobbies[0], HOST, &lv);
    EXPECT(strcmp(lv.log, "P1 CHANGED COLOR TO GOLD") == 0, "the event line does not name the ship color");
    CoopMenu_SetSeatShipModel(HOST, 0, 1);
    Run(500);
    now += 100;
    CoopMenu_View(HOST, &mv);
    CoopLobby_Tick(&sLobbies[0], &mv, now);
    Lobby_See(&sLobbies[0], HOST, &lv);
    EXPECT(strcmp(lv.log, "P1 CHANGED SHIP TO WOLFEN") == 0, "the event line does not name the ship model");
    CoopMenu_View(HOST, &mv);
    CoopLobby_Tick(&sLobbies[0], &mv, now + COOP_LOBBY_LOG_MS + 1);
    Lobby_See(&sLobbies[0], HOST, &lv);
    EXPECT(lv.log[0] == '\0', "the event line stays after its time");
    CoopMenu_SetName(B, "Buzz");
    EXPECT(CoopMenu_Join(B, SIM_ADDRESS, "45000", sNet.now), "joining did not start");
    Run(500);
    now += 200;
    CoopMenu_View(HOST, &mv);
    CoopLobby_Tick(&sLobbies[0], &mv, now);
    Lobby_See(&sLobbies[0], HOST, &lv);
    EXPECT(strcmp(lv.log, "P3 JOINED") == 0, "the event line does not announce a join");
    CoopMenu_Leave(B);
    Run(500);
    now += 100;
    CoopMenu_View(HOST, &mv);
    CoopLobby_Tick(&sLobbies[0], &mv, now);
    Lobby_See(&sLobbies[0], HOST, &lv);
    EXPECT(strcmp(lv.log, "P3 LEFT") == 0, "the event line does not announce a leave");
    Menus_Close();
    Run(200);

    // Player pictures: 48 x 48 from the session is sampled to 10 x 10 for the player list.
    {
        static uint8_t rgb[COOP_AVATAR_BYTES];

        Menus_Init(20);
        for (i = 0; i < MENUS; i++) {
            CoopLobby_Reset(&sLobbies[i]);
        }
        Start_Host();
        Join(A);
        for (i = 0; i < COOP_AVATAR_BYTES; i += 3) {
            rgb[i] = 200;
            rgb[i + 1] = 100;
            rgb[i + 2] = 50;
        }
        CoopMenu_SetAvatar(A, rgb);
        Run(3000);
        CoopMenu_View(HOST, &mv);
        CoopLobby_View(&sLobbies[0], &mv, &lv);
        CoopLobby_SetPictures(&lv, CoopSession_Avatars(sMenus[0].session));
        EXPECT(lv.playerLines == 2 && !lv.hasPicture[0] && lv.hasPicture[1],
               "the lobby pictures are not set from the session");
        EXPECT(lv.pictures[1][0] == 200 && lv.pictures[1][1] == 100 && lv.pictures[1][2] == 50 &&
                   lv.pictures[1][(COOP_LOBBY_PIC * COOP_LOBBY_PIC - 1) * 3 + 2] == 50,
               "the sampled picture pixels are not the picture's color");
        CoopLobby_SetPictures(&lv, NULL);
        EXPECT(!lv.hasPicture[1], "a NULL avatar list keeps the pictures");
        Menus_Close();
        Run(200);
    }

    // Chat and emote lines in the footer: the newest message within the chat show time, wrapped to the lobby's width.
    memset(&lv, 0, sizeof(lv));
    memset(&chat, 0, sizeof(chat));
    chat.count = 2;
    chat.lines[0].sender = 0;
    snprintf(chat.lines[0].speaker, sizeof(chat.lines[0].speaker), "Captain");
    snprintf(chat.lines[0].text, sizeof(chat.lines[0].text), "Nice shot!");
    chat.lines[0].atMs = 1000;
    chat.lines[1].sender = 1;
    snprintf(chat.lines[1].speaker, sizeof(chat.lines[1].speaker), "Sam");
    snprintf(chat.lines[1].text, sizeof(chat.lines[1].text), "Good luck!");
    chat.lines[1].atMs = 2000;
    CoopLobby_SetChat(&lv, &chat, 2500);
    EXPECT(strcmp(lv.chat, "SAM: GOOD LUCK!") == 0, "the lobby does not show the newest chat line");
    CoopLobby_SetChat(&lv, &chat, 2000 + COOP_CHAT_SHOW_MS);
    EXPECT(lv.chat[0] == '\0', "chat lines stay after their time in the lobby");
    chat.count = 1;
    snprintf(chat.lines[0].text, sizeof(chat.lines[0].text), "ABCDEFGHIJKLMNOPQRSTUVWXYZ ABCDEFGHIJKLMNOPQRSTUVWXYZ");
    chat.lines[0].atMs = 1000;
    CoopLobby_SetChat(&lv, &chat, 1500);
    EXPECT(strcmp(lv.chat, "CAPTAIN: ABCDEFGHIJKLMNOPQRSTUVWXYZ..") == 0,
           "the long chat message is not cut to one line");
    Lobby_TextOk(lv.chat, "a chat line the small font cannot draw in one line");

    // Quick emotes: the pad's B, Z and R bits and the raw keyboard letter B (once per press), blocked while the Co-op
    // window or a text field takes the keys, the key state kept through the frames the lobby is closed.
    {
        CoopLobby emoteLobby;

        memset(&emoteLobby, 0, sizeof(emoteLobby));
        EXPECT(CoopLobby_Emotes(&emoteLobby, true, 0x4000, false, false) == COOP_LOBBY_EMOTE_HI,
               "pad B is not the Hi! emote");
        EXPECT(CoopLobby_Emotes(&emoteLobby, true, 0x2000, false, false) == COOP_LOBBY_EMOTE_GOOD_LUCK,
               "pad Z is not the Good luck! emote");
        EXPECT(CoopLobby_Emotes(&emoteLobby, true, 0x0010, false, false) == COOP_LOBBY_EMOTE_READY,
               "pad R is not the Ready? emote");
        EXPECT(CoopLobby_Emotes(&emoteLobby, true, 0, false, false) == 0, "no key sends an emote");
        EXPECT(CoopLobby_Emotes(&emoteLobby, true, 0, true, false) == COOP_LOBBY_EMOTE_HI,
               "the keyboard letter B is not Hi!");
        EXPECT(CoopLobby_Emotes(&emoteLobby, true, 0, true, false) == 0, "a held B sends Hi! again");
        EXPECT(CoopLobby_Emotes(&emoteLobby, true, 0, false, false) == 0, "releasing B sends an emote");
        EXPECT(CoopLobby_Emotes(&emoteLobby, true, 0, true, true) == 0, "a blocked B sends an emote");
        EXPECT(CoopLobby_Emotes(&emoteLobby, true, 0x2000, true, true) == COOP_LOBBY_EMOTE_GOOD_LUCK,
               "the pad's Z emote does not send while the Co-op window is open");
        EXPECT(CoopLobby_Emotes(&emoteLobby, true, 0, true, false) == 0,
               "closing the window while B is held sends Hi!");
        EXPECT(CoopLobby_Emotes(&emoteLobby, false, 0, false, false) == 0, "a closed lobby sends an emote");
        EXPECT(CoopLobby_Emotes(&emoteLobby, true, 0, true, false) == COOP_LOBBY_EMOTE_HI,
               "B pressed while the lobby is closed is not Hi! once it opens");
        EXPECT(CoopLobby_Emotes(&emoteLobby, false, 0, true, false) == 0, "a closed lobby sends an emote");
        EXPECT(CoopLobby_Emotes(&emoteLobby, true, 0, true, false) == 0,
               "B held across the lobby's closed frames sends Hi!");
    }

    // Host auto start: one countdown per all-ready state; when the room is no longer eligible (a player unreadies,
    // joins or leaves) the next all-ready state begins a countdown again. A manual start or a cancel keeps it off.
    {
        CoopLobby autoLobby;

        memset(&autoLobby, 0, sizeof(autoLobby));
        EXPECT(!CoopLobby_AutoStart(NULL, true), "auto start with no lobby");
        EXPECT(!CoopLobby_AutoStart(&autoLobby, false), "auto start begins while not eligible");
        EXPECT(CoopLobby_AutoStart(&autoLobby, true), "auto start does not begin when every player is ready");
        EXPECT(!CoopLobby_AutoStart(&autoLobby, true), "auto start begins a second countdown for the same ready state");
        autoLobby.autoDone = true; // a manual start, or the host cancelled the countdown
        EXPECT(!CoopLobby_AutoStart(&autoLobby, true), "auto start begins again after the host cancelled");
        EXPECT(!CoopLobby_AutoStart(&autoLobby, false), "auto start begins while not eligible");
        EXPECT(CoopLobby_AutoStart(&autoLobby, true), "auto start does not begin when the room is ready again");
    }
}

static void Status_Check(const CoopStatusView* sv, const char* want, const char* what) {
    EXPECT(sv->show, what);
    if (strcmp(sv->line, want) != 0) {
        printf("status: got '%s', want '%s'\n", sv->line, want);
    }
    EXPECT(strcmp(sv->line, want) == 0, what);
    Lobby_TextOk(sv->line, "a status line the small font cannot draw in one line");
}

// The line on screen while the game waits (status.c): who paused, the countdown of a player coming back, the hold
// while the level starts again, and the wait for a player. The menu's view carries the same facts.
static void Test_Status(void) {
    CoopMenuView mv;
    CoopStatusView sv;

    sScenario = "status";
    memset(&mv, 0, sizeof(mv));
    CoopStatus_Line(&mv, -1, &sv);
    EXPECT(!sv.show, "a line shows with nothing to wait for");
    CoopStatus_Line(NULL, -1, &sv);
    EXPECT(!sv.show, "a line shows with no menu and no pause");
    CoopStatus_Line(NULL, 0, &sv);
    Status_Check(&sv, "PAUSED BY PLAYER 1", "the pause line with no menu");

    Menus_Init(20);
    Start_Three();
    EXPECT(CoopMenu_Start(HOST), "Start did nothing");
    Run(500);
    sWaitingFor = 1;
    sWaitingMs = 3400;
    CoopMenu_View(HOST, &mv);
    EXPECT(mv.waiting && mv.waitingPlayer == 1 && mv.waitingSeconds == 3, "the view does not hold the wait");
    CoopStatus_Line(&mv, -1, &sv);
    Status_Check(&sv, "WAITING FOR PLAYER 2 - 3 S", "the wait line");
    sWaitingMs = 0;

    CoopStatus_Line(&mv, 1, &sv);
    Status_Check(&sv, "PAUSED BY PLAYER 2", "the pause line");
    CoopStatus_Line(&mv, 0, &sv);
    Status_Check(&sv, "PAUSED BY PLAYER 1", "the pause line of player 1");

    memset(&mv, 0, sizeof(mv));
    mv.rejoining = true;
    mv.rejoinSecondsLeft = 5;
    CoopStatus_Line(&mv, -1, &sv);
    Status_Check(&sv, "WAITING FOR THE HOST - 5 S LEFT", "the rejoin line");
    mv.rejoinSecondsLeft = 30;
    CoopStatus_Line(&mv, -1, &sv);
    Status_Check(&sv, "WAITING FOR THE HOST - 30 S LEFT", "the longest rejoin line");

    memset(&mv, 0, sizeof(mv));
    mv.recovering = true;
    CoopStatus_Line(&mv, -1, &sv);
    Status_Check(&sv, "WAITING FOR THE LEVEL TO START AGAIN", "the recovery line");

    memset(&mv, 0, sizeof(mv));
    mv.waiting = true;
    mv.waitingPlayer = 3;
    mv.waitingSeconds = 4294967295u;
    CoopStatus_Line(&mv, -1, &sv);
    Status_Check(&sv, "WAITING FOR PLAYER 4 - 4294967295 S", "the widest wait line");
    Menus_Close();
}

static void Bad_JoinSteam(CoopMenu* m, const char* hostId, const char* needle) {
    int calls = sSteam.connectCalls;

    EXPECT(!CoopMenu_JoinSteam(m, hostId, sNet.now), "a bad Steam join input was taken");
    EXPECT(sSteam.connectCalls == calls, "a bad Steam join input reached the Steam transport");
    EXPECT(View(m)->phase == COOP_MENU_IDLE, "a bad Steam join input left the idle phase");
    Expect_Has(View(m)->message, needle, "the Steam join message does not say what is wrong");
}

static void Test_SteamInfo(void) {
    const CoopMenuView* v;

    sScenario = "steam_info";
    Menus_Init(0);
    v = View(HOST);
    EXPECT(v->steamSupport, "the menu has no Steam controls with a Steam backend");
    EXPECT(v->steamState == COOP_MENU_STEAM_UNCHECKED && v->steamText[0] == '\0' && v->steamId[0] == '\0',
           "an unchecked menu shows something about Steam");
    Expect_Lacks(v->status, "Steam", "the idle status talks about Steam");
    EXPECT(CoopMenu_CheckSteam(HOST), "the Steam check failed with Steam ready");
    EXPECT(sSteam.infoCalls == 1, "the Steam check did not ask the backend");
    v = View(HOST);
    EXPECT(v->steamState == COOP_MENU_STEAM_OK && strcmp(v->steamId, SIM_STEAM_SELF) == 0,
           "the view lacks the player's Steam ID");
    EXPECT(strcmp(v->steamText, "Your Steam name: Sim Fox") == 0, "the Steam line is not the player's Steam name");
    EXPECT(strcmp(v->steamName, "Sim Fox") == 0, "the view lacks the player's Steam name");
    // Without a Steam name the line shows the Steam ID.
    sSteam.infoName[0] = '\0';
    EXPECT(CoopMenu_CheckSteam(HOST), "the Steam check failed");
    EXPECT(strcmp(View(HOST)->steamText, "Your Steam ID: " SIM_STEAM_SELF) == 0,
           "the Steam line without a name is not the player's Steam ID");
    snprintf(sSteam.infoName, sizeof(sSteam.infoName), "%s", "Sim Fox");
    EXPECT(CoopMenu_CheckSteam(HOST), "the Steam check failed");
    Expect_Lacks(v->status, "Steam", "the idle status talks about Steam");
    Expect_Lacks(v->invite, "Steam", "an idle menu has a Steam invite");

    sSteam.infoState = COOP_MENU_STEAM_NO_LIBRARY;
    EXPECT(!CoopMenu_CheckSteam(HOST), "the Steam check passed with no Steam library");
    v = View(HOST);
    EXPECT(v->steamState == COOP_MENU_STEAM_NO_LIBRARY && v->steamId[0] == '\0',
           "the view lacks the missing-library state");
    EXPECT(strcmp(v->steamText,
                  "No Steam library found. Put steam_api64.dll (Windows) or libsteam_api.so (Linux) in the game's "
                  "folder, then try again.") == 0,
           "the missing-library line is wrong");

    sSteam.infoState = COOP_MENU_STEAM_NOT_RUNNING;
    EXPECT(!CoopMenu_CheckSteam(HOST), "the Steam check passed with Steam not running");
    v = View(HOST);
    EXPECT(v->steamState == COOP_MENU_STEAM_NOT_RUNNING && v->steamId[0] == '\0',
           "the view lacks the not-running state");
    EXPECT(strcmp(v->steamText, "Steam is not running or not logged in. Start Steam and log in, then try again.") == 0,
           "the not-running line is wrong");

    sSteam.infoState = COOP_MENU_STEAM_FAILED;
    snprintf(sSteam.infoWhy, sizeof(sSteam.infoWhy), "the Steam library is too old: it has no SteamAPI_InitFlat");
    EXPECT(!CoopMenu_CheckSteam(HOST), "the Steam check passed with a failure");
    v = View(HOST);
    EXPECT(v->steamState == COOP_MENU_STEAM_FAILED, "the view lacks the failed state");
    EXPECT(strcmp(v->steamText, "Steam could not start: the Steam library is too old: it has no SteamAPI_InitFlat") == 0,
           "the failed line does not carry the backend's detail");

    sSteam.infoWhy[0] = '\0';
    EXPECT(!CoopMenu_CheckSteam(HOST), "the Steam check passed with a failure");
    v = View(HOST);
    EXPECT(strcmp(v->steamText, "Steam could not start.") == 0, "the failed line without detail is wrong");

    // A backend that answers nothing must not leave the window checking Steam on every frame.
    sSteam.infoState = COOP_MENU_STEAM_UNCHECKED;
    EXPECT(!CoopMenu_CheckSteam(HOST), "the Steam check passed with no answer");
    v = View(HOST);
    EXPECT(v->steamState == COOP_MENU_STEAM_FAILED, "an empty Steam answer left the check unchecked");
    Expect_Has(v->steamText, "Steam could not start.", "an empty Steam answer has no line");
    Menus_Close();
}

static void Test_SteamBadInput(void) {
    static const char* const badNames[] = { "", NULL, "   " };
    char tooLong[COOP_MENU_STEAM_NAME_CHARS + 2];
    char ctrl[8] = "Sim Fox";
    size_t i;

    sScenario = "steam_bad_input";
    Menus_Init(0);
    memset(tooLong, 'a', sizeof(tooLong) - 1);
    tooLong[sizeof(tooLong) - 1] = '\0';
    for (i = 0; i < sizeof(badNames) / sizeof(badNames[0]); i++) {
        Bad_JoinSteam(A, badNames[i], "Enter the host's Steam name.");
    }
    // A Steam name is 1 to 64 bytes and has no control character in it; a 17-digit ID is still taken as an ID.
    Bad_JoinSteam(A, tooLong, "Enter the host's Steam name.");
    ctrl[3] = 0x0A;
    Bad_JoinSteam(A, ctrl, "Enter the host's Steam name.");
    ctrl[3] = 0x7F;
    Bad_JoinSteam(A, ctrl, "Enter the host's Steam name.");
    // A well-formed ID reaches Steam, and Steam's answer is the message.
    sSteam.connectState = COOP_MENU_STEAM_NOT_RUNNING;
    EXPECT(!CoopMenu_JoinSteam(A, SIM_STEAM_HOST, sNet.now), "Steam joining started with Steam not running");
    EXPECT(sSteam.connectCalls == 1 && strcmp(sSteam.lastHostId, SIM_STEAM_HOST) == 0,
           "a well-formed Steam ID did not reach Steam");
    EXPECT(View(A)->phase == COOP_MENU_IDLE, "a Steam join with Steam not running left the idle phase");
    Expect_Has(View(A)->message, "Steam is not running or not logged in.", "the join message does not say Steam is not running");
    Expect_Has(View(A)->message, "Start Steam and log in", "the join message does not say what to do");
    sSteam.connectState = COOP_MENU_STEAM_OK;
    // A host whose Steam library is missing, or whose Steam failed for another reason.
    sSteam.hostState = COOP_MENU_STEAM_NO_LIBRARY;
    EXPECT(!CoopMenu_HostSteam(HOST), "Steam hosting started without a Steam library");
    EXPECT(sSteam.hostCalls == 1, "Steam hosting did not reach the Steam transport");
    EXPECT(View(HOST)->phase == COOP_MENU_IDLE, "a Steam host without a library left the idle phase");
    Expect_Has(View(HOST)->message, "No Steam library found.", "the host message does not say the library is missing");
    Expect_Has(View(HOST)->message, "steam_api64.dll", "the host message does not name the library");
    Expect_Has(View(HOST)->message, "in the game's folder", "the host message does not say where to put the library");
    sSteam.hostState = COOP_MENU_STEAM_FAILED;
    snprintf(sSteam.hostWhy, sizeof(sSteam.hostWhy), "the Steam library is too old: it has no SteamAPI_InitFlat");
    EXPECT(!CoopMenu_HostSteam(HOST), "Steam hosting started with a failed Steam");
    Expect_Has(View(HOST)->message, "Steam could not start: the Steam library is too old",
               "the host message lacks Steam's detail");
    sSteam.hostWhy[0] = '\0';
    EXPECT(!CoopMenu_HostSteam(HOST), "Steam hosting started with a failed Steam");
    EXPECT(strcmp(View(HOST)->message, "Steam could not start.") == 0, "the host failure without detail is wrong");
    sSteam.hostState = COOP_MENU_STEAM_OK;
    // My own Steam ID: refused from the last check's ID, with Steam not asked again.
    sSteam.infoState = COOP_MENU_STEAM_OK;
    EXPECT(CoopMenu_CheckSteam(A), "the Steam check failed");
    Bad_JoinSteam(A, SIM_STEAM_SELF, "your own Steam ID");
    {
        CoopMenu m;
        int calls = sSteam.connectCalls;

        // A menu that was never checked: the backend reports the own ID, and the menu still names it.
        CoopMenu_Init(&m, &sSimBackend);
        EXPECT(!CoopMenu_JoinSteam(&m, SIM_STEAM_SELF, sNet.now), "joining my own Steam ID started");
        EXPECT(sSteam.connectCalls == calls + 1, "the unchecked own-ID join did not reach the Steam transport");
        Expect_Has(View(&m)->message, "your own Steam ID", "the Steam transport's own-ID refusal is not named");
        // A build without the Steam calls: no Steam support, and Host or Join says so.
        CoopMenu_Init(&m, &sSurviveBackend);
        EXPECT(!View(&m)->steamSupport, "a build without Steam claims Steam support");
        Expect_Has(View(&m)->steamText, "This build has no Steam support.", "a build without Steam does not say so");
        EXPECT(!CoopMenu_CheckSteam(&m), "the Steam check passed without a Steam backend");
        EXPECT(!CoopMenu_HostSteam(&m), "Steam hosting started without a Steam backend");
        EXPECT(View(&m)->phase == COOP_MENU_IDLE, "Steam hosting without a backend left the idle phase");
        EXPECT(strcmp(View(&m)->message, "This build has no Steam support.") == 0,
               "Steam hosting without a backend does not say why");
        calls = sSteam.connectCalls;
        EXPECT(!CoopMenu_JoinSteam(&m, SIM_STEAM_HOST, sNet.now), "Steam joining started without a Steam backend");
        EXPECT(sSteam.connectCalls == calls, "a build without Steam asked the Steam transport");
        EXPECT(strcmp(View(&m)->message, "This build has no Steam support.") == 0,
               "Steam joining without a backend does not say why");
    }
    Menus_Close();
}

static void Test_SteamHostJoin(void) {
    const CoopMenuView* v;

    sScenario = "steam_host_join";
    Menus_Init(0);
    EXPECT(CoopMenu_CheckSteam(HOST), "the Steam check failed");
    EXPECT(CoopMenu_HostSteam(HOST), "Steam hosting did not start");
    EXPECT(sSteam.hostCalls == 1 && sNet.lastTimeoutMs == COOP_MENU_TIMEOUT_MS,
           "the host's Steam transport did not get the menu's time-out");
    v = View(HOST);
    EXPECT(v->phase == COOP_MENU_HOSTING && v->steam && !v->relay, "the host is not hosting over Steam");
    Expect_Has(v->status, "Hosting on Steam, 1 of 4 players.", "the Steam host status is wrong");
    EXPECT(strcmp(v->steamId, SIM_STEAM_SELF) == 0, "the hosting view lacks the host's Steam ID");
    EXPECT(strcmp(v->steamName, "Sim Fox") == 0, "the hosting view lacks the host's Steam name");
    EXPECT(strcmp(v->invite, "Join my Starship Co-op game on Steam. My Steam name is Sim Fox, Steam ID " SIM_STEAM_SELF
                             ".") == 0,
           "the Steam invite text is wrong");
    // The client types the host's Steam ID, with spaces around it.
    EXPECT(CoopMenu_JoinSteam(A, "  " SIM_STEAM_HOST " ", sNet.now), "Steam joining did not start");
    EXPECT(sSteam.connectCalls == 1 && strcmp(sSteam.lastHostId, SIM_STEAM_HOST) == 0,
           "the Steam join did not reach the transport with the host's Steam ID");
    EXPECT(sNet.lastTimeoutMs == COOP_MENU_TIMEOUT_MS, "the client's Steam transport did not get the menu's time-out");
    v = View(A);
    EXPECT(v->phase == COOP_MENU_CONNECTING && v->steam, "the client is not connecting over Steam");
    Expect_Has(v->status, "Connecting to Sim Falco over Steam...", "the Steam connecting status is wrong");
    Run(500);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_JOINED, "the Steam client did not get in");
    Expect_Has(v->status, "In the session via Steam as player 2.", "the Steam joined status is wrong");
    EXPECT(strcmp(v->steamId, SIM_STEAM_SELF) == 0, "the joined view lost the player's Steam ID");
    EXPECT(strcmp(v->steamName, "Sim Fox") == 0, "the joined view lost the player's Steam name");
    Expect_Has(View(HOST)->status, "2 of 4 players.", "the Steam host does not count the client");
    EXPECT(View(HOST)->invite[0] != '\0' && View(A)->invite[0] == '\0', "the Steam invite is wrong for host or client");
    EXPECT(A->steam && strcmp(A->steamHostId, SIM_STEAM_HOST) == 0, "the client did not keep the host's Steam ID");
    Pick(A, FALCO);
    EXPECT(CoopMenu_Start(HOST), "Start did nothing on a Steam session");
    Run(500);
    EXPECT(sEnters[0] == 1 && sEnters[1] == 1, "a Steam session did not start the level for both games");
    CoopMenu_Leave(HOST);
    Run(500);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_IDLE && !v->steam, "the Steam client did not end with the host");
    EXPECT(!A->steam && A->steamHostId[0] == '\0', "leaving did not clear the client's Steam state");
    v = View(HOST);
    EXPECT(v->phase == COOP_MENU_IDLE && !v->steam && v->invite[0] == '\0', "leaving kept the host's Steam session");
    EXPECT(strcmp(v->steamId, SIM_STEAM_SELF) == 0, "leaving lost the player's Steam ID");
    Expect_Has(v->status, "Not in a session.", "the status after a Steam session is wrong");
    // A host whose Steam name is not known: the join line falls back to the Steam ID.
    sSteam.hostName[0] = '\0';
    EXPECT(CoopMenu_HostSteam(HOST), "Steam hosting did not start");
    EXPECT(CoopMenu_JoinSteam(A, SIM_STEAM_HOST, sNet.now), "Steam joining did not start");
    Expect_Has(View(A)->status, "Connecting to Steam ID " SIM_STEAM_HOST "...",
               "the connecting status without a host name is wrong");
    Menus_Close();
}

// What Steam friends see while a Steam session is open: on every tick the menu tells the backend who hosts and how
// many players are in the session (0 while a client connects), and nothing after the session ends.
// A Steam join by the host's Steam name: the lookup runs on the ticks, the connecting line names the host from the
// lookup even when Steam has no name for the host's ID, and a lookup that fails says why.
static void Test_SteamFind(void) {
    const CoopMenuView* v;
    CoopMenu m;
    CoopMenuBackend noFind;
    char longName[COOP_MENU_STEAM_NAME_CHARS + 2];
    char ctrl[8] = "Sim Fox";
    int connects;

    sScenario = "steam_find";
    // The name reaches the lookup trimmed; the first ticks report "still looking" (the status says so and a friend's
    // request waits), then the host it names is joined.
    Sim_Reset(0);
    CoopMenu_Init(&m, &sSimBackend);
    sSteam.findBusyCalls = 2;
    sSteam.findResult = 1;
    snprintf(sSteam.findHostId, sizeof(sSteam.findHostId), "%s", SIM_STEAM_HOST);
    snprintf(sSteam.findHostName, sizeof(sSteam.findHostName), "%s", "Sim Falco");
    sSteam.hostName[0] = '\0'; // Steam has no name for the host's ID: the lookup's name is used
    EXPECT(CoopMenu_JoinSteam(&m, "  Sim Falco  ", sNet.now), "joining by Steam name did not start");
    EXPECT(sSteam.findCalls == 1 && strcmp(sSteam.findName, "Sim Falco") == 0,
           "the Steam name join did not reach the lookup trimmed");
    v = View(&m);
    EXPECT(v->phase == COOP_MENU_IDLE && v->message[0] == '\0',
           "a lookup on its way opened a session or left a message");
    EXPECT(strcmp(v->status, "Looking for Sim Falco on Steam...") == 0, "the looking status is wrong");
    CoopMenu_Tick(&m, sNet.now);
    EXPECT(sSteam.findCalls == 2 && m.phase == COOP_MENU_IDLE, "the tick did not ask the lookup again");
    EXPECT(sSteam.joinRequestCalls == 0, "a friend's request was polled while a Steam name lookup was on its way");
    EXPECT(strcmp(View(&m)->status, "Looking for Sim Falco on Steam...") == 0, "the looking status did not stay");
    CoopMenu_Tick(&m, sNet.now);
    v = View(&m);
    EXPECT(sSteam.findCalls == 3 && v->phase == COOP_MENU_CONNECTING && m.steam,
           "the host the lookup named was not joined");
    EXPECT(sSteam.connectCalls == 1 && strcmp(sSteam.lastHostId, SIM_STEAM_HOST) == 0,
           "the lookup's host ID did not reach the Steam transport");
    EXPECT(strcmp(v->status, "Connecting to Sim Falco over Steam...") == 0,
           "the connecting line did not use the lookup's host name");
    CoopMenu_Leave(&m);
    // A corrected name clicked while a lookup is on its way asks Steam for the new name and joins that host.
    Sim_Reset(0);
    CoopMenu_Init(&m, &sSimBackend);
    sSteam.findBusyCalls = 1;
    sSteam.findResult = 1;
    snprintf(sSteam.findHostId, sizeof(sSteam.findHostId), "%s", SIM_STEAM_HOST);
    snprintf(sSteam.findHostName, sizeof(sSteam.findHostName), "%s", "Sim Fox");
    sSteam.hostName[0] = '\0';
    EXPECT(CoopMenu_JoinSteam(&m, "Sim Falco", sNet.now), "joining by a Steam name did not start");
    EXPECT(CoopMenu_JoinSteam(&m, "Sim Fox", sNet.now), "joining by the corrected Steam name did not start");
    EXPECT(sSteam.findCalls == 2 && strcmp(sSteam.findName, "Sim Fox") == 0,
           "the corrected Steam name did not reach the lookup");
    v = View(&m);
    EXPECT(v->phase == COOP_MENU_CONNECTING && strcmp(v->status, "Connecting to Sim Fox over Steam...") == 0,
           "the corrected Steam name did not join the host it named");
    CoopMenu_Leave(&m);
    // A lookup that fails says why and brings the window up, once; it is not asked again.
    Sim_Reset(0);
    CoopMenu_Init(&m, &sSimBackend);
    sSteam.findResult = 2;
    snprintf(sSteam.findWhy, sizeof(sSteam.findWhy), "%s",
             "no Steam game was found under the host name Nobody. Check the name, and that the host clicked Host on "
             "Steam");
    EXPECT(!CoopMenu_JoinSteam(&m, "Nobody", sNet.now), "a Steam name that was not found reported a start");
    v = View(&m);
    EXPECT(v->phase == COOP_MENU_IDLE && m.steamFind[0] == '\0', "a failed lookup left a join pending");
    EXPECT(strcmp(v->status, "Not in a session.") == 0, "the status after a failed lookup is wrong");
    EXPECT(strcmp(v->message, sSteam.findWhy) == 0, "the failed lookup does not say why");
    EXPECT(CoopMenu_WantsEyes(&m), "the window did not come up for a failed lookup");
    EXPECT(!CoopMenu_WantsEyes(&m), "the window wants the player's eyes twice for one failed lookup");
    connects = sSteam.connectCalls;
    CoopMenu_Tick(&m, sNet.now);
    EXPECT(sSteam.findCalls == 1 && sSteam.connectCalls == connects,
           "a failed lookup was asked again or asked the Steam transport");
    // A 17-digit Steam ID still joins directly, with no lookup; a name longer than 64 bytes, or with a control
    // character, is refused before Steam is asked.
    Sim_Reset(0);
    CoopMenu_Init(&m, &sSimBackend);
    EXPECT(CoopMenu_JoinSteam(&m, SIM_STEAM_HOST, sNet.now), "joining by Steam ID did not start");
    EXPECT(sSteam.findCalls == 0 && sSteam.connectCalls == 1 && strcmp(sSteam.lastHostId, SIM_STEAM_HOST) == 0,
           "a Steam ID went to the lookup instead of the Steam transport");
    CoopMenu_Leave(&m);
    memset(longName, 'a', sizeof(longName) - 1);
    longName[sizeof(longName) - 1] = '\0';
    Bad_JoinSteam(&m, longName, "Enter the host's Steam name.");
    ctrl[3] = 0x0A;
    Bad_JoinSteam(&m, ctrl, "Enter the host's Steam name.");
    ctrl[3] = 0x7F;
    Bad_JoinSteam(&m, ctrl, "Enter the host's Steam name.");
    EXPECT(sSteam.findCalls == 0, "a bad Steam name reached the lookup");
    // A build with Steam but without the lookup: a name says so, and an ID still works.
    Sim_Reset(0);
    noFind = sSimBackend;
    noFind.steamFindHost = NULL;
    CoopMenu_Init(&m, &noFind);
    EXPECT(!CoopMenu_JoinSteam(&m, "Sim Falco", sNet.now), "a build without the lookup joined by name");
    EXPECT(strcmp(View(&m)->message, "This build cannot join by Steam name.") == 0,
           "a build without the lookup does not say why");
    EXPECT(CoopMenu_JoinSteam(&m, SIM_STEAM_HOST, sNet.now), "a Steam ID did not work without the lookup");
    CoopMenu_Leave(&m);
    // A session the player opens while a lookup is on its way drops the lookup.
    Sim_Reset(0);
    CoopMenu_Init(&m, &sSimBackend);
    sSteam.findBusyCalls = 1;
    sSteam.findResult = 1;
    snprintf(sSteam.findHostId, sizeof(sSteam.findHostId), "%s", SIM_STEAM_HOST);
    EXPECT(CoopMenu_JoinSteam(&m, "Sim Falco", sNet.now), "joining by Steam name did not start");
    EXPECT(CoopMenu_Host(&m, "0"), "hosting did not start while a lookup was on its way");
    CoopMenu_Leave(&m);
    connects = sSteam.connectCalls;
    CoopMenu_Tick(&m, sNet.now);
    EXPECT(sSteam.findCalls == 1 && sSteam.connectCalls == connects && m.phase == COOP_MENU_IDLE,
           "a Steam name lookup survived a session the player opened");
    Menus_Close();
}

static void Test_SteamPresence(void) {
    int calls;

    sScenario = "steam_presence";
    Menus_Init(0);
    EXPECT(CoopMenu_CheckSteam(HOST), "the Steam check failed");
    EXPECT(CoopMenu_HostSteam(HOST), "Steam hosting did not start");
    CoopMenu_Tick(HOST, sNet.now);
    EXPECT(sSteam.presenceCalls == 1 && sSteam.presenceHosting && sSteam.presencePlayers == 1,
           "the host did not tell Steam it hosts with 1 player");
    EXPECT(CoopMenu_JoinSteam(A, SIM_STEAM_HOST, sNet.now), "Steam joining did not start");
    CoopMenu_Tick(A, sNet.now);
    EXPECT(sSteam.presenceCalls == 2 && !sSteam.presenceHosting && sSteam.presencePlayers == 0,
           "a connecting client did not tell Steam about no session");
    Run(500);
    EXPECT(View(A)->phase == COOP_MENU_JOINED, "the Steam client did not get in");
    CoopMenu_Tick(HOST, sNet.now);
    EXPECT(sSteam.presenceHosting && sSteam.presencePlayers == 2, "the host did not tell Steam about 2 players");
    CoopMenu_Tick(A, sNet.now);
    EXPECT(!sSteam.presenceHosting && sSteam.presencePlayers == 2, "the client did not tell Steam about 2 players");
    // A client that leaves: the host's count goes down to 1.
    CoopMenu_Leave(A);
    Run(500);
    CoopMenu_Tick(HOST, sNet.now);
    EXPECT(sSteam.presenceHosting && sSteam.presencePlayers == 1,
           "the host did not tell Steam about 1 player after a client left");
    // The client comes back: no player count on the way, 2 again once in.
    EXPECT(CoopMenu_JoinSteam(A, SIM_STEAM_HOST, sNet.now), "Steam joining did not start");
    CoopMenu_Tick(A, sNet.now);
    EXPECT(!sSteam.presenceHosting && sSteam.presencePlayers == 0,
           "a client coming back did not tell Steam about no session");
    Run(500);
    EXPECT(View(A)->phase == COOP_MENU_JOINED, "the Steam client did not get back in");
    CoopMenu_Tick(A, sNet.now);
    EXPECT(!sSteam.presenceHosting && sSteam.presencePlayers == 2,
           "the client did not tell Steam about 2 players after coming back");
    // No session any more: neither side tells Steam about one.
    CoopMenu_Leave(HOST);
    Run(500);
    EXPECT(View(A)->phase == COOP_MENU_IDLE && !A->steam, "the Steam client did not end with the host");
    calls = sSteam.presenceCalls;
    CoopMenu_Tick(HOST, sNet.now);
    CoopMenu_Tick(A, sNet.now);
    EXPECT(sSteam.presenceCalls == calls, "a menu told Steam about a session that had ended");
    // A build without the presence call: a Steam host ticks and stays in its session.
    {
        CoopMenu m;

        Sim_Reset(0);
        CoopMenu_Init(&m, &sNoSteamFriendsBackend);
        EXPECT(CoopMenu_HostSteam(&m), "Steam hosting did not start without the presence call");
        calls = sSteam.presenceCalls;
        CoopMenu_Tick(&m, sNet.now);
        EXPECT(sSteam.presenceCalls == calls && m.phase == COOP_MENU_HOSTING,
               "a build without the presence call told Steam about presence, or lost its session");
        CoopMenu_Leave(&m);
    }
    Menus_Close();
}

static void Test_SteamRejoin(void) {
    const CoopMenuView* v;
    int i;

    sScenario = "steam_rejoin";
    Menus_Init(20);
    for (i = 0; i < MENUS; i++) {
        CoopMenu_Init(&sMenus[i], &sResumeBackend);
    }
    sResumeCalls = 0;
    sResumeAnswer = true;
    EXPECT(CoopMenu_CheckSteam(HOST), "the Steam check failed");
    EXPECT(CoopMenu_HostSteam(HOST), "Steam hosting did not start");
    EXPECT(CoopMenu_JoinSteam(A, SIM_STEAM_HOST, sNet.now), "Steam joining did not start");
    Run(500);
    Pick(A, FALCO);
    EXPECT(CoopMenu_Start(HOST), "Start did nothing");
    Run(500);
    sNet.cut = true;
    Run(COOP_MENU_TIMEOUT_MS + 1000);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_CONNECTING, "the Steam client did not try to come back");
    Expect_Has(v->status, "Coming back to Sim Falco over Steam...", "the Steam coming back status is wrong");
    EXPECT(sSteam.connectCalls == 2 && strcmp(sSteam.lastHostId, SIM_STEAM_HOST) == 0,
           "the Steam rejoin did not use the saved host Steam ID");
    sNet.cut = false;
    Run(2500);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_JOINED && sSessionsEnded == 0, "the Steam client did not get back in");
    Expect_Has(v->status, "In the session via Steam as player 2.", "the Steam status after coming back is wrong");
    EXPECT(sResumeCalls == 1, "the host's game was not asked to go on after a Steam rejoin");
    // Steam stops while the client is on its way back: the next try fails, the client ends, and says why.
    sNet.cut = true;
    Run(COOP_MENU_TIMEOUT_MS + 1000);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_CONNECTING && sSteam.connectCalls == 3, "the Steam client did not try to come back again");
    sSteam.connectState = COOP_MENU_STEAM_NOT_RUNNING;
    Run(COOP_MENU_TIMEOUT_MS + 1000);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_IDLE && !v->steam, "a Steam rejoin with Steam gone left the session open");
    EXPECT(sSteam.connectCalls == 4, "the failed Steam retry was not made");
    Expect_Has(v->message, "Could not come back to the session over Steam. Steam is not running or not logged in.",
               "the Steam rejoin failure does not say Steam is not running");
    EXPECT(v->steamState == COOP_MENU_STEAM_NOT_RUNNING, "the Steam line did not keep the last Steam state");
    sSteam.connectState = COOP_MENU_STEAM_OK;
    sNet.cut = false;
    Menus_Close();
}

static void Test_SteamFriends(void) {
    const CoopMenuView* v;
    CoopMenu m;

    sScenario = "steam_friends";
    Menus_Init(0);
    // Only the host and the client get the Steam backend here: the other idle menus would ask Steam and poll for
    // requests on every tick too (steam_friends_start checks that they do).
    CoopMenu_Init(B, &sSurviveBackend);
    CoopMenu_Init(C, &sSurviveBackend);
    CoopMenu_Init(D, &sSurviveBackend);
    EXPECT(CoopMenu_CheckSteam(HOST), "the Steam check failed");
    v = View(HOST);
    EXPECT(v->steamFriends, "the view does not offer Steam friends");
    // Inviting needs a Steam session this player hosts: idle and a client do not reach Steam.
    {
        int calls = sSteam.inviteCalls;

        EXPECT(!CoopMenu_InviteSteam(A), "inviting worked with no session");
        EXPECT(sSteam.inviteCalls == calls, "inviting without a session asked Steam");
    }
    EXPECT(CoopMenu_HostSteam(HOST), "Steam hosting did not start");
    sSteam.inviteOk = true;
    EXPECT(CoopMenu_InviteSteam(HOST), "inviting Steam friends failed");
    EXPECT(sSteam.inviteCalls == 1, "inviting Steam friends did not reach Steam");
    EXPECT(strcmp(View(HOST)->message, "") == 0, "a good invite left a message");
    {
        int calls = sSteam.inviteCalls;

        EXPECT(!CoopMenu_InviteSteam(A), "a player who is not hosting could open an invite window");
        EXPECT(sSteam.inviteCalls == calls, "a player who is not hosting asked Steam for an invite");
    }
    sSteam.inviteOk = false;
    snprintf(sSteam.inviteWhy, sizeof(sSteam.inviteWhy), "this Steam library has no lobby support");
    EXPECT(!CoopMenu_InviteSteam(HOST), "inviting Steam friends worked without a lobby");
    Expect_Has(View(HOST)->message, "Could not open the Steam invite window.",
               "the failed Steam invite does not say what went wrong");
    Expect_Has(View(HOST)->message, "no lobby support", "the failed Steam invite lacks Steam's detail");
    sSteam.inviteWhy[0] = '\0';
    // A friend's "Join game" from the Steam friends list: while idle and Steam is OK, the tick joins the friend's game
    // (the friend hosts the game HOST has open here).
    sSteam.infoState = COOP_MENU_STEAM_OK;
    EXPECT(CoopMenu_CheckSteam(A), "the Steam check failed");
    {
        int connects = sSteam.connectCalls;

        sSteam.joinRequestResult = 1;
        snprintf(sSteam.joinRequestHost, sizeof(sSteam.joinRequestHost), "%s", SIM_STEAM_HOST);
        Run(16);
        EXPECT(sSteam.joinRequestCalls == 1, "the tick did not poll for a Steam friend's request");
        EXPECT(A->phase == COOP_MENU_CONNECTING && A->steam, "a friend's Steam request did not start the join");
        EXPECT(sSteam.connectCalls == connects + 1 && strcmp(sSteam.lastHostId, SIM_STEAM_HOST) == 0,
               "the friend's Steam request did not reach Steam with the host's ID");
        Expect_Has(View(A)->status, "Connecting to Sim Falco over Steam...", "the friend-join status is wrong");
        Run(500);
        EXPECT(View(A)->phase == COOP_MENU_JOINED, "the friend-join client did not get in");
    }
    // A client in a friend's game: no invite window for it.
    {
        int calls = sSteam.inviteCalls;

        sSteam.inviteOk = true;
        EXPECT(!CoopMenu_InviteSteam(A), "a client could open the host's invite window");
        EXPECT(sSteam.inviteCalls == calls, "a client's invite reached Steam");
        sSteam.inviteOk = false;
    }
    // With a session open, a request is not polled.
    {
        int calls = sSteam.joinRequestCalls;

        sSteam.joinRequestResult = 1;
        snprintf(sSteam.joinRequestHost, sizeof(sSteam.joinRequestHost), "%s", SIM_STEAM_HOST);
        Run(16);
        EXPECT(sSteam.joinRequestCalls == calls, "a Steam friend's request was polled while a session was open");
    }
    CoopMenu_Leave(A);
    // A friend's lobby that cannot be joined: the message says why and nothing opens.
    {
        int connects = sSteam.connectCalls;

        sSteam.joinRequestResult = 2;
        snprintf(sSteam.joinRequestWhy, sizeof(sSteam.joinRequestWhy), "the lobby is full (Steam code 4)");
        Run(16);
        EXPECT(A->phase == COOP_MENU_IDLE, "a failed friend join left the idle phase");
        EXPECT(sSteam.connectCalls == connects, "a failed friend join asked the Steam transport");
        Expect_Has(View(A)->message, "Could not join your friend's Steam game. the lobby is full",
                   "the failed friend join does not say why");
    }
    // With Steam not OK, nothing is polled.
    {
        int calls = sSteam.joinRequestCalls;

        sSteam.infoState = COOP_MENU_STEAM_NOT_RUNNING;
        EXPECT(!CoopMenu_CheckSteam(A), "the Steam check passed with Steam not running");
        sSteam.joinRequestResult = 1;
        snprintf(sSteam.joinRequestHost, sizeof(sSteam.joinRequestHost), "%s", SIM_STEAM_HOST);
        Run(16);
        EXPECT(sSteam.joinRequestCalls == calls, "a Steam friend's request was polled with Steam not running");
        sSteam.joinRequestResult = 0;
        sSteam.infoState = COOP_MENU_STEAM_OK;
    }
    // A build with Steam but without the friends calls: no Invite friends, and no polling.
    {
        int calls = sSteam.joinRequestCalls;

        CoopMenu_Init(&m, &sNoSteamFriendsBackend);
        EXPECT(CoopMenu_CheckSteam(&m), "the Steam check failed without friends calls");
        EXPECT(!View(&m)->steamFriends, "a build without friends calls offers Steam friends");
        EXPECT(CoopMenu_HostSteam(&m), "Steam hosting did not start without friends calls");
        EXPECT(!CoopMenu_InviteSteam(&m), "a build without friends calls could invite");
        EXPECT(strcmp(View(&m)->message, "This build cannot invite Steam friends.") == 0,
               "the missing Steam friends line is wrong");
        sSteam.joinRequestResult = 1;
        snprintf(sSteam.joinRequestHost, sizeof(sSteam.joinRequestHost), "%s", SIM_STEAM_HOST);
        CoopMenu_Tick(&m, sNet.now);
        EXPECT(sSteam.joinRequestCalls == calls, "a build without friends calls polled for Steam friends");
        sSteam.joinRequestResult = 0;
        CoopMenu_Leave(&m);
    }
    Menus_Close();
}

// A game whose Co-op window was never opened: the menu's first tick asks Steam by itself, then polls for a Steam
// friend's request to play, and a request brings the window up by itself (CoopMenu_WantsEyes).
static void Test_SteamFriendsStart(void) {
    const CoopMenuView* v;
    CoopMenu m;

    sScenario = "steam_friends_start";
    // A new menu (no Check Steam, the window never drawn): the first tick asks Steam once, then polls for requests.
    Sim_Reset(0);
    CoopMenu_Init(&m, &sSimBackend);
    EXPECT(sSteam.infoCalls == 0 && sSteam.joinRequestCalls == 0, "a new menu asked Steam before its first tick");
    EXPECT(!CoopMenu_WantsEyes(&m), "the window wants the player's eyes before anything happened");
    CoopMenu_Tick(&m, sNet.now);
    EXPECT(sSteam.infoCalls == 1, "the first tick did not ask Steam");
    EXPECT(sSteam.joinRequestCalls == 1, "the first tick did not poll for a Steam friend's request");
    v = View(&m);
    EXPECT(v->steamState == COOP_MENU_STEAM_OK && strcmp(v->steamId, SIM_STEAM_SELF) == 0,
           "the menu has no Steam ID after the first tick asked Steam");
    EXPECT(!CoopMenu_WantsEyes(&m), "asking Steam brought the window up");
    CoopMenu_Tick(&m, sNet.now);
    CoopMenu_Tick(&m, sNet.now);
    EXPECT(sSteam.infoCalls == 1, "a later tick asked Steam again");
    EXPECT(sSteam.joinRequestCalls == 3, "a later tick stopped polling for a Steam friend's request");
    // A friend's request reaches the join, and the window comes up by itself for it, once.
    sSteam.joinRequestResult = 1;
    snprintf(sSteam.joinRequestHost, sizeof(sSteam.joinRequestHost), "%s", SIM_STEAM_HOST);
    CoopMenu_Tick(&m, sNet.now);
    EXPECT(m.phase == COOP_MENU_CONNECTING && m.steam, "the friend's request did not start the join");
    EXPECT(sSteam.connectCalls == 1 && strcmp(sSteam.lastHostId, SIM_STEAM_HOST) == 0,
           "the friend's request did not reach Steam with the host's ID");
    EXPECT(CoopMenu_WantsEyes(&m), "the window did not come up for a friend's request");
    EXPECT(!CoopMenu_WantsEyes(&m), "the window wants the player's eyes twice for one request");
    CoopMenu_Leave(&m);
    // A request that fails brings the window up too, with the reason.
    sSteam.joinRequestResult = 2;
    snprintf(sSteam.joinRequestWhy, sizeof(sSteam.joinRequestWhy), "the lobby is full (Steam code 4)");
    CoopMenu_Tick(&m, sNet.now);
    v = View(&m);
    EXPECT(v->phase == COOP_MENU_IDLE, "a failed friend join left the idle phase");
    EXPECT(strcmp(v->message, "Could not join your friend's Steam game. the lobby is full (Steam code 4)") == 0,
           "the failed friend join does not say why");
    EXPECT(CoopMenu_WantsEyes(&m), "the window did not come up for a failed friend join");
    EXPECT(!CoopMenu_WantsEyes(&m), "the window wants the player's eyes twice for one failed request");
    CoopMenu_Leave(&m);
    // Steam not running at the first tick: Steam is asked once, no request is polled, and the window stays closed.
    Sim_Reset(0);
    sSteam.infoState = COOP_MENU_STEAM_NOT_RUNNING;
    CoopMenu_Init(&m, &sSimBackend);
    CoopMenu_Tick(&m, sNet.now);
    EXPECT(sSteam.infoCalls == 1 && sSteam.joinRequestCalls == 0,
           "a first tick with Steam not running did not ask Steam once, or polled for a request");
    v = View(&m);
    EXPECT(v->steamState == COOP_MENU_STEAM_NOT_RUNNING, "the view lacks the not-running state after the first tick");
    sSteam.joinRequestResult = 1;
    snprintf(sSteam.joinRequestHost, sizeof(sSteam.joinRequestHost), "%s", SIM_STEAM_HOST);
    CoopMenu_Tick(&m, sNet.now);
    EXPECT(sSteam.infoCalls == 1 && sSteam.joinRequestCalls == 0 && m.phase == COOP_MENU_IDLE,
           "a later tick asked Steam again, or joined, with Steam not running");
    EXPECT(!CoopMenu_WantsEyes(&m), "the window came up with Steam not running and no request");
    // A build without the Steam friends calls does not ask Steam from the tick either.
    Sim_Reset(0);
    CoopMenu_Init(&m, &sNoSteamFriendsBackend);
    CoopMenu_Tick(&m, sNet.now);
    EXPECT(sSteam.infoCalls == 0 && sSteam.joinRequestCalls == 0,
           "a build without friends calls asked Steam from the tick");
    v = View(&m);
    EXPECT(v->steamState == COOP_MENU_STEAM_UNCHECKED && !v->steamFriends,
           "a build without friends calls changed the Steam line on its own");
    // In the tick loop, with no Check Steam and no window: a host that hosts over Steam and a friend's request get
    // into one session. Run ticks every menu, as the game ticks its own.
    Menus_Init(0);
    Run(16);
    EXPECT(sSteam.infoCalls == MENUS, "the menus did not each ask Steam once on their first tick");
    EXPECT(strcmp(View(HOST)->steamId, SIM_STEAM_SELF) == 0 && strcmp(View(A)->steamId, SIM_STEAM_SELF) == 0,
           "the menus have no Steam ID after their first ticks");
    EXPECT(CoopMenu_HostSteam(HOST), "Steam hosting did not start on a menu that only ticked");
    sSteam.joinRequestResult = 1;
    snprintf(sSteam.joinRequestHost, sizeof(sSteam.joinRequestHost), "%s", SIM_STEAM_HOST);
    Run(SIM_STEP_MS);
    EXPECT(View(A)->phase == COOP_MENU_CONNECTING && A->steam, "the friend did not start to join after one tick");
    EXPECT(CoopMenu_WantsEyes(A), "the friend's window did not come up");
    EXPECT(!CoopMenu_WantsEyes(HOST), "the host's window came up for the friend's request");
    EXPECT(!CoopMenu_WantsEyes(B) && !CoopMenu_WantsEyes(C), "another idle game's window came up for a request");
    Run(500);
    EXPECT(View(A)->phase == COOP_MENU_JOINED, "the friend did not get into the host's Steam game");
    Expect_Has(View(A)->status, "In the session via Steam as player 2.", "the friend-join status is wrong");
    EXPECT(!CoopMenu_WantsEyes(A), "the window wants the player's eyes again after the join");
    Menus_Close();
}

// Steam's +connect_lobby argument: a friend's "Join game" while the game was not running started this game with the
// friend's lobby ID. The tick joins that lobby once Steam is OK, like a friend's request, and the window comes up.
static void Test_SteamLobby(void) {
    static const char* const badIds[] = { "",           NULL,     "abc",       "12345x", "123456789012345678901",
                                          " 123",       "123 ",   "0",         "0123",   "+123",
                                          "-123",       "18446744073709551616" };
    const CoopMenuView* v;
    CoopMenu m;
    size_t i;

    sScenario = "steam_lobby";
    // A lobby ID is 1 to 20 digits; anything else is refused and leaves no lobby pending.
    Sim_Reset(0);
    CoopMenu_Init(&m, &sSimBackend);
    for (i = 0; i < sizeof(badIds) / sizeof(badIds[0]); i++) {
        EXPECT(!CoopMenu_JoinSteamLobby(&m, badIds[i]), "a bad Steam lobby ID was taken");
    }
    CoopMenu_Tick(&m, sNet.now);
    EXPECT(sSteam.infoCalls == 1 && sSteam.joinLobbyCalls == 0 && sSteam.joinRequestCalls == 1,
           "a bad Steam lobby ID asked Steam or polled for a request");
    EXPECT(!CoopMenu_WantsEyes(&m), "a bad Steam lobby ID brought the window up");
    // A good lobby ID: the first tick asks Steam once and starts the lobby join; the lobby join takes a few ticks,
    // then the menu joins the host it names, and the window comes up by itself, once.
    Sim_Reset(0);
    CoopMenu_Init(&m, &sSimBackend);
    EXPECT(CoopMenu_JoinSteamLobby(&m, "109775240917155234"), "a good Steam lobby ID was refused");
    sSteam.joinLobbyResult = 0;
    CoopMenu_Tick(&m, sNet.now);
    EXPECT(sSteam.infoCalls == 1, "the first tick did not ask Steam");
    EXPECT(sSteam.joinLobbyCalls == 1 && strcmp(sSteam.joinLobbyId, "109775240917155234") == 0,
           "the first tick did not start the lobby join with the lobby ID");
    EXPECT(sSteam.joinRequestCalls == 0, "a pending lobby polled for a friend's request");
    EXPECT(m.phase == COOP_MENU_IDLE && !CoopMenu_WantsEyes(&m), "the lobby join on its way opened the window or joined");
    CoopMenu_Tick(&m, sNet.now);
    EXPECT(sSteam.joinLobbyCalls == 2 && sSteam.infoCalls == 1,
           "a later tick stopped the lobby join or asked Steam again");
    sSteam.joinLobbyResult = 1;
    snprintf(sSteam.joinLobbyHost, sizeof(sSteam.joinLobbyHost), "%s", SIM_STEAM_HOST);
    CoopMenu_Tick(&m, sNet.now);
    EXPECT(m.phase == COOP_MENU_CONNECTING && m.steam, "the lobby join did not start the join");
    EXPECT(sSteam.connectCalls == 1 && strcmp(sSteam.lastHostId, SIM_STEAM_HOST) == 0,
           "the lobby join did not reach Steam with the host's ID");
    EXPECT(CoopMenu_WantsEyes(&m), "the window did not come up for the lobby join");
    EXPECT(!CoopMenu_WantsEyes(&m), "the window wants the player's eyes twice for one lobby join");
    CoopMenu_Leave(&m);
    // The lobby join is asked once: after it named the host, later ticks poll for friend requests again.
    {
        int calls = sSteam.joinLobbyCalls;

        CoopMenu_Tick(&m, sNet.now);
        EXPECT(sSteam.joinLobbyCalls == calls && sSteam.joinRequestCalls == 1,
               "a tick after the lobby join started it again, or did not poll for requests");
    }
    // A lobby join that fails brings the window up with the reason, once, and is not tried again.
    Sim_Reset(0);
    CoopMenu_Init(&m, &sSimBackend);
    EXPECT(CoopMenu_JoinSteamLobby(&m, "109775240917155234"), "a good Steam lobby ID was refused");
    sSteam.joinLobbyResult = 2;
    snprintf(sSteam.joinLobbyWhy, sizeof(sSteam.joinLobbyWhy), "the lobby no longer exists (Steam code 2)");
    CoopMenu_Tick(&m, sNet.now);
    v = View(&m);
    EXPECT(v->phase == COOP_MENU_IDLE, "a failed lobby join left the idle phase");
    EXPECT(strcmp(v->message, "Could not join your friend's Steam game. the lobby no longer exists (Steam code 2)") == 0,
           "the failed lobby join does not say why");
    EXPECT(CoopMenu_WantsEyes(&m), "the window did not come up for a failed lobby join");
    EXPECT(!CoopMenu_WantsEyes(&m), "the window wants the player's eyes twice for one failed lobby join");
    CoopMenu_Tick(&m, sNet.now);
    EXPECT(sSteam.joinLobbyCalls == 1, "a failed lobby join was tried again");
    // Steam not OK at the first tick: the window comes up once to show why, no lobby join starts, and the lobby stays
    // pending; once Steam is OK (Check Steam), the next tick joins it.
    Sim_Reset(0);
    sSteam.infoState = COOP_MENU_STEAM_NOT_RUNNING;
    CoopMenu_Init(&m, &sSimBackend);
    EXPECT(CoopMenu_JoinSteamLobby(&m, "109775240917155234"), "a good Steam lobby ID was refused");
    CoopMenu_Tick(&m, sNet.now);
    v = View(&m);
    EXPECT(sSteam.infoCalls == 1 && sSteam.joinLobbyCalls == 0, "a tick with Steam not running asked or joined");
    EXPECT(v->steamState == COOP_MENU_STEAM_NOT_RUNNING, "the view lacks the not-running state");
    EXPECT(CoopMenu_WantsEyes(&m), "the window did not come up to show why the lobby join cannot start");
    EXPECT(!CoopMenu_WantsEyes(&m), "the window wants the player's eyes twice for one pending lobby");
    CoopMenu_Tick(&m, sNet.now);
    EXPECT(!CoopMenu_WantsEyes(&m) && sSteam.joinLobbyCalls == 0, "the window came up again, or the lobby join started");
    sSteam.infoState = COOP_MENU_STEAM_OK;
    EXPECT(CoopMenu_CheckSteam(&m), "the Steam check failed");
    sSteam.joinLobbyResult = 1;
    snprintf(sSteam.joinLobbyHost, sizeof(sSteam.joinLobbyHost), "%s", SIM_STEAM_HOST);
    CoopMenu_Tick(&m, sNet.now);
    EXPECT(sSteam.joinLobbyCalls == 1 && m.phase == COOP_MENU_CONNECTING && m.steam,
           "the pending lobby was not joined once Steam was OK");
    EXPECT(CoopMenu_WantsEyes(&m), "the window did not come up for the lobby join after Steam was OK");
    CoopMenu_Leave(&m);
    // A build with Steam but without the lobby call: the window comes up with the reason.
    Sim_Reset(0);
    CoopMenu_Init(&m, &sNoSteamFriendsBackend);
    EXPECT(CoopMenu_JoinSteamLobby(&m, "109775240917155234"), "a good Steam lobby ID was refused");
    CoopMenu_Tick(&m, sNet.now);
    v = View(&m);
    EXPECT(v->phase == COOP_MENU_IDLE && sSteam.joinLobbyCalls == 0, "a build without the lobby call joined");
    EXPECT(strcmp(v->message, "Could not join your friend's Steam game. This build cannot join Steam lobbies.") == 0,
           "a build without the lobby call does not say why");
    EXPECT(CoopMenu_WantsEyes(&m), "the window did not come up for a lobby join without the lobby call");
    // A build without Steam at all: the window comes up at once and says so.
    Sim_Reset(0);
    CoopMenu_Init(&m, &sSurviveBackend);
    EXPECT(CoopMenu_JoinSteamLobby(&m, "109775240917155234"), "a good Steam lobby ID was refused without Steam");
    v = View(&m);
    EXPECT(strcmp(v->message, "This build has no Steam support.") == 0, "a build without Steam does not say so");
    EXPECT(CoopMenu_WantsEyes(&m), "the window did not come up for a lobby join without Steam");
    CoopMenu_Tick(&m, sNet.now);
    EXPECT(sSteam.infoCalls == 0 && sSteam.joinLobbyCalls == 0, "a build without Steam asked Steam for a lobby");
    // A session the player opens while the lobby join is pending drops the pending lobby.
    Sim_Reset(0);
    CoopMenu_Init(&m, &sSimBackend);
    EXPECT(CoopMenu_JoinSteamLobby(&m, "109775240917155234"), "a good Steam lobby ID was refused");
    sSteam.joinLobbyResult = 0;
    CoopMenu_Tick(&m, sNet.now);
    EXPECT(sSteam.joinLobbyCalls == 1, "the pending lobby did not start");
    EXPECT(CoopMenu_HostSteam(&m), "Steam hosting did not start");
    CoopMenu_Leave(&m);
    sSteam.joinLobbyResult = 1;
    snprintf(sSteam.joinLobbyHost, sizeof(sSteam.joinLobbyHost), "%s", SIM_STEAM_HOST);
    CoopMenu_Tick(&m, sNet.now);
    EXPECT(sSteam.joinLobbyCalls == 1 && m.phase == COOP_MENU_IDLE,
           "a pending lobby survived a session the player opened");
    // In the tick loop: a game started with +connect_lobby joins a host that hosts over Steam, with no window opened.
    Menus_Init(0);
    EXPECT(CoopMenu_JoinSteamLobby(A, "109775240917155234"), "a good Steam lobby ID was refused");
    sSteam.joinLobbyResult = 1;
    snprintf(sSteam.joinLobbyHost, sizeof(sSteam.joinLobbyHost), "%s", SIM_STEAM_HOST);
    Run(16);
    EXPECT(sSteam.joinLobbyCalls == 1 && strcmp(sSteam.joinLobbyId, "109775240917155234") == 0,
           "the game started with +connect_lobby did not join the lobby on its first tick");
    EXPECT(View(A)->phase == COOP_MENU_CONNECTING && A->steam, "the +connect_lobby game did not start to join");
    EXPECT(CoopMenu_WantsEyes(A), "the +connect_lobby game's window did not come up");
    EXPECT(!CoopMenu_WantsEyes(HOST) && !CoopMenu_WantsEyes(B), "another game's window came up for +connect_lobby");
    EXPECT(CoopMenu_HostSteam(HOST), "Steam hosting did not start");
    Run(500);
    EXPECT(View(A)->phase == COOP_MENU_JOINED, "the +connect_lobby game did not get into the host's Steam game");
    Expect_Has(View(A)->status, "In the session via Steam as player 2.", "the +connect_lobby join status is wrong");
    Menus_Close();
    // The largest 64-bit lobby ID is taken (20 digits); 21 digits are not.
    Sim_Reset(0);
    CoopMenu_Init(&m, &sSimBackend);
    EXPECT(CoopMenu_JoinSteamLobby(&m, "18446744073709551615"), "the largest 64-bit lobby ID was refused");
    sSteam.joinLobbyResult = 0;
    CoopMenu_Tick(&m, sNet.now);
    EXPECT(sSteam.joinLobbyCalls == 1 && strcmp(sSteam.joinLobbyId, "18446744073709551615") == 0,
           "the largest 64-bit lobby ID did not reach the lobby join");
}

// The Steam tab's Public games list: the backend lists the open Steam Co-op lobbies and the Open Net public rooms
// published on Steam; the view carries each game (host name, players, version, and for an Open Net room its server,
// port and room); Join joins a Steam lobby over Steam by the host's Steam ID or the Open Net room on its server; a list
// that fails says why; a build without the list says so.
static void Test_SteamPublicGames(void) {
    const CoopMenuView* v;
    CoopMenuBackend b;
    CoopMenuBackend noList;
    CoopMenu m;
    int connects;
    int roomJoins;

    sScenario = "steam_public_games";
    Sim_Reset(0);
    // The same backend with the Open Net public rooms calls, so an Open Net room from the list joins its server.
    b = sSimBackend;
    b.hostOpenNetPublic = Sim_HostOpenNetPublic;
    b.connectOpenNetRoom = Sim_ConnectOpenNetRoom;
    b.searchOpenNet = Sim_SearchOpenNet;
    b.searchOpenNetPage = Sim_SearchOpenNetPage;
    CoopMenu_Init(&m, &b);
    EXPECT(CoopMenu_CheckSteam(&m), "the Steam check failed");
    v = View(&m);
    EXPECT(v->steamLobbies, "the view does not offer the public games list");
    EXPECT(!v->publicGamesSearched && !v->publicGamesLooking && v->publicGameCount == 0,
           "a new menu already has a public games list");
    memset(sSteam.lobbyGames, 0, sizeof(sSteam.lobbyGames));
    sSteam.lobbyGameCount = 2;
    sSteam.lobbyGames[0].openNet = false;
    snprintf(sSteam.lobbyGames[0].hostId, sizeof(sSteam.lobbyGames[0].hostId), "%s", SIM_STEAM_HOST);
    snprintf(sSteam.lobbyGames[0].hostName, sizeof(sSteam.lobbyGames[0].hostName), "%s", "Sim Falco");
    sSteam.lobbyGames[0].players = 2;
    sSteam.lobbyGames[0].maxPlayers = 4;
    snprintf(sSteam.lobbyGames[0].version, sizeof(sSteam.lobbyGames[0].version), "%s", "v0.2.0-a2");
    sSteam.lobbyGames[1].openNet = true;
    snprintf(sSteam.lobbyGames[1].hostId, sizeof(sSteam.lobbyGames[1].hostId), "%s", "76561198000000003");
    snprintf(sSteam.lobbyGames[1].hostName, sizeof(sSteam.lobbyGames[1].hostName), "%s", "Open Alice");
    sSteam.lobbyGames[1].players = 1;
    sSteam.lobbyGames[1].maxPlayers = 4;
    snprintf(sSteam.lobbyGames[1].version, sizeof(sSteam.lobbyGames[1].version), "%s", "68418ad9-dirty");
    snprintf(sSteam.lobbyGames[1].openNetServer, sizeof(sSteam.lobbyGames[1].openNetServer), "%s", "open.example.com");
    sSteam.lobbyGames[1].openNetPort = 36100;
    snprintf(sSteam.lobbyGames[1].openNetRoom, sizeof(sSteam.lobbyGames[1].openNetRoom), "%s", "555666777");
    sSteam.lobbyListBusyCalls = 2;
    sSteam.lobbyListResult = 1;
    EXPECT(CoopMenu_RefreshPublicGames(&m), "asking for public games did not start");
    v = View(&m);
    EXPECT(sSteam.lobbyListCalls == 1 && v->publicGamesLooking && v->publicGamesSearched && v->publicGameCount == 0,
           "the public games list is not shown as on its way");
    CoopMenu_Tick(&m, sNet.now);
    EXPECT(sSteam.lobbyListCalls == 2 && View(&m)->publicGamesLooking, "the list poll stopped while it was on its way");
    CoopMenu_Tick(&m, sNet.now);
    v = View(&m);
    EXPECT(sSteam.lobbyListCalls == 3 && !v->publicGamesLooking && v->publicGamesSearched && v->publicGameCount == 2 &&
               v->publicGamesError[0] == '\0',
           "the public games list is not in the view");
    EXPECT(!v->publicGameList[0].openNet && strcmp(v->publicGameList[0].hostName, "Sim Falco") == 0 &&
               strcmp(v->publicGameList[0].hostId, SIM_STEAM_HOST) == 0 && v->publicGameList[0].players == 2 &&
               v->publicGameList[0].maxPlayers == 4 && strcmp(v->publicGameList[0].version, "v0.2.0-a2") == 0,
           "the Steam Co-op lobby row is wrong");
    EXPECT(v->publicGameList[1].openNet && strcmp(v->publicGameList[1].hostName, "Open Alice") == 0 &&
               strcmp(v->publicGameList[1].hostId, "76561198000000003") == 0 && v->publicGameList[1].players == 1 &&
               v->publicGameList[1].maxPlayers == 4 &&
               strcmp(v->publicGameList[1].version, "68418ad9-dirty") == 0 &&
               strcmp(v->publicGameList[1].openNetServer, "open.example.com") == 0 &&
               v->publicGameList[1].openNetPort == 36100 &&
               strcmp(v->publicGameList[1].openNetRoom, "555666777") == 0,
           "the Open Net room row is wrong");
    {
        int calls = sSteam.lobbyListCalls;

        CoopMenu_Tick(&m, sNet.now);
        EXPECT(sSteam.lobbyListCalls == calls, "the tick asked for the public games list after it was in");
    }
    // Join the Steam Co-op lobby: over Steam by the host's Steam ID, with its name on the connecting line.
    connects = sSteam.connectCalls;
    EXPECT(CoopMenu_JoinPublicGame(&m, 0, sNet.now), "joining a public Steam game failed");
    EXPECT(sSteam.connectCalls == connects + 1 && strcmp(sSteam.lastHostId, SIM_STEAM_HOST) == 0,
           "the public Steam game join did not use the host's Steam ID");
    Expect_Has(View(&m)->status, "Connecting to Sim Falco over Steam...",
               "the public Steam game join status is wrong");
    EXPECT(!CoopMenu_JoinPublicGame(&m, 0, sNet.now), "a public game join started with a session open");
    CoopMenu_Leave(&m);
    // A session the player opened drops the list; asking again and joining the Open Net room uses its server and room.
    v = View(&m);
    EXPECT(!v->publicGamesSearched && v->publicGameCount == 0, "opening a session kept the public games list");
    sSteam.lobbyListBusyCalls = 0;
    EXPECT(CoopMenu_RefreshPublicGames(&m), "asking for public games again did not start");
    v = View(&m);
    EXPECT(!v->publicGamesLooking && v->publicGameCount == 2, "the list that answered at once is not in the view");
    roomJoins = sOpenNet.connectRoomCalls;
    EXPECT(CoopMenu_JoinPublicGame(&m, 1, sNet.now), "joining a public Open Net room from the list failed");
    EXPECT(sOpenNet.connectRoomCalls == roomJoins + 1 && strcmp(sOpenNet.connectRoomId, "555666777") == 0 &&
               strcmp(sOpenNet.connectServer, "open.example.com") == 0 && sOpenNet.connectPort == 36100,
           "the public Open Net room join did not use its server, port and room");
    EXPECT(m.phase == COOP_MENU_CONNECTING && m.openNet && m.openNetPublic,
           "the Open Net join from the list is not connecting to a public room");
    CoopMenu_Leave(&m);
    // Bad indexes and rows without an address or room: nothing starts and the message says why.
    EXPECT(CoopMenu_RefreshPublicGames(&m), "asking for public games again did not start");
    EXPECT(!CoopMenu_JoinPublicGame(&m, -1, sNet.now) && !CoopMenu_JoinPublicGame(&m, 2, sNet.now),
           "an out of range public game was joined");
    snprintf(sSteam.lobbyGames[1].openNetServer, sizeof(sSteam.lobbyGames[1].openNetServer), "%s", "");
    snprintf(sSteam.lobbyGames[0].hostId, sizeof(sSteam.lobbyGames[0].hostId), "%s", "");
    EXPECT(CoopMenu_RefreshPublicGames(&m), "asking for public games again did not start");
    connects = sSteam.connectCalls;
    roomJoins = sOpenNet.connectRoomCalls;
    EXPECT(!CoopMenu_JoinPublicGame(&m, 0, sNet.now), "a Steam game without a host ID was joined");
    Expect_Has(View(&m)->message, "Refresh public games", "a Steam game without a host ID does not say why");
    EXPECT(!CoopMenu_JoinPublicGame(&m, 1, sNet.now), "an Open Net room without a server was joined");
    Expect_Has(View(&m)->message, "Refresh public games", "an Open Net room without a server does not say why");
    EXPECT(sSteam.connectCalls == connects && sOpenNet.connectRoomCalls == roomJoins,
           "an unjoinable public game reached a transport");
    // The player's own Steam ID (a lobby of this account): refused as the own Steam ID.
    snprintf(sSteam.lobbyGames[0].hostId, sizeof(sSteam.lobbyGames[0].hostId), "%s", SIM_STEAM_SELF);
    snprintf(sSteam.lobbyGames[0].hostName, sizeof(sSteam.lobbyGames[0].hostName), "%s", "Sim Fox");
    EXPECT(CoopMenu_RefreshPublicGames(&m), "asking for public games again did not start");
    EXPECT(!CoopMenu_JoinPublicGame(&m, 0, sNet.now), "the player's own Steam ID was joined from the list");
    Expect_Has(View(&m)->message, "That is your own Steam ID", "the own Steam ID refusal is wrong");
    // A list that fails: the view says why, with no games. A failure without a reason has a general line; an empty
    // list is shown as empty.
    sSteam.lobbyListResult = 2;
    snprintf(sSteam.lobbyListWhy, sizeof(sSteam.lobbyListWhy), "%s", "Steam refused the lobby search");
    EXPECT(CoopMenu_RefreshPublicGames(&m), "asking for public games did not start");
    v = View(&m);
    EXPECT(v->publicGamesSearched && !v->publicGamesLooking && v->publicGameCount == 0 &&
               strcmp(v->publicGamesError, "Steam refused the lobby search") == 0,
           "a failed public games list does not say why in the view");
    sSteam.lobbyListWhy[0] = '\0';
    EXPECT(CoopMenu_RefreshPublicGames(&m), "asking for public games did not start");
    EXPECT(strcmp(View(&m)->publicGamesError, "Could not list public games.") == 0,
           "a failed public games list with no reason has no general line");
    sSteam.lobbyListResult = 1;
    sSteam.lobbyGameCount = 0;
    EXPECT(CoopMenu_RefreshPublicGames(&m), "asking for public games did not start");
    v = View(&m);
    EXPECT(v->publicGamesSearched && v->publicGameCount == 0 && v->publicGamesError[0] == '\0',
           "an empty public games list is not shown as empty");
    // A list still on its way when a session opens is dropped: the session leaves no list and the next Refresh asks
    // again and shows the new list.
    snprintf(sSteam.lobbyGames[0].hostId, sizeof(sSteam.lobbyGames[0].hostId), "%s", SIM_STEAM_HOST);
    snprintf(sSteam.lobbyGames[0].hostName, sizeof(sSteam.lobbyGames[0].hostName), "%s", "Sim Falco");
    sSteam.lobbyGames[0].openNet = false;
    sSteam.lobbyGames[0].players = 1;
    sSteam.lobbyGames[0].maxPlayers = 4;
    sSteam.lobbyGameCount = 1;
    sSteam.lobbyListResult = 1;
    sSteam.lobbyListBusyCalls = 5;
    EXPECT(CoopMenu_RefreshPublicGames(&m), "asking for public games did not start");
    v = View(&m);
    EXPECT(v->publicGamesLooking, "the list is not on its way before the session opens");
    EXPECT(CoopMenu_Host(&m, "45000"), "hosting did not start");
    v = View(&m);
    EXPECT(v->phase == COOP_MENU_HOSTING && !v->publicGamesLooking && !v->publicGamesSearched &&
               v->publicGameCount == 0,
           "opening a session while the list is on its way did not drop the list");
    CoopMenu_Leave(&m);
    sSteam.lobbyListBusyCalls = 0;
    {
        int calls = sSteam.lobbyListCalls;

        EXPECT(CoopMenu_RefreshPublicGames(&m), "asking for public games after the session did not start");
        v = View(&m);
        EXPECT(sSteam.lobbyListCalls == calls + 1 && !v->publicGamesLooking && v->publicGamesSearched &&
                   v->publicGameCount == 1,
               "the list after the session is not a fresh one");
    }
    // A build without the Steam lobby list: the view says so and Refresh refuses, with the reason in the view.
    noList = sSimBackend;
    noList.steamLobbies = NULL;
    CoopMenu_Init(&m, &noList);
    EXPECT(!CoopMenu_RefreshPublicGames(&m), "a build without the lobby list started one");
    v = View(&m);
    EXPECT(!v->steamLobbies && strcmp(v->publicGamesError, "This build cannot list public games.") == 0,
           "a build without the lobby list does not say so");
    // A session open: Refresh does nothing.
    Menus_Init(0);
    Start_Host();
    EXPECT(!CoopMenu_RefreshPublicGames(HOST), "a hosting menu asked for public games");
    Menus_Close();
}

// Follow-ups 2, 3 and 5 after the Public games list, menu side: the auto refresh while the Steam tab stays open, live
// updates from the watch, the friends-only host choice, the block list (hidden rows, refused joins) and the lobby-name
// mismatch mark. The two filtered Steam searches behind them are in coop_steam_test list.
static void Test_SteamListPrivacy(void) {
    CoopMenuBackend b = sSimBackend;
    const CoopMenuView* v;
    CoopMenu m;
    const uint32_t t = 100000;
    int calls;
    int watches;
    char id[COOP_MENU_STEAM_ID_SIZE];

    sScenario = "steam_list_privacy";
    Sim_Reset(0);
    b.hostOpenNetPublic = Sim_HostOpenNetPublic;
    b.connectOpenNetRoom = Sim_ConnectOpenNetRoom;
    b.searchOpenNet = Sim_SearchOpenNet;
    b.searchOpenNetPage = Sim_SearchOpenNetPage;
    b.steamFriends = Sim_SteamFriends;
    b.steamInviteFriend = Sim_SteamInviteFriend;
    b.steamHandoff = Sim_SteamHandoff;
    b.steamOpenNetPresence = Sim_SteamOpenNetPresence;
    // Two public games: a Steam Co-op lobby and an Open Net room published on Steam.
    memset(sSteam.lobbyGames, 0, sizeof(sSteam.lobbyGames));
    sSteam.lobbyGameCount = 2;
    sSteam.lobbyListResult = 1;
    snprintf(sSteam.lobbyGames[0].hostId, sizeof(sSteam.lobbyGames[0].hostId), "%s", SIM_STEAM_HOST);
    snprintf(sSteam.lobbyGames[0].hostName, sizeof(sSteam.lobbyGames[0].hostName), "%s", "Sim Falco");
    sSteam.lobbyGames[0].players = 2;
    sSteam.lobbyGames[0].maxPlayers = 4;
    snprintf(sSteam.lobbyGames[0].version, sizeof(sSteam.lobbyGames[0].version), "%s", "v0.2.0-a2");
    sSteam.lobbyGames[1].openNet = true;
    snprintf(sSteam.lobbyGames[1].hostId, sizeof(sSteam.lobbyGames[1].hostId), "%s", "76561198000000003");
    snprintf(sSteam.lobbyGames[1].hostName, sizeof(sSteam.lobbyGames[1].hostName), "%s", "Open Alice");
    sSteam.lobbyGames[1].players = 1;
    sSteam.lobbyGames[1].maxPlayers = 4;
    snprintf(sSteam.lobbyGames[1].version, sizeof(sSteam.lobbyGames[1].version), "%s", "68418ad9-dirty");
    snprintf(sSteam.lobbyGames[1].openNetServer, sizeof(sSteam.lobbyGames[1].openNetServer), "%s", "open.example.com");
    sSteam.lobbyGames[1].openNetPort = 36100;
    snprintf(sSteam.lobbyGames[1].openNetRoom, sizeof(sSteam.lobbyGames[1].openNetRoom), "%s", "555666777");
    CoopMenu_Init(&m, &b);
    // With Steam not OK the tab show asks for nothing; with Steam OK the first show loads the list once.
    sSteam.infoState = COOP_MENU_STEAM_FAILED;
    EXPECT(!CoopMenu_CheckSteam(&m), "the Steam check passed with Steam failed");
    CoopMenu_PublicGamesShown(&m, t);
    EXPECT(!View(&m)->publicGamesSearched && sSteam.lobbyListCalls == 0,
           "showing the Steam tab asked for public games with Steam not OK");
    sSteam.infoState = COOP_MENU_STEAM_OK;
    EXPECT(CoopMenu_CheckSteam(&m), "the Steam check failed");
    CoopMenu_PublicGamesShown(&m, t);
    v = View(&m);
    EXPECT(sSteam.lobbyListCalls == 1 && v->publicGamesSearched && !v->publicGamesLooking && v->publicGameCount == 2,
           "the first show of the Steam tab did not load the public games list");
    // No new list before COOP_MENU_PUBLIC_GAMES_AUTO_MS has passed...
    CoopMenu_PublicGamesShown(&m, t + 100);
    CoopMenu_PublicGamesShown(&m, t + COOP_MENU_PUBLIC_GAMES_AUTO_MS - 1);
    EXPECT(sSteam.lobbyListCalls == 1, "the public games list refreshed before its time");
    // ...then a background refresh: the shown rows stay while the new list is on its way, and are replaced when it
    // arrives.
    sSteam.lobbyListBusyCalls = 1;
    sSteam.lobbyGameCount = 1;
    sSteam.lobbyGames[0] = sSteam.lobbyGames[1];
    CoopMenu_PublicGamesShown(&m, t + COOP_MENU_PUBLIC_GAMES_AUTO_MS);
    v = View(&m);
    EXPECT(sSteam.lobbyListCalls == 2 && v->publicGamesLooking && v->publicGameCount == 2 &&
               v->publicGamesError[0] == '\0',
           "the auto refresh did not keep the shown rows while the new list is on its way");
    CoopMenu_Tick(&m, t + COOP_MENU_PUBLIC_GAMES_AUTO_MS + 10);
    v = View(&m);
    EXPECT(!v->publicGamesLooking && v->publicGameCount == 1 && v->publicGameList[0].openNet &&
               strcmp(v->publicGameList[0].hostName, "Open Alice") == 0,
           "the auto-refreshed public games list is not in the view");
    // Live updates: an idle tick watches the shown list; a change replaces the rows; a watch error keeps them.
    watches = sSteam.lobbyWatchCalls;
    CoopMenu_Tick(&m, t + COOP_MENU_PUBLIC_GAMES_AUTO_MS + 20);
    EXPECT(sSteam.lobbyWatchCalls == watches + 1, "an idle tick did not watch the public games list");
    sSteam.lobbyWatchResult = 1;
    sSteam.lobbyGameCount = 2;
    sSteam.lobbyGames[0].openNet = false;
    snprintf(sSteam.lobbyGames[0].hostId, sizeof(sSteam.lobbyGames[0].hostId), "%s", SIM_STEAM_HOST);
    snprintf(sSteam.lobbyGames[0].hostName, sizeof(sSteam.lobbyGames[0].hostName), "%s", "Sim Falco");
    sSteam.lobbyGames[0].players = 4;
    sSteam.lobbyGames[0].maxPlayers = 4;
    snprintf(sSteam.lobbyGames[0].version, sizeof(sSteam.lobbyGames[0].version), "%s", "v0.2.0-a3");
    sSteam.lobbyGames[0].nameMismatch = true;
    CoopMenu_Tick(&m, t + COOP_MENU_PUBLIC_GAMES_AUTO_MS + 30);
    v = View(&m);
    EXPECT(v->publicGameCount == 2 && !v->publicGameList[0].openNet && v->publicGameList[0].players == 4 &&
               strcmp(v->publicGameList[0].version, "v0.2.0-a3") == 0 && v->publicGameList[0].nameMismatch &&
               !v->publicGameList[1].nameMismatch,
           "a watched public games list change is not in the view");
    sSteam.lobbyWatchResult = 2;
    snprintf(sSteam.lobbyWatchWhy, sizeof(sSteam.lobbyWatchWhy), "%s", "watch failed");
    sSteam.lobbyGameCount = 0;
    CoopMenu_Tick(&m, t + COOP_MENU_PUBLIC_GAMES_AUTO_MS + 40);
    v = View(&m);
    EXPECT(v->publicGameCount == 2 && v->publicGamesError[0] == '\0' && !v->publicGamesLooking,
           "a failed watch dropped or failed the shown list");
    sSteam.lobbyWatchResult = 0;
    // The block list: a blocked host leaves the shown list at once and on every list, and joins to them are refused.
    EXPECT(!CoopMenu_BlockSteamId(&m, "not a Steam ID") && CoopMenu_BlockedCount(&m) == 0,
           "a bad Steam ID was blocked");
    Expect_Has(View(&m)->message, "17 digits", "blocking a bad Steam ID does not say why");
    EXPECT(CoopMenu_BlockSteamId(&m, SIM_STEAM_HOST) && CoopMenu_IsBlockedSteamId(&m, SIM_STEAM_HOST) &&
               CoopMenu_BlockedCount(&m) == 1 && strcmp(CoopMenu_BlockedId(&m, 0), SIM_STEAM_HOST) == 0 &&
               strcmp(CoopMenu_BlockedId(&m, 1), "") == 0,
           "blocking a host did not go into the block list");
    v = View(&m);
    EXPECT(v->publicGameCount == 1 && v->blockedCount == 1 && strcmp(v->blockedIds[0], SIM_STEAM_HOST) == 0 &&
               v->publicGameList[0].openNet,
           "blocking a host did not hide their game at once");
    EXPECT(CoopMenu_BlockSteamId(&m, SIM_STEAM_HOST) && CoopMenu_BlockedCount(&m) == 1,
           "blocking the same host twice changed the block list");
    sSteam.lobbyGameCount = 2;
    EXPECT(CoopMenu_RefreshPublicGames(&m), "asking for public games did not start");
    v = View(&m);
    EXPECT(v->publicGameCount == 1 && v->publicGameList[0].openNet, "a refreshed list showed a blocked host");
    // A watched list stays filtered too.
    calls = sSteam.lobbyListCalls;
    sSteam.lobbyWatchResult = 1;
    sSteam.lobbyGameCount = 2; // the Steam row at 0 and the Open Net room at 1, as given above
    CoopMenu_Tick(&m, t + COOP_MENU_PUBLIC_GAMES_AUTO_MS + 50);
    v = View(&m);
    EXPECT(sSteam.lobbyListCalls == calls && v->publicGameCount == 1 && v->publicGameList[0].openNet,
           "a watched list showed a blocked host");
    sSteam.lobbyWatchResult = 0;
    // Joins to a blocked host are refused: by Steam ID and from the Steam friends list.
    calls = sSteam.connectCalls;
    EXPECT(!CoopMenu_JoinSteam(&m, SIM_STEAM_HOST, sNet.now), "a blocked Steam ID was joined");
    Expect_Has(View(&m)->message, "You blocked this player", "the blocked Steam join does not say why");
    memset(sSteam.friends, 0, sizeof(sSteam.friends));
    sSteam.friendCount = 1;
    snprintf(sSteam.friends[0].id, sizeof(sSteam.friends[0].id), "%s", SIM_STEAM_HOST);
    snprintf(sSteam.friends[0].name, sizeof(sSteam.friends[0].name), "%s", "Sim Falco");
    sSteam.friends[0].online = true;
    sSteam.friends[0].hosting = true;
    CoopMenu_RefreshSteamFriends(&m);
    EXPECT(!CoopMenu_JoinSteamFriend(&m, 0, sNet.now), "a blocked Steam friend's game was joined");
    Expect_Has(View(&m)->message, "You blocked this player", "the blocked friend join does not say why");
    EXPECT(sSteam.connectCalls == calls, "a blocked host reached the Steam transport");
    // The block list is full at COOP_MENU_BLOCKED_MAX: an extra ID is refused with a message.
    for (int i = 0; i < (COOP_MENU_BLOCKED_MAX - 1); i++) {
        snprintf(id, sizeof(id), "7656119000000%04d", 100 + i);
        EXPECT(CoopMenu_BlockSteamId(&m, id), "the block list refused an ID before it was full");
    }
    EXPECT(CoopMenu_BlockedCount(&m) == COOP_MENU_BLOCKED_MAX, "the block list count is wrong");
    EXPECT(!CoopMenu_BlockSteamId(&m, "76561190000009999") && CoopMenu_BlockedCount(&m) == COOP_MENU_BLOCKED_MAX,
           "a full block list took another ID");
    Expect_Has(View(&m)->message, "blocked list is full", "a full block list does not say why");
    // Unblocking takes the host off the list; their game shows again on the next list.
    EXPECT(CoopMenu_UnblockSteamId(&m, SIM_STEAM_HOST) && !CoopMenu_IsBlockedSteamId(&m, SIM_STEAM_HOST) &&
               CoopMenu_BlockedCount(&m) == (COOP_MENU_BLOCKED_MAX - 1),
           "unblocking did not remove the host");
    EXPECT(!CoopMenu_UnblockSteamId(&m, SIM_STEAM_HOST), "unblocking a host that is not blocked succeeded");
    EXPECT(CoopMenu_RefreshPublicGames(&m), "asking for public games did not start");
    EXPECT(View(&m)->publicGameCount == 2, "an unblocked host's game did not show again");
    // Friends-only: the host choice reaches steamHost; public is the default.
    CoopMenu_Init(&m, &b);
    EXPECT(CoopMenu_CheckSteam(&m), "the Steam check failed");
    EXPECT(CoopMenu_HostSteam(&m), "hosting over Steam did not start");
    EXPECT(!sSteam.hostFriendsOnly && !View(&m)->steamFriendsOnly, "the default Steam host is not public");
    CoopMenu_PublicGamesShown(&m, t);
    EXPECT(!View(&m)->publicGamesSearched, "showing the Steam tab with a session open asked for public games");
    CoopMenu_Leave(&m);
    CoopMenu_SetSteamFriendsOnly(&m, true);
    EXPECT(View(&m)->steamFriendsOnly, "the view does not show the friends-only choice");
    EXPECT(CoopMenu_HostSteam(&m), "friends-only hosting over Steam did not start");
    EXPECT(sSteam.hostFriendsOnly && View(&m)->steamFriendsOnly, "the friends-only choice did not reach steamHost");
    CoopMenu_Leave(&m);
}

// Follow-up items 2, 6, 8, 10 and 11: balance scaling, quick messages, public Open Net rooms and the Steam friends list.
static void Test_FollowUps(void) {
    CoopMenuBackend b = sSimBackend;
    const CoopMenuView* v;
    int connects;

    sScenario = "follow_ups";
    // Item 10: original vs co-op balance.
    CoopBalance_Set(COOP_BALANCE_ORIGINAL);
    EXPECT(!CoopBalance_On(), "original balance is not the default state");
    EXPECT(CoopBalance_Factor(2) == 1.5f, "2 player balance factor is not 1.5");
    EXPECT(CoopBalance_Factor(3) == 2.0f, "3 player balance factor is not 2.0");
    EXPECT(CoopBalance_Factor(4) == 2.5f, "4 player balance factor is not 2.5");
    EXPECT(CoopBalance_Health(100, 4) == 100, "original balance changed enemy health");
    EXPECT(CoopBalance_MedalHits(10, 4) == 10, "original balance changed medal hits");
    CoopBalance_Set(COOP_BALANCE_COOP);
    EXPECT(CoopBalance_On(), "co-op balance did not turn on");
    EXPECT(CoopBalance_Health(100, 1) == 100, "co-op balance scaled a 1 player enemy");
    EXPECT(CoopBalance_Health(100, 2) == 150, "2 player enemy health is wrong");
    EXPECT(CoopBalance_Health(100, 3) == 200, "3 player enemy health is wrong");
    EXPECT(CoopBalance_Health(100, 4) == 250, "4 player enemy health is wrong");
    EXPECT(CoopBalance_Health(0, 4) == 0 && CoopBalance_Health(-5, 4) == 0, "zero health was scaled");
    EXPECT(CoopBalance_Health(20000, 4) == 32767, "enemy health did not clamp to s16");
    EXPECT(CoopBalance_MedalHits(10, 2) == 15, "2 player medal target is wrong");
    EXPECT(CoopBalance_MedalHits(10, 3) == 20, "3 player medal target is wrong");
    EXPECT(CoopBalance_MedalHits(10, 4) == 25, "4 player medal target is wrong");
    EXPECT(CoopBalance_MedalHits(3, 2) == 5, "medal target did not round up");
    EXPECT(CoopBalance_Damage(20, 1) == 20, "co-op balance scaled a 1 player hit");
    EXPECT(CoopBalance_Damage(20, 2) == 30, "2 player damage is wrong");
    EXPECT(CoopBalance_Damage(20, 3) == 40, "3 player damage is wrong");
    EXPECT(CoopBalance_Damage(20, 4) == 50, "4 player damage is wrong");
    EXPECT(CoopBalance_Damage(1, 2) == 2 && CoopBalance_Damage(0, 4) == 0 && CoopBalance_Damage(-5, 4) == 0,
           "small or zero damage was scaled wrong");
    EXPECT(CoopBalance_FireTimer(12, 1) == 12, "co-op balance shortened a 1 player fire timer");
    EXPECT(CoopBalance_FireTimer(12, 2) == 8, "2 player fire timer is wrong");
    EXPECT(CoopBalance_FireTimer(12, 3) == 6, "3 player fire timer is wrong");
    EXPECT(CoopBalance_FireTimer(12, 4) == 5, "4 player fire timer is wrong");
    EXPECT(CoopBalance_FireTimer(1, 4) == 1 && CoopBalance_FireTimer(0, 4) == 0 && CoopBalance_FireTimer(-5, 4) == 0,
           "small or zero fire timer was scaled wrong");
    EXPECT(COOP_BALANCE_COOP && CoopBalance_ExtraShots(1) == 0 && CoopBalance_ExtraShots(2) == 0,
           "extra enemy shots appeared for 1 or 2 players");
    EXPECT(CoopBalance_ExtraShots(3) == 1 && CoopBalance_ExtraShots(4) == 2 && CoopBalance_ExtraShots(9) == 2,
           "extra enemy shots are wrong for 3 or 4 players");
    CoopBalance_Set(COOP_BALANCE_ORIGINAL);
    EXPECT(CoopBalance_Damage(20, 4) == 20 && CoopBalance_FireTimer(12, 4) == 12 && CoopBalance_ExtraShots(4) == 0,
           "original balance changed damage or enemy fire");
    CoopBalance_Set(COOP_BALANCE_COOP);
    CoopBalance_Set(COOP_BALANCE_ORIGINAL);
    // Item 11: four quick messages in the D-pad and quick radio order.
    EXPECT(COOP_CHAT_QUICK_COUNT == 4, "the quick message count is not 4");
    EXPECT(strcmp(CoopChat_QuickText(COOP_CHAT_QUICK_HELP), "Help!") == 0, "quick message 0 is wrong");
    EXPECT(strcmp(CoopChat_QuickText(COOP_CHAT_QUICK_NICE), "Nice shot!") == 0, "quick message 1 is wrong");
    EXPECT(strcmp(CoopChat_QuickText(COOP_CHAT_QUICK_THANKS), "Thanks!") == 0, "quick message 2 is wrong");
    EXPECT(strcmp(CoopChat_QuickText(COOP_CHAT_QUICK_WATCH_OUT), "Watch out!") == 0, "quick message 3 is wrong");
    EXPECT(strcmp(CoopChat_QuickText(COOP_CHAT_QUICK_COUNT), "") == 0, "quick message out of range is not empty");
    // Menu balance choice and the new optional backend calls.
    b.hostOpenNetPublic = Sim_HostOpenNetPublic;
    b.connectOpenNetRoom = Sim_ConnectOpenNetRoom;
    b.searchOpenNet = Sim_SearchOpenNet;
    b.searchOpenNetPage = Sim_SearchOpenNetPage;
    b.steamFriends = Sim_SteamFriends;
    b.steamInviteFriend = Sim_SteamInviteFriend;
    b.steamHandoff = Sim_SteamHandoff;
    b.steamOpenNetPresence = Sim_SteamOpenNetPresence;
    Sim_Reset(0);
    Menus_Init(0);
    CoopMenu_Init(HOST, &b);
    CoopMenu_Init(A, &sSurviveBackend);
    CoopMenu_Init(B, &sSurviveBackend);
    CoopMenu_Init(C, &sSurviveBackend);
    CoopMenu_Init(D, &sSurviveBackend);
    EXPECT(!View(HOST)->balanceCoop, "balance view defaults to co-op");
    CoopMenu_SetBalance(HOST, true);
    EXPECT(View(HOST)->balanceCoop, "balance view does not show co-op balance");
    CoopMenu_SetBalance(HOST, false);
    EXPECT(!View(HOST)->balanceCoop, "balance view did not return to original");
    // Item 3: the room browser pages through public rooms and lists joinable rooms only.
    {
        CoopOpenNetRoomList list;

        sOpenNet.searchPageCalls = 0;
        sOpenNet.searchStart = 99;
        EXPECT(CoopMenu_SearchOpenNetRooms(HOST, "open.example.com", 0, &list), "Open Net room search failed");
        EXPECT(list.ok && list.count == 1 && strcmp(list.rooms[0].id, "111") == 0 && list.total == 20 &&
                   list.fetched == 16 && list.more && list.start == 0,
               "the first room page is wrong");
        EXPECT(CoopMenu_SearchOpenNetRooms(HOST, "open.example.com:36100", 16, &list), "the second room page failed");
        EXPECT(list.ok && list.start == 16 && list.fetched == 4 && !list.more && list.count == 1 &&
                   strcmp(list.rooms[0].id, "222") == 0,
               "the second room page is wrong");
        EXPECT(sOpenNet.searchPageCalls == 2 && sOpenNet.searchStart == 16 && sOpenNet.searchPort == 36100 &&
                   strcmp(sOpenNet.searchServer, "open.example.com") == 0,
               "the room page start did not reach the backend");
        EXPECT(!CoopMenu_SearchOpenNetRooms(HOST, "bad address", 0, &list) &&
                   strstr(list.error, "server address") != NULL,
               "a bad server address did not fail the room search");
        sOpenNet.failSearch = true;
        EXPECT(!CoopMenu_SearchOpenNetRooms(HOST, "open.example.com", 0, &list) && list.ok == false &&
                   strstr(list.error, "test search failure") != NULL,
               "a failed room search lost its error");
        sOpenNet.failSearch = false;
    }
    // Item 6: host a public Open Net room, show its room ID and publish it to Steam.
    snprintf(sOpenNet.hostRoom, sizeof(sOpenNet.hostRoom), "%s", "123456789");
    EXPECT(CoopMenu_HostOpenNetPublic(HOST, "open.example.com:36100"), "public Open Net hosting did not start");
    EXPECT(sOpenNet.hostPublicCalls == 1, "public Open Net hosting did not reach the backend");
    EXPECT(strcmp(sOpenNet.hostServer, "open.example.com") == 0 && sOpenNet.hostPort == 36100,
           "public Open Net server address is wrong");
    Run(100);
    EXPECT(HOST->phase == COOP_MENU_HOSTING && HOST->openNet && HOST->openNetPublic,
           "public Open Net host is not hosting a public room");
    v = View(HOST);
    EXPECT(v->openNetPublic && strcmp(v->room, "123456789") == 0, "the public room ID is not shown");
    Expect_Has(v->invite, "public room 123456789", "the public room invite lacks the room ID");
    Expect_Has(v->invite, "open.example.com:36100", "the public room invite lacks the server");
    Run(16);
    EXPECT(sSteam.presenceCalls > 0 && strcmp(sSteam.presenceServer, "open.example.com") == 0 &&
               sSteam.presencePort == 36100 && strcmp(sSteam.presenceRoom, "123456789") == 0 &&
               sSteam.presenceRoomPlayers == 1,
           "the public room was not published to Steam with its player count");
    // Item 2: Steam friends list shows online and hosting state, invites one friend while public Open Net hosts.
    memset(sSteam.friends, 0, sizeof(sSteam.friends));
    sSteam.friendCount = 2;
    snprintf(sSteam.friends[0].id, sizeof(sSteam.friends[0].id), "%s", "76561198000000001");
    snprintf(sSteam.friends[0].name, sizeof(sSteam.friends[0].name), "%s", "Alice");
    sSteam.friends[0].online = true;
    sSteam.friends[0].hosting = true;
    sSteam.friends[0].hostingOpenNet = true;
    snprintf(sSteam.friends[0].openNetServer, sizeof(sSteam.friends[0].openNetServer), "%s", "open.example.com");
    sSteam.friends[0].openNetPort = 36100;
    snprintf(sSteam.friends[0].openNetRoom, sizeof(sSteam.friends[0].openNetRoom), "%s", "555666777");
    snprintf(sSteam.friends[1].id, sizeof(sSteam.friends[1].id), "%s", "76561198000000002");
    snprintf(sSteam.friends[1].name, sizeof(sSteam.friends[1].name), "%s", "Bob");
    sSteam.friends[1].online = false;
    CoopMenu_RefreshSteamFriends(HOST);
    v = View(HOST);
    EXPECT(v->steamFriendCount == 2 && strcmp(v->steamFriendList[0].name, "Alice") == 0,
           "the Steam friends list is not in the view");
    EXPECT(v->steamFriendList[0].online && v->steamFriendList[0].hostingOpenNet && !v->steamFriendList[1].online,
           "the Steam friends online and hosting state is wrong");
    sSteam.inviteFriendOk = true;
    EXPECT(CoopMenu_InviteSteamFriend(HOST, 0), "inviting a Steam friend while hosting a public Open Net room failed");
    EXPECT(sSteam.inviteFriendCalls == 1 && sSteam.invitedFriendId == UINT64_C(76561198000000001),
           "the Steam friend invite did not reach the backend with the friend's ID");
    EXPECT(!CoopMenu_InviteSteamFriend(HOST, 2), "an out of range friend invite was accepted");
    sSteam.inviteOk = true;
    {
        int calls = sSteam.inviteCalls;

        EXPECT(CoopMenu_InviteSteam(HOST), "the Steam invite window did not open for a public Open Net host");
        EXPECT(sSteam.inviteCalls == calls + 1, "the Steam invite window did not reach Steam");
    }
    CoopMenu_Leave(HOST);
    Run(500);
    // Join a friend's public Open Net room with one click from the Steam friends list.
    CoopMenu_RefreshSteamFriends(HOST);
    connects = sOpenNet.connectRoomCalls;
    EXPECT(CoopMenu_JoinSteamFriend(HOST, 0, sNet.now), "one-click join of a friend's public Open Net room failed");
    EXPECT(sOpenNet.connectRoomCalls == connects + 1 && strcmp(sOpenNet.connectRoomId, "555666777") == 0,
           "the friend Open Net join did not use the room ID");
    EXPECT(strcmp(sOpenNet.connectServer, "open.example.com") == 0 && sOpenNet.connectPort == 36100,
           "the friend Open Net join used the wrong server");
    EXPECT(HOST->phase == COOP_MENU_CONNECTING && HOST->openNet && HOST->openNetPublic,
           "the friend Open Net join is not connecting to a public room");
    CoopMenu_Leave(HOST);
    Run(500);
    // A friend who is not hosting: nothing starts and the message says so.
    sSteam.friends[1].online = true;
    sSteam.friends[1].hosting = false;
    CoopMenu_RefreshSteamFriends(HOST);
    connects = sOpenNet.connectRoomCalls;
    EXPECT(!CoopMenu_JoinSteamFriend(HOST, 1, sNet.now), "a join of an idle friend started");
    Expect_Has(View(HOST)->message, "is not hosting a game", "the idle friend join message is wrong");
    EXPECT(sOpenNet.connectRoomCalls == connects, "an idle friend join reached the transport");
    // Join a public room by ID directly, and reject bad room IDs.
    EXPECT(!CoopMenu_JoinOpenNetRoom(HOST, "open.example.com", "0", sNet.now), "room ID 0 was accepted");
    EXPECT(!CoopMenu_JoinOpenNetRoom(HOST, "open.example.com", "abc", sNet.now), "a text room ID was accepted");
    EXPECT(!CoopMenu_JoinOpenNetRoom(HOST, "open.example.com", "9007199254740992", sNet.now),
           "a room ID above 2^53-1 was accepted");
    connects = sOpenNet.connectRoomCalls;
    EXPECT(CoopMenu_JoinOpenNetRoom(HOST, "open.example.com:36100", "987654321", sNet.now),
           "joining a public Open Net room by ID failed");
    EXPECT(sOpenNet.connectRoomCalls == connects + 1 && strcmp(sOpenNet.connectRoomId, "987654321") == 0,
           "the public room join did not use the room ID");
    v = View(HOST);
    EXPECT(v->openNetPublic && strcmp(v->room, "987654321") == 0, "the joined public room ID is not shown");
    CoopMenu_Leave(HOST);
    Run(500);
    // Item 6: the one Join Open Net field takes a public room ID (digits) or an invite code (8 symbols).
    connects = sOpenNet.connectRoomCalls;
    EXPECT(CoopMenu_JoinOpenNetAny(HOST, "open.example.com", "555666777", sNet.now),
           "the one Join Open Net field did not take a public room ID");
    EXPECT(sOpenNet.connectRoomCalls == connects + 1 && strcmp(sOpenNet.connectRoomId, "555666777") == 0,
           "the one Join Open Net field did not use the public room ID");
    CoopMenu_Leave(HOST);
    Run(500);
    {
        int calls = sOpenNet.connectCalls;

        EXPECT(CoopMenu_JoinOpenNetAny(HOST, "open.example.com", "ABCD-EFGH", sNet.now),
               "the one Join Open Net field did not take an invite code");
        EXPECT(sOpenNet.connectCalls == calls + 1, "the one Join Open Net field did not use the invite code");
        CoopMenu_Leave(HOST);
        Run(500);
    }
    EXPECT(!CoopMenu_JoinOpenNetAny(HOST, "open.example.com", "ABC", sNet.now),
           "a bad room code or ID was accepted");
    Expect_Has(View(HOST)->message, "The room code has to be 8 letters or digits",
               "a bad room code or ID did not give the code message");
    connects = sOpenNet.connectRoomCalls;
    EXPECT(!CoopMenu_JoinOpenNetAny(HOST, "open.example.com", "9007199254740992", sNet.now),
           "a room ID above 2^53-1 was accepted from the one field");
    EXPECT(sOpenNet.connectRoomCalls == connects, "an out of range room ID reached the transport");
    Expect_Has(View(HOST)->message, "The room ID is a number from the public room list",
               "an out of range room ID did not give the room ID message");
    // Item 2 handoff: a Steam friend's join request carries the public Open Net room in the lobby data.
    sSteam.infoState = COOP_MENU_STEAM_OK;
    EXPECT(CoopMenu_CheckSteam(HOST), "the Steam check failed before the handoff");
    sSteam.joinRequestResult = 1;
    snprintf(sSteam.joinRequestHost, sizeof(sSteam.joinRequestHost), "%s", SIM_STEAM_HOST);
    sSteam.handoffOk = true;
    snprintf(sSteam.handoffServer, sizeof(sSteam.handoffServer), "%s", "open.example.com");
    sSteam.handoffPort = 36100;
    snprintf(sSteam.handoffRoom, sizeof(sSteam.handoffRoom), "%s", "444555666");
    connects = sOpenNet.connectRoomCalls;
    Run(16);
    EXPECT(HOST->phase == COOP_MENU_CONNECTING && HOST->openNet && HOST->openNetPublic,
           "the Steam invite handoff did not join the public Open Net room");
    EXPECT(sOpenNet.connectRoomCalls == connects + 1 && strcmp(sOpenNet.connectRoomId, "444555666") == 0,
           "the Steam invite handoff did not use the handed-over room ID");
    EXPECT(strcmp(sOpenNet.connectServer, "open.example.com") == 0 && sOpenNet.connectPort == 36100,
           "the Steam invite handoff used the wrong Open Net server");
    CoopMenu_Leave(HOST);
    Run(500);
    // A public host without the room search callback: public Open Net rooms are not offered.
    {
        CoopMenuBackend noSearch = b;
        CoopMenu m;

        noSearch.searchOpenNet = NULL;
        CoopMenu_Init(&m, &noSearch);
        EXPECT(!CoopMenu_HostOpenNetPublic(&m, "open.example.com"), "public hosting worked without room search");
        EXPECT(!CoopMenu_JoinOpenNetRoom(&m, "open.example.com", "123456", sNet.now),
               "public join worked without room search");
    }
    Menus_Close();
}

// Follow-up item 8: a local split-screen pair joins as one client, sees two choice rows, picks for both seats, starts
// the level with both, and comes back into both seats after a lost connection.
static void Test_SplitPair(void) {
    static uint8_t av0[COOP_AVATAR_BYTES];
    static uint8_t av1[COOP_AVATAR_BYTES];
    const CoopMenuView* v;

    sScenario = "split_pair";
    memset(av0, 0x31, sizeof(av0));
    memset(av1, 0x42, sizeof(av1));
    Menus_Init(20);
    {
        int i;

        for (i = 0; i < MENUS; i++) {
            CoopMenu_Init(&sMenus[i], &sSurviveBackend);
        }
    }
    Start_Host();
    CoopMenu_SetSplitJoin(HOST, true);
    EXPECT(!View(HOST)->splitJoin, "the hosting menu took the split join flag");
    CoopMenu_SetSplitJoin(A, true);
    EXPECT(CoopMenu_SplitJoin(A) && View(A)->splitJoin, "the split join flag is not in the view");
    CoopMenu_SetSeatName(A, 0, "sam");
    CoopMenu_SetSeatName(A, 1, "alex");
    CoopMenu_SetSeatAvatar(A, 0, av0);
    CoopMenu_SetSeatAvatar(A, 1, av1);
    Join(A);
    v = View(A);
    EXPECT(v->self == 1 && v->self2 == 2, "the pair client does not hold seats 1 and 2");
    EXPECT(v->showChoices && v->showChoices2, "the pair client does not see two choice rows");
    EXPECT(View(HOST)->players[1].present && View(HOST)->players[2].present, "the host does not list both pair seats");
    // Follow-up item 11: one ship color scheme per pair seat.
    CoopMenu_SetSeatShip(A, 0, 2);
    CoopMenu_SetSeatShip(A, 1, 3);
    Run(500);
    EXPECT(View(HOST)->players[1].ship == 2 && View(HOST)->players[2].ship == 3,
           "the host does not see one ship color per pair seat");
    v = View(A);
    EXPECT(v->shipScheme == 2 && v->shipScheme2 == 3, "the pair does not show both ship colors");
    EXPECT(Choice(v, FALCO)->enabled && Choice2(v, FALCO)->enabled, "the pair cannot pick");
    EXPECT(CoopMenu_PickSeat(A, 0, FALCO), "the first pair seat could not pick");
    Run(500);
    EXPECT(Choice2(View(A), SLIPPY)->enabled, "the second pair seat cannot pick another wingman");
    EXPECT(CoopMenu_PickSeat(A, 1, SLIPPY), "the second pair seat could not pick");
    Run(500);
    EXPECT(View(HOST)->players[1].character == FALCO && View(HOST)->players[2].character == SLIPPY,
           "the host does not list both pair characters");
    EXPECT(View(HOST)->canStart, "Start is grey with both pair seats filled");
    EXPECT(CoopMenu_Start(HOST), "Start did nothing for a pair");
    Run(500);
    EXPECT(View(A)->phase == COOP_MENU_JOINED && sEntered[1].roster[1] == FALCO && sEntered[1].roster[2] == SLIPPY,
           "the pair did not enter the level with both characters");
    // Lose the connection during the level: the pair client comes back into the same two seats.
    sNet.cut = true;
    Run(COOP_MENU_TIMEOUT_MS + 1000);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_CONNECTING, "the pair client did not try to come back");
    sNet.cut = false;
    Run(2500);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_JOINED && v->self == 1 && v->self2 == 2, "the pair client did not come back into both seats");
    EXPECT(View(HOST)->players[1].character == FALCO && View(HOST)->players[2].character == SLIPPY,
           "the pair lost a character on coming back");
    EXPECT(strcmp(CoopSession_Names(HOST->session)->name[1], "SAM") == 0 &&
               strcmp(CoopSession_Names(HOST->session)->name[2], "ALEX") == 0,
           "the pair lost a name on coming back");
    EXPECT(CoopSession_Avatars(HOST->session)->present[1] &&
               CoopSession_Avatars(HOST->session)->rgb[1][0] == 0x31 &&
               CoopSession_Avatars(HOST->session)->present[2] &&
               CoopSession_Avatars(HOST->session)->rgb[2][0] == 0x42,
           "the pair lost a picture on coming back");
    EXPECT(View(HOST)->players[1].ship == 2 && View(HOST)->players[2].ship == 3,
           "the pair lost a ship color on coming back");
    Menus_Close();
}

// Follow-ups items 5 and 6: a private room join code from the menu, and the co-op ranking row line.
static void Test_JoinCodeAndResults(void) {
    const CoopMenuView* v;
    uint8_t row[COOP_MENU_RANK_ROW_SIZE];
    char line[COOP_MENU_LINE_SIZE];

    sScenario = "join_code_results";
    Menus_Init(0);
    EXPECT(CoopMenu_SetJoinCode(HOST, "ab-12 34") && strcmp(View(HOST)->joinCode, "AB1234") == 0,
           "the menu join code is not cleaned and shown");
    EXPECT(!CoopMenu_SetJoinCode(HOST, "bad!code") && strcmp(View(HOST)->joinCode, "AB1234") == 0,
           "a bad join code was taken and changed the room code");
    Start_Host();
    CoopMenu_SetJoinCode(A, "WRONG");
    EXPECT(CoopMenu_Join(A, SIM_ADDRESS, "45000", sNet.now), "joining did not start");
    Run(500);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_IDLE, "a client with the wrong join code got in");
    Expect_Has(v->message, "join code", "the client is not told that the join code is wrong");
    CoopMenu_SetJoinCode(A, "ab1234");
    EXPECT(CoopMenu_Join(A, SIM_ADDRESS, "45000", sNet.now), "joining with the code did not start");
    Run(500);
    EXPECT(View(A)->phase == COOP_MENU_JOINED, "a client with the right join code did not get in");
    EXPECT(strcmp(View(HOST)->joinCode, "AB1234") == 0, "the host view lost its join code");
    Menus_Close();

    memset(row, 0, sizeof(row));
    EXPECT(!CoopMenu_RankLine(row, line, sizeof(line)) && line[0] == '\0', "an empty ranking row made a line");
    memcpy(row, "FOX", 3);
    row[3] = 2;
    row[4] = 3;
    row[5] = 0x05;
    row[6] = 0;
    EXPECT(CoopMenu_RankLine(row, line, sizeof(line)) && strstr(line, "FOX") != NULL &&
               strstr(line, "route 2") != NULL && strstr(line, "lives 3") != NULL &&
               strstr(line, "medals 2") != NULL,
           "the ranking row line is wrong");

    // Follow-up item 1: a spectator joins through the menu with no seat.
    Menus_Init(0);
    Start_Host();
    CoopMenu_SetSpectatorJoin(A, true);
    EXPECT(CoopMenu_SpectatorJoin(A) && View(A)->spectatorJoin && !View(A)->splitJoin,
           "the spectator join flag is not in the view");
    EXPECT(CoopMenu_Join(A, SIM_ADDRESS, "45000", sNet.now), "spectator joining did not start");
    Run(500);
    v = View(A);
    EXPECT(v->phase == COOP_MENU_JOINED && CoopSession_IsSpectator(A->session), "the spectator did not join");
    EXPECT(v->self >= COOP_SESSION_PLAYERS, "the spectator is shown as a player");
    Expect_Has(v->status, "spectator", "the spectator status is missing");
    EXPECT(!v->showChoices && !v->showChoices2, "the spectator is offered character choices");
    EXPECT(View(HOST)->players[1].present == false, "the host gave a spectator a player slot");
    // A player joins and the level starts; the spectator leaving must not end the host's session.
    Join(B);
    Pick(B, FALCO);
    EXPECT(View(HOST)->canStart, "Start is grey with a player and a spectator");
    EXPECT(CoopMenu_Start(HOST), "the host could not start with a spectator in the room");
    Run(600);
    CoopMenu_Leave(A);
    Run(600);
    EXPECT(View(HOST)->phase == COOP_MENU_HOSTING, "a spectator leaving ended the host session");
    EXPECT(strstr(View(HOST)->message, "session is over") == NULL,
           "a spectator leaving said the session is over");
    Menus_Close();
}

// Follow-up items 6 and 9: names and pictures per local seat, ready check, random pick, pair labels and the AFK hint.
static void Test_RoomFlow(void) {
    static uint8_t av0[COOP_AVATAR_BYTES];
    static uint8_t av1[COOP_AVATAR_BYTES];
    const CoopMenuView* v;

    sScenario = "room_flow";
    memset(av0, 0x11, sizeof(av0));
    memset(av1, 0x22, sizeof(av1));
    Menus_Init(20);
    CoopMenu_SetName(HOST, "host");
    CoopMenu_SetSeatName(A, 0, "sam");
    CoopMenu_SetSeatName(A, 1, "alex");
    CoopMenu_SetSeatAvatar(A, 0, av0);
    CoopMenu_SetSeatAvatar(A, 1, av1);
    Start_Host();
    CoopMenu_SetReadyCheck(HOST, true);
    CoopMenu_SetSplitJoin(A, true);
    Join(A);
    EXPECT(strcmp(CoopSession_Names(HOST->session)->name[0], "HOST") == 0 &&
               strcmp(CoopSession_Names(HOST->session)->name[1], "SAM") == 0 &&
               strcmp(CoopSession_Names(HOST->session)->name[2], "ALEX") == 0,
           "the host did not hold one name per seat");
    EXPECT(strcmp(CoopSession_Names(A->session)->name[1], "SAM") == 0 &&
               strcmp(CoopSession_Names(A->session)->name[2], "ALEX") == 0,
           "the pair client did not show both seat names");
    EXPECT(CoopSession_Avatars(HOST->session)->present[1] &&
               CoopSession_Avatars(HOST->session)->rgb[1][0] == 0x11 &&
               CoopSession_Avatars(HOST->session)->present[2] &&
               CoopSession_Avatars(HOST->session)->rgb[2][0] == 0x22,
           "the host did not hold one picture per seat");
    v = View(HOST);
    EXPECT(v->readyCheck && v->players[1].partner == 2 && v->players[2].partner == 1,
           "the host does not show the ready check and pair partners");
    Expect_Has(v->players[1].text, "Players 2 and 3: SAM", "the host pair line is wrong");
    Expect_Has(v->players[1].text, "not ready", "the host pair line does not show its state");
    v = View(A);
    Expect_Has(v->players[1].text, "Players 2 and 3 (you): SAM", "the pair client's own line is wrong");
    EXPECT(!CoopMenu_Start(HOST), "Start worked while the pair was not ready");
    EXPECT(CoopMenu_PickSeat(A, 0, FALCO), "the first pair seat could not pick");
    Run(300);
    EXPECT(CoopMenu_PickSeat(A, 1, SLIPPY), "the second pair seat could not pick");
    Run(300);
    v = View(HOST);
    EXPECT(!v->canStart, "Start is lit before the pair is ready");
    Expect_Has(v->startLabel, "ready", "Start does not say that it waits for ready players");
    EXPECT(CoopMenu_SetReady(A, true), "the pair client could not get ready");
    Run(500);
    v = View(HOST);
    EXPECT(v->players[1].ready && v->players[2].ready && v->canStart,
           "the host did not see both ready seats and Start");
    Expect_Has(v->players[1].text, "ready", "the pair line does not show ready");
    EXPECT(View(A)->readyCheck && View(A)->selfReady, "the client does not see the ready state");
    EXPECT(CoopMenu_Start(HOST), "Start did not work when everyone was ready");
    Run(500);
    EXPECT(View(A)->phase == COOP_MENU_JOINED && sEntered[1].roster[1] == FALCO && sEntered[1].roster[2] == SLIPPY,
           "the ready pair did not enter the level");
    Menus_Close();

    // Random picks fill every unpicked local seat, and every unpicked client seat on the host.
    Menus_Init(0);
    Start_Host();
    CoopMenu_SetSplitJoin(A, true);
    Join(A);
    EXPECT(View(A)->canRandomPick, "the pair client cannot random pick");
    EXPECT(CoopMenu_RandomPick(A), "the pair random pick did nothing");
    Run(500);
    v = View(HOST);
    EXPECT(v->players[1].character >= COOP_CHARACTER_FALCO && v->players[1].character <= COOP_CHARACTER_PEPPY &&
               v->players[2].character >= COOP_CHARACTER_FALCO && v->players[2].character <= COOP_CHARACTER_PEPPY &&
               v->players[1].character != v->players[2].character,
           "the pair random pick did not fill both seats with different wingmen");
    EXPECT(!CoopMenu_RandomPick(A), "a random pick was made with no unpicked seat left");
    Menus_Close();
    Menus_Init(0);
    Start_Host();
    Join(A);
    EXPECT(CoopMenu_RandomPick(HOST), "the host random pick did nothing");
    Run(500);
    EXPECT(View(HOST)->players[1].character >= COOP_CHARACTER_FALCO &&
               View(HOST)->players[1].character <= COOP_CHARACTER_PEPPY,
           "the host random pick did not fill the client seat");
    EXPECT(!CoopMenu_RandomPick(HOST), "the host random pick ran with no unpicked seat left");
    Menus_Close();

    // A player who is not ready for 30 s may be AFK; getting ready clears the hint.
    Menus_Init(0);
    Start_Host();
    CoopMenu_SetReadyCheck(HOST, true);
    Join(A);
    Run(31000);
    v = View(HOST);
    EXPECT(v->players[1].afk, "a client not ready for 30 s is not shown as AFK");
    Expect_Has(v->players[1].text, "may be AFK", "the AFK line is missing");
    EXPECT(CoopMenu_SetReady(A, true), "the client could not get ready after the AFK wait");
    Run(500);
    v = View(HOST);
    EXPECT(!v->players[1].afk && strstr(v->players[1].text, "may be AFK") == NULL,
           "the AFK hint stayed after the client got ready");
    Menus_Close();
}

// Host room controls (follow-up item 4) and late join (follow-up item 2).
static void Test_RoomControls(void) {
    const CoopMenuView* v;
    int cSelf;

    sScenario = "room_controls";
    Menus_Init(20);
    EXPECT(HOST->maxPlayers == 4 && HOST->lateJoin, "the menu's host room defaults are wrong");
    EXPECT(!CoopMenu_SetMaxPlayers(HOST, 2), "the room limit changed with no session");
    EXPECT(!CoopMenu_RemovePlayer(HOST, 1), "a player was removed with no session");
    Start_Host();
    EXPECT(sNet.lastMaxPeers == 3, "the default host transport did not get three peer places");
    v = View(HOST);
    EXPECT(v->maxPlayers == 4 && v->lateJoin && !v->roomClosed, "the room controls are not in the view");
    EXPECT(!CoopMenu_SetMaxPlayers(HOST, 1) && !CoopMenu_SetMaxPlayers(HOST, 5),
           "a room limit outside 2 to 4 was taken");
    EXPECT(CoopMenu_SetMaxPlayers(HOST, 2), "the room limit could not be set to 2");
    v = View(HOST);
    EXPECT(v->maxPlayers == 2, "the room limit is not in the view");
    Expect_Has(v->status, "1 of 2 players", "the status does not show the room limit");
    Join(A);
    Pick(A, FALCO);
    Run(200);
    Expect_Has(View(HOST)->status, "2 of 2 players", "the status does not count to the limit");
    EXPECT(CoopMenu_Join(B, SIM_ADDRESS, "45000", sNet.now), "joining a full room did not start");
    Run(500);
    EXPECT(View(B)->phase == COOP_MENU_IDLE, "a client got into a full room");
    Expect_Has(View(B)->message, "room is full", "the refused client is not told the room is full");
    EXPECT(CoopMenu_SetMaxPlayers(HOST, 4), "the room limit could not be raised again");
    Join(B);
    Pick(B, SLIPPY);
    Run(200);
    // Closing the room refuses a new player, and opening it takes players again.
    EXPECT(CoopMenu_SetRoomClosed(HOST, true), "the room could not be closed");
    Expect_Has(View(HOST)->status, "3 of 4 players", "the status is wrong after raising the limit");
    Expect_Has(View(HOST)->message, "closed to new players", "closing the room says nothing");
    EXPECT(View(HOST)->roomClosed, "the closed room is not in the view");
    EXPECT(CoopMenu_Join(C, SIM_ADDRESS, "45000", sNet.now), "joining a closed room did not start");
    Run(500);
    EXPECT(View(C)->phase == COOP_MENU_IDLE, "a client got into a closed room");
    Expect_Has(View(C)->message, "closed the room", "the refused client is not told the room is closed");
    EXPECT(CoopMenu_SetRoomClosed(HOST, false), "the room could not be opened again");
    EXPECT(!View(HOST)->roomClosed && View(HOST)->message[0] != '\0', "opening the room is not shown");
    // Removing a player tells the client and frees its character.
    EXPECT(!CoopMenu_RemovePlayer(HOST, 0) && !CoopMenu_RemovePlayer(HOST, 4) &&
               !CoopMenu_RemovePlayer(HOST, 3),
           "a bad player slot was removed");
    EXPECT(CoopMenu_RemovePlayer(HOST, 1), "player 2 could not be removed");
    Run(500);
    EXPECT(View(A)->phase == COOP_MENU_IDLE, "a removed client stayed");
    Expect_Has(View(A)->message, "removed this player", "the removed client is not told");
    EXPECT(!View(HOST)->players[1].present, "the removed player is still listed");
    // Start the level with one client, then a new player joins late: the level starts again for everyone and the new
    // player enters it with the free wingman.
    EXPECT(CoopMenu_Start(HOST), "the level could not start after a player was removed");
    Run(600);
    EXPECT(sEnters[0] == 1 && sEnters[2] == 1 && sEnters[1] == 0, "the host or player 3 did not enter the level");
    EXPECT(CoopMenu_Join(C, SIM_ADDRESS, "45000", sNet.now), "a late join did not start");
    Run(1000);
    EXPECT(View(C)->phase == COOP_MENU_JOINED, "a late player did not get in");
    EXPECT(sEnters[0] == 2 && sEnters[2] == 2, "the level did not start again for the players in it");
    EXPECT(sEnters[3] == 1, "the late player did not enter the level");
    cSelf = View(C)->self;
    EXPECT(cSelf >= 1 && View(C)->players[cSelf].character == FALCO, "the late player did not get the free wingman");
    EXPECT(View(HOST)->players[cSelf].character == FALCO, "the host does not list the late player's wingman");
    EXPECT(sEntered[3].roster[cSelf] == FALCO, "the late player's level start lacks its wingman");
    // With late join off, a new player is refused as before.
    EXPECT(CoopMenu_SetLateJoin(HOST, false), "late join could not be turned off");
    EXPECT(!View(HOST)->lateJoin, "late join off is not in the view");
    EXPECT(CoopMenu_Join(D, SIM_ADDRESS, "45000", sNet.now), "joining with late join off did not start");
    Run(500);
    EXPECT(View(D)->phase == COOP_MENU_IDLE, "a client got in after the start with late join off");
    Expect_Has(View(D)->message, "already started", "the client is not told the level has started");
    Menus_Close();
}

// Follow-up items 3, 4, 5, 7, 8: host rules, room presets with a share code, custom ship colors with palette codes,
// and the profile's preferred wingman picked on join.
static void Test_SettingsFollowUps(void) {
    static const uint8_t primaryRgb[3] = { 0x11, 0x22, 0x33 };
    static const uint8_t accentRgb[3] = { 0x44, 0x55, 0x66 };
    const CoopMenuView* v;
    CoopRoomPreset preset;
    CoopRoomPreset parsed;
    char code[COOP_ROOM_PRESET_CODE_SIZE];
    char palette[COOP_SHIP_PALETTE_CODE_SIZE];
    char why[96];
    int32_t mode = -1;
    int32_t level = -1;
    uint8_t scheme = 0;
    uint8_t accent = 0;
    uint8_t rgb[3] = { 0, 0, 0 };
    uint8_t palAccent[3] = { 0, 0, 0 };

    sScenario = "settings_followups";
    Menus_Init(20);
    v = View(HOST);
    EXPECT(v->sharedLives && (v->lives == COOP_RULES_LIVES_DEFAULT) &&
               (v->friendlyFire == COOP_RULES_FRIENDLY_FIRE_OFF) && (v->maxPlayers == COOP_SESSION_PLAYERS) &&
               v->lateJoin,
           "host rule defaults changed");
    CoopMenu_SetSharedLives(HOST, false);
    CoopMenu_SetLives(HOST, 5);
    CoopMenu_SetFriendlyFire(HOST, COOP_RULES_FRIENDLY_FIRE_HALF);
    CoopMenu_SetBalance(HOST, true);
    v = View(HOST);
    EXPECT(!v->sharedLives && (v->lives == 5) && (v->friendlyFire == COOP_RULES_FRIENDLY_FIRE_HALF) &&
               v->balanceCoop,
           "host rules not in the view");
    CoopMenu_SetLives(HOST, 10);
    CoopMenu_SetFriendlyFire(HOST, 9);
    v = View(HOST);
    EXPECT((v->lives == COOP_RULES_LIVES_DEFAULT) && (v->friendlyFire == COOP_RULES_FRIENDLY_FIRE_OFF),
           "bad rule values were kept");

    Start_Host();
    EXPECT(CoopMenu_SetMaxPlayers(HOST, 3), "the room limit could not be set for the preset");
    EXPECT(CoopMenu_SetLateJoin(HOST, false), "late join could not be turned off for the preset");
    CoopMenu_SetReadyCheck(HOST, true);
    CoopMenu_SetLives(HOST, 5);
    CoopMenu_SetFriendlyFire(HOST, COOP_RULES_FRIENDLY_FIRE_HALF);
    CoopMenu_PresetCapture(HOST, &preset);
    preset.used = true;
    snprintf(preset.name, sizeof(preset.name), "Boss Rush Night");
    EXPECT(preset.balanceCoop && !preset.sharedLives && (preset.lives == 5) &&
               (preset.friendlyFire == COOP_RULES_FRIENDLY_FIRE_HALF) && (preset.maxPlayers == 3) && !preset.lateJoin &&
               preset.readyCheck,
           "preset capture lost a setting");
    EXPECT(CoopMenu_PresetFormat(&preset, COOP_MODE_BOSS_RUSH, 4, code, sizeof(code)), "preset format failed");
    EXPECT(strcmp(code, "STARSHIP-ROOM-1|Boss Rush Night|1|0|1|3|0|1|2|4|5") == 0, "preset code fields are wrong");
    EXPECT(CoopMenu_PresetParse(code, &parsed, &mode, &level, why, sizeof(why)), "a valid preset code was rejected");
    EXPECT(parsed.used && (strcmp(parsed.name, "Boss Rush Night") == 0) && parsed.balanceCoop && !parsed.sharedLives &&
               (parsed.lives == 5) && (parsed.friendlyFire == COOP_RULES_FRIENDLY_FIRE_HALF) &&
               (parsed.maxPlayers == 3) && !parsed.lateJoin && parsed.readyCheck && (mode == COOP_MODE_BOSS_RUSH) &&
               (level == 4),
           "preset parse lost a setting");
    EXPECT(!CoopMenu_PresetParse("BAD|X|1|0|1|3|0|1|2|4|5", &parsed, &mode, &level, why, sizeof(why)) &&
               (why[0] != '\0'),
           "a bad preset prefix was taken");
    EXPECT(!CoopMenu_PresetParse("STARSHIP-ROOM-1|X|1|0|3|3|0|1|2|4|5", &parsed, &mode, &level, why, sizeof(why)),
           "a bad friendly fire level was taken");
    EXPECT(!CoopMenu_PresetParse("STARSHIP-ROOM-1|X|1|0|1|5|0|1|2|4|5", &parsed, &mode, &level, why, sizeof(why)),
           "a bad room limit was taken");
    EXPECT(!CoopMenu_PresetParse("STARSHIP-ROOM-1|X|1|0|1|3|0|1|2|4|10", &parsed, &mode, &level, why, sizeof(why)),
           "a bad life count was taken");
    EXPECT(!CoopMenu_PresetParse("STARSHIP-ROOM-1||1|0|1|3|0|1|2|4|5", &parsed, &mode, &level, why, sizeof(why)),
           "an empty preset name was taken");
    CoopMenu_SetBalance(HOST, false);
    CoopMenu_SetSharedLives(HOST, true);
    CoopMenu_SetLives(HOST, 0);
    CoopMenu_SetFriendlyFire(HOST, COOP_RULES_FRIENDLY_FIRE_OFF);
    EXPECT(CoopMenu_SetMaxPlayers(HOST, 4) && CoopMenu_SetLateJoin(HOST, true), "the host room options did not reset");
    CoopMenu_SetReadyCheck(HOST, false);
    EXPECT(CoopMenu_PresetApply(HOST, &parsed), "a valid preset could not be applied");
    v = View(HOST);
    EXPECT(v->balanceCoop && !v->sharedLives && (v->lives == 5) &&
               (v->friendlyFire == COOP_RULES_FRIENDLY_FIRE_HALF) && (v->maxPlayers == 3) && !v->lateJoin &&
               CoopMenu_ReadyCheck(HOST),
           "an applied preset is not in the host settings");
    parsed.maxPlayers = 9;
    EXPECT(!CoopMenu_PresetApply(HOST, &parsed), "a bad preset was applied");
    Menus_Close();

    // Friendly fire strength scales the damage the game applies to a teammate.
    CoopRules_SetFriendlyFire(COOP_RULES_FRIENDLY_FIRE_OFF);
    EXPECT(!CoopRules_FriendlyFire() && (CoopRules_FriendlyDamage(60) == 0), "friendly fire off did damage");
    CoopRules_SetFriendlyFire(COOP_RULES_FRIENDLY_FIRE_HALF);
    EXPECT(CoopRules_FriendlyFire() && (CoopRules_FriendlyDamage(60) == 30) && (CoopRules_FriendlyDamage(1) == 1) &&
               (CoopRules_FriendlyDamage(0) == 0),
           "half friendly fire did not halve the damage");
    CoopRules_SetFriendlyFire(COOP_RULES_FRIENDLY_FIRE_FULL);
    EXPECT(CoopRules_FriendlyDamage(60) == 60, "full friendly fire did not keep the damage");
    CoopRules_SetFriendlyFire(COOP_RULES_FRIENDLY_FIRE_OFF);

    // Custom ship colors and the palette share code.
    Menus_Init(20);
    Start_Host();
    CoopMenu_SetShip(HOST, COOP_SHIP_SCHEME_CUSTOM);
    CoopMenu_SetShipAccent(HOST, COOP_SHIP_ACCENT_CUSTOM);
    CoopMenu_SetSeatShipCustom(HOST, 0, primaryRgb);
    CoopMenu_SetSeatShipAccentCustom(HOST, 0, accentRgb);
    CoopShipColor_SetCustom(0, primaryRgb);
    CoopShipColor_SetAccentCustom(0, accentRgb);
    Run(200);
    v = View(HOST);
    EXPECT((v->players[0].ship == COOP_SHIP_SCHEME_CUSTOM) && (v->players[0].accent == COOP_SHIP_ACCENT_CUSTOM),
           "custom ship scheme is not in the host view");
    EXPECT((v->players[0].custom[0] == 0x11) && (v->players[0].custom[1] == 0x22) && (v->players[0].custom[2] == 0x33) &&
               (v->players[0].accentCustom[0] == 0x44) && (v->players[0].accentCustom[1] == 0x55) &&
               (v->players[0].accentCustom[2] == 0x66),
           "custom ship RGB is not in the host view");
    EXPECT((v->players[0].rgb[0] == 0x11) && (v->players[0].rgb[1] == 0x22) && (v->players[0].rgb[2] == 0x33),
           "custom ship primary RGB did not resolve");
    EXPECT(CoopShipColor_FormatPalette(COOP_SHIP_SCHEME_CUSTOM, COOP_SHIP_ACCENT_CUSTOM, primaryRgb, accentRgb, palette,
                                       sizeof(palette)),
           "palette format failed");
    EXPECT(strcmp(palette, "STARSHIP-COLOR-1|Custom|Custom|112233|445566") == 0, "palette code is wrong");
    EXPECT(CoopShipColor_ParsePalette("STARSHIP-COLOR-1|Custom|Custom|112233|445566", &scheme, &accent, rgb, palAccent,
                                      why, sizeof(why)),
           "a valid palette code was rejected");
    EXPECT((scheme == COOP_SHIP_SCHEME_CUSTOM) && (accent == COOP_SHIP_ACCENT_CUSTOM) && (rgb[0] == 0x11) &&
               (rgb[1] == 0x22) && (rgb[2] == 0x33) && (palAccent[0] == 0x44) && (palAccent[1] == 0x55) &&
               (palAccent[2] == 0x66),
           "palette parse lost a color");
    EXPECT(CoopShipColor_ParsePalette("STARSHIP-COLOR-1|Gold|Violet|FFCD3C|C364FF", &scheme, &accent, rgb, palAccent,
                                      why, sizeof(why)),
           "a preset palette code was rejected");
    EXPECT((scheme == 2) && (accent == 6), "palette names mapped to the wrong scheme or accent");
    EXPECT(!CoopShipColor_ParsePalette("STARSHIP-COLOR-1|Custom|Custom|12345|445566", &scheme, &accent, rgb,
                                       palAccent, why, sizeof(why)) &&
               (why[0] != '\0'),
           "a bad palette color was taken");
    EXPECT(!CoopShipColor_ParsePalette("STARSHIP-COLOR-1|Mystery|Custom|112233|445566", &scheme, &accent, rgb,
                                       palAccent, why, sizeof(why)),
           "an unknown palette color was taken");
    EXPECT(!CoopShipColor_ParsePalette("not a palette", &scheme, &accent, rgb, palAccent, why, sizeof(why)),
           "a bad palette prefix was taken");
    Menus_Close();

    // The profile's preferred wingman is asked for on join when free, and ignored when someone else holds it.
    Menus_Init(20);
    CoopMenu_SetPreferredPick(A, FALCO);
    CoopMenu_SetPreferredPick(B, FALCO);
    EXPECT(View(A)->preferredPick == FALCO, "the preferred wingman is not in the view");
    CoopMenu_SetPreferredPick(B, FOX);
    EXPECT(View(B)->preferredPick == 0, "a preferred wingman that is not a pick was kept");
    CoopMenu_SetPreferredPick(B, FALCO);
    Start_Host();
    Join(A);
    v = View(A);
    EXPECT(v->players[v->self].character == FALCO, "the preferred wingman was not picked on join");
    EXPECT(View(HOST)->players[1].character == FALCO, "the host did not see the preferred wingman");
    Join(B);
    v = View(B);
    EXPECT(v->players[v->self].character == UNPICKED, "a taken preferred wingman was picked anyway");
    EXPECT(v->phase == COOP_MENU_JOINED, "the client without its preferred wingman did not join");
    Menus_Close();
}

// The ship model table (src/port/coop/game/ship_model.c): the game's own ships the lobby picker offers.
static void Test_ShipModels(void) {
    static const char* const shipAssets[COOP_SHIP_MODEL_COUNT - 1] = {
        "__OTR__ast_star_wolf/aStarWolfStandardShipDL", "__OTR__ast_star_wolf/aStarWolfUpgradedShipDL",
        "__OTR__ast_enmy_planet/aVenomFighter1DL",      "__OTR__ast_enmy_planet/aVenomFighter2DL",
        "__OTR__ast_enmy_space/aAttacker1DL",           "__OTR__ast_allies/aBillShipDL",
        "__OTR__ast_allies/aKattShipDL",                "__OTR__ast_versus/D_versus_300EE80",
    };
    const CoopShipModelInfo* info;
    int i;

    sScenario = "ship_models";
    EXPECT(CoopShipModel_Count() == COOP_SHIP_MODEL_COUNT, "the model count is wrong");
    EXPECT(strcmp(CoopShipModel_Name(COOP_SHIP_MODEL_ARWING), "Arwing") == 0, "id 0 is not the Arwing");
    EXPECT(strcmp(CoopShipModel_Name(1), "Wolfen") == 0, "id 1 is not the Wolfen");
    EXPECT(strcmp(CoopShipModel_Name(8), "Versus Arwing") == 0, "id 8 is not the Versus Arwing");
    EXPECT(CoopShipModel_Name(COOP_SHIP_MODEL_COUNT)[0] == '\0', "a value past the table has a name");
    EXPECT(CoopShipModel_Info(COOP_SHIP_MODEL_COUNT) == NULL, "a value past the table has an entry");
    info = CoopShipModel_Info(COOP_SHIP_MODEL_ARWING);
    EXPECT((info != NULL) && (info->asset == NULL) && (info->scale == 1.0f) && (info->offset[0] == 0.0f) &&
               (info->offset[1] == 0.0f) && (info->offset[2] == 0.0f),
           "the Arwing entry is wrong");
    for (i = 1; i < COOP_SHIP_MODEL_COUNT; i++) {
        info = CoopShipModel_Info((uint8_t) i);
        EXPECT((info != NULL) && (info->name[0] != '\0') && (strcmp(info->name, CoopShipModel_Name((uint8_t) i)) == 0),
               "a ship has no name");
        EXPECT((info->asset != NULL) && (strcmp(info->asset, shipAssets[i - 1]) == 0),
               "a ship has the wrong display list");
        EXPECT((info->scale > 0.0f) && (info->scale <= 1.0f), "a ship has a scale outside 0 to 1");
    }
    // The placement of two ships, as SHIPS in tools/coop/ship_swap.py gives it.
    info = CoopShipModel_Info(1);
    EXPECT((info->scale == 0.80f) && (info->offset[0] == 0.0f) && (info->offset[1] == 6.0f) &&
               (info->offset[2] == 12.0f),
           "the Wolfen placement is wrong");
    info = CoopShipModel_Info(8);
    EXPECT((info->scale == 0.85f) && (info->offset[0] == 0.0f) && (info->offset[1] == 0.0f) &&
               (info->offset[2] == -4.0f),
           "the Versus Arwing placement is wrong");

    // Follow-up 4: each chosen ship has its own 13 x 9 picture for the lobby and the team preview; the Arwing uses
    // the color preview of ship_color.c and has no picture here. Every picture has a hull, no two pictures are equal.
    {
        uint8_t rgb[3];
        uint32_t hashes[COOP_SHIP_MODEL_COUNT];
        int x, y;
        int j;

        hashes[0] = 0;
        EXPECT(!CoopShipModelPreview_Rgb(COOP_SHIP_MODEL_ARWING, 0, 0, rgb), "the Arwing has a model picture");
        EXPECT(!CoopShipModelPreview_Rgb(1, -1, 0, rgb) && !CoopShipModelPreview_Rgb(1, COOP_SHIP_MODEL_PREVIEW_W, 0, rgb) &&
                   !CoopShipModelPreview_Rgb(1, 0, -1, rgb) && !CoopShipModelPreview_Rgb(1, 0, COOP_SHIP_MODEL_PREVIEW_H, rgb),
               "a model picture cell outside the grid was taken");
        EXPECT(!CoopShipModelPreview_Rgb(COOP_SHIP_MODEL_COUNT, 0, 0, rgb) &&
                   !CoopShipModelPreview_Rgb(255, 0, 0, rgb),
               "a value past the models has a picture");
        EXPECT(!CoopShipModelPreview_Rgb(1, 0, 0, NULL), "a NULL color was taken");
        for (i = 1; i < COOP_SHIP_MODEL_COUNT; i++) {
            uint32_t hash = 2166136261u;
            int filled = 0;
            int bright = 0;
            int dark = 0;
            int sum;

            for (y = 0; y < COOP_SHIP_MODEL_PREVIEW_H; y++) {
                for (x = 0; x < COOP_SHIP_MODEL_PREVIEW_W; x++) {
                    if (CoopShipModelPreview_Rgb((uint8_t) i, x, y, rgb)) {
                        filled++;
                        sum = rgb[0] + rgb[1] + rgb[2];
                        if (sum >= 540) {
                            bright++;
                        }
                        if (sum <= 390) {
                            dark++;
                        }
                        hash = (hash ^ (rgb[0] + (rgb[1] << 8) + ((uint32_t) rgb[2] << 16) + 0x1000000u)) * 16777619u;
                    } else {
                        hash = (hash ^ 0xFFFFFFFFu) * 16777619u;
                    }
                }
            }
            hashes[i] = hash;
            EXPECT((filled >= 12) && (filled <= 70), "a ship model picture is empty or too full");
            EXPECT((bright > 0) && (dark > 0), "a ship model picture has no light or no dark hull shade");
            for (j = 1; j < i; j++) {
                EXPECT(hash != hashes[j], "two ship models have the same picture");
            }
        }
    }

    // Follow-up 2: the Arwing's wing damage cues on a chosen ship model: hit red, repair blue, red over blue, broken
    // steady dark red; no cue on a healthy ship or with the flash flag off.
    {
        uint8_t cue[4] = { 9, 9, 9, 9 };

        EXPECT(!CoopShipModel_DamageCue(true, 0, 0, false, false, cue) && (cue[0] == 9),
               "a healthy ship model got a damage cue");
        EXPECT(CoopShipModel_DamageCue(true, 29, 0, false, false, cue) && (cue[0] == 255) && (cue[1] == 0) &&
                   (cue[2] == 0) && (cue[3] == 255),
               "an odd wing hit timer is not the red flash");
        EXPECT(CoopShipModel_DamageCue(true, 0, 15, false, false, cue) && (cue[0] == 255) && (cue[2] == 0),
               "an odd right wing hit timer is not the red flash");
        EXPECT(!CoopShipModel_DamageCue(true, 30, 16, false, false, cue), "an even wing hit timer flashes");
        EXPECT(CoopShipModel_DamageCue(true, 1049, 0, false, false, cue) && (cue[0] == 32) && (cue[1] == 32) &&
                   (cue[2] == 255) && (cue[3] == 255),
               "an odd repair timer is not the blue flash");
        EXPECT(CoopShipModel_DamageCue(true, 0, 1031, false, false, cue) && (cue[0] == 32) && (cue[2] == 255),
               "an odd right repair timer is not the blue flash");
        EXPECT(!CoopShipModel_DamageCue(true, 1050, 1030, false, false, cue), "an even repair timer flashes");
        EXPECT(CoopShipModel_DamageCue(true, 21, 1033, false, false, cue) && (cue[0] == 255) && (cue[2] == 0),
               "a wing hit flash did not win over a repair flash");
        EXPECT(!CoopShipModel_DamageCue(false, 21, 1033, false, false, cue), "the flash ran with flashes disabled");
        EXPECT(CoopShipModel_DamageCue(true, 0, 0, true, false, cue) && (cue[0] == 176) && (cue[1] == 48) &&
                   (cue[2] == 48) && (cue[3] == 255),
               "a broken left wing has no steady dark red tint");
        EXPECT(CoopShipModel_DamageCue(true, 0, 0, false, true, cue) && (cue[0] == 176) && (cue[1] == 48),
               "a broken right wing has no steady dark red tint");
        EXPECT(CoopShipModel_DamageCue(true, 29, 0, true, false, cue) && (cue[0] == 255) && (cue[1] == 0),
               "a wing hit flash did not win over a broken wing");
        EXPECT(CoopShipModel_DamageCue(true, 0, 1049, false, true, cue) && (cue[0] == 32) && (cue[2] == 255),
               "a repair flash did not win over a broken wing");
        EXPECT(!CoopShipModel_DamageCue(true, 0, 0, false, false, NULL), "a NULL cue color was taken");
    }

    // One choice per player slot; an unknown id becomes the Arwing and a bad slot is ignored.
    CoopShipModel_ClearAll();
    for (i = 0; i < COOP_SHIP_MODEL_PLAYERS; i++) {
        EXPECT(CoopShipModel_Get(i) == COOP_SHIP_MODEL_ARWING, "a cleared slot is not the Arwing");
    }
    CoopShipModel_Set(0, 3);
    CoopShipModel_Set(1, 8);
    CoopShipModel_Set(2, 1);
    EXPECT((CoopShipModel_Get(0) == 3) && (CoopShipModel_Get(1) == 8) && (CoopShipModel_Get(2) == 1) &&
               (CoopShipModel_Get(3) == COOP_SHIP_MODEL_ARWING),
           "the slot choices are wrong");
    CoopShipModel_Set(0, COOP_SHIP_MODEL_COUNT);
    CoopShipModel_Set(2, 255);
    EXPECT((CoopShipModel_Get(0) == COOP_SHIP_MODEL_ARWING) && (CoopShipModel_Get(2) == COOP_SHIP_MODEL_ARWING),
           "an unknown id did not become the Arwing");
    CoopShipModel_Set(-1, 4);
    CoopShipModel_Set(COOP_SHIP_MODEL_PLAYERS, 4);
    EXPECT((CoopShipModel_Get(1) == 8) && (CoopShipModel_Get(-1) == COOP_SHIP_MODEL_ARWING) &&
               (CoopShipModel_Get(COOP_SHIP_MODEL_PLAYERS) == COOP_SHIP_MODEL_ARWING),
           "a slot outside the players was taken or read");
    CoopShipModel_ClearAll();
    EXPECT((CoopShipModel_Get(0) == COOP_SHIP_MODEL_ARWING) && (CoopShipModel_Get(1) == COOP_SHIP_MODEL_ARWING) &&
               (CoopShipModel_Get(2) == COOP_SHIP_MODEL_ARWING),
           "ClearAll left a choice");

    // The draw trace the view trace reads: each player's model drawn this frame, -1 for none.
    CoopShipModel_BeginFrame();
    for (i = 0; i < COOP_SHIP_MODEL_PLAYERS; i++) {
        EXPECT(CoopShipModel_Drawn(i) == -1, "a ship is marked drawn before any draw");
    }
    CoopShipModel_MarkDrawn(2, 5);
    CoopShipModel_MarkDrawn(0, COOP_SHIP_MODEL_ARWING);
    CoopShipModel_MarkDrawn(-1, 3);
    CoopShipModel_MarkDrawn(COOP_SHIP_MODEL_PLAYERS, 3);
    EXPECT((CoopShipModel_Drawn(0) == COOP_SHIP_MODEL_ARWING) && (CoopShipModel_Drawn(1) == -1) &&
               (CoopShipModel_Drawn(2) == 5) && (CoopShipModel_Drawn(3) == -1),
           "the drawn models are wrong");
    EXPECT((CoopShipModel_Drawn(-1) == -1) && (CoopShipModel_Drawn(COOP_SHIP_MODEL_PLAYERS) == -1),
           "a bad slot reads as drawn");
    CoopShipModel_BeginFrame();
    EXPECT((CoopShipModel_Drawn(0) == -1) && (CoopShipModel_Drawn(2) == -1),
           "BeginFrame did not clear the drawn models");
}

// The menu's ship model state (step 3): one model per local seat, sent to the session with the seat settings, shown in
// the view, and kept across a session.
static void Test_ShipModelMenu(void) {
    const CoopMenuView* v;

    sScenario = "ship_model_menu";
    Menus_Init(20);
    EXPECT(View(HOST)->shipModel == COOP_SHIP_MODEL_ARWING && View(HOST)->shipModel2 == COOP_SHIP_MODEL_ARWING,
           "a new menu is not on the Arwing");
    CoopMenu_SetSeatShipModel(HOST, 0, 3);
    CoopMenu_SetSeatShipModel(HOST, 1, 7);
    EXPECT(View(HOST)->shipModel == 3 && View(HOST)->shipModel2 == 7, "the ship models are not in the view");
    CoopMenu_SetSeatShipModel(HOST, 0, COOP_SHIP_MODEL_COUNT);
    CoopMenu_SetSeatShipModel(HOST, 1, 255);
    CoopMenu_SetSeatShipModel(HOST, 2, 4);
    CoopMenu_SetSeatShipModel(HOST, -1, 4);
    EXPECT(View(HOST)->shipModel == 3 && View(HOST)->shipModel2 == 7, "a bad ship model or seat was taken");
    HOST->shipModel = COOP_SHIP_MODEL_COUNT;
    HOST->shipModel2 = 255;
    EXPECT(View(HOST)->shipModel == COOP_SHIP_MODEL_ARWING && View(HOST)->shipModel2 == COOP_SHIP_MODEL_ARWING,
           "a bad stored ship model did not read as the Arwing");

    // Hosting sends the primary seat's model; the second local seat has no slot on a host.
    Menus_Init(20);
    CoopMenu_SetSeatShipModel(HOST, 0, 2);
    CoopMenu_SetSeatShipModel(HOST, 1, 7);
    Start_Host();
    Run(200);
    EXPECT(CoopSession_Ships(HOST->session)->model[0] == 2, "hosting did not send the host's ship model");
    EXPECT(CoopSession_Ships(HOST->session)->model[1] == COOP_SHIP_MODEL_ARWING,
           "the host sent a ship model for a seat it does not have");
    CoopMenu_SetSeatShipModel(HOST, 0, 5);
    Run(200);
    EXPECT(CoopSession_Ships(HOST->session)->model[0] == 5 && View(HOST)->shipModel == 5,
           "a ship model change did not reach the open host session");
    Menus_Close();

    // A split-screen pair sends one model per seat, and changes reach the host while joined.
    Menus_Init(20);
    Start_Host();
    CoopMenu_SetSplitJoin(A, true);
    CoopMenu_SetSeatShipModel(A, 0, 3);
    CoopMenu_SetSeatShipModel(A, 1, 6);
    Join(A);
    Run(500);
    EXPECT(View(A)->phase == COOP_MENU_JOINED, "the pair client did not get in");
    EXPECT(CoopSession_Ships(HOST->session)->model[1] == 3 && CoopSession_Ships(HOST->session)->model[2] == 6,
           "the host did not get one ship model per pair seat");
    v = View(A);
    EXPECT(v->shipModel == 3 && v->shipModel2 == 6, "the pair client does not show both ship models");
    CoopMenu_SetSeatShipModel(A, 0, 8);
    CoopMenu_SetSeatShipModel(A, 1, 1);
    Run(500);
    EXPECT(CoopSession_Ships(HOST->session)->model[1] == 8 && CoopSession_Ships(HOST->session)->model[2] == 1,
           "a ship model change on a pair client did not reach the host");
    CoopMenu_SetSeatShipModel(A, 0, COOP_SHIP_MODEL_COUNT);
    Run(500);
    EXPECT(CoopSession_Ships(HOST->session)->model[1] == 8, "an unknown ship model was sent to the host");
    Menus_Close();
}

// Step 5: the remembered ship choice text of gCoopShip1/2 and the profile lines. The model id is the ninth value; old
// text with 8 values and an unknown model load as the Arwing (0).
static void Test_ShipModelSaved(void) {
    static const uint8_t rgb[3] = { 17, 34, 51 };
    static const uint8_t accentRgb[3] = { 68, 85, 102 };
    static const uint8_t defaultRgb[3] = { 255, 128, 0 };
    static const uint8_t defaultAccentRgb[3] = { 0, 200, 255 };
    CoopMenu m;
    char text[64];
    uint8_t scheme = 0;
    uint8_t accent = 0;
    uint8_t model = 0;
    uint8_t custom[3] = { 0, 0, 0 };
    uint8_t accentCustom[3] = { 0, 0, 0 };

    sScenario = "ship_model_saved";
    memset(&m, 0, sizeof(m));
    CoopMenu_SetSeatShip(&m, 0, 2);
    CoopMenu_SetSeatShipAccent(&m, 0, 6);
    CoopMenu_SetSeatShipCustom(&m, 0, rgb);
    CoopMenu_SetSeatShipAccentCustom(&m, 0, accentRgb);
    CoopMenu_SetSeatShipModel(&m, 0, 3);
    CoopMenu_SetSeatShip(&m, 1, 8);
    CoopMenu_SetSeatShipAccent(&m, 1, 9);
    CoopMenu_SetSeatShipCustom(&m, 1, accentRgb);
    CoopMenu_SetSeatShipAccentCustom(&m, 1, rgb);
    CoopMenu_SetSeatShipModel(&m, 1, 8);
    EXPECT(CoopMenu_SeatShipFormat(&m, 0, text, sizeof(text)) && (strcmp(text, "2,6,17,34,51,68,85,102,3") == 0),
           "the seat 0 ship choice text is wrong");
    EXPECT(CoopMenu_SeatShipFormat(&m, 1, text, sizeof(text)) && (strcmp(text, "8,9,68,85,102,17,34,51,8") == 0),
           "the seat 1 ship choice text is wrong");
    EXPECT(!CoopMenu_SeatShipFormat(&m, 0, text, 8), "a short buffer took the ship choice text");
    EXPECT(!CoopMenu_SeatShipFormat(&m, 2, text, sizeof(text)) && !CoopMenu_SeatShipFormat(NULL, 0, text, sizeof(text)) &&
               !CoopMenu_SeatShipFormat(&m, 0, NULL, sizeof(text)) && !CoopMenu_SeatShipFormat(&m, 0, text, 0),
           "a bad seat or buffer was formatted");

    // New text loads all nine values.
    EXPECT(CoopMenu_SeatShipParse("2,6,17,34,51,68,85,102,5", &scheme, &accent, custom, accentCustom, &model),
           "new ship choice text was rejected");
    EXPECT((scheme == 2) && (accent == 6) && (model == 5) && (custom[0] == 17) && (custom[1] == 34) &&
               (custom[2] == 51) && (accentCustom[0] == 68) && (accentCustom[1] == 85) && (accentCustom[2] == 102),
           "new ship choice text parsed wrong");
    // Old text without a model (8 values) loads as the Arwing.
    EXPECT(CoopMenu_SeatShipParse("8,9,17,34,51,68,85,102", &scheme, &accent, custom, accentCustom, &model),
           "old 8-value ship choice text was rejected");
    EXPECT((scheme == 8) && (accent == 9) && (model == COOP_SHIP_MODEL_ARWING) && (custom[0] == 17) &&
               (custom[1] == 34) && (custom[2] == 51) && (accentCustom[0] == 68) && (accentCustom[1] == 85) &&
               (accentCustom[2] == 102),
           "old 8-value ship choice text did not load as the Arwing");
    // An unknown or negative model becomes the Arwing; a bad scheme or accent becomes the default.
    EXPECT(CoopMenu_SeatShipParse("3,4,1,2,3,4,5,6,42", &scheme, &accent, custom, accentCustom, &model) &&
               (scheme == 3) && (accent == 4) && (model == COOP_SHIP_MODEL_ARWING),
           "an unknown model did not become the Arwing");
    EXPECT(CoopMenu_SeatShipParse("3,4,1,2,3,4,5,6,-1", &scheme, &accent, custom, accentCustom, &model) &&
               (model == COOP_SHIP_MODEL_ARWING),
           "a negative model did not become the Arwing");
    EXPECT(CoopMenu_SeatShipParse("9,10,1,2,3,4,5,6,2", &scheme, &accent, custom, accentCustom, &model) &&
               (scheme == COOP_SHIP_SCHEME_DEFAULT) && (accent == COOP_SHIP_ACCENT_MATCH) && (model == 2),
           "a bad scheme or accent did not become the default");
    // All-zero custom colors become the default RGB, as before.
    EXPECT(CoopMenu_SeatShipParse("1,1,0,0,0,0,0,0,4", &scheme, &accent, custom, accentCustom, &model) &&
               (memcmp(custom, defaultRgb, 3) == 0) && (memcmp(accentCustom, defaultAccentRgb, 3) == 0) &&
               (model == 4),
           "zero custom RGB did not load as the default RGB");
    // Bad text leaves the outputs alone.
    scheme = 1;
    accent = 2;
    model = 6;
    custom[0] = 7;
    EXPECT(!CoopMenu_SeatShipParse("2,6,17,34", &scheme, &accent, custom, accentCustom, &model) && (scheme == 1) &&
               (accent == 2) && (model == 6) && (custom[0] == 7),
           "bad ship choice text was taken");
    EXPECT(!CoopMenu_SeatShipParse(NULL, &scheme, &accent, custom, accentCustom, &model) &&
               !CoopMenu_SeatShipParse("0,0,1,2,3,4,5,6,0", NULL, &accent, custom, accentCustom, &model) &&
               !CoopMenu_SeatShipParse("0,0,1,2,3,4,5,6,0", &scheme, &accent, custom, accentCustom, NULL),
           "a missing text or output was taken");
    // A full round trip: the formatted text parses back to the menu's values for the second local seat too.
    memset(&m, 0, sizeof(m));
    CoopMenu_SeatShipParse("8,9,68,85,102,17,34,51,8", &scheme, &accent, custom, accentCustom, &model);
    CoopMenu_SetSeatShip(&m, 1, scheme);
    CoopMenu_SetSeatShipAccent(&m, 1, accent);
    CoopMenu_SetSeatShipCustom(&m, 1, custom);
    CoopMenu_SetSeatShipAccentCustom(&m, 1, accentCustom);
    CoopMenu_SetSeatShipModel(&m, 1, model);
    EXPECT(CoopMenu_SeatShipFormat(&m, 1, text, sizeof(text)) && (strcmp(text, "8,9,68,85,102,17,34,51,8") == 0),
           "the seat 1 text did not round-trip");
}

// Step 4: the Ship row and the player list in the in-game lobby (ship models, protocol 26).
static void Test_ShipModelLobby(void) {
    CoopLobbyView lv;

    sScenario = "ship_model_lobby";
    Menus_Init(20);
    CoopLobby_Reset(&sLobbies[0]);
    CoopLobby_Reset(&sLobbies[1]);
    CoopLobby_SetRoomApi(NULL);
    Start_Host();
    Run(500);
    Lobby_See(&sLobbies[0], HOST, &lv);
    Lobby_Check(&lv);
    EXPECT(lv.rowCount == 4 && lv.rows[1].kind == COOP_LOBBY_ROW_SHIP_MODEL &&
               strcmp(lv.rows[1].label, "SHIP: ARWING") == 0,
           "the host alone does not show the default Ship row");
    EXPECT(lv.shipModel == COOP_SHIP_MODEL_ARWING, "the lobby view does not carry the ship model");
    Expect_Has(lv.players[0], "P1 YOU HOST: FOX - ARWING - STANDARD",
               "the default Arwing model is not named in the player line");

    // The host cycles the Ship row with A; the session and the view get it.
    CoopLobby_Key(&sLobbies[0], HOST, COOP_LOBBY_DOWN);
    CoopLobby_Key(&sLobbies[0], HOST, COOP_LOBBY_CONFIRM);
    Run(500);
    Lobby_See(&sLobbies[0], HOST, &lv);
    Lobby_Check(&lv);
    EXPECT(lv.selected == 1 && strcmp(lv.rows[1].label, "SHIP: WOLFEN") == 0,
           "A on the Ship row did not choose the Wolfen");
    EXPECT(CoopSession_Ships(HOST->session)->model[0] == 1 && lv.shipModel == 1,
           "the host's ship model did not reach the session or view");
    Expect_Has(lv.players[0], "P1 YOU HOST: FOX - WOLFEN - STANDARD", "the host's line does not name its ship");

    // The model name has no apostrophe in the small font; Left wraps from the Arwing to the last ship.
    CoopMenu_SetSeatShipModel(HOST, 0, 6);
    Run(500);
    Lobby_See(&sLobbies[0], HOST, &lv);
    Lobby_Check(&lv);
    EXPECT(strcmp(lv.rows[1].label, "SHIP: BILLS SHIP") == 0, "Bill's ship label has an apostrophe or is wrong");
    CoopMenu_SetSeatShipModel(HOST, 0, COOP_SHIP_MODEL_ARWING);
    Run(500);
    CoopLobby_Key(&sLobbies[0], HOST, COOP_LOBBY_LEFT);
    Run(500);
    Lobby_See(&sLobbies[0], HOST, &lv);
    EXPECT(strcmp(lv.rows[1].label, "SHIP: VERSUS ARWING") == 0 && lv.shipModel == 8,
           "Left on the Ship row did not wrap the Arwing to the Versus Arwing");
    CoopLobby_Key(&sLobbies[0], HOST, COOP_LOBBY_RIGHT);
    Run(500);

    // A client cycles its own Ship row; the host sees the held model and the ship name in its player line.
    Join(A);
    Pick(A, FALCO);
    Run(500);
    Lobby_See(&sLobbies[1], A, &lv);
    Lobby_Check(&lv);
    EXPECT(lv.rowCount == 6 && lv.rows[3].kind == COOP_LOBBY_ROW_SHIP_MODEL &&
               strcmp(lv.rows[3].label, "SHIP: ARWING") == 0,
           "the client's Ship row is not before Ship color");
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_DOWN);
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_DOWN);
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_DOWN);
    Lobby_See(&sLobbies[1], A, &lv);
    EXPECT(lv.selected == 3 && lv.rows[3].kind == COOP_LOBBY_ROW_SHIP_MODEL, "Down did not reach the Ship row");
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_CONFIRM);
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_CONFIRM);
    Run(500);
    Lobby_See(&sLobbies[1], A, &lv);
    Lobby_Check(&lv);
    EXPECT(strcmp(lv.rows[3].label, "SHIP: UPGRADED WOLFEN") == 0, "A twice did not reach the Upgraded Wolfen");
    Lobby_See(&sLobbies[0], HOST, &lv);
    Lobby_Check(&lv);
    EXPECT(lv.shipsModel[1] == 2 && View(HOST)->players[1].model == 2,
           "the host's view does not carry the client's ship model");
    Expect_Has(lv.players[1], "P2: FALCO - UPW - STD", "the host's player line does not name the client's ship");

    // With long names the shorter model code keeps the line on one row.
    CoopMenu_SetName(HOST, "Captain");
    CoopMenu_SetName(A, "Sam!");
    Run(500);
    Lobby_See(&sLobbies[0], HOST, &lv);
    Lobby_Check(&lv);
    Expect_Has(lv.players[1], "UPW", "the long player line did not shorten the ship model");

    Menus_Close();

    // Follow-up 8: a split-screen pair's client lobby shows a P1 Ship row and a P2 Ship row before Ship color; each
    // row cycles its own seat's model, the seat 0 row leaves seat 1 alone, and the host sees the seat 1 model.
    Menus_Init(20);
    CoopLobby_Reset(&sLobbies[0]);
    CoopLobby_Reset(&sLobbies[1]);
    CoopLobby_SetRoomApi(NULL);
    Start_Host();
    CoopMenu_SetSplitJoin(A, true);
    Join(A);
    Run(500);
    Pick(A, FALCO);
    Run(500);
    Lobby_See(&sLobbies[1], A, &lv);
    Lobby_Check(&lv);
    EXPECT(lv.shipPair && (lv.rowCount >= 7) && (lv.rows[3].kind == COOP_LOBBY_ROW_SHIP_MODEL) &&
               (lv.rows[4].kind == COOP_LOBBY_ROW_SHIP_MODEL2) && (lv.rows[5].kind == COOP_LOBBY_ROW_SHIP),
           "the pair client's lobby does not show P1 Ship, P2 Ship and Ship color in order");
    EXPECT((strcmp(lv.rows[3].label, "P1 SHIP: ARWING") == 0) && (strcmp(lv.rows[4].label, "P2 SHIP: ARWING") == 0),
           "the pair client's Ship rows do not name both seats");
    EXPECT((lv.shipModel == COOP_SHIP_MODEL_ARWING) && (lv.shipModel2 == COOP_SHIP_MODEL_ARWING),
           "the pair lobby view does not carry both ship models");
    Lobby_See(&sLobbies[0], HOST, &lv);
    EXPECT(!lv.shipPair && (lv.rows[1].kind == COOP_LOBBY_ROW_SHIP_MODEL) &&
               (strcmp(lv.rows[1].label, "SHIP: ARWING") == 0),
           "the host's lobby shows a P2 Ship row or lost its Ship row");
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_DOWN);
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_DOWN);
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_DOWN);
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_DOWN);
    Lobby_See(&sLobbies[1], A, &lv);
    EXPECT(lv.selected == 4 && lv.rows[4].kind == COOP_LOBBY_ROW_SHIP_MODEL2, "Down did not reach the P2 Ship row");
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_CONFIRM);
    CoopLobby_Key(&sLobbies[1], A, COOP_LOBBY_CONFIRM);
    Run(500);
    Lobby_See(&sLobbies[1], A, &lv);
    Lobby_Check(&lv);
    EXPECT(lv.shipModel == COOP_SHIP_MODEL_ARWING && lv.shipModel2 == 2,
           "A twice on the P2 Ship row did not set only the second seat's model");
    EXPECT(strcmp(lv.rows[3].label, "P1 SHIP: ARWING") == 0 &&
               strcmp(lv.rows[4].label, "P2 SHIP: UPGRADED WOLFEN") == 0,
           "the P1 and P2 Ship row labels are wrong after cycling the P2 row");
    EXPECT(CoopSession_Ships(HOST->session)->model[1] == COOP_SHIP_MODEL_ARWING &&
               CoopSession_Ships(HOST->session)->model[2] == 2,
           "the host did not get the second seat's model alone");
    CoopMenu_SetSeatShipModel(A, 0, 7);
    Run(500);
    Lobby_See(&sLobbies[1], A, &lv);
    Lobby_Check(&lv);
    EXPECT(lv.shipModel == 7 && lv.shipModel2 == 2 && strcmp(lv.rows[3].label, "P1 SHIP: KATTS SHIP") == 0 &&
               strcmp(lv.rows[4].label, "P2 SHIP: UPGRADED WOLFEN") == 0,
           "the pair's two ship models are not independent");
    Menus_Close();
}

static int Run_Sim(void) {
    Test_Idle();
    Test_BadInput();
    Test_TransportFails();
    Test_HostAlone();
    Test_Join();
    Test_TakenCannotBeChosen();
    Test_Race();
    Test_OtherRoster();
    Test_PickNotSent();
    Test_ChangePick();
    Test_Leave();
    Test_HostCloses();
    Test_Refused();
    Test_WarnedPlatform();
    Test_NoHost();
    Test_HostFull();
    Test_OneTick();
    Test_Ping();
    Test_GameMessage();
    Test_StartButton();
    Test_LevelStart();
    Test_LevelPickInFlight();
    Test_LevelLost();
    Test_LevelEnds();
    Test_Chat();
    Test_PlayerNames();
    Test_Lobby();
    Test_LobbyExtras();
    Test_Status();
    Test_Survive();
    Test_Resume();
    Test_RelayBadInput();
    Test_RelayHostJoin();
    Test_RelayRejoin();
    Test_RelayErrors();
    Test_RelayTimeout();
    Test_OpenNetBadInput();
    Test_OpenNetHostJoin();
    Test_OpenNetRejoin();
    Test_OpenNetErrors();
    Test_SteamInfo();
    Test_SteamBadInput();
    Test_SteamHostJoin();
    Test_SteamFind();
    Test_SteamPresence();
    Test_SteamRejoin();
    Test_SteamFriends();
    Test_SteamFriendsStart();
    Test_SteamLobby();
    Test_SteamPublicGames();
    Test_SteamListPrivacy();
    Test_FollowUps();
    Test_SplitPair();
    Test_RoomControls();
    Test_RoomFlow();
    Test_JoinCodeAndResults();
    Test_SettingsFollowUps();
    Test_ShipModels();
    Test_ShipModelMenu();
    Test_ShipModelSaved();
    Test_ShipModelLobby();
    printf("PASS: 60 scenarios\n");
    return 0;
}

// ---- Real UDP ----

static const CoopMenuBackend sUdpBackend = { CoopNetSdl_Host, CoopNetSdl_Connect, CoopNetSdl_Port,
                                             Id_Test,         Level_FromGame,     Level_Enter,
                                             Session_Ended,   Sync_Message,       Sync_Waiting,
                                             NULL,            NULL,              NULL,
                                             NULL,            NULL,              NULL,
                                             CoopNetSdl_HostRelay, CoopNetSdl_ConnectRelay, CoopNetSdl_RelayReady,
                                             CoopNetSdl_RelayHostState, CoopNetSdl_RelayJoinState };

typedef bool (*Until)(void);

static void Udp_Run(Until until, const char* what) {
    uint32_t start = SDL_GetTicks();

    while (!until()) {
        int i;

        if (SDL_GetTicks() - start > 10000) {
            Fail(what);
        }
        for (i = 0; i < 3; i++) {
            sTicking = i;
            CoopMenu_Tick(&sMenus[i], SDL_GetTicks());
            sTicking = NOT_TICKING;
        }
        SDL_Delay(2);
    }
}

#define RELAY_TEST_ROOM "TEST-2345"

static bool Udp_RelayHosted(void) {
    return strstr(View(HOST)->status, "Hosting room " RELAY_TEST_ROOM " via relay ") != NULL;
}

static bool Udp_BothIn(void) {
    return View(A)->phase == COOP_MENU_JOINED && View(B)->phase == COOP_MENU_JOINED &&
           View(B)->players[1].character == UNPICKED && View(A)->players[2].character == UNPICKED;
}

static bool Udp_FalcoSeen(void) {
    return View(B)->players[1].character == FALCO;
}

static bool Udp_PingSeen(void) {
    return View(A)->players[0].hasPing && View(HOST)->players[1].hasPing && View(HOST)->players[2].hasPing;
}

static bool Udp_Gone(void) {
    return !View(HOST)->players[1].present && !View(B)->players[1].present;
}

static bool Udp_CanStart(void) {
    return View(HOST)->canStart;
}

static bool Udp_BothEntered(void) {
    return sEnters[0] == 1 && sEnters[2] == 1;
}

static bool Udp_Ended(void) {
    return View(B)->phase == COOP_MENU_IDLE;
}

static int Run_Udp(void) {
    char port[16];
    const CoopMenuView* v;
    int i;

    sScenario = "udp";
    for (i = 0; i < 3; i++) {
        CoopMenu_Init(&sMenus[i], &sUdpBackend);
    }
    EXPECT(CoopMenu_Host(HOST, "0"), "hosting on a free port did not start");
    EXPECT(HOST->port != 0, "the menu does not know the port it got");
    snprintf(port, sizeof(port), "%u", (unsigned) HOST->port);
    Expect_Has(View(HOST)->status, port, "the status does not show the port the transport chose");
    EXPECT(CoopMenu_Join(A, "127.0.0.1", port, SDL_GetTicks()), "joining did not start");
    EXPECT(CoopMenu_Join(B, "127.0.0.1", port, SDL_GetTicks()), "joining did not start");
    Udp_Run(Udp_BothIn, "two clients did not get in");
    EXPECT(CoopMenu_Pick(A, FALCO), "a free character could not be picked");
    Udp_Run(Udp_FalcoSeen, "the pick did not reach the other client");
    v = View(B);
    EXPECT(!Choice(v, FALCO)->enabled, "a taken character can be chosen");
    EXPECT(!CoopMenu_Pick(B, FALCO), "a taken character was chosen");
    Udp_Run(Udp_PingSeen, "no ping after 10 s");
    CoopMenu_Leave(A);
    Udp_Run(Udp_Gone, "a client that left is still listed");
    EXPECT(Choice(View(B), FALCO)->enabled, "the character of a player who left is still taken");
    EXPECT(!View(HOST)->canStart, "Start is lit with a client that holds nothing");
    EXPECT(CoopMenu_Pick(B, SLIPPY), "a free character could not be picked");
    Udp_Run(Udp_CanStart, "Start stayed grey with everyone holding a character");
    EXPECT(CoopMenu_Start(HOST), "Start did nothing");
    Udp_Run(Udp_BothEntered, "the host and the client did not both enter the level");
    EXPECT(memcmp(&sEntered[0], &sEntered[2], sizeof(sEntered[0])) == 0, "the two games entered different levels");
    EXPECT(sEntered[2].values[COOP_LEVEL_START_VALUES - 1] == TEST_VALUE_LAST, "the values did not cross");
    CoopMenu_Leave(HOST);
    Udp_Run(Udp_Ended, "the client did not end with the host");
    Expect_Has(View(B)->message, "closed the connection", "the client is not told why");
    printf("PASS: host, two clients, pick, ping, leave, level start over UDP\n");
    return 0;
}

static int Run_Relay(const char* server) {
    const CoopMenuView* v;
    int i;

    sScenario = "relay";
    for (i = 0; i < 3; i++) {
        CoopMenu_Init(&sMenus[i], &sUdpBackend);
    }
    EXPECT(CoopMenu_HostRelay(HOST, server, RELAY_TEST_ROOM), "hosting through the relay did not start");
    Udp_Run(Udp_RelayHosted, "the relay server did not answer the host");
    v = View(HOST);
    EXPECT(v->relay, "the host is not using a relay");
    Expect_Has(v->status, "Hosting room " RELAY_TEST_ROOM " via relay ", "the host status does not show the room");
    EXPECT(CoopMenu_JoinRelay(A, server, "test 2345", SDL_GetTicks()), "joining through the relay did not start");
    EXPECT(CoopMenu_JoinRelay(B, server, RELAY_TEST_ROOM, SDL_GetTicks()), "joining through the relay did not start");
    Udp_Run(Udp_BothIn, "two relay clients did not get in");
    v = View(A);
    EXPECT(v->relay && strcmp(v->room, RELAY_TEST_ROOM) == 0, "the client view does not show the room");
    Expect_Has(v->status, "In the session via relay ", "the client status does not say relay");
    Expect_Has(v->status, "(room " RELAY_TEST_ROOM ").", "the client status does not show the room");
    EXPECT(CoopMenu_Pick(A, FALCO), "a free character could not be picked");
    Udp_Run(Udp_FalcoSeen, "the pick did not reach the other relay client");
    v = View(B);
    EXPECT(!Choice(v, FALCO)->enabled, "a taken character can be chosen");
    EXPECT(!CoopMenu_Pick(B, FALCO), "a taken character was chosen");
    Udp_Run(Udp_PingSeen, "no ping through the relay after 10 s");
    CoopMenu_Leave(A);
    Udp_Run(Udp_Gone, "a relay client that left is still listed");
    EXPECT(Choice(View(B), FALCO)->enabled, "the character of a relay player who left is still taken");
    EXPECT(!View(HOST)->canStart, "Start is lit with a relay client that holds nothing");
    EXPECT(CoopMenu_Pick(B, SLIPPY), "a free character could not be picked");
    Udp_Run(Udp_CanStart, "Start stayed grey with everyone holding a character");
    EXPECT(CoopMenu_Start(HOST), "Start did nothing");
    Udp_Run(Udp_BothEntered, "the host and the relay client did not both enter the level");
    EXPECT(memcmp(&sEntered[0], &sEntered[2], sizeof(sEntered[0])) == 0,
           "the two games entered different levels");
    EXPECT(sEntered[2].values[COOP_LEVEL_START_VALUES - 1] == TEST_VALUE_LAST, "the values did not cross the relay");
    CoopMenu_Leave(HOST);
    Udp_Run(Udp_Ended, "the relay client did not end with the host");
    Expect_Has(View(B)->message, "The host closed room " RELAY_TEST_ROOM, "the relay client is not told why");
    Expect_Has(View(B)->message, "Host this room", "the relay client is not offered a takeover");
    printf("PASS: host, two clients, pick, ping, leave, level start through a relay server\n");
    return 0;
}

int main(int argc, char** argv) {
    int code = 2;

    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc == 2 && strcmp(argv[1], "sim") == 0) {
        code = Run_Sim();
    } else if (argc == 2 && strcmp(argv[1], "udp") == 0) {
        code = Run_Udp();
    } else if (argc == 3 && strcmp(argv[1], "relay") == 0) {
        code = Run_Relay(argv[2]);
    } else {
        printf("usage: coop_menu_test sim|udp|relay <server[:port]>\n");
    }
    free(sNet.packets);
    return code;
}
