// The co-op menu without ImGui, see menu.h.

#ifdef USE_NETWORKING

#include "menu.h"

#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const uint8_t sChoices[COOP_MENU_CHOICES] = { COOP_CHARACTER_FALCO, COOP_CHARACTER_SLIPPY,
                                                     COOP_CHARACTER_PEPPY };

#define MENU_AFK_MS 30000u          // follow-up item 9: a player not ready for this long may be AFK
#define MENU_WAIT_AFK_SECONDS 15u   // and one waited for in a level for this long

static void Menu_Say(CoopMenu* m, const char* format, ...) {
    va_list args;

    va_start(args, format);
    vsnprintf(m->message, sizeof(m->message), format, args);
    va_end(args);
}

static void Menu_ClearRelay(CoopMenu* m) {
    m->relay = false;
    m->relayTransport = NULL;
    m->relayServer[0] = '\0';
    m->relayPort = 0;
    m->room[0] = '\0';
}

static void Menu_ClearOpenNet(CoopMenu* m) {
    m->openNet = false;
    m->openNetPublic = false;
    m->openNetTransport = NULL;
    m->openNetServer[0] = '\0';
    m->openNetPort = 0;
    m->openNetRoom[0] = '\0';
}

// The Open Net controls need all four backend calls; without them the menu says this build has no Open Net support.
static bool Menu_HasOpenNet(const CoopMenu* m) {
    return (m->backend->hostOpenNet != NULL) && (m->backend->connectOpenNet != NULL) &&
           (m->backend->openNetState != NULL) && (m->backend->openNetRoom != NULL);
}

// True when the Open Net controls include public rooms and the room browser.
static bool Menu_HasOpenNetPublic(const CoopMenu* m) {
    return (m->backend->hostOpenNetPublic != NULL) && (m->backend->connectOpenNetRoom != NULL) &&
           (m->backend->searchOpenNet != NULL);
}

// An Open Net room as text: invite code as XXXX-XXXX, or the decimal room ID of a public room.
static void OpenNet_RoomText(const CoopMenu* m, char* out, size_t size) {
    if (out == NULL || size == 0) {
        return;
    }
    if (m->openNetPublic) {
        snprintf(out, size, "%s", m->openNetRoom);
    } else {
        CoopOpenNet_FormatCode(m->openNetRoom, out);
    }
}

// The session is over: no Steam session, but the last thing Steam said stays, for the Steam line.
static void Menu_ClearSteam(CoopMenu* m) {
    m->steam = false;
    m->steamHostId[0] = '\0';
    m->steamHostName[0] = '\0';
}

// The Steam controls need all three backend calls; without them the menu says this build has no Steam support.
static bool Menu_HasSteam(const CoopMenu* m) {
    return (m->backend->steamInfo != NULL) && (m->backend->steamHost != NULL) && (m->backend->steamConnect != NULL);
}

// Friends invites and a friend's join request need both Steam friends calls.
static bool Menu_HasSteamFriends(const CoopMenu* m) {
    return (m->backend->steamInvite != NULL) && (m->backend->steamJoinRequest != NULL);
}

// What the player reads about Steam: this player's own name, or why Steam cannot be used. "" before the first check.
static void Steam_Text(const CoopMenuSteamInfo* info, char* out, size_t size) {
    switch (info->state) {
        case COOP_MENU_STEAM_OK:
            if (info->name[0] != '\0') {
                snprintf(out, size, "Your Steam name: %s", info->name);
            } else {
                snprintf(out, size, "Your Steam ID: %s", info->id);
            }
            break;
        case COOP_MENU_STEAM_NO_LIBRARY:
            snprintf(out, size,
                     "No Steam library found. Put steam_api64.dll (Windows) or libsteam_api.so (Linux) in the game's "
                     "folder, then try again.");
            break;
        case COOP_MENU_STEAM_NOT_RUNNING:
            snprintf(out, size, "Steam is not running or not logged in. Start Steam and log in, then try again.");
            break;
        case COOP_MENU_STEAM_FAILED:
            if (info->why[0] != '\0') {
                snprintf(out, size, "Steam could not start: %s", info->why);
            } else {
                snprintf(out, size, "Steam could not start.");
            }
            break;
        default:
            out[0] = '\0';
            break;
    }
}

// A Steam ID: 17 digits, no leading zero, with spaces around them ignored. False for anything else.
static bool SteamId_Read(const char* text, char out[COOP_MENU_STEAM_ID_SIZE]) {
    size_t length;
    size_t i;

    if (text == NULL) {
        return false;
    }
    while (*text == ' ' || *text == '\t') {
        text++;
    }
    length = strlen(text);
    while ((length > 0) && ((text[length - 1] == ' ') || (text[length - 1] == '\t'))) {
        length--;
    }
    if ((length != COOP_MENU_STEAM_ID_DIGITS) || (text[0] == '0')) {
        return false;
    }
    for (i = 0; i < length; i++) {
        if (!isdigit((unsigned char) text[i])) {
            return false;
        }
    }
    memcpy(out, text, length);
    out[length] = '\0';
    return true;
}

// A Steam lobby ID: a decimal number that fits 64 bits, no leading zero, no spaces. False for anything else.
static bool SteamLobby_Read(const char* text) {
    char* end = NULL;

    if ((text == NULL) || !isdigit((unsigned char) text[0]) || (text[0] == '0')) {
        return false;
    }
    errno = 0;
    (void) strtoull(text, &end, 10);
    return (errno == 0) && (*end == '\0');
}

// strtol takes signs and spaces, a port field should not. A number too large for long comes back as LONG_MAX.
static bool Port_Read(const char* text, long lowest, uint16_t* out) {
    char* end;
    long value;

    if (text == NULL || !isdigit((unsigned char) text[0])) {
        return false;
    }
    value = strtol(text, &end, 10);
    if (*end != '\0' || value < lowest || value > 65535) {
        return false;
    }
    *out = (uint16_t) value;
    return true;
}

// How many players are in the open session, 0 with none.
static int Menu_Players(const CoopMenu* m) {
    const CoopRoster* roster = (m->session != NULL) ? CoopSession_Roster(m->session) : NULL;
    int i;
    int players = 0;

    if (roster == NULL) {
        return 0;
    }
    for (i = 0; i < COOP_SESSION_PLAYERS; i++) {
        players += roster->character[i] != COOP_CHARACTER_NO_PLAYER;
    }
    return players;
}

// Hands every player's name to the game (#258), "" for each without a session.
static void Menu_Names(const CoopMenu* m) {
    const CoopSessionNames* names = (m->session != NULL) ? CoopSession_Names(m->session) : NULL;
    int i;

    if (m->backend->names == NULL) {
        return;
    }
    for (i = 0; i < COOP_SESSION_PLAYERS; i++) {
        m->backend->names(i, (names != NULL) ? names->name[i] : "");
    }
}

// The rest stays at the transport's defaults.
static const CoopNetConfig kNetConfig = { COOP_MENU_TIMEOUT_MS, 0, 0 };

// Host transport settings: the room's player limit becomes the transport's peer limit (players - 1).
static CoopNetConfig Menu_HostConfig(const CoopMenu* m) {
    CoopNetConfig cfg = kNetConfig;
    uint8_t players = ((m->maxPlayers >= COOP_SESSION_MIN_PLAYERS) && (m->maxPlayers <= COOP_SESSION_PLAYERS))
                          ? m->maxPlayers
                          : (uint8_t) COOP_SESSION_PLAYERS;

    cfg.maxPeers = (uint8_t) (players - 1);
    return cfg;
}

static void Menu_EndSession(CoopMenu* m, bool leaving) {
    if (m->backend->handover != NULL) {
        m->backend->handover(m->session, leaving);
    }
    CoopSession_Close(m->session);
    m->session = NULL;
    m->phase = COOP_MENU_IDLE;
    m->pendingPick = 0;
    m->pendingPick2 = 0;
    m->character2 = 0;
    m->levelStarted = false;
    Menu_Names(m);
    m->recovering = false;
    m->rejoining = false;
    m->roomClosed = false;
    Menu_ClearRelay(m);
    Menu_ClearOpenNet(m);
    Menu_ClearSteam(m);
    m->backend->sessionEnded();
}

// Decision 0016 part A is on for this game.
static bool Menu_Resumes(const CoopMenu* m) {
    return (m->backend->resumeOn != NULL) && m->backend->resumeOn();
}

// The local seat names, pictures and ship colors of this menu, applied to a new or reopened session.
static void Menu_ApplySeatSettings(CoopMenu* m, CoopSession* s) {
    CoopSession_SetSeatName(s, 0, m->name);
    CoopSession_SetSeatName(s, 1, m->name2);
    if (m->hasAvatar) {
        CoopSession_SetSeatAvatar(s, 0, m->avatar);
    }
    if (m->hasAvatar2) {
        CoopSession_SetSeatAvatar(s, 1, m->avatar2);
    }
    CoopSession_SetSeatShip(s, 0, m->shipScheme);
    CoopSession_SetSeatShip(s, 1, m->shipScheme2);
}

// The connection to the host went in a level, without the host saying that the session is over: go back to it on a new
// connection, as the player this game was (the session survives). True if that is under way; the session's events
// say how it ends. Once per loss: a session that came back and is lost again before its level start ends.
static bool Menu_Rejoin(CoopMenu* m, CoopSessionEnd end) {
    CoopIdentity identity;
    CoopMenuSteamInfo steamInfo;
    CoopTransport* t;
    uint64_t id;
    bool pair;

    // A try that reached nobody is made again while the host still keeps the slot (decision 0016 part A).
    bool again = m->rejoining && Menu_Resumes(m) && (end == COOP_SESSION_END_TIMEOUT) &&
                 ((uint32_t) (m->nowMs - m->lostAt) < COOP_SESSION_RESUME_MS);

    pair = (m->session != NULL) && (CoopSession_SelfCount(m->session) == 2);
    if (((m->session != NULL) && CoopSession_IsSpectator(m->session)) || (m->phase != COOP_MENU_JOINED && !again) ||
        !m->levelStarted || (m->rejoining && !again) || m->character == 0 ||
        (pair && (m->character2 == 0)) || (end != COOP_SESSION_END_TIMEOUT && end != COOP_SESSION_END_CLOSED)) {
        return false;
    }
    id = CoopSession_Id(m->session);
    if (id == 0) {
        return false;
    }
    if (m->relay) {
        if (m->backend->connectRelay == NULL) {
            return false;
        }
        t = m->backend->connectRelay(m->relayServer, m->relayPort, m->room, &kNetConfig);
    } else if (m->openNet) {
        if (m->openNetPublic) {
            if (m->backend->connectOpenNetRoom == NULL) {
                return false;
            }
            t = m->backend->connectOpenNetRoom(m->openNetServer, m->openNetPort, m->name, m->openNetRoom, &kNetConfig);
        } else {
            if (m->backend->connectOpenNet == NULL) {
                return false;
            }
            t = m->backend->connectOpenNet(m->openNetServer, m->openNetPort, m->name, m->openNetRoom, &kNetConfig);
        }
    } else if (m->steam) {
        if (m->backend->steamConnect == NULL) {
            return false;
        }
        memset(&steamInfo, 0, sizeof(steamInfo));
        t = m->backend->steamConnect(m->steamHostId, &steamInfo, &kNetConfig);
        m->steamInfo = steamInfo;
        snprintf(m->steamHostName, sizeof(m->steamHostName), "%s", steamInfo.hostName);
    } else {
        t = m->backend->connect(m->address, m->port, &kNetConfig);
    }
    if (t == NULL) {
        return false;
    }
    // The old connection is gone, so there is nobody to hand anything over to.
    CoopSession_Close(m->session);
    m->backend->identity(&identity);
    m->session = pair ? CoopSession_RejoinPair(t, &identity, m->nowMs, id, m->character, m->character2)
                      : CoopSession_Rejoin(t, &identity, m->nowMs, id, m->character);
    if (m->session != NULL) {
        Menu_ApplySeatSettings(m, m->session);
    }
    if (m->session == NULL) {
        m->phase = COOP_MENU_IDLE;
        m->levelStarted = false;
        Menu_ClearRelay(m);
        Menu_ClearOpenNet(m);
        Menu_ClearSteam(m);
        m->backend->sessionEnded();
        return true;
    }
    m->relayTransport = m->relay ? t : NULL;
    m->openNetTransport = m->openNet ? t : NULL;
    m->phase = COOP_MENU_CONNECTING;
    if (!m->rejoining) {
        m->lostAt = m->nowMs;
        m->lostEnd = end;
    }
    m->rejoining = true;
    m->recovering = true;
    m->eyes = true;
    // A game that resumes keeps its lockstep standing, waiting for the host's input, so that it can go on where it was if
    // the host takes it back; the RECOVER event stops it if the level has to start again.
    if ((m->backend->recover != NULL) && !Menu_Resumes(m)) {
        m->backend->recover();
    }
    Menu_Say(m, "The connection to the host was lost. Trying to come back to the session.");
    return true;
}

// The session is open: its name, picture, session id and resume setting, as the backend gives them.
static void Menu_SessionReady(CoopMenu* m) {
    Menu_ApplySeatSettings(m, m->session);
    CoopSession_SetReadyCheck(m->session, m->readyCheck);
    if (m->backend->sessionId != NULL) {
        CoopSession_SetId(m->session, m->backend->sessionId());
    }
    CoopSession_SetResume(m->session, Menu_Resumes(m));
}

// Opens this game's host session on t (which the session owns from here) on port, and puts the menu in hosting. False
// if the session cannot start; t is closed then and nothing else changes.
static bool Menu_OpenHost(CoopMenu* m, CoopTransport* t, uint16_t port) {
    CoopIdentity identity;

    m->backend->identity(&identity);
    m->session = CoopSession_Host(t, &identity);
    if (m->session == NULL) {
        Menu_Say(m, "Could not start the session.");
        return false;
    }
    CoopSession_SetJoinCode(m->session, m->joinCode);
    Menu_SessionReady(m);
    m->roomClosed = false;
    CoopSession_SetLateJoin(m->session, m->lateJoin);
    CoopSession_SetMaxPlayers(m->session, m->maxPlayers);
    m->address[0] = '\0';
    Menu_ClearRelay(m);
    Menu_ClearOpenNet(m);
    Menu_ClearSteam(m);
    m->steamLobby[0] = '\0'; // the player opened another session: a pending +connect_lobby lobby is dropped
    m->port = port;
    m->phase = COOP_MENU_HOSTING;
    m->self = 0;
    return true;
}

// Opens this game's client session on t (which the session owns from here), and puts the menu in connecting. False if
// the session cannot start; t is closed then and nothing else changes.
static bool Menu_OpenClient(CoopMenu* m, CoopTransport* t, uint32_t nowMs) {
    CoopIdentity identity;

    m->backend->identity(&identity);
    m->session = m->spectatorJoin ? CoopSession_JoinSpectator(t, &identity, nowMs)
                 : m->splitJoin    ? CoopSession_JoinPair(t, &identity, nowMs)
                                   : CoopSession_Join(t, &identity, nowMs);
    if (m->session == NULL) {
        Menu_Say(m, "Could not start the session.");
        return false;
    }
    CoopSession_SetJoinCode(m->session, m->joinCode);
    Menu_ApplySeatSettings(m, m->session);
    m->address[0] = '\0';
    Menu_ClearRelay(m);
    Menu_ClearOpenNet(m);
    Menu_ClearSteam(m);
    m->steamLobby[0] = '\0'; // the player opened another session: a pending +connect_lobby lobby is dropped
    m->phase = COOP_MENU_CONNECTING;
    return true;
}

void CoopMenu_Init(CoopMenu* m, const CoopMenuBackend* backend) {
    memset(m, 0, sizeof(*m));
    m->backend = backend;
    m->maxPlayers = COOP_SESSION_PLAYERS;
    m->lateJoin = true; // a hosted session accepts late join unless the host turns it off
    m->randomState = 0x9E3779B9u;
}

void CoopMenu_SetSplitJoin(CoopMenu* m, bool on) {
    m->splitJoin = on && (m->phase == COOP_MENU_IDLE);
    if (m->splitJoin) {
        m->spectatorJoin = false;
    }
}

bool CoopMenu_SplitJoin(const CoopMenu* m) {
    return m->splitJoin;
}

void CoopMenu_SetSpectatorJoin(CoopMenu* m, bool on) {
    m->spectatorJoin = on && (m->phase == COOP_MENU_IDLE);
    if (m->spectatorJoin) {
        m->splitJoin = false;
    }
}

bool CoopMenu_SpectatorJoin(const CoopMenu* m) {
    return m->spectatorJoin;
}

void CoopMenu_SetSeatName(CoopMenu* m, int local, const char* name) {
    if (local == 0) {
        CoopSession_CleanName(name, m->name);
    } else if (local == 1) {
        CoopSession_CleanName(name, m->name2);
    }
}

void CoopMenu_SetName(CoopMenu* m, const char* name) {
    CoopMenu_SetSeatName(m, 0, name);
}

bool CoopMenu_SetJoinCode(CoopMenu* m, const char* text) {
    char clean[COOP_SESSION_JOIN_CODE_LEN + 1];

    if ((m == NULL) || !CoopSession_CleanJoinCode(text, clean)) {
        if (m != NULL) {
            Menu_Say(m, "The join code is 1 to 8 letters or digits. Dashes and spaces are ignored.");
        }
        return false;
    }
    memcpy(m->joinCode, clean, sizeof(m->joinCode));
    if (m->session != NULL) {
        CoopSession_SetJoinCode(m->session, m->joinCode);
    }
    return true;
}

void CoopMenu_SetSeatAvatar(CoopMenu* m, int local, const uint8_t* rgb) {
    uint8_t* avatar;
    bool* has;

    if (local == 0) {
        avatar = m->avatar;
        has = &m->hasAvatar;
    } else if (local == 1) {
        avatar = m->avatar2;
        has = &m->hasAvatar2;
    } else {
        return;
    }
    if (rgb == NULL) {
        *has = false;
        memset(avatar, 0, COOP_AVATAR_BYTES);
    } else {
        *has = true;
        memcpy(avatar, rgb, COOP_AVATAR_BYTES);
    }
    if (m->session != NULL) {
        CoopSession_SetSeatAvatar(m->session, local, *has ? avatar : NULL);
    }
}

void CoopMenu_SetAvatar(CoopMenu* m, const uint8_t* rgb) {
    CoopMenu_SetSeatAvatar(m, 0, rgb);
}

void CoopMenu_SetReadyCheck(CoopMenu* m, bool on) {
    m->readyCheck = on;
    if ((m->session != NULL) && (m->phase == COOP_MENU_HOSTING)) {
        CoopSession_SetReadyCheck(m->session, on);
    }
}

bool CoopMenu_ReadyCheck(const CoopMenu* m) {
    if ((m != NULL) && (m->session != NULL) && (m->phase != COOP_MENU_HOSTING)) {
        return CoopSession_ReadyCheck(m->session);
    }
    return (m != NULL) && m->readyCheck;
}

bool CoopMenu_SetReady(CoopMenu* m, bool ready) {
    if ((m == NULL) || (m->session == NULL) || (m->phase == COOP_MENU_HOSTING)) {
        return false;
    }
    return CoopSession_SetReady(m->session, ready);
}

bool CoopMenu_IsReady(const CoopMenu* m) {
    if ((m == NULL) || (m->session == NULL)) {
        return false;
    }
    if (m->phase == COOP_MENU_HOSTING) {
        return true;
    }
    return CoopSession_Ready(m->session, m->self);
}

// Follow-up item 11: one ship color scheme per local seat. CoopMenu_SetShip sets the primary seat.
void CoopMenu_SetSeatShip(CoopMenu* m, int local, uint8_t scheme) {
    if ((m == NULL) || (scheme >= COOP_SHIP_SCHEME_COUNT) || (local < 0) || (local >= 2)) {
        return;
    }
    if (local == 0) {
        m->shipScheme = scheme;
    } else {
        m->shipScheme2 = scheme;
    }
    if (m->session != NULL) {
        CoopSession_SetSeatShip(m->session, local, scheme);
    }
}

void CoopMenu_SetShip(CoopMenu* m, uint8_t scheme) {
    CoopMenu_SetSeatShip(m, 0, scheme);
}

bool CoopMenu_Host(CoopMenu* m, const char* portText) {
    CoopTransport* t;
    uint16_t port;

    if (m->phase != COOP_MENU_IDLE) {
        return false;
    }
    m->message[0] = '\0';
    if (!Port_Read(portText, 0, &port)) {
        Menu_Say(m, "The port has to be a number from 0 to 65535. 0 picks a free one.");
        return false;
    }
    {
        CoopNetConfig cfg = Menu_HostConfig(m);

        t = m->backend->host(port, &cfg);
    }
    if (t == NULL) {
        Menu_Say(m, "Could not open UDP port %u. Another program may be using it.", (unsigned) port);
        return false;
    }
    return Menu_OpenHost(m, t, m->backend->port(t));
}

bool CoopMenu_Join(CoopMenu* m, const char* address, const char* portText, uint32_t nowMs) {
    CoopTransport* t;
    uint16_t port;

    if (m->phase != COOP_MENU_IDLE) {
        return false;
    }
    m->message[0] = '\0';
    if (address == NULL || address[0] == '\0') {
        Menu_Say(m, "Enter the host's address.");
        return false;
    }
    if (!Port_Read(portText, 1, &port)) {
        Menu_Say(m, "The port has to be a number from 1 to 65535, the one the host shows.");
        return false;
    }
    t = m->backend->connect(address, port, &kNetConfig);
    if (t == NULL) {
        Menu_Say(m, "Could not reach %s. Check the address.", address);
        return false;
    }
    if (!Menu_OpenClient(m, t, nowMs)) {
        return false;
    }
    snprintf(m->address, sizeof(m->address), "%s", address);
    m->port = port;
    return true;
}

bool CoopMenu_HostRelay(CoopMenu* m, const char* serverText, const char* roomText) {
    CoopTransport* t;
    char server[COOP_RELAY_SERVER_MAX];
    char room[COOP_RELAY_CODE_LEN + 1];
    uint16_t port;

    if (m->phase != COOP_MENU_IDLE) {
        return false;
    }
    m->message[0] = '\0';
    if (m->backend->hostRelay == NULL) {
        Menu_Say(m, "This build has no relay support.");
        return false;
    }
    if (!CoopRelay_ParseServer(serverText, server, sizeof(server), &port)) {
        Menu_Say(m, "Enter the relay server address, such as relay.example.com or relay.example.com:46464.");
        return false;
    }
    if (!CoopRelay_NormalizeCode(roomText, room)) {
        Menu_Say(m, "The room code has to be 8 letters or digits. Dashes and spaces are ignored.");
        return false;
    }
    {
        CoopNetConfig cfg = Menu_HostConfig(m);

        t = m->backend->hostRelay(server, port, room, &cfg);
    }
    if (t == NULL) {
        Menu_Say(m, "Could not host through relay %s:%u. Check the relay server address.", server, (unsigned) port);
        return false;
    }
    if (!Menu_OpenHost(m, t, port)) {
        return false;
    }
    m->relay = true;
    m->relayTransport = t;
    snprintf(m->relayServer, sizeof(m->relayServer), "%s", server);
    m->relayPort = port;
    snprintf(m->room, sizeof(m->room), "%s", room);
    snprintf(m->lastRelayServer, sizeof(m->lastRelayServer), "%s", server);
    snprintf(m->lastRelayRoom, sizeof(m->lastRelayRoom), "%s", room);
    return true;
}

// Follow-up item 2: host migration by re-hosting the last relay room.
bool CoopMenu_TakeOverHost(CoopMenu* m) {
    char server[COOP_RELAY_SERVER_MAX];
    char room[COOP_RELAY_CODE_LEN + 1];

    if ((m == NULL) || (m->phase != COOP_MENU_IDLE) || (m->lastRelayRoom[0] == '\0')) {
        return false;
    }
    snprintf(server, sizeof(server), "%s", m->lastRelayServer);
    snprintf(room, sizeof(room), "%s", m->lastRelayRoom);
    if (!CoopMenu_HostRelay(m, server, room)) {
        return false;
    }
    Menu_Say(m, "You host the room now. The other players join again.");
    return true;
}

bool CoopMenu_JoinRelay(CoopMenu* m, const char* serverText, const char* roomText, uint32_t nowMs) {
    CoopTransport* t;
    char server[COOP_RELAY_SERVER_MAX];
    char room[COOP_RELAY_CODE_LEN + 1];
    uint16_t port;

    if (m->phase != COOP_MENU_IDLE) {
        return false;
    }
    m->message[0] = '\0';
    if (m->backend->connectRelay == NULL) {
        Menu_Say(m, "This build has no relay support.");
        return false;
    }
    if (!CoopRelay_ParseServer(serverText, server, sizeof(server), &port)) {
        Menu_Say(m, "Enter the relay server address, such as relay.example.com or relay.example.com:46464.");
        return false;
    }
    if (!CoopRelay_NormalizeCode(roomText, room)) {
        Menu_Say(m, "The room code has to be 8 letters or digits. Dashes and spaces are ignored.");
        return false;
    }
    t = m->backend->connectRelay(server, port, room, &kNetConfig);
    if (t == NULL) {
        Menu_Say(m, "Could not reach relay %s:%u. Check the relay server address.", server, (unsigned) port);
        return false;
    }
    if (!Menu_OpenClient(m, t, nowMs)) {
        return false;
    }
    m->relay = true;
    m->relayTransport = t;
    snprintf(m->relayServer, sizeof(m->relayServer), "%s", server);
    m->relayPort = port;
    snprintf(m->room, sizeof(m->room), "%s", room);
    m->port = port;
    snprintf(m->lastRelayServer, sizeof(m->lastRelayServer), "%s", server);
    snprintf(m->lastRelayRoom, sizeof(m->lastRelayRoom), "%s", room);
    return true;
}

bool CoopMenu_HostOpenNet(CoopMenu* m, const char* serverText) {
    CoopTransport* t;
    char server[COOP_OPENNET_SERVER_MAX];
    uint16_t port;

    if (m->phase != COOP_MENU_IDLE) {
        return false;
    }
    m->message[0] = '\0';
    if (!Menu_HasOpenNet(m)) {
        Menu_Say(m, "This build has no Open Net support.");
        return false;
    }
    if (!CoopOpenNet_ParseServer(serverText, server, sizeof(server), &port)) {
        Menu_Say(m, "Enter the Open Net server address, such as open.example.com or open.example.com:36100.");
        return false;
    }
    {
        CoopNetConfig cfg = Menu_HostConfig(m);

        t = m->backend->hostOpenNet(server, port, m->name, &cfg);
    }
    if (t == NULL) {
        Menu_Say(m, "Could not host on Open Net server %s:%u. Check the server address.", server, (unsigned) port);
        return false;
    }
    if (!Menu_OpenHost(m, t, port)) {
        return false;
    }
    m->openNet = true;
    m->openNetTransport = t;
    snprintf(m->openNetServer, sizeof(m->openNetServer), "%s", server);
    m->openNetPort = port;
    m->openNetRoom[0] = '\0'; // the host's invite code comes from the open-net server
    return true;
}

bool CoopMenu_JoinOpenNet(CoopMenu* m, const char* serverText, const char* roomText, uint32_t nowMs) {
    CoopTransport* t;
    char server[COOP_OPENNET_SERVER_MAX];
    char room[COOP_OPENNET_CODE_LEN + 1];
    uint16_t port;

    if (m->phase != COOP_MENU_IDLE) {
        return false;
    }
    m->message[0] = '\0';
    if (!Menu_HasOpenNet(m)) {
        Menu_Say(m, "This build has no Open Net support.");
        return false;
    }
    if (!CoopOpenNet_ParseServer(serverText, server, sizeof(server), &port)) {
        Menu_Say(m, "Enter the Open Net server address, such as open.example.com or open.example.com:36100.");
        return false;
    }
    if (!CoopOpenNet_NormalizeCode(roomText, room)) {
        Menu_Say(m, "The room code has to be 8 letters or digits. Dashes and spaces are ignored.");
        return false;
    }
    t = m->backend->connectOpenNet(server, port, m->name, room, &kNetConfig);
    if (t == NULL) {
        Menu_Say(m, "Could not reach Open Net server %s:%u. Check the server address.", server, (unsigned) port);
        return false;
    }
    if (!Menu_OpenClient(m, t, nowMs)) {
        return false;
    }
    m->openNet = true;
    m->openNetTransport = t;
    snprintf(m->openNetServer, sizeof(m->openNetServer), "%s", server);
    m->openNetPort = port;
    snprintf(m->openNetRoom, sizeof(m->openNetRoom), "%s", room);
    m->port = port;
    return true;
}

bool CoopMenu_HostOpenNetPublic(CoopMenu* m, const char* serverText) {
    CoopTransport* t;
    char server[COOP_OPENNET_SERVER_MAX];
    uint16_t port;

    if (m->phase != COOP_MENU_IDLE) {
        return false;
    }
    m->message[0] = '\0';
    if (!Menu_HasOpenNet(m) || !Menu_HasOpenNetPublic(m)) {
        Menu_Say(m, "This build has no Open Net public rooms support.");
        return false;
    }
    if (!CoopOpenNet_ParseServer(serverText, server, sizeof(server), &port)) {
        Menu_Say(m, "Enter the Open Net server address, such as open.example.com or open.example.com:36100.");
        return false;
    }
    {
        CoopNetConfig cfg = Menu_HostConfig(m);

        t = m->backend->hostOpenNetPublic(server, port, m->name, &cfg);
    }
    if (t == NULL) {
        Menu_Say(m, "Could not host on Open Net server %s:%u. Check the server address.", server, (unsigned) port);
        return false;
    }
    if (!Menu_OpenHost(m, t, port)) {
        return false;
    }
    m->openNet = true;
    m->openNetPublic = true;
    m->openNetTransport = t;
    snprintf(m->openNetServer, sizeof(m->openNetServer), "%s", server);
    m->openNetPort = port;
    m->openNetRoom[0] = '\0'; // the server gives the public room ID when the room is ready
    return true;
}

// True for a non-empty run of decimal digits.
static bool OpenNet_IsDigits(const char* text) {
    const char* p;

    if ((text == NULL) || (*text == '\0')) {
        return false;
    }
    for (p = text; *p != '\0'; p++) {
        if (!isdigit((unsigned char) *p)) {
            return false;
        }
    }
    return true;
}

// A public room ID: decimal digits, 1 to COOP_OPENNET_ROOM_TEXT_MAX - 1, value 1 to 2^53-1.
static bool OpenNet_RoomIdRead(const char* text, char out[COOP_MENU_OPENNET_ROOM_SIZE]) {
    char* end = NULL;
    unsigned long long id;

    if (!OpenNet_IsDigits(text) || (strlen(text) >= COOP_MENU_OPENNET_ROOM_SIZE)) {
        return false;
    }
    errno = 0;
    id = strtoull(text, &end, 10);
    if ((errno != 0) || (*end != '\0') || (id == 0) || (id > UINT64_C(9007199254740991))) {
        return false;
    }
    memcpy(out, text, strlen(text) + 1);
    return true;
}

bool CoopMenu_JoinOpenNetRoom(CoopMenu* m, const char* serverText, const char* roomIdText, uint32_t nowMs) {
    CoopTransport* t;
    char server[COOP_OPENNET_SERVER_MAX];
    char room[COOP_MENU_OPENNET_ROOM_SIZE];
    uint16_t port;

    if (m->phase != COOP_MENU_IDLE) {
        return false;
    }
    m->message[0] = '\0';
    if (!Menu_HasOpenNet(m) || !Menu_HasOpenNetPublic(m)) {
        Menu_Say(m, "This build has no Open Net public rooms support.");
        return false;
    }
    if (!CoopOpenNet_ParseServer(serverText, server, sizeof(server), &port)) {
        Menu_Say(m, "Enter the Open Net server address, such as open.example.com or open.example.com:36100.");
        return false;
    }
    if (!OpenNet_RoomIdRead(roomIdText, room)) {
        Menu_Say(m, "The room ID is a number from the public room list.");
        return false;
    }
    t = m->backend->connectOpenNetRoom(server, port, m->name, room, &kNetConfig);
    if (t == NULL) {
        Menu_Say(m, "Could not reach Open Net server %s:%u. Check the server address.", server, (unsigned) port);
        return false;
    }
    if (!Menu_OpenClient(m, t, nowMs)) {
        return false;
    }
    m->openNet = true;
    m->openNetPublic = true;
    m->openNetTransport = t;
    snprintf(m->openNetServer, sizeof(m->openNetServer), "%s", server);
    m->openNetPort = port;
    snprintf(m->openNetRoom, sizeof(m->openNetRoom), "%s", room);
    m->port = port;
    return true;
}

// Join Open Net from the one field that takes an invite code or a public room ID. An 8-symbol invite code (dashes,
// spaces and look-alike letters allowed) wins when the text normalizes as a code; else decimal digits go to the
// public room join. Non-code text goes to CoopMenu_JoinOpenNet, which gives the code error.
bool CoopMenu_JoinOpenNetAny(CoopMenu* m, const char* serverText, const char* roomText, uint32_t nowMs) {
    char code[COOP_OPENNET_CODE_LEN + 1];

    if (!CoopOpenNet_NormalizeCode(roomText, code) && OpenNet_IsDigits(roomText)) {
        return CoopMenu_JoinOpenNetRoom(m, serverText, roomText, nowMs);
    }
    return CoopMenu_JoinOpenNet(m, serverText, roomText, nowMs);
}

void CoopMenu_SetBalance(CoopMenu* m, bool on) {
    m->balanceCoop = on;
}

bool CoopMenu_SetMaxPlayers(CoopMenu* m, uint8_t players) {
    if ((m->phase != COOP_MENU_HOSTING) || (m->session == NULL) || !CoopSession_SetMaxPlayers(m->session, players)) {
        return false;
    }
    m->maxPlayers = players;
    return true;
}

bool CoopMenu_SetLateJoin(CoopMenu* m, bool on) {
    if ((m->phase != COOP_MENU_HOSTING) || (m->session == NULL) || !CoopSession_SetLateJoin(m->session, on)) {
        return false;
    }
    m->lateJoin = on;
    return true;
}

bool CoopMenu_SetRoomClosed(CoopMenu* m, bool closed) {
    if ((m->phase != COOP_MENU_HOSTING) || (m->session == NULL) || !CoopSession_SetClosed(m->session, closed)) {
        return false;
    }
    m->roomClosed = closed;
    m->message[0] = '\0';
    if (closed) {
        Menu_Say(m, "The room is closed to new players. Players in it stay and can come back.");
    } else {
        Menu_Say(m, "The room is open to new players.");
    }
    return true;
}

bool CoopMenu_RemovePlayer(CoopMenu* m, int32_t player) {
    if ((m->phase != COOP_MENU_HOSTING) || (m->session == NULL) || (player < 1) ||
        (player >= COOP_SESSION_PLAYERS)) {
        return false;
    }
    if (!CoopSession_RemovePlayer(m->session, (int) player, m->nowMs)) {
        return false;
    }
    Menu_Say(m, "Player %d was removed from the room.", (int) player + 1);
    return true;
}

bool CoopMenu_SearchOpenNetRooms(CoopMenu* m, const char* serverText, uint16_t start, CoopOpenNetRoomList* out) {
    char server[COOP_OPENNET_SERVER_MAX];
    uint16_t port;
    bool ok;

    if (out == NULL) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->start = start;
    if (m == NULL || !Menu_HasOpenNet(m) || !Menu_HasOpenNetPublic(m)) {
        snprintf(out->error, sizeof(out->error), "this build has no Open Net public rooms support");
        return false;
    }
    if (!CoopOpenNet_ParseServer(serverText, server, sizeof(server), &port)) {
        snprintf(out->error, sizeof(out->error), "enter the Open Net server address first");
        return false;
    }
    if (m->backend->searchOpenNetPage != NULL) {
        return m->backend->searchOpenNetPage(server, port, m->name, start, out);
    }
    if ((start == 0) && (m->backend->searchOpenNet != NULL)) {
        ok = m->backend->searchOpenNet(server, port, m->name, out);
        out->start = 0;
        out->total = (uint16_t) out->count;
        out->fetched = (uint16_t) out->count;
        out->more = false;
        return ok;
    }
    snprintf(out->error, sizeof(out->error), "this build cannot show another page of rooms");
    return false;
}

void CoopMenu_RefreshSteamFriends(CoopMenu* m) {
    m->steamFriendCount = 0;
    memset(m->steamFriends, 0, sizeof(m->steamFriends));
    if (m->backend->steamFriends != NULL) {
        int32_t count = m->backend->steamFriends(m->steamFriends, COOP_MENU_STEAM_FRIENDS_MAX);

        if (count < 0) {
            count = 0;
        }
        if (count > COOP_MENU_STEAM_FRIENDS_MAX) {
            count = COOP_MENU_STEAM_FRIENDS_MAX;
        }
        m->steamFriendCount = count;
    }
    m->steamFriendsAt = m->nowMs;
}

bool CoopMenu_InviteSteamFriend(CoopMenu* m, int32_t index) {
    char why[COOP_MENU_LINE_SIZE] = "";
    uint64_t id;

    if ((index < 0) || (index >= m->steamFriendCount) || (m->backend->steamInviteFriend == NULL)) {
        return false;
    }
    {
        const bool openNetHost = m->openNet && m->openNetPublic && (m->backend->steamOpenNetPresence != NULL);

        if ((m->phase != COOP_MENU_HOSTING) || (!m->steam && !openNetHost)) {
            Menu_Say(m, "Invite Steam friends only works while hosting on Steam or a public Open Net room.");
            return false;
        }
    }
    id = (uint64_t) strtoull(m->steamFriends[index].id, NULL, 10);
    if (id == 0) {
        return false;
    }
    m->message[0] = '\0';
    if (!m->backend->steamInviteFriend(id, why, sizeof(why))) {
        Menu_Say(m, "Could not invite %s.%s%s", m->steamFriends[index].name, why[0] != '\0' ? " " : "", why);
        return false;
    }
    Menu_Say(m, "Invited %s on Steam.", m->steamFriends[index].name);
    return true;
}

bool CoopMenu_JoinSteamFriend(CoopMenu* m, int32_t index, uint32_t nowMs) {
    const CoopMenuSteamFriend* f;

    if ((index < 0) || (index >= m->steamFriendCount) || (m->phase != COOP_MENU_IDLE)) {
        return false;
    }
    f = &m->steamFriends[index];
    if (!f->online) {
        Menu_Say(m, "%s is offline.", f->name);
        return false;
    }
    if (f->hostingOpenNet && (f->openNetRoom[0] != '\0')) {
        char server[COOP_OPENNET_SERVER_MAX + 16];

        if (f->openNetPort != 0) {
            snprintf(server, sizeof(server), "%s:%u", f->openNetServer, (unsigned) f->openNetPort);
        } else {
            snprintf(server, sizeof(server), "%s", f->openNetServer);
        }
        return CoopMenu_JoinOpenNetRoom(m, server, f->openNetRoom, nowMs);
    }
    if (f->hosting) {
        return CoopMenu_JoinSteam(m, f->id, nowMs);
    }
    Menu_Say(m, "%s is not hosting a game.", f->name);
    return false;
}

bool CoopMenu_CheckSteam(CoopMenu* m) {
    if (!Menu_HasSteam(m)) {
        return false;
    }
    memset(&m->steamInfo, 0, sizeof(m->steamInfo));
    m->backend->steamInfo(&m->steamInfo);
    if (m->steamInfo.state == COOP_MENU_STEAM_UNCHECKED) {
        // A backend that says nothing must not make the window ask again on every frame.
        m->steamInfo.state = COOP_MENU_STEAM_FAILED;
    }
    if (m->steamInfo.state == COOP_MENU_STEAM_OK) {
        CoopMenu_RefreshSteamFriends(m);
    }
    return m->steamInfo.state == COOP_MENU_STEAM_OK;
}

bool CoopMenu_HostSteam(CoopMenu* m) {
    CoopTransport* t;
    CoopMenuSteamInfo info;
    char text[COOP_MENU_LINE_SIZE];

    if (m->phase != COOP_MENU_IDLE) {
        return false;
    }
    m->message[0] = '\0';
    if (!Menu_HasSteam(m)) {
        Menu_Say(m, "This build has no Steam support.");
        return false;
    }
    memset(&info, 0, sizeof(info));
    {
        CoopNetConfig cfg = Menu_HostConfig(m);

        t = m->backend->steamHost(&info, &cfg);
    }
    m->steamInfo = info;
    if (t == NULL) {
        if ((info.state == COOP_MENU_STEAM_UNCHECKED) || (info.state == COOP_MENU_STEAM_OK)) {
            Menu_Say(m, "Could not host over Steam.");
        } else {
            Steam_Text(&info, text, sizeof(text));
            Menu_Say(m, "%s", text);
        }
        return false;
    }
    if (!Menu_OpenHost(m, t, 0)) {
        // The session closed the transport and freed its backend: like any session end, forget it.
        m->backend->sessionEnded();
        return false;
    }
    m->steam = true;
    return true;
}

bool CoopMenu_JoinSteam(CoopMenu* m, const char* hostIdText, uint32_t nowMs) {
    CoopTransport* t;
    CoopMenuSteamInfo info;
    char hostId[COOP_MENU_STEAM_ID_SIZE];
    char text[COOP_MENU_LINE_SIZE];

    if (m->phase != COOP_MENU_IDLE) {
        return false;
    }
    m->message[0] = '\0';
    if (!Menu_HasSteam(m)) {
        Menu_Say(m, "This build has no Steam support.");
        return false;
    }
    if (!SteamId_Read(hostIdText, hostId)) {
        Menu_Say(m, "Enter the host's Steam ID: 17 digits.");
        return false;
    }
    if ((m->steamInfo.state == COOP_MENU_STEAM_OK) && (strcmp(m->steamInfo.id, hostId) == 0)) {
        Menu_Say(m, "That is your own Steam ID. Enter the host's Steam ID.");
        return false;
    }
    memset(&info, 0, sizeof(info));
    t = m->backend->steamConnect(hostId, &info, &kNetConfig);
    m->steamInfo = info;
    if (t == NULL) {
        if ((info.id[0] != '\0') && (strcmp(info.id, hostId) == 0)) {
            Menu_Say(m, "That is your own Steam ID. Enter the host's Steam ID.");
        } else if ((info.state == COOP_MENU_STEAM_UNCHECKED) || (info.state == COOP_MENU_STEAM_OK)) {
            Menu_Say(m, "Could not connect over Steam.");
        } else {
            Steam_Text(&info, text, sizeof(text));
            Menu_Say(m, "%s", text);
        }
        return false;
    }
    if (!Menu_OpenClient(m, t, nowMs)) {
        // The session closed the transport and freed its backend: like any session end, forget it.
        m->backend->sessionEnded();
        return false;
    }
    m->steam = true;
    snprintf(m->steamHostId, sizeof(m->steamHostId), "%s", hostId);
    snprintf(m->steamHostName, sizeof(m->steamHostName), "%s", info.hostName);
    return true;
}

bool CoopMenu_JoinSteamLobby(CoopMenu* m, const char* lobbyId) {
    if (!SteamLobby_Read(lobbyId)) {
        return false;
    }
    if (!Menu_HasSteam(m)) {
        Menu_Say(m, "This build has no Steam support.");
        m->eyes = true;
        return true;
    }
    snprintf(m->steamLobby, sizeof(m->steamLobby), "%s", lobbyId);
    m->steamLobbyShown = false;
    return true;
}

bool CoopMenu_InviteSteam(CoopMenu* m) {
    char why[COOP_MENU_LINE_SIZE] = "";
    bool openNetHost = m->openNet && m->openNetPublic && (m->backend->steamOpenNetPresence != NULL);

    if ((m->phase != COOP_MENU_HOSTING) || (!m->steam && !openNetHost)) {
        return false;
    }
    if (m->backend->steamInvite == NULL) {
        Menu_Say(m, "This build cannot invite Steam friends.");
        return false;
    }
    m->message[0] = '\0';
    if (!m->backend->steamInvite(why, sizeof(why))) {
        Menu_Say(m, "Could not open the Steam invite window.%s%s", why[0] != '\0' ? " " : "", why);
        return false;
    }
    return true;
}

// The index of the player who holds character, -1 if nobody does.
static int Roster_Holder(const CoopRoster* roster, uint8_t character) {
    int i;

    for (i = 0; i < COOP_SESSION_PLAYERS; i++) {
        if (roster->character[i] == character) {
            return i;
        }
    }
    return -1;
}

static bool Choice_Is(uint8_t character) {
    int i;

    for (i = 0; i < COOP_MENU_CHOICES; i++) {
        if (sChoices[i] == character) {
            return true;
        }
    }
    return false;
}

// This is the one rule for what can be chosen: the view shows it, and CoopMenu_PickSeat holds to it.
static bool Menu_CanPickSeat(const CoopMenu* m, const CoopRoster* roster, int32_t local, uint8_t character) {
    uint8_t pending = (local == 0) ? m->pendingPick : m->pendingPick2;
    uint8_t other = (local == 0) ? m->pendingPick2 : m->pendingPick;

    return m->session != NULL && m->phase == COOP_MENU_JOINED && !m->levelStarted && roster != NULL &&
           (local >= 0) && (local < CoopSession_SelfCount(m->session)) && (pending == 0) && Choice_Is(character) &&
           (other != character) && (Roster_Holder(roster, character) < 0);
}

bool CoopMenu_PickSeat(CoopMenu* m, int32_t local, uint8_t character) {
    int32_t seat;

    if (m->session == NULL || !Menu_CanPickSeat(m, CoopSession_Roster(m->session), local, character)) {
        return false;
    }
    seat = CoopSession_SelfSeat(m->session, local);
    if (seat < 0) {
        return false;
    }
    m->message[0] = '\0';
    if (!CoopSession_PickSeat(m->session, seat, (CoopCharacter) character)) {
        Menu_Say(m, "Could not ask the host. Try again.");
        return false;
    }
    if (local == 0) {
        m->pendingPick = character;
    } else {
        m->pendingPick2 = character;
    }
    return true;
}

bool CoopMenu_Pick(CoopMenu* m, uint8_t character) {
    return CoopMenu_PickSeat(m, 0, character);
}

// Follow-up item 9: every player in the room has to be ready when the host's ready check is on.
static bool Menu_AllReady(const CoopMenu* m) {
    const CoopRoster* roster = CoopSession_Roster(m->session);
    int i;

    if (roster == NULL) {
        return false;
    }
    for (i = 0; i < COOP_SESSION_PLAYERS; i++) {
        if ((roster->character[i] != COOP_CHARACTER_NO_PLAYER) && !CoopSession_Ready(m->session, i)) {
            return false;
        }
    }
    return true;
}

// This is the one rule for the start button: the view shows it, and CoopMenu_Start holds to it. The session decides.
static bool Menu_CanStart(const CoopMenu* m) {
    if ((m->phase != COOP_MENU_HOSTING) || !CoopSession_CanStart(m->session)) {
        return false;
    }
    return !m->readyCheck || Menu_AllReady(m);
}

static uint32_t Menu_Random(CoopMenu* m) {
    m->randomState = m->randomState * 1664525u + 1013904223u;
    return m->randomState >> 16;
}

static int Menu_FreeWingmen(const CoopRoster* roster, uint8_t* out) {
    static const uint8_t order[3] = { COOP_CHARACTER_FALCO, COOP_CHARACTER_SLIPPY, COOP_CHARACTER_PEPPY };
    int count = 0;
    int c, i;

    for (c = 0; c < 3; c++) {
        bool held = false;

        for (i = 0; i < COOP_SESSION_PLAYERS; i++) {
            if (roster->character[i] == order[c]) {
                held = true;
            }
        }
        if (!held) {
            out[count++] = order[c];
        }
    }
    return count;
}

bool CoopMenu_RandomPickSeat(CoopMenu* m, int local) {
    const CoopRoster* roster;
    uint8_t freeChars[3];
    int seat;
    int count;

    if ((m == NULL) || (m->session == NULL) || (m->phase != COOP_MENU_JOINED) || m->levelStarted ||
        (local < 0) || (local >= CoopSession_SelfCount(m->session))) {
        return false;
    }
    roster = CoopSession_Roster(m->session);
    seat = CoopSession_SelfSeat(m->session, local);
    if ((roster == NULL) || (seat < 0) || (roster->character[seat] != COOP_CHARACTER_UNPICKED)) {
        return false;
    }
    count = Menu_FreeWingmen(roster, freeChars);
    {
        uint8_t other = (local == 0) ? m->pendingPick2 : m->pendingPick;
        int at = 0;
        int k;

        for (k = 0; k < count; k++) {
            if (freeChars[k] != other) {
                freeChars[at++] = freeChars[k];
            }
        }
        count = at;
    }
    if (count <= 0) {
        return false;
    }
    return CoopMenu_PickSeat(m, local, freeChars[Menu_Random(m) % (uint32_t) count]);
}

bool CoopMenu_RandomPick(CoopMenu* m) {
    bool any = false;
    int i;

    if ((m == NULL) || (m->session == NULL) || m->levelStarted) {
        return false;
    }
    if (m->phase == COOP_MENU_HOSTING) {
        for (i = 1; i < COOP_SESSION_PLAYERS; i++) {
            const CoopRoster* roster = CoopSession_Roster(m->session);
            uint8_t freeChars[3];
            int count;

            if ((roster == NULL) || (roster->character[i] != COOP_CHARACTER_UNPICKED)) {
                continue;
            }
            count = Menu_FreeWingmen(roster, freeChars);
            if ((count > 0) && CoopSession_HostPickSeat(m->session, i, freeChars[Menu_Random(m) % (uint32_t) count])) {
                any = true;
            }
        }
        return any;
    }
    if (m->phase == COOP_MENU_JOINED) {
        for (i = 0; i < CoopSession_SelfCount(m->session); i++) {
            if (CoopMenu_RandomPickSeat(m, i)) {
                any = true;
            }
        }
    }
    return any;
}

bool CoopMenu_Start(CoopMenu* m) {
    CoopLevelStart start;

    if (!Menu_CanStart(m)) {
        return false;
    }
    m->message[0] = '\0';
    m->backend->levelStart(&start);
    if (!CoopSession_StartLevel(m->session, &start)) {
        Menu_Say(m, "Could not start the level.");
        return false;
    }
    return true;
}

void CoopMenu_Leave(CoopMenu* m) {
    if (m->session != NULL) {
        Menu_EndSession(m, true);
        m->message[0] = '\0';
    }
}

void CoopMenu_Fail(CoopMenu* m, const char* text) {
    if (m->session != NULL) {
        Menu_Say(m, "%s", text);
        m->lost = m->levelStarted;
        Menu_EndSession(m, false);
    }
}

bool CoopMenu_WantsEyes(CoopMenu* m) {
    int32_t player;
    bool lost = m->lost || m->eyes;

    m->lost = false;
    m->eyes = false;
    return lost || (m->session != NULL && m->backend->waiting(&player) != 0);
}

static void Menu_OnEvent(CoopMenu* m, const CoopSessionEvent* ev) {
    const CoopRoster* roster;

    switch (ev->type) {
        case COOP_SESSION_EV_JOINED:
            if (m->phase == COOP_MENU_CONNECTING) {
                m->phase = COOP_MENU_JOINED;
                m->self = CoopSession_IsSpectator(m->session) ? 0xFF : ev->playerIndex;
                if (ev->seatCount == 2) {
                    m->splitJoin = true;
                }
                m->pendingPick2 = 0;
                Menu_Say(m, "%s", ev->text);
                if (m->rejoining && Menu_Resumes(m)) {
                    // Back in the session: the host says whether the level goes on (SYNC_RESUME) or starts again
                    // (RECOVER, which sets this again). Another loss before either is a new loss.
                    m->recovering = false;
                    m->rejoining = false;
                }
            } else if (ev->rejoined && ev->resume && (m->backend->resume != NULL)) {
                Menu_Say(m, "Player %d is back.", ev->playerIndex + 1);
                if (!m->backend->resume(ev->peer)) {
                    CoopSession_Recover(m->session, COOP_RECOVER_LOST, m->nowMs);
                }
            } else {
                Menu_Say(m, "Player %d joined.\n%s", ev->playerIndex + 1, ev->text);
            }
            break;
        case COOP_SESSION_EV_REFUSED:
            if (m->phase == COOP_MENU_HOSTING) {
                Menu_Say(m, "A player was refused.\n%s", ev->text);
            } else {
                Menu_Say(m, "%s", ev->text);
            }
            break;
        case COOP_SESSION_EV_LEFT:
            if (ev->spectator) {
                Menu_Say(m, "A spectator left. %s", ev->text);
            } else if (m->levelStarted && CoopSession_Recovering(m->session)) {
                // The level starts again for whoever is there: the RECOVER event says so, and what the player reads.
            } else if (m->levelStarted && ev->away && Menu_Resumes(m)) {
                Menu_Say(m, "Player %d lost the connection. Waiting for it to come back (%d s).", ev->peer + 2,
                         (int) (COOP_SESSION_RESUME_MS / 1000));
                m->eyes = true;
            } else if (m->levelStarted) {
                char text[COOP_SESSION_TEXT];

                // Every frame needs every player's input, so nobody can carry on without this one.
                snprintf(text, sizeof(text), "Player %d left, so the session is over. %s", ev->peer + 2, ev->text);
                CoopMenu_Fail(m, text);
            } else {
                Menu_Say(m, "Player %d left. %s", ev->peer + 2, ev->text);
            }
            break;
        case COOP_SESSION_EV_ENDED:
            if (Menu_Rejoin(m, ev->end)) {
                break;
            }
            // After a refusal the REFUSED event has already said more than this one can. A game that tried to come
            // back and reached nobody says how it lost its host, as it would have without trying.
            if (m->rejoining && (ev->end == COOP_SESSION_END_TIMEOUT || ev->end == COOP_SESSION_END_CLOSED)) {
                CoopSessionEnd why = (m->lostEnd != COOP_SESSION_END_NONE) ? m->lostEnd : ev->end;

                if (m->relay) {
                    char roomText[COOP_RELAY_CODE_TEXT_SIZE];

                    CoopRelay_FormatCode(m->room, roomText);
                    Menu_Say(m,
                             "Could not come back to room %s. %s Click Host this room to open it again, or try again.",
                             roomText, CoopSession_EndText(why));
                } else if (m->openNet) {
                    char roomText[COOP_MENU_OPENNET_ROOM_SIZE];

                    OpenNet_RoomText(m, roomText, sizeof(roomText));
                    Menu_Say(m,
                             "Could not come back to room %s on Open Net server %s:%u. %s Join again or ask the host "
                             "to open a new room.",
                             roomText, m->openNetServer, (unsigned) m->openNetPort, CoopSession_EndText(why));
                } else if (m->steam && (m->steamInfo.state != COOP_MENU_STEAM_OK)) {
                    char steamText[COOP_MENU_LINE_SIZE];

                    Steam_Text(&m->steamInfo, steamText, sizeof(steamText));
                    Menu_Say(m, "Could not come back to the session over Steam. %s", steamText);
                } else {
                    Menu_Say(m, "Could not come back to the session. %s", CoopSession_EndText(why));
                }
            } else if (m->relay && ev->end == COOP_SESSION_END_TIMEOUT) {
                char roomText[COOP_RELAY_CODE_TEXT_SIZE];
                bool accepted = (m->backend->relayJoinState != NULL) && (m->relayTransport != NULL) &&
                                (m->backend->relayJoinState(m->relayTransport) == COOP_RELAY_JOIN_ACCEPTED);

                CoopRelay_FormatCode(m->room, roomText);
                if (accepted) {
                    Menu_Say(m,
                             "The relay accepted room %s, but the host did not answer through %s:%u. Ask the host to "
                             "check that the game is still hosting.",
                             roomText, m->relayServer, (unsigned) m->relayPort);
                } else {
                    Menu_Say(m,
                             "The relay server %s:%u did not answer (room %s). Check the relay server address and that "
                             "it is running.",
                             m->relayServer, (unsigned) m->relayPort, roomText);
                }
            } else if (m->openNet && ev->end == COOP_SESSION_END_TIMEOUT) {
                char roomText[COOP_MENU_OPENNET_ROOM_SIZE];
                bool accepted = (m->backend->openNetState != NULL) && (m->openNetTransport != NULL) &&
                                (m->backend->openNetState(m->openNetTransport) == COOP_OPENNET_READY);

                OpenNet_RoomText(m, roomText, sizeof(roomText));
                if (accepted) {
                    Menu_Say(m,
                             "The Open Net room %s accepted you, but the host did not answer through %s:%u. Ask the "
                             "host to check that the game is still hosting.",
                             roomText, m->openNetServer, (unsigned) m->openNetPort);
                } else {
                    Menu_Say(m,
                             "The Open Net server %s:%u did not answer (room %s). Check the server address and that "
                             "the open-net server is running.",
                             m->openNetServer, (unsigned) m->openNetPort, roomText);
                }
            } else if (ev->end != COOP_SESSION_END_REFUSED) {
                Menu_Say(m, "%s", ev->text);
            }
            m->lost = m->levelStarted;
            Menu_EndSession(m, false);
            break;
        case COOP_SESSION_EV_ROSTER:
            roster = CoopSession_Roster(m->session);
            if (roster != NULL) {
                int32_t seat1 = CoopSession_SelfSeat(m->session, 1);

                if ((m->self < COOP_SESSION_PLAYERS) && (roster->character[m->self] == m->pendingPick)) {
                    m->pendingPick = 0;
                }
                if ((seat1 >= 0) && (roster->character[seat1] == m->pendingPick2)) {
                    m->pendingPick2 = 0;
                }
            }
            break;
        case COOP_SESSION_EV_PICK_REFUSED:
            if (m->phase == COOP_MENU_HOSTING) {
                Menu_Say(m, "Player %d: %s", ev->peer + 2, ev->text);
            } else {
                m->pendingPick = 0;
                m->pendingPick2 = 0;
                Menu_Say(m, "%s", ev->text);
            }
            break;
        case COOP_SESSION_EV_LEVEL_START: {
            int32_t seat2 = CoopSession_SelfSeat(m->session, 1);

            // A pick still on its way is dropped, and no answer comes. What this player holds is in the level start.
            m->pendingPick = 0;
            m->pendingPick2 = 0;
            m->levelStarted = true;
            m->recovering = false;
            m->rejoining = false;
            m->character = (m->self < COOP_SESSION_PLAYERS) ? ev->levelStart->roster[m->self] : 0;
            m->character2 = (seat2 >= 0) ? ev->levelStart->roster[seat2] : 0;
            m->backend->enterLevel(ev->levelStart);
            break;
        }
            break;
        case COOP_SESSION_EV_RECOVER:
            // One line, and the window comes up by itself to show it (CoopMenu_WantsEyes).
            Menu_Say(m, "%s", ev->text);
            m->recovering = true;
            m->eyes = true;
            if (m->backend->recover != NULL) {
                m->backend->recover();
            }
            break;
        case COOP_SESSION_EV_MESSAGE:
            // Nothing above the session range is for the menu. This switch has no default, so the compiler names a new
            // event.
            m->backend->message(ev->peer, ev->msgId, ev->data, ev->size);
            break;
    }
}

// The relay server answers a host registration and every join with a small result packet. Act on it at once, so a wrong
// room code, a full room or a host that closed the room does not wait for the session time-out.
static void Menu_CheckRelay(CoopMenu* m) {
    char roomText[COOP_RELAY_CODE_TEXT_SIZE];
    char text[COOP_SESSION_TEXT];
    int state;

    if (!m->relay || m->session == NULL || m->relayTransport == NULL) {
        return;
    }
    CoopRelay_FormatCode(m->room, roomText);
    if (m->phase == COOP_MENU_HOSTING && m->backend->relayHostState != NULL) {
        state = m->backend->relayHostState(m->relayTransport);
        if (state == COOP_RELAY_HOST_ROOM_IN_USE) {
            snprintf(text, sizeof(text),
                     "Room %s is already in use on relay %s:%u. Wait for that host to leave, or pick a new room "
                     "code.",
                     roomText, m->relayServer, (unsigned) m->relayPort);
            CoopMenu_Fail(m, text);
            return;
        }
        if (state == COOP_RELAY_HOST_FULL) {
            snprintf(text, sizeof(text),
                     "The relay %s:%u is full. Try again later, or use another relay server.", m->relayServer,
                     (unsigned) m->relayPort);
            CoopMenu_Fail(m, text);
            return;
        }
        if (state == COOP_RELAY_HOST_BLOCKED) {
            snprintf(text, sizeof(text),
                     "Room %s is blocked on relay %s:%u. Pick a new room code, or ask the relay admin to unblock it.",
                     roomText, m->relayServer, (unsigned) m->relayPort);
            CoopMenu_Fail(m, text);
            return;
        }
    }
    if ((m->phase != COOP_MENU_CONNECTING && m->phase != COOP_MENU_JOINED) ||
        m->backend->relayJoinState == NULL) {
        return;
    }
    state = m->backend->relayJoinState(m->relayTransport);
    if (m->rejoining && m->phase == COOP_MENU_CONNECTING) {
        if (state == COOP_RELAY_JOIN_CLOSED) {
            snprintf(text, sizeof(text), "Could not come back to room %s. The host closed the room.", roomText);
            CoopMenu_Fail(m, text);
        } else if (state == COOP_RELAY_JOIN_NO_ROOM) {
            // A relay that restarted or a host that has not sent its next HOST_REGISTER yet: keep trying until the
            // rejoin wait ends.
            Menu_Say(m, "Room %s is not open yet. Waiting for the host to come back on relay %s:%u.", roomText,
                     m->relayServer, (unsigned) m->relayPort);
        } else if (state == COOP_RELAY_JOIN_FULL) {
            Menu_Say(m, "Room %s is full. Waiting for a place to open up.", roomText);
        }
        return;
    }
    if (m->phase == COOP_MENU_CONNECTING) {
        if (state == COOP_RELAY_JOIN_NO_ROOM) {
            snprintf(text, sizeof(text),
                     "Room %s was not found on relay %s:%u. Check the room code, or ask the host to open the room.",
                     roomText, m->relayServer, (unsigned) m->relayPort);
            CoopMenu_Fail(m, text);
        } else if (state == COOP_RELAY_JOIN_FULL) {
            snprintf(text, sizeof(text),
                     "Room %s is full on relay %s:%u. Try again when a player leaves.", roomText, m->relayServer,
                     (unsigned) m->relayPort);
            CoopMenu_Fail(m, text);
        } else if (state == COOP_RELAY_JOIN_CLOSED) {
            snprintf(text, sizeof(text), "The host closed room %s.", roomText);
            CoopMenu_Fail(m, text);
        }
    } else if (state == COOP_RELAY_JOIN_CLOSED) {
        snprintf(text, sizeof(text),
                 "The host closed room %s. Click Host this room to open it again, or join a new room.", roomText);
        CoopMenu_Fail(m, text);
    } else if (state == COOP_RELAY_JOIN_NO_ROOM) {
        snprintf(text, sizeof(text),
                 "Room %s is no longer on relay %s:%u. The host may have left. Click Host this room to open it again.",
                 roomText, m->relayServer, (unsigned) m->relayPort);
        CoopMenu_Fail(m, text);
    }
}

// What the player reads for an Open Net room state that is not PENDING or READY.
static void OpenNet_ErrorText(const CoopMenu* m, int state, char* out, size_t size) {
    char roomText[COOP_MENU_OPENNET_ROOM_SIZE] = "";

    OpenNet_RoomText(m, roomText, sizeof(roomText));
    switch (state) {
        case COOP_OPENNET_NOT_FOUND:
            snprintf(out, size,
                     "Room %s was not found on Open Net server %s:%u. Check the room code, or ask the host to open "
                     "the room.",
                     roomText, m->openNetServer, (unsigned) m->openNetPort);
            break;
        case COOP_OPENNET_FULL:
            snprintf(out, size,
                     "Room %s is full on Open Net server %s:%u. Try again when a player leaves.", roomText,
                     m->openNetServer, (unsigned) m->openNetPort);
            break;
        case COOP_OPENNET_CLOSED:
            snprintf(out, size, "The host closed Open Net room %s.", roomText);
            break;
        case COOP_OPENNET_KICKED:
            snprintf(out, size, "You were removed from Open Net room %s.", roomText);
            break;
        case COOP_OPENNET_INCOMPATIBLE:
            snprintf(out, size,
                     "The Open Net room is incompatible with this build. Make sure both players use the same game "
                     "build and open-net room kit version.");
            break;
        case COOP_OPENNET_NAME_TAKEN:
            snprintf(out, size,
                     "That player name is already in use on the Open Net server. Set another name in Settings, then "
                     "try again.");
            break;
        case COOP_OPENNET_SERVER:
            snprintf(out, size,
                     "Could not connect to Open Net server %s:%u. Check the server address and that the open-net "
                     "server is running.",
                     m->openNetServer, (unsigned) m->openNetPort);
            break;
        case COOP_OPENNET_TIMEOUT:
            snprintf(out, size, "The Open Net server %s:%u did not answer in time. Check the address and try again.",
                     m->openNetServer, (unsigned) m->openNetPort);
            break;
        case COOP_OPENNET_NO_RELAY:
            snprintf(out, size, "The Open Net server %s:%u has no relay. Start the open-net server with -relay.",
                     m->openNetServer, (unsigned) m->openNetPort);
            break;
        case COOP_OPENNET_NO_CODE:
            snprintf(out, size,
                     "The Open Net server did not give the room an invite code. Use an open-net server with the room "
                     "kit, started with -relay.");
            break;
        case COOP_OPENNET_REFUSED:
            snprintf(out, size,
                     "The Open Net server refused the request. Check that it is an open-net server with the room kit "
                     "and try again.");
            break;
        case COOP_OPENNET_ARG:
            snprintf(out, size, "The Open Net room settings are not valid. Check the server address and room code.");
            break;
        case COOP_OPENNET_SYSTEM:
            snprintf(out, size, "Could not open a network connection for Open Net. Check your firewall and network.");
            break;
        default:
            snprintf(out, size, "The Open Net session could not start.");
            break;
    }
}

// The Open Net room kit reports its state: show the host's room code as soon as the server gives it, and stop a room
// that failed or lost its host with a line that says why, before the session's own time-out.
static void Menu_CheckOpenNet(CoopMenu* m) {
    char text[COOP_SESSION_TEXT];
    int state;

    if (!m->openNet || m->session == NULL || m->openNetTransport == NULL || m->backend->openNetState == NULL) {
        return;
    }
    state = m->backend->openNetState(m->openNetTransport);
    if (state == COOP_OPENNET_PENDING) {
        return;
    }
    if (m->phase == COOP_MENU_HOSTING) {
        if (state == COOP_OPENNET_READY) {
            if (m->openNetRoom[0] == '\0') {
                const char* code = m->backend->openNetRoom != NULL ? m->backend->openNetRoom(m->openNetTransport) : NULL;

                if (m->openNetPublic) {
                    char room[COOP_MENU_OPENNET_ROOM_SIZE];

                    if (code == NULL || !OpenNet_RoomIdRead(code, room)) {
                        OpenNet_ErrorText(m, COOP_OPENNET_NO_CODE, text, sizeof(text));
                        CoopMenu_Fail(m, text);
                        return;
                    }
                    snprintf(m->openNetRoom, sizeof(m->openNetRoom), "%s", room);
                } else {
                    char room[COOP_OPENNET_CODE_LEN + 1];

                    if (code == NULL || !CoopOpenNet_NormalizeCode(code, room)) {
                        OpenNet_ErrorText(m, COOP_OPENNET_NO_CODE, text, sizeof(text));
                        CoopMenu_Fail(m, text);
                        return;
                    }
                    snprintf(m->openNetRoom, sizeof(m->openNetRoom), "%s", room);
                }
            }
            return;
        }
        OpenNet_ErrorText(m, state, text, sizeof(text));
        CoopMenu_Fail(m, text);
        return;
    }
    if (m->phase != COOP_MENU_CONNECTING && m->phase != COOP_MENU_JOINED) {
        return;
    }
    if (state == COOP_OPENNET_READY) {
        return;
    }
    if (m->rejoining && m->phase == COOP_MENU_CONNECTING) {
        if (state == COOP_OPENNET_NOT_FOUND) {
            char roomText[COOP_MENU_OPENNET_ROOM_SIZE];

            OpenNet_RoomText(m, roomText, sizeof(roomText));
            Menu_Say(m, "Room %s is not open on Open Net server %s:%u yet. Waiting for the host to come back.",
                     roomText, m->openNetServer, (unsigned) m->openNetPort);
            return;
        }
        if (state == COOP_OPENNET_FULL) {
            char roomText[COOP_MENU_OPENNET_ROOM_SIZE];

            OpenNet_RoomText(m, roomText, sizeof(roomText));
            Menu_Say(m, "Room %s is full. Waiting for a place to open up.", roomText);
            return;
        }
        if (state == COOP_OPENNET_NAME_TAKEN) {
            // The server keeps a dropped member's name until its own time-out; wait for it instead of ending rejoin.
            Menu_Say(m,
                     "Your player name is still in use on Open Net server %s:%u. Waiting for the old connection to "
                     "clear. If it stays, change your name in Settings and join again.",
                     m->openNetServer, (unsigned) m->openNetPort);
            return;
        }
        if (state == COOP_OPENNET_SERVER || state == COOP_OPENNET_TIMEOUT || state == COOP_OPENNET_NO_RELAY) {
            Menu_Say(m, "Open Net server %s:%u is not ready. Waiting to try again.", m->openNetServer,
                     (unsigned) m->openNetPort);
            return;
        }
        OpenNet_ErrorText(m, state, text, sizeof(text));
        CoopMenu_Fail(m, text);
        return;
    }
    if (m->phase == COOP_MENU_JOINED && m->levelStarted && state == COOP_OPENNET_SERVER) {
        // Let the session's own time-out start a rejoin at once; the room kit cannot carry data until the server is back.
        Menu_Say(m, "Lost the connection to Open Net server %s:%u. Trying to come back.", m->openNetServer,
                 (unsigned) m->openNetPort);
        return;
    }
    OpenNet_ErrorText(m, state, text, sizeof(text));
    CoopMenu_Fail(m, text);
}

// One idle tick with Steam OK: a pending +connect_lobby lobby is joined (or a friend's request is polled), and a
// host it names is joined; the window comes up for the join or for why it failed, once.
static void Menu_SteamIdle(CoopMenu* m, uint32_t nowMs) {
    char hostId[COOP_MENU_STEAM_ID_SIZE] = "";
    char why[COOP_MENU_LINE_SIZE] = "";
    int request;

    if (m->steamLobby[0] != '\0') {
        if (m->backend->steamJoinLobby != NULL) {
            request = m->backend->steamJoinLobby(m->steamLobby, hostId, sizeof(hostId), why, sizeof(why));
        } else {
            request = 2;
            snprintf(why, sizeof(why), "%s", "This build cannot join Steam lobbies.");
        }
        if (request != 0) {
            m->steamLobby[0] = '\0';
        }
    } else {
        request = m->backend->steamJoinRequest(hostId, sizeof(hostId), why, sizeof(why));
    }
    if ((request == 1) || (request == 2)) {
        m->eyes = true;
    }
    if (request == 1) {
        char server[COOP_OPENNET_SERVER_MAX + 16] = "";
        char room[COOP_MENU_OPENNET_ROOM_SIZE] = "";
        uint16_t port = 0;

        // Open Net via Steam invite handoff (follow-up item 2): the friend's Steam lobby carried the Open Net server
        // and room while the friend hosts a public Open Net room. Join that room instead of a Steam session.
        if ((m->backend->steamHandoff != NULL) &&
            m->backend->steamHandoff(server, COOP_OPENNET_SERVER_MAX, &port, room, sizeof(room)) && room[0] != '\0') {
            char serverText[COOP_OPENNET_SERVER_MAX + 16];

            if (port != 0) {
                snprintf(serverText, sizeof(serverText), "%s:%u", server, (unsigned) port);
            } else {
                snprintf(serverText, sizeof(serverText), "%s", server);
            }
            if (!CoopMenu_JoinOpenNetRoom(m, serverText, room, nowMs)) {
                m->eyes = true;
            }
        } else {
            CoopMenu_JoinSteam(m, hostId, nowMs);
        }
    } else if (request == 2) {
        Menu_Say(m, "Could not join your friend's Steam game.%s%s", why[0] != '\0' ? " " : "", why);
    }
}

// Follow-up item 9: note when each room slot last changed (presence, character, ready flag, name), for the AFK hint.
static void Menu_TrackActivity(CoopMenu* m, uint32_t nowMs) {
    const CoopRoster* roster = (m->session != NULL) ? CoopSession_Roster(m->session) : NULL;
    const CoopSessionNames* names = (m->session != NULL) ? CoopSession_Names(m->session) : NULL;
    int i;

    for (i = 0; i < COOP_SESSION_PLAYERS; i++) {
        bool present = (roster != NULL) && (roster->character[i] != COOP_CHARACTER_NO_PLAYER);
        const char* name;
        uint8_t character;
        bool ready;

        if (!present) {
            m->trackSeen[i] = false;
            continue;
        }
        character = roster->character[i];
        ready = CoopSession_Ready(m->session, i);
        name = (names != NULL) ? names->name[i] : "";
        if (!m->trackSeen[i] || (m->trackCharacter[i] != character) || (m->trackReady[i] != ready) ||
            (strcmp(m->trackName[i], name) != 0)) {
            m->trackSeen[i] = true;
            m->trackCharacter[i] = character;
            m->trackReady[i] = ready;
            snprintf(m->trackName[i], sizeof(m->trackName[i]), "%s", name);
            m->trackChangedAt[i] = nowMs;
        }
    }
}

void CoopMenu_Tick(CoopMenu* m, uint32_t nowMs) {
    CoopSessionEvent ev;

    m->nowMs = nowMs;
    while (m->session != NULL && CoopSession_Poll(m->session, nowMs, &ev)) {
        Menu_OnEvent(m, &ev);
    }
    if (m->session != NULL) {
        Menu_CheckRelay(m);
    }
    if (m->session != NULL) {
        Menu_CheckOpenNet(m);
    }
    if (m->session != NULL) {
        Menu_Names(m);
    }
    Menu_TrackActivity(m, nowMs);
    if (m->steam && (m->backend->steamPresence != NULL)) {
        bool hosting = m->phase == COOP_MENU_HOSTING;
        bool in = hosting || (m->phase == COOP_MENU_JOINED);

        m->backend->steamPresence(hosting, in ? Menu_Players(m) : 0);
    }
    if (m->backend->steamOpenNetPresence != NULL) {
        if (m->openNet && m->openNetPublic && (m->phase == COOP_MENU_HOSTING) && (m->openNetRoom[0] != '\0')) {
            m->backend->steamOpenNetPresence(m->openNetServer, m->openNetPort, m->openNetRoom);
        } else {
            m->backend->steamOpenNetPresence(NULL, 0, "");
        }
    }
    if ((m->backend->steamFriends != NULL) && (m->steamInfo.state == COOP_MENU_STEAM_OK) &&
        ((m->steamFriendsAt == 0) || ((uint32_t) (nowMs - m->steamFriendsAt) >= 1000))) {
        CoopMenu_RefreshSteamFriends(m);
    }
    // A friend asked through Steam to play (the friends list's "Join game", or an accepted Steam invite), or Steam
    // started this game with +connect_lobby (a friend's "Join game" while the game was not running): the Steam
    // backend joined the friend's lobby and named its host. Only when nothing is open. The first tick asks Steam by
    // itself, so a request reaches a game whose Co-op window was never opened (the game must be running when the friend
    // asks); an answer other than OK is not asked again here, the player asks in the window. A request brings the
    // window up by itself (CoopMenu_WantsEyes), whether the join works or fails; a pending +connect_lobby lobby with
    // Steam not OK brings the window up once to show why, and stays pending.
    if ((m->phase == COOP_MENU_IDLE) && ((m->backend->steamJoinRequest != NULL) || (m->steamLobby[0] != '\0'))) {
        if (Menu_HasSteam(m) && (m->steamInfo.state == COOP_MENU_STEAM_UNCHECKED)) {
            CoopMenu_CheckSteam(m);
        }
        if (m->steamInfo.state == COOP_MENU_STEAM_OK) {
            Menu_SteamIdle(m, nowMs);
        } else if ((m->steamLobby[0] != '\0') && !m->steamLobbyShown) {
            // A friend's "Join game" started this game, but Steam cannot be used: show the window with the reason.
            m->steamLobbyShown = true;
            m->eyes = true;
        }
    }
}

// A host measures the round trip to each client, a client only the one to the host.
static int View_PingPeer(const CoopMenu* m, int player) {
    if (m->phase == COOP_MENU_HOSTING) {
        return player > 0 ? player - 1 : -1;
    }
    return player == 0 ? 0 : -1;
}

static void View_Player(const CoopMenu* m, const CoopRoster* roster, int player, CoopMenuPlayer* out) {
    const char* name;
    const char* typed = CoopSession_Names(m->session)->name[player];
    int partner = CoopSession_Partner(m->session, player);
    const char* you = ((player == m->self) || (partner == m->self)) ? " (you)" : "";
    char who[64];
    char ping[32] = "";
    char ship[32] = "";
    char ready[32] = "";
    int peer = View_PingPeer(m, player);

    out->character = roster->character[player];
    out->present = out->character != COOP_CHARACTER_NO_PLAYER;
    out->partner = (int8_t) partner;
    out->ready = out->present && CoopSession_Ready(m->session, player);
    if (!out->present) {
        return;
    }
    if (partner >= 0) {
        int lo = (player < partner) ? player : partner;
        int hi = (player < partner) ? partner : player;

        snprintf(who, sizeof(who), "Players %d and %d%s", lo + 1, hi + 1, you);
    } else {
        snprintf(who, sizeof(who), "Player %d%s", player + 1, you);
    }
    if (CoopMenu_ReadyCheck(m)) {
        snprintf(ready, sizeof(ready), ", %s", out->ready ? "ready" : "not ready");
    }
    out->ship = CoopSession_Ships(m->session)->scheme[player];
    if (out->ship != COOP_SHIP_SCHEME_DEFAULT && out->ship < COOP_SHIP_SCHEME_COUNT) {
        snprintf(ship, sizeof(ship), " - %s", CoopShipColor_Name(out->ship));
    }
    snprintf(out->name, sizeof(out->name), "%s", typed);
    name = out->character == COOP_CHARACTER_UNPICKED ? "no character yet" : CoopSession_CharacterName(out->character);
    if (peer >= 0) {
        CoopNetStats stats;

        // The transport gives 0 until the first pong.
        out->hasPing = CoopSession_Stats(m->session, peer, &stats) && stats.rttMs != 0;
        if (out->hasPing) {
            out->pingMs = stats.rttMs;
            snprintf(ping, sizeof(ping), ", ping %u ms", (unsigned) stats.rttMs);
        } else {
            snprintf(ping, sizeof(ping), ", ping not measured yet");
        }
    }
    if (typed[0] != '\0') {
        snprintf(out->text, sizeof(out->text), "%s: %s, %s%s%s%s", who, typed, name, ship, ping, ready);
    } else {
        snprintf(out->text, sizeof(out->text), "%s: %s%s%s%s", who, name, ship, ping, ready);
    }
}

static void View_Choice(const CoopMenu* m, const CoopRoster* roster, int32_t local, uint8_t character,
                        CoopMenuChoice* out) {
    const char* name = CoopSession_CharacterName(character);
    int holder = Roster_Holder(roster, character);
    int32_t own = (m->session != NULL) ? CoopSession_SelfSeat(m->session, local) : -1;
    uint8_t pending = (local == 0) ? m->pendingPick : m->pendingPick2;

    out->character = character;
    out->enabled = Menu_CanPickSeat(m, roster, local, character);
    if (character == pending) {
        snprintf(out->label, sizeof(out->label), "%s (asking the host)", name);
    } else if (holder == own) {
        snprintf(out->label, sizeof(out->label), "%s (you)", name);
    } else if (holder >= 0) {
        snprintf(out->label, sizeof(out->label), "%s (player %d)", name, holder + 1);
    } else {
        snprintf(out->label, sizeof(out->label), "%s", name);
    }
}

void CoopMenu_View(const CoopMenu* m, CoopMenuView* out) {
    const CoopRoster* roster = m->session != NULL ? CoopSession_Roster(m->session) : NULL;
    char roomText[COOP_RELAY_CODE_TEXT_SIZE] = "";
    int players = 0;
    int i;

    memset(out, 0, sizeof(*out));
    out->phase = m->phase;
    out->inLobby = (m->session != NULL) && !m->levelStarted;
    out->self = m->self;
    out->self2 = (uint8_t) ((m->session != NULL) ? CoopSession_SelfSeat(m->session, 1) : -1);
    out->splitJoin = m->splitJoin;
    out->shipScheme = (m->shipScheme < COOP_SHIP_SCHEME_COUNT) ? m->shipScheme : COOP_SHIP_SCHEME_DEFAULT;
    out->shipScheme2 = (m->shipScheme2 < COOP_SHIP_SCHEME_COUNT) ? m->shipScheme2 : COOP_SHIP_SCHEME_DEFAULT;
    snprintf(out->joinCode, sizeof(out->joinCode), "%s", m->joinCode);
    out->spectatorJoin = m->spectatorJoin;
    out->canRehost = (m->phase == COOP_MENU_IDLE) && (m->lastRelayRoom[0] != '\0');
    if (out->canRehost) {
        CoopRelay_FormatCode(m->lastRelayRoom, out->rehostRoom);
    } else {
        out->rehostRoom[0] = '\0';
    }
    snprintf(out->message, sizeof(out->message), "%s", m->message);
    if (m->relay && m->phase != COOP_MENU_IDLE) {
        CoopRelay_FormatCode(m->room, roomText);
        out->relay = true;
        snprintf(out->room, sizeof(out->room), "%s", roomText);
        snprintf(out->invite, sizeof(out->invite), "Join my Starship Co-op room %s on relay %s:%u", roomText,
                 m->relayServer, (unsigned) m->relayPort);
    } else if (m->openNet && m->phase != COOP_MENU_IDLE) {
        OpenNet_RoomText(m, roomText, sizeof(roomText));
        out->openNet = true;
        out->openNetPublic = m->openNetPublic;
        snprintf(out->room, sizeof(out->room), "%s", roomText);
        if (roomText[0] != '\0') {
            if (m->openNetPublic) {
                snprintf(out->invite, sizeof(out->invite),
                         "Join my Starship Co-op public room %s on Open Net server %s:%u (no password)", roomText,
                         m->openNetServer, (unsigned) m->openNetPort);
            } else {
                snprintf(out->invite, sizeof(out->invite), "Join my Starship Co-op room %s on Open Net server %s:%u",
                         roomText, m->openNetServer, (unsigned) m->openNetPort);
            }
        }
    } else if (m->steam && (m->phase == COOP_MENU_HOSTING) && (m->steamInfo.state == COOP_MENU_STEAM_OK) &&
               (m->steamInfo.id[0] != '\0')) {
        if (m->steamInfo.name[0] != '\0') {
            snprintf(out->invite, sizeof(out->invite),
                     "Join my Starship Co-op game on Steam. My Steam name is %s, Steam ID %s.", m->steamInfo.name,
                     m->steamInfo.id);
        } else {
            snprintf(out->invite, sizeof(out->invite), "Join my Starship Co-op game on Steam. My Steam ID is %s.",
                     m->steamInfo.id);
        }
    }
    out->steam = m->steam && (m->phase != COOP_MENU_IDLE);
    out->steamSupport = Menu_HasSteam(m);
    out->steamFriends = Menu_HasSteamFriends(m);
    out->steamState = COOP_MENU_STEAM_UNCHECKED;
    if (out->steamSupport) {
        out->steamState = m->steamInfo.state;
        if ((m->steamInfo.state == COOP_MENU_STEAM_OK) && (m->steamInfo.id[0] != '\0')) {
            snprintf(out->steamId, sizeof(out->steamId), "%s", m->steamInfo.id);
            snprintf(out->steamName, sizeof(out->steamName), "%s", m->steamInfo.name);
        }
        Steam_Text(&m->steamInfo, out->steamText, sizeof(out->steamText));
    } else {
        snprintf(out->steamText, sizeof(out->steamText), "This build has no Steam support.");
    }
    out->readyCheck = CoopMenu_ReadyCheck(m);
    out->selfReady = CoopMenu_IsReady(m);
    if (roster != NULL) {
        uint32_t speaking = (m->backend->voiceSpeaking != NULL) ? m->backend->voiceSpeaking() : 0;

        for (i = 0; i < COOP_SESSION_PLAYERS; i++) {
            bool afk;

            View_Player(m, roster, i, &out->players[i]);
            out->players[i].speaking = out->players[i].present && ((speaking & (1u << i)) != 0);
            afk = out->readyCheck && out->players[i].present && !out->players[i].ready && m->trackSeen[i] &&
                  ((uint32_t) (m->nowMs - m->trackChangedAt[i]) >= MENU_AFK_MS);
            out->players[i].afk = afk;
            if (afk) {
                char line[COOP_MENU_LINE_SIZE];

                snprintf(line, sizeof(line), "%s, may be AFK", out->players[i].text);
                snprintf(out->players[i].text, sizeof(out->players[i].text), "%s", line);
            }
            players += out->players[i].present;
        }
    }
    out->canRandomPick = false;
    if ((m->session != NULL) && !m->levelStarted && (roster != NULL)) {
        if (m->phase == COOP_MENU_HOSTING) {
            for (i = 1; i < COOP_SESSION_PLAYERS; i++) {
                if (roster->character[i] == COOP_CHARACTER_UNPICKED) {
                    out->canRandomPick = true;
                }
            }
        } else if (m->phase == COOP_MENU_JOINED) {
            int32_t local;

            for (local = 0; local < CoopSession_SelfCount(m->session); local++) {
                int seat = CoopSession_SelfSeat(m->session, local);

                if ((seat >= 0) && (roster->character[seat] == COOP_CHARACTER_UNPICKED)) {
                    out->canRandomPick = true;
                }
            }
        }
    }
    out->balanceCoop = m->balanceCoop;
    out->maxPlayers = m->maxPlayers;
    out->lateJoin = m->lateJoin;
    out->roomClosed = m->roomClosed;
    out->serverMode = m->backend->steamFriends != NULL;
    out->steamFriendCount = m->steamFriendCount;
    if (m->steamFriendCount > 0) {
        memcpy(out->steamFriendList, m->steamFriends, sizeof(out->steamFriendList));
    }
    if (m->phase == COOP_MENU_JOINED && !m->levelStarted && roster != NULL &&
        !CoopSession_IsSpectator(m->session)) {
        out->showChoices = true;
        for (i = 0; i < COOP_MENU_CHOICES; i++) {
            View_Choice(m, roster, 0, sChoices[i], &out->choices[i]);
        }
        if (CoopSession_SelfCount(m->session) == 2) {
            out->showChoices2 = true;
            for (i = 0; i < COOP_MENU_CHOICES; i++) {
                View_Choice(m, roster, 1, sChoices[i], &out->choices2[i]);
            }
        }
    }
    out->showStart = m->phase == COOP_MENU_HOSTING && !m->levelStarted;
    out->canStart = Menu_CanStart(m);
    if (out->canStart) {
        snprintf(out->startLabel, sizeof(out->startLabel), "Start the level");
    } else if ((m->session != NULL) && !CoopSession_CanStart(m->session)) {
        snprintf(out->startLabel, sizeof(out->startLabel), "Start the level (every player has to choose first)");
    } else {
        snprintf(out->startLabel, sizeof(out->startLabel), "Start the level (waiting for every player to be ready)");
    }
    out->rejoining = m->rejoining;
    out->recovering = m->recovering;
    if (m->levelStarted) {
        int32_t player = 0;
        uint32_t waited = m->backend->waiting(&player);

        if (m->rejoining) {
            uint32_t wait = Menu_Resumes(m) ? COOP_SESSION_RESUME_MS : COOP_SESSION_REJOIN_MS;
            uint32_t elapsed = m->nowMs - m->lostAt;
            unsigned left = (elapsed >= wait) ? 0 : (unsigned) ((wait - elapsed + 999) / 1000);

            out->rejoinSecondsLeft = left;
            snprintf(out->level, sizeof(out->level), "Trying to come back to the host (%u s left).", left);
        } else if (m->recovering) {
            snprintf(out->level, sizeof(out->level), "Waiting for the level to start again.");
        } else if (waited != 0) {
            out->waiting = true;
            out->waitingPlayer = (uint8_t) ((player >= 0) ? player : 0);
            out->waitingSeconds = waited / 1000;
            if (out->waitingSeconds >= MENU_WAIT_AFK_SECONDS) {
                snprintf(out->level, sizeof(out->level), "Waiting for player %d (%u s, may be AFK).", (int) player + 1,
                         (unsigned) (waited / 1000));
            } else {
                snprintf(out->level, sizeof(out->level), "Waiting for player %d (%u s).", (int) player + 1,
                         (unsigned) (waited / 1000));
            }
        } else {
            snprintf(out->level, sizeof(out->level), "The level has started.");
        }
    } else if (m->phase == COOP_MENU_JOINED) {
        snprintf(out->level, sizeof(out->level), "Waiting for the host to start the level.");
    }

    switch (m->phase) {
        case COOP_MENU_IDLE:
            snprintf(out->status, sizeof(out->status), "Not in a session.");
            break;
        case COOP_MENU_HOSTING:
            if (m->relay) {
                bool ready = (m->backend->relayReady == NULL) || (m->relayTransport == NULL) ||
                             m->backend->relayReady(m->relayTransport);

                if (ready) {
                    snprintf(out->status, sizeof(out->status),
                             "Hosting room %s via relay %s:%u, %d of %d players.", roomText, m->relayServer,
                             (unsigned) m->relayPort, players, CoopSession_MaxPlayers(m->session));
                } else {
                    snprintf(out->status, sizeof(out->status),
                             "Waiting for the relay server %s:%u to answer (room %s)...", m->relayServer,
                             (unsigned) m->relayPort, roomText);
                }
            } else if (m->openNet) {
                bool ready = (m->backend->openNetState == NULL) || (m->openNetTransport == NULL) ||
                             (m->backend->openNetState(m->openNetTransport) == COOP_OPENNET_READY);

                if (ready && m->openNetRoom[0] != '\0') {
                    snprintf(out->status, sizeof(out->status),
                             "Hosting %sroom %s via Open Net server %s:%u, %d of %d players.",
                             m->openNetPublic ? "public " : "", roomText, m->openNetServer,
                             (unsigned) m->openNetPort, players, CoopSession_MaxPlayers(m->session));
                } else {
                    snprintf(out->status, sizeof(out->status),
                             "Waiting for Open Net server %s:%u to create the room...", m->openNetServer,
                             (unsigned) m->openNetPort);
                }
            } else if (m->steam) {
                snprintf(out->status, sizeof(out->status), "Hosting on Steam, %d of %d players.", players,
                         CoopSession_MaxPlayers(m->session));
            } else {
                snprintf(out->status, sizeof(out->status), "Hosting on port %u, %d of %d players.",
                         (unsigned) m->port, players, CoopSession_MaxPlayers(m->session));
            }
            break;
        case COOP_MENU_CONNECTING:
            if (m->relay) {
                snprintf(out->status, sizeof(out->status), "%s room %s via relay %s:%u...",
                         m->rejoining ? "Coming back to" : "Connecting to", roomText, m->relayServer,
                         (unsigned) m->relayPort);
            } else if (m->openNet) {
                snprintf(out->status, sizeof(out->status), "%s room %s via Open Net server %s:%u...",
                         m->rejoining ? "Coming back to" : "Connecting to", roomText, m->openNetServer,
                         (unsigned) m->openNetPort);
            } else if (m->steam) {
                if (m->steamHostName[0] != '\0') {
                    snprintf(out->status, sizeof(out->status), "%s %s over Steam...",
                             m->rejoining ? "Coming back to" : "Connecting to", m->steamHostName);
                } else {
                    snprintf(out->status, sizeof(out->status), "%s Steam ID %s...",
                             m->rejoining ? "Coming back to" : "Connecting to", m->steamHostId);
                }
            } else {
                snprintf(out->status, sizeof(out->status), "%s %s:%u...",
                         m->rejoining ? "Coming back to" : "Connecting to", m->address, (unsigned) m->port);
            }
            break;
        case COOP_MENU_JOINED:
            if ((m->session != NULL) && CoopSession_IsSpectator(m->session)) {
                if (m->relay) {
                    snprintf(out->status, sizeof(out->status),
                             "Watching room %s via relay %s:%u as a spectator.", roomText, m->relayServer,
                             (unsigned) m->relayPort);
                } else if (m->openNet) {
                    snprintf(out->status, sizeof(out->status),
                             "Watching room %s via Open Net server %s:%u as a spectator.", roomText, m->openNetServer,
                             (unsigned) m->openNetPort);
                } else if (m->steam) {
                    snprintf(out->status, sizeof(out->status), "Watching the session via Steam as a spectator.");
                } else {
                    snprintf(out->status, sizeof(out->status), "Watching the session at %s:%u as a spectator.",
                             m->address, (unsigned) m->port);
                }
            } else if (m->relay) {
                snprintf(out->status, sizeof(out->status),
                         "In the session via relay %s:%u as player %d (room %s).", m->relayServer,
                         (unsigned) m->relayPort, m->self + 1, roomText);
            } else if (m->openNet) {
                snprintf(out->status, sizeof(out->status),
                         "In the session via Open Net server %s:%u as player %d (room %s).", m->openNetServer,
                         (unsigned) m->openNetPort, m->self + 1, roomText);
            } else if (m->steam) {
                snprintf(out->status, sizeof(out->status), "In the session via Steam as player %d.", m->self + 1);
            } else {
                snprintf(out->status, sizeof(out->status), "In the session at %s:%u as player %d.", m->address,
                         (unsigned) m->port, m->self + 1);
            }
            break;
    }
}

bool CoopMenu_RankLine(const uint8_t row[COOP_MENU_RANK_ROW_SIZE], char* out, size_t cap) {
    char name[4];
    uint32_t medal;
    int n = 0;
    int i;
    int medals = 0;

    if ((out == NULL) || (cap == 0)) {
        return false;
    }
    out[0] = '\0';
    if (row == NULL) {
        return false;
    }
    for (i = 0; i < COOP_MENU_RANK_ROW_SIZE; i++) {
        if (row[i] != 0) {
            break;
        }
    }
    if (i == COOP_MENU_RANK_ROW_SIZE) {
        return false; // an empty row
    }
    for (i = 0; i < 3; i++) {
        uint8_t c = row[i];

        if ((c == 0) && (n == 0)) {
            name[n++] = '?';
        } else if ((c >= 32) && (c < 127)) {
            name[n++] = (char) c;
        } else if (n > 0) {
            break;
        } else {
            name[n++] = '?';
        }
    }
    name[n] = '\0';
    medal = (uint32_t) row[5] | ((uint32_t) row[6] << 8);
    for (i = 0; i < 16; i++) {
        medals += (int) ((medal >> i) & 1u);
    }
    snprintf(out, cap, "%.3s  route %u  lives %u  medals %d", name, (unsigned) row[3], (unsigned) row[4], medals);
    return true;
}

#endif
