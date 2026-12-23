// Steam relay glue for the Co-op window, see menu_steam.h.

#if defined(USE_NETWORKING) && defined(USE_STEAM_RELAY)

#include "menu_steam.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/coop/net/transport_steam.h"
#include "port/coop/session/identity_game.h"
#include "port/coop/ui/version_text.h"

// Idle ticks between tries to open the idle Steam connection again after a try failed: about two seconds at 30 frames
// a second. So a game whose Steam went away does not load and start Steam on every frame, and hears friends again
// once Steam comes back. Check Steam, Host and Join try at once.
#define IDLE_RETRY_TICKS 60

// The game's Steam app ID setting (gCoopSteamAppId): 0 automatic, the default.
static uint32_t sAppId;
// The Steam connection kept open while the window is idle and Steam is OK, so a friend's join request (a Steam
// callback) can arrive; the next Host or Join takes it over.
static CoopSteamBackend* sWatch;
// Idle ticks left before the idle connection is tried again after a failed try (see IDLE_RETRY_TICKS); 0 tries now.
static int sIdleWait;
// The backend of the Steam session that is open (host or client): Invite asks it for the game's lobby, and Presence
// sets the lobby data and the rich presence through it. It is freed with the transport when the session ends, before
// CoopMenuSteam_Forget.
static CoopSteamBackend* sSession;
// The rich presence text last given to Steam for this session, "" for none: Steam is told only when it changes.
static char sPresence[COOP_MENU_LINE_SIZE];
// The lobby's last "players" value ("2/4"), "" for none: the lobby data is set when it changes or the lobby appears.
static char sLobbyData[16];
// Public Open Net room published on Steam: the last rich presence text, lobby data set and lobby "players" value,
// "" for none.
static char sOpenNetPresence[COOP_MENU_LINE_SIZE];
static char sOpenNetData[COOP_MENU_LINE_SIZE];
static char sOpenNetPlayers[16];

void CoopMenuSteam_SetAppId(uint32_t appId) {
    sAppId = appId;
}

static int Steam_State(CoopSteamOpenResult result) {
    switch (result) {
        case COOP_STEAM_OPEN_OK:
            return COOP_MENU_STEAM_OK;
        case COOP_STEAM_OPEN_NO_LIBRARY:
            return COOP_MENU_STEAM_NO_LIBRARY;
        case COOP_STEAM_OPEN_NOT_RUNNING:
            return COOP_MENU_STEAM_NOT_RUNNING;
        default:
            return COOP_MENU_STEAM_FAILED;
    }
}

// Steam sets SteamAppId when it starts the game; a game started any other way has none.
static bool Steam_Launched(void) {
    const char* id = getenv("SteamAppId");

    return (id != NULL) && (atoi(id) != 0);
}

// A nonzero setting is the app ID to run as, on a Steam launch too. A setting of 0 is automatic: 0 means Steam's own
// app ID when Steam started this game (nothing written to steam_appid.txt), else 480 (Spacewar).
static uint32_t Steam_AppId(void) {
    if (sAppId != 0) {
        return sAppId;
    }
    return Steam_Launched() ? 0 : COOP_MENU_STEAM_APP_ID_DEFAULT;
}

// Fills out from a backend that is open: Steam is OK, out->id is this player's Steam ID and out->name its Steam name.
static void Steam_FillInfo(CoopSteamBackend* backend, CoopMenuSteamInfo* out) {
    CoopSteamId self = backend->ops->self(backend);

    memset(out, 0, sizeof(*out));
    out->state = COOP_MENU_STEAM_OK;
    snprintf(out->id, sizeof(out->id), "%llu", (unsigned long long) self);
    CoopSteamFlat_Name(backend, self, out->name, sizeof(out->name));
}

// Opens the real Steam backend and reads this player's Steam ID into out. NULL on failure, with out->state and (for
// COOP_MENU_STEAM_FAILED) out->why saying why Steam cannot be used. The library is looked for next to the program
// first, then on the system's search path.
static CoopSteamBackend* Steam_Open(CoopMenuSteamInfo* out) {
    char error[1024] = { 0 };
    CoopSteamOpenResult result = COOP_STEAM_OPEN_FAILED;
    CoopSteamBackend* backend;

    memset(out, 0, sizeof(*out));
    backend = CoopSteamFlat_Open(NULL, Steam_AppId(), error, sizeof(error), &result);
    out->state = Steam_State(result);
    if (backend == NULL) {
        if ((out->state == COOP_MENU_STEAM_FAILED) && (error[0] != '\0')) {
            snprintf(out->why, sizeof(out->why), "%s", error);
        }
        return NULL;
    }
    Steam_FillInfo(backend, out);
    return backend;
}

// The backend that stays open while no session runs, so Steam callbacks arrive. Opens it when needed; out, when not
// NULL, is filled in then.
static CoopSteamBackend* Steam_Keep(CoopMenuSteamInfo* out) {
    CoopMenuSteamInfo ignored;

    if (sWatch != NULL) {
        return sWatch;
    }
    sWatch = Steam_Open(out != NULL ? out : &ignored);
    return sWatch;
}

void CoopMenuSteam_Info(CoopMenuSteamInfo* out) {
    sIdleWait = 0;
    if (sWatch != NULL) {
        sWatch->ops->destroy(sWatch);
        sWatch = NULL;
    }
    Steam_Keep(out);
}

CoopTransport* CoopMenuSteam_Host(CoopMenuSteamInfo* out, bool friendsOnly, const CoopNetConfig* config) {
    CoopSteamBackend* backend;
    CoopTransport* t;
    char error[192] = { 0 };

    sIdleWait = 0;
    if (sWatch != NULL) {
        backend = sWatch;
        sWatch = NULL;
        Steam_FillInfo(backend, out);
    } else {
        backend = Steam_Open(out);
        if (backend == NULL) {
            return NULL;
        }
    }
    sSession = NULL;
    // The transport takes over the backend and destroys it on failure.
    t = CoopNetSteam_Host(backend, config);
    if (t == NULL) {
        out->state = COOP_MENU_STEAM_FAILED;
        snprintf(out->why, sizeof(out->why), "the Steam transport could not start");
        return NULL;
    }
    sSession = backend;
    // A lobby with its Steam name, so friends see "Join game" in their Steam friends list and Invite friends can
    // open the Steam invite window for it. Public (the default) lets another player join by typing the host's Steam
    // name and shows the game in the Public games list; friendsOnly is in no list. A library without lobby support
    // still hosts: the Steam ID can be typed as before.
    CoopSteamFlat_LobbyCreate(backend, friendsOnly, error, sizeof(error));
    return t;
}

CoopTransport* CoopMenuSteam_Connect(const char* hostId, CoopMenuSteamInfo* out, const CoopNetConfig* config) {
    CoopSteamBackend* backend;
    CoopSteamId host;
    CoopSteamId self;
    char* end = NULL;
    CoopTransport* t;

    sIdleWait = 0;
    if (sWatch != NULL) {
        backend = sWatch;
        sWatch = NULL;
        Steam_FillInfo(backend, out);
    } else {
        backend = Steam_Open(out);
        if (backend == NULL) {
            return NULL;
        }
    }
    self = backend->ops->self(backend);
    host = (CoopSteamId) strtoull(hostId != NULL ? hostId : "", &end, 10);
    if ((host == 0) || (end == NULL) || (*end != '\0')) {
        backend->ops->destroy(backend);
        memset(out, 0, sizeof(*out));
        out->state = COOP_MENU_STEAM_FAILED;
        snprintf(out->why, sizeof(out->why), "the host's Steam ID is not valid");
        return NULL;
    }
    if (host == self) {
        // Steam works and out->id holds this player's ID: the menu's own-ID line reads it from there.
        backend->ops->destroy(backend);
        return NULL;
    }
    CoopSteamFlat_Name(backend, host, out->hostName, sizeof(out->hostName));
    // The transport takes over the backend and destroys it on failure.
    t = CoopNetSteam_Connect(backend, host, config);
    if (t == NULL) {
        out->state = COOP_MENU_STEAM_FAILED;
        snprintf(out->why, sizeof(out->why), "the Steam transport could not start");
        return NULL;
    }
    sSession = backend;
    return t;
}

bool CoopMenuSteam_Invite(char* why, size_t whySize) {
    char error[192] = { 0 };
    CoopSteamBackend* backend = (sSession != NULL) ? sSession : NULL;

    if ((backend == NULL) && (sWatch != NULL) && (CoopSteamFlat_LobbyId(sWatch) != 0)) {
        backend = sWatch; // hosting a public Open Net room with a public Steam lobby
    }
    if (backend == NULL) {
        snprintf(why, whySize, "%s", "Steam is not hosting a game");
        return false;
    }
    if (!CoopSteamFlat_LobbyInvite(backend, error, sizeof(error))) {
        snprintf(why, whySize, "%s", error);
        return false;
    }
    return true;
}

// Pumps the idle Steam connection for a lobby join: lobby is 0 for a friend's request (Steam's callback), or the
// lobby ID of Steam's +connect_lobby argument, which is joined first. 0 nothing yet (or Steam is not there now), 1
// hostId holds the host's Steam ID, 2 it failed and why says why.
static int Steam_PumpLobby(CoopSteamId lobby, char* hostId, size_t hostIdSize, char* why, size_t whySize) {
    CoopSteamId host = 0;
    char error[192] = { 0 };
    CoopSteamLobbyEvent ev;

    if (sIdleWait > 0) {
        sIdleWait--;
        return 0;
    }
    if (Steam_Keep(NULL) == NULL) {
        sIdleWait = IDLE_RETRY_TICKS;
        return 0;
    }
    if ((lobby != 0) && !CoopSteamFlat_LobbyJoin(sWatch, lobby, error, sizeof(error))) {
        snprintf(why, whySize, "%s", error);
        return 2;
    }
    ev = CoopSteamFlat_LobbyPump(sWatch, &host, error, sizeof(error));
    if ((ev == COOP_STEAM_LOBBY_JOIN) && (host != 0)) {
        snprintf(hostId, hostIdSize, "%llu", (unsigned long long) host);
        return 1;
    }
    if (ev == COOP_STEAM_LOBBY_ERROR) {
        snprintf(why, whySize, "%s", error);
        return 2;
    }
    return 0;
}

int CoopMenuSteam_JoinRequest(char* hostId, size_t hostIdSize, char* why, size_t whySize) {
    return Steam_PumpLobby(0, hostId, hostIdSize, why, whySize);
}

// A Steam lobby ID: a decimal number that fits 64 bits, no leading zero, no spaces; 0 if text is not one.
static CoopSteamId Steam_LobbyId(const char* text) {
    char* end = NULL;
    CoopSteamId lobby;

    if ((text == NULL) || !isdigit((unsigned char) text[0]) || (text[0] == '0')) {
        return 0;
    }
    errno = 0;
    lobby = (CoopSteamId) strtoull(text, &end, 10);
    return ((errno == 0) && (*end == '\0')) ? lobby : 0;
}

int CoopMenuSteam_JoinLobby(const char* lobbyId, char* hostId, size_t hostIdSize, char* why, size_t whySize) {
    CoopSteamId lobby = Steam_LobbyId(lobbyId);

    if (lobby == 0) {
        snprintf(why, whySize, "%s", "the lobby ID is not valid");
        return 2;
    }
    return Steam_PumpLobby(lobby, hostId, hostIdSize, why, whySize);
}

// CoopMenuBackend.steamFindHost: finds a public Steam lobby that hosts under a Steam name. Uses the idle Steam
// connection (opens it when needed); a Steam that cannot open is reported in the player's words.
int CoopMenuSteam_FindHost(const char* name, char* hostId, size_t hostIdSize, char* hostName, size_t hostNameSize,
                           char* why, size_t whySize) {
    CoopMenuSteamInfo info;
    char error[COOP_MENU_LINE_SIZE] = "";
    CoopSteamId host = 0;
    int result;

    if ((hostId != NULL) && (hostIdSize > 0)) {
        hostId[0] = '\0';
    }
    if ((hostName != NULL) && (hostNameSize > 0)) {
        hostName[0] = '\0';
    }
    if (whySize > 0) {
        why[0] = '\0';
    }
    if (Steam_Keep(&info) == NULL) {
        CoopMenu_SteamInfoText(&info, why, whySize);
        return 2;
    }
    result = CoopSteamFlat_FindByName(sWatch, name, &host, hostName, hostNameSize, error, sizeof(error));
    if (result == 1) {
        if ((hostId != NULL) && (hostIdSize > 0)) {
            snprintf(hostId, hostIdSize, "%llu", (unsigned long long) host);
        }
        return 1;
    }
    if (result == 2) {
        snprintf(why, whySize, "%s", (error[0] != '\0') ? error : "Could not find that Steam name.");
        return 2;
    }
    return 0;
}

// One public game in the menu's list from the backend's entry.
static void Steam_CopyLobby(CoopMenuPublicGame* g, const CoopSteamLobbyInfo* l) {
    memset(g, 0, sizeof(*g));
    g->openNet = l->openNet;
    snprintf(g->hostId, sizeof(g->hostId), "%llu", (unsigned long long) l->owner);
    snprintf(g->hostName, sizeof(g->hostName), "%s", l->hostName);
    g->nameMismatch = l->nameMismatch;
    g->players = l->players;
    g->maxPlayers = l->maxPlayers;
    snprintf(g->version, sizeof(g->version), "%s", l->version);
    snprintf(g->openNetServer, sizeof(g->openNetServer), "%s", l->openNetServer);
    g->openNetPort = l->openNetPort;
    snprintf(g->openNetRoom, sizeof(g->openNetRoom), "%s", l->openNetRoom);
}

// CoopMenuBackend.steamLobbies: the public games for the Steam tab's Public games list. Uses the idle Steam connection
// (opens it when needed); a Steam that cannot open is reported in the player's words.
int CoopMenuSteam_Lobbies(CoopMenuPublicGame* out, int max, int* count, char* why, size_t whySize) {
    CoopMenuSteamInfo info;
    CoopSteamLobbyInfo lobbies[COOP_MENU_PUBLIC_GAMES_MAX];
    char error[COOP_MENU_LINE_SIZE] = "";
    int result;
    int found = 0;
    int i;

    if (count != NULL) {
        *count = 0;
    }
    if ((why != NULL) && (whySize > 0)) {
        why[0] = '\0';
    }
    if ((out == NULL) || (max <= 0)) {
        return 2;
    }
    if (max > COOP_MENU_PUBLIC_GAMES_MAX) {
        max = COOP_MENU_PUBLIC_GAMES_MAX;
    }
    if (Steam_Keep(&info) == NULL) {
        CoopMenu_SteamInfoText(&info, why, whySize);
        return 2;
    }
    result = CoopSteamFlat_ListLobbies(sWatch, lobbies, max, &found, error, sizeof(error));
    if (result != 1) {
        if ((result == 2) && (why != NULL) && (whySize > 0)) {
            snprintf(why, whySize, "%s", (error[0] != '\0') ? error : "Could not list public games.");
        }
        return result;
    }
    if (found < 0) {
        found = 0;
    }
    if (found > max) {
        found = max;
    }
    for (i = 0; i < found; i++) {
        Steam_CopyLobby(&out[i], &lobbies[i]);
    }
    if (count != NULL) {
        *count = found;
    }
    return 1;
}

// CoopMenuBackend.steamLobbiesWatch: live updates of the list the last CoopMenuSteam_Lobbies call handed out.
int CoopMenuSteam_LobbiesWatch(CoopMenuPublicGame* out, int max, int* count, char* why, size_t whySize) {
    CoopSteamLobbyInfo lobbies[COOP_MENU_PUBLIC_GAMES_MAX];
    char error[COOP_MENU_LINE_SIZE] = "";
    int result;
    int found = 0;
    int i;

    if (count != NULL) {
        *count = 0;
    }
    if ((why != NULL) && (whySize > 0)) {
        why[0] = '\0';
    }
    if (out == NULL) {
        return 2;
    }
    if (max > COOP_MENU_PUBLIC_GAMES_MAX) {
        max = COOP_MENU_PUBLIC_GAMES_MAX;
    }
    if ((max <= 0) || (sWatch == NULL)) {
        return 0;
    }
    result = CoopSteamFlat_ListWatch(sWatch, lobbies, max, &found, error, sizeof(error));
    if (result != 1) {
        if ((result == 2) && (why != NULL) && (whySize > 0)) {
            snprintf(why, whySize, "%s", (error[0] != '\0') ? error : "Could not list public games.");
        }
        return result;
    }
    if (found < 0) {
        found = 0;
    }
    if (found > max) {
        found = max;
    }
    for (i = 0; i < found; i++) {
        Steam_CopyLobby(&out[i], &lobbies[i]);
    }
    if (count != NULL) {
        *count = found;
    }
    return 1;
}

// The game version for Steam's rich presence and lobby data: the menu bar's short label ("v0.2.0-a2" for a clean
// release, "68418ad9-dirty" for a dirty test build; the 8-character build id for a clean test build).
static void Steam_Version(char* out, size_t size) {
    if (!CoopUi_VersionLabelText(CoopIdentity_BuildId(), CoopIdentity_ReleaseTag(), true, out, size)) {
        CoopUi_VersionLabelText(CoopIdentity_BuildId(), CoopIdentity_ReleaseTag(), false, out, size);
        if (strncmp(out, "Co-op ", 6) == 0) {
            memmove(out, out + 6, strlen(out + 6) + 1);
        }
    }
}

void CoopMenuSteam_Presence(bool hosting, int players) {
    char status[COOP_MENU_LINE_SIZE];
    char version[32];
    char count[16];
    bool playersOk;
    bool versionOk;

    if (players <= 0) {
        if (sPresence[0] != '\0') {
            if (sSession != NULL) {
                CoopSteamFlat_ClearPresence(sSession);
            }
            sPresence[0] = '\0';
        }
        sLobbyData[0] = '\0';
        return;
    }
    if (players > COOP_SESSION_PLAYERS) {
        players = COOP_SESSION_PLAYERS;
    }
    if (sSession == NULL) {
        return;
    }
    Steam_Version(version, sizeof(version));
    snprintf(status, sizeof(status), "%s on Steam, %d of %d players - %s",
             hosting ? "Hosting" : "In a Co-op game", players, COOP_SESSION_PLAYERS, version);
    if ((strcmp(status, sPresence) != 0) && CoopSteamFlat_SetPresence(sSession, "status", status)) {
        snprintf(sPresence, sizeof(sPresence), "%s", status);
    }
    if (!hosting) {
        sLobbyData[0] = '\0';
        return;
    }
    if (CoopSteamFlat_LobbyId(sSession) != 0) {
        snprintf(count, sizeof(count), "%d/%d", players, COOP_SESSION_PLAYERS);
        if (strcmp(count, sLobbyData) != 0) {
            playersOk = CoopSteamFlat_LobbySetData(sSession, "players", count);
            versionOk = CoopSteamFlat_LobbySetData(sSession, "version", version);
            if (playersOk && versionOk) {
                snprintf(sLobbyData, sizeof(sLobbyData), "%s", count);
            }
        }
    }
}

int CoopMenuSteam_Friends(CoopMenuSteamFriend* out, int max) {
    CoopSteamBackend* backend = (sWatch != NULL) ? sWatch : sSession;
    int count;
    int i;
    int n = 0;

    if ((out == NULL) || (max <= 0) || (backend == NULL)) {
        return 0;
    }
    count = CoopSteamFlat_FriendCount(backend);
    for (i = 0; (i < count) && (n < max); i++) {
        CoopSteamFriendInfo info;
        CoopMenuSteamFriend* f;

        if (!CoopSteamFlat_Friend(backend, i, &info)) {
            continue;
        }
        f = &out[n];
        memset(f, 0, sizeof(*f));
        snprintf(f->id, sizeof(f->id), "%llu", (unsigned long long) info.id);
        snprintf(f->name, sizeof(f->name), "%s", info.name);
        f->online = info.online;
        f->hosting = info.hosting;
        f->hostingOpenNet = info.hostingOpenNet;
        snprintf(f->openNetServer, sizeof(f->openNetServer), "%s", info.openNetServer);
        f->openNetPort = info.openNetPort;
        snprintf(f->openNetRoom, sizeof(f->openNetRoom), "%s", info.openNetRoom);
        snprintf(f->lobbyId, sizeof(f->lobbyId), "%s", info.lobbyId);
        n++;
    }
    return n;
}

bool CoopMenuSteam_InviteFriend(uint64_t friendId, char* why, size_t whySize) {
    CoopSteamBackend* backend = (sSession != NULL) ? sSession : sWatch;

    if (backend == NULL) {
        snprintf(why, whySize, "%s", "Steam is not ready");
        return false;
    }
    return CoopSteamFlat_InviteFriend(backend, friendId, why, whySize);
}

bool CoopMenuSteam_Handoff(char* server, size_t serverSize, uint16_t* port, char* room, size_t roomSize) {
    if (sWatch != NULL && CoopSteamFlat_Handoff(sWatch, server, serverSize, port, room, roomSize)) {
        return true;
    }
    if (sSession != NULL && CoopSteamFlat_Handoff(sSession, server, serverSize, port, room, roomSize)) {
        return true;
    }
    return false;
}

void CoopMenuSteam_OpenNetPresence(const char* server, uint16_t port, const char* room, int players) {
    char serverKey[COOP_OPENNET_SERVER_MAX + 32];
    char portKey[16];
    char status[COOP_MENU_LINE_SIZE];
    char lobbyKey[24];
    char count[16];
    char error[128] = { 0 };

    if ((server == NULL) || (server[0] == '\0') || (room == NULL) || (room[0] == '\0')) {
        if ((sOpenNetPresence[0] != '\0') || (sOpenNetData[0] != '\0')) {
            // A Steam session owns the shared Steam rich presence: keep the old room cached, and clear it on the
            // first tick after CoopMenuSteam_Forget() drops sSession.
            if (sSession != NULL) {
                return;
            }
            if (sWatch != NULL) {
                CoopSteamFlat_ClearPresence(sWatch);
                CoopSteamFlat_LobbyClose(sWatch);
            }
            sOpenNetPresence[0] = '\0';
            sOpenNetData[0] = '\0';
            sOpenNetPlayers[0] = '\0';
        }
        return;
    }
    if (Steam_Keep(NULL) == NULL) {
        return;
    }
    if (players <= 0) {
        players = 1;
    }
    if (players > COOP_SESSION_PLAYERS) {
        players = COOP_SESSION_PLAYERS;
    }
    snprintf(serverKey, sizeof(serverKey), "%s:%u", server, (unsigned) port);
    snprintf(portKey, sizeof(portKey), "%u", (unsigned) port);
    snprintf(status, sizeof(status), "Hosting public Open Net room %s on %s", room, serverKey);
    // Rich presence is what the friends list shows; set it only when the room or server changes.
    if (strcmp(status, sOpenNetPresence) != 0) {
        CoopSteamFlat_SetPresence(sWatch, "opennet_server", server);
        CoopSteamFlat_SetPresence(sWatch, "opennet_port", portKey);
        CoopSteamFlat_SetPresence(sWatch, "opennet_room", room);
        CoopSteamFlat_SetPresence(sWatch, "status", status);
        snprintf(sOpenNetPresence, sizeof(sOpenNetPresence), "%s", status);
    }
    // A public Steam lobby carries the same details, so a Steam invite or Join game hands the friend to Open Net, and
    // the Steam tab's Public games list shows the room with its host name, player count and version.
    if (CoopSteamFlat_LobbyCreate(sWatch, false, error, sizeof(error)) &&
        CoopSteamFlat_LobbyReady(sWatch, error, sizeof(error))) {
        char lobbyKeyText[24];
        char ownName[COOP_MENU_STEAM_NAME_SIZE] = "";
        char version[32] = "";

        snprintf(lobbyKeyText, sizeof(lobbyKeyText), "%llu", (unsigned long long) CoopSteamFlat_LobbyId(sWatch));
        snprintf(lobbyKey, sizeof(lobbyKey), "%s", lobbyKeyText);
        snprintf(count, sizeof(count), "%d/%d", players, COOP_SESSION_PLAYERS);
        if (strcmp(sOpenNetData, status) != 0) {
            // Not a Steam session host: mark the lobby as an Open Net room, so a join by Steam name does not pick it
            // (friends reach the room through the Steam invite or Join game handoff). Every key is set until all of
            // them took: a key Steam refused is tried again on the next tick.
            bool ok = CoopSteamFlat_LobbySetData(sWatch, "starship", "opennet");

            if (CoopSteamFlat_Name(sWatch, sWatch->ops->self(sWatch), ownName, sizeof(ownName))) {
                ok = CoopSteamFlat_LobbySetData(sWatch, "hostname", ownName) && ok;
            } else {
                ok = false;
            }
            Steam_Version(version, sizeof(version));
            ok = CoopSteamFlat_LobbySetData(sWatch, "version", version) && ok;
            ok = CoopSteamFlat_LobbySetData(sWatch, "opennet_server", server) && ok;
            ok = CoopSteamFlat_LobbySetData(sWatch, "opennet_port", portKey) && ok;
            ok = CoopSteamFlat_LobbySetData(sWatch, "opennet_room", room) && ok;
            CoopSteamFlat_SetPresence(sWatch, "lobby", lobbyKey);
            if (ok) {
                snprintf(sOpenNetData, sizeof(sOpenNetData), "%s", status);
                sOpenNetPlayers[0] = '\0'; // the new lobby has no players value yet
            }
        }
        if (strcmp(count, sOpenNetPlayers) != 0) {
            if (CoopSteamFlat_LobbySetData(sWatch, "players", count)) {
                snprintf(sOpenNetPlayers, sizeof(sOpenNetPlayers), "%s", count);
            }
        }
    }
}

void CoopMenuSteam_Forget(void) {
    sSession = NULL;
    sPresence[0] = '\0';
    sLobbyData[0] = '\0';
}

#endif
