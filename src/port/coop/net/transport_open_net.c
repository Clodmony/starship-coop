// Open Net transport over the undecuple/open-net room kit (see transport_open_net.h and open_net/). The room kit gives
// us per-member unreliable datagrams, punching and relay fallback; CoopNetCore still runs our own connection and
// reliability protocol on top, and the session handshake and checks are unchanged.

#ifdef USE_NETWORKING

#include "transport_open_net.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL2/SDL.h>
#include <SDL2/SDL_net.h>

#include "net_core.h"
#include "open_net/psnr_room.h"

#define MAX_RECEIVES_PER_PUMP 256
// The longest one call may wait while the room kit connects, so a game frame is not held up.
#define OPENNET_POLL_MS 4
// Shorter than COOP_MENU_TIMEOUT_MS (10000), so a room failure is reported before the session's own time-out.
#define OPENNET_ROOM_TIMEOUT_MS 8000
// A 12-byte title id, as the room kit expects.
#define OPENNET_TITLE "STARFOX_0001"
// The client's opaque CoopNetAddr for the host. Host datagrams arrive with this address; member ids are small numbers.
#define OPENNET_CLIENT_HOST_ADDR UINT64_C(0x4F50454E4E4554) // "OPENNET"
static const char kCodeSymbols[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";

typedef struct {
    CoopTransport base;
    CoopNetCore* core;
    psnr_room_kit* room;
    bool host;
    bool publicRoom; // host: a public room with no invite code
    bool ownerKnown;
    uint16_t ownerId; // the member that owns the room: the game host
    bool closed;      // the host left the room, or this host lost ownership
    bool incompatible;
    bool connectingStarted; // the handshake time-out was restarted once the room was ready
    uint8_t rxBuf[COOP_NET_MAX_DATAGRAM + 1]; // one byte more than a datagram may have, like transport_sdlnet.c
    char roomText[COOP_OPENNET_ROOM_TEXT_MAX]; // invite code, or decimal room ID for a public room
} OpenNetTransport;

static unsigned sFallbackName;

bool CoopOpenNet_NormalizeCode(const char* text, char out[COOP_OPENNET_CODE_LEN + 1]) {
    int n = 0;
    const char* p;

    if (text == NULL || out == NULL) {
        return false;
    }
    for (p = text; *p != '\0'; p++) {
        unsigned char c = (unsigned char) *p;

        if (c == '-' || c == ' ' || c == '\t') {
            continue;
        }
        if (c >= 'a' && c <= 'z') {
            c = (unsigned char) (c - 'a' + 'A');
        }
        if (c == 'O') {
            c = '0';
        } else if (c == 'I' || c == 'L') {
            c = '1';
        }
        if (strchr(kCodeSymbols, (int) c) == NULL || n >= COOP_OPENNET_CODE_LEN) {
            return false;
        }
        out[n++] = (char) c;
    }
    if (n != COOP_OPENNET_CODE_LEN) {
        return false;
    }
    out[n] = '\0';
    return true;
}

void CoopOpenNet_FormatCode(const char* code, char out[COOP_OPENNET_CODE_TEXT_SIZE]) {
    int i;

    if (out == NULL) {
        return;
    }
    out[0] = '\0';
    if (code == NULL || (int) strlen(code) != COOP_OPENNET_CODE_LEN) {
        return;
    }
    for (i = 0; i < COOP_OPENNET_CODE_LEN; i++) {
        if (strchr(kCodeSymbols, (int) (unsigned char) code[i]) == NULL) {
            return;
        }
    }
    memcpy(out, code, 4);
    out[4] = '-';
    memcpy(out + 5, code + 4, 4);
    out[COOP_OPENNET_CODE_TEXT_SIZE - 1] = '\0';
}

bool CoopOpenNet_ParseServer(const char* text, char* host, size_t hostSize, uint16_t* port) {
    const char* start;
    const char* end;
    const char* colon = NULL;
    const char* p;
    unsigned long value = 0;
    size_t len;

    if (text == NULL || host == NULL || hostSize == 0 || port == NULL) {
        return false;
    }
    start = text;
    while (*start == ' ' || *start == '\t') {
        start++;
    }
    end = start + strlen(start);
    while (end > start && (end[-1] == ' ' || end[-1] == '\t')) {
        end--;
    }
    if (end == start) {
        return false;
    }
    for (p = start; p < end; p++) {
        if (*p == ':') {
            if (colon != NULL) {
                return false;
            }
            colon = p;
        } else if (*p == ' ' || *p == '\t') {
            return false;
        }
    }
    if (colon != NULL) {
        if (colon == start || colon + 1 == end) {
            return false;
        }
        for (p = colon + 1; p < end; p++) {
            if (*p < '0' || *p > '9') {
                return false;
            }
            value = value * 10 + (unsigned long) (*p - '0');
            if (value > 65535) {
                return false;
            }
        }
        if (value == 0) {
            return false;
        }
        *port = (uint16_t) value;
        len = (size_t) (colon - start);
    } else {
        *port = COOP_OPENNET_DEFAULT_PORT;
        len = (size_t) (end - start);
    }
    if (len == 0 || len >= hostSize) {
        return false;
    }
    memcpy(host, start, len);
    host[len] = '\0';
    return true;
}

// The room kit wants 1 to 16 bytes for the player's name. An empty name gets a short fallback so two games on one
// server do not both send the same empty name.
static void OpenNet_Name(const char* name, char out[PSNR_ONLINE_ID_MAX + 1]) {
    size_t n = 0;
    const char* p;

    for (p = (name != NULL) ? name : ""; *p != '\0' && n < PSNR_ONLINE_ID_MAX; p++) {
        unsigned char c = (unsigned char) *p;

        if (c >= 32 && c <= 126) {
            out[n++] = (char) c;
        }
    }
    out[n] = '\0';
    if (n == 0) {
        sFallbackName++;
        snprintf(out, PSNR_ONLINE_ID_MAX + 1, "FOX-%04X",
                 (unsigned) ((SDL_GetTicks() + sFallbackName * 7919u) & 0xFFFFu));
    }
}

// Resolves the server once, here, so the first room step never blocks on a DNS lookup. SDL2_net is already linked.
static bool OpenNet_Resolve(const char* server, uint16_t port, char* out, size_t outSize) {
    IPaddress address;
    const unsigned char* bytes;

    if (server == NULL || server[0] == '\0' || out == NULL || outSize < 16) {
        return false;
    }
    if (SDLNet_Init() != 0) {
        return false;
    }
    if (SDLNet_ResolveHost(&address, server, port) != 0) {
        SDLNet_Quit();
        return false;
    }
    bytes = (const unsigned char*) &address.host;
    snprintf(out, outSize, "%u.%u.%u.%u", (unsigned) bytes[0], (unsigned) bytes[1], (unsigned) bytes[2],
             (unsigned) bytes[3]);
    SDLNet_Quit();
    return true;
}

static CoopOpenNetState OpenNet_MapError(int error) {
    switch (error) {
        case PSNR_ROOM_E_ARG:
            return COOP_OPENNET_ARG;
        case PSNR_ROOM_E_SERVER:
            return COOP_OPENNET_SERVER;
        case PSNR_ROOM_E_NOT_FOUND:
            return COOP_OPENNET_NOT_FOUND;
        case PSNR_ROOM_E_FULL:
            return COOP_OPENNET_FULL;
        case PSNR_ROOM_E_INCOMPATIBLE:
            return COOP_OPENNET_INCOMPATIBLE;
        case PSNR_ROOM_E_TIMEOUT:
            return COOP_OPENNET_TIMEOUT;
        case PSNR_ROOM_E_NO_RELAY:
            return COOP_OPENNET_NO_RELAY;
        case PSNR_ROOM_E_KICKED:
            return COOP_OPENNET_KICKED;
        case PSNR_ROOM_E_NAME_TAKEN:
            return COOP_OPENNET_NAME_TAKEN;
        case PSNR_ROOM_E_REFUSED:
            return COOP_OPENNET_REFUSED;
        case PSNR_ROOM_E_SYSTEM:
            return COOP_OPENNET_SYSTEM;
        default:
            return COOP_OPENNET_SERVER;
    }
}

static void OpenNet_CheckOwner(OpenNetTransport* s) {
    if (s->room != NULL && !s->ownerKnown && psnr_room_state(s->room) == PSNR_ROOM_IN_ROOM) {
        s->ownerId = psnr_room_owner_id(s->room);
        s->ownerKnown = s->ownerId != 0;
    }
}

static void OpenNet_Events(OpenNetTransport* s) {
    psnr_room_event ev;

    if (s->room == NULL) {
        return;
    }
    while (psnr_room_next_event(s->room, &ev)) {
        switch (ev.type) {
            case PSNR_ROOM_EV_MEMBER_LEFT:
                if (s->host) {
                    // Tell CoopNetCore at once that this peer is gone, so the session does not wait for its time-out.
                    CoopNetCore_AddrLost(s->core, (CoopNetAddr) ev.member_id, COOP_NET_END_CLOSED);
                } else if (s->ownerKnown && ev.member_id == s->ownerId) {
                    s->closed = true;
                }
                break;
            case PSNR_ROOM_EV_OWNER_CHANGED:
                if (s->host) {
                    if (ev.member_id != psnr_room_my_id(s->room)) {
                        s->closed = true;
                    }
                } else if (!s->ownerKnown || ev.member_id != s->ownerId) {
                    // The original host left: the room now has another owner and the game session has no host.
                    s->closed = true;
                }
                break;
            case PSNR_ROOM_EV_MEMBER_INCOMPATIBLE:
                if (!s->host && (!s->ownerKnown || ev.member_id == s->ownerId)) {
                    s->incompatible = true;
                }
                break;
            default:
                break;
        }
    }
}

static void OpenNet_Tx(void* user, CoopNetAddr to, const uint8_t* data, uint16_t size) {
    OpenNetTransport* s = (OpenNetTransport*) user;
    uint16_t member;

    if (s->room == NULL || s->closed || s->incompatible || psnr_room_state(s->room) != PSNR_ROOM_IN_ROOM) {
        return;
    }
    if (s->host) {
        member = (uint16_t) to;
    } else {
        if (!s->ownerKnown) {
            return;
        }
        member = s->ownerId;
    }
    // A dropped or unsent datagram is the same as a lost packet; CoopNetCore resends what it must.
    (void) psnr_room_send(s->room, member, data, size);
}

static void OpenNet_Pump(OpenNetTransport* s) {
    int roomState;
    int n;
    int i;
    uint16_t from;
    uint32_t now;

    if (s->room == NULL) {
        CoopNetCore_Update(s->core, SDL_GetTicks());
        return;
    }
    roomState = psnr_room_state(s->room);
    if (roomState == PSNR_ROOM_CONNECTING_SERVER) {
        // The room kit soft-caps its blocking TCP connect/HELLO to this budget and tries again on the next call.
        psnr_room_wait(s->room, OPENNET_POLL_MS);
        roomState = psnr_room_state(s->room);
    }
    if (roomState == PSNR_ROOM_IN_ROOM) {
        if (!s->connectingStarted) {
            // Entering the room can take up to the room kit's 8 s; start the handshake time-out only now so it does
            // not expire right after a slow room join.
            CoopNetCore_BeginConnect(s->core, SDL_GetTicks());
            s->connectingStarted = true;
        }
        OpenNet_CheckOwner(s);
        for (i = 0; i < MAX_RECEIVES_PER_PUMP; i++) {
            n = psnr_room_recv(s->room, &from, s->rxBuf, sizeof(s->rxBuf), 0);
            if (n <= 0) {
                break;
            }
            now = SDL_GetTicks();
            if (s->host) {
                CoopNetCore_Receive(s->core, (CoopNetAddr) from, s->rxBuf, (uint32_t) n, now);
            } else if (s->ownerKnown && from == s->ownerId) {
                // Only the host is the client's peer; other members of the room are not part of this game session.
                CoopNetCore_Receive(s->core, OPENNET_CLIENT_HOST_ADDR, s->rxBuf, (uint32_t) n, now);
            }
        }
    }
    OpenNet_Events(s);
    OpenNet_CheckOwner(s);
    CoopNetCore_Update(s->core, SDL_GetTicks());
}

static bool OpenNet_Send(CoopTransport* t, int peer, uint16_t msgId, const void* data, uint16_t size, CoopNetLane lane) {
    return CoopNetCore_Send(((OpenNetTransport*) t)->core, peer, msgId, data, size, lane, SDL_GetTicks());
}

static bool OpenNet_Poll(CoopTransport* t, CoopNetEvent* ev) {
    OpenNetTransport* s = (OpenNetTransport*) t;

    if (CoopNetCore_Poll(s->core, ev)) {
        return true;
    }
    OpenNet_Pump(s);
    return CoopNetCore_Poll(s->core, ev);
}

static void OpenNet_Disconnect(CoopTransport* t, int peer) {
    CoopNetCore_Disconnect(((OpenNetTransport*) t)->core, peer);
}

static bool OpenNet_Stats(CoopTransport* t, int peer, CoopNetStats* out) {
    return CoopNetCore_Stats(((OpenNetTransport*) t)->core, peer, out);
}

static void OpenNet_Close(CoopTransport* t) {
    OpenNetTransport* s = (OpenNetTransport*) t;

    if (s == NULL) {
        return;
    }
    CoopNetCore_Destroy(s->core);
    psnr_room_close(s->room);
    free(s);
}

static const CoopTransportOps sOpenNetOps = {
    OpenNet_Send, OpenNet_Poll, OpenNet_Disconnect, OpenNet_Stats, OpenNet_Close,
};

// NULL for a transport that is not Open Net, so the state and room queries honor their header contract.
static const OpenNetTransport* OpenNet_From(const CoopTransport* t) {
    return (t != NULL && t->ops == &sOpenNetOps) ? (const OpenNetTransport*) t : NULL;
}

static OpenNetTransport* OpenNet_Open(const char* server, uint16_t port, const char* name, const char* roomCode,
                                      uint64_t roomId, bool host, bool publicRoom, const CoopNetConfig* config) {
    OpenNetTransport* s;
    psnr_room_config cfg;
    char ip[32];
    char code[COOP_OPENNET_CODE_LEN + 1];
    uint32_t nonce;

    if (server == NULL || server[0] == '\0') {
        return NULL;
    }
    if (port == 0) {
        port = COOP_OPENNET_DEFAULT_PORT;
    }
    code[0] = '\0';
    if (!host && (roomId == 0) && !CoopOpenNet_NormalizeCode(roomCode, code)) {
        return NULL;
    }
    if (!OpenNet_Resolve(server, port, ip, sizeof(ip))) {
        return NULL;
    }
    s = calloc(1, sizeof(*s));
    if (s == NULL) {
        return NULL;
    }
    s->base.ops = &sOpenNetOps;
    s->host = host;
    s->publicRoom = publicRoom;
    psnr_room_config_init(&cfg);
    snprintf(cfg.host, sizeof(cfg.host), "%s", ip);
    cfg.port = port;
    snprintf(cfg.title, sizeof(cfg.title), "%s", OPENNET_TITLE);
    OpenNet_Name(name, cfg.name);
    cfg.role = host ? PSNR_ROOM_HOST : PSNR_ROOM_JOIN;
    if (!host) {
        if ((code != NULL) && (code[0] != '\0')) {
            snprintf(cfg.code, sizeof(cfg.code), "%s", code);
        } else {
            cfg.room = roomId; // public room: join by its room ID, no code
        }
    }
    cfg.public_room = publicRoom ? 1 : 0; // public: listed by SEARCH_ROOMS and joined by ID; else invite-only code
    // COOP: the host's player limit (follow-up item 4), host included; the room kit takes 2 to 8 members.
    {
        uint8_t peers = ((config != NULL) && (config->maxPeers > 0) && (config->maxPeers <= COOP_NET_MAX_PEERS))
                            ? config->maxPeers
                            : (uint8_t) COOP_NET_MAX_PEERS;
        int members = (int) peers + 1;

        if (members < 2) {
            members = 2;
        }
        cfg.max_members = members;
    }
    // Keep the room kit from refusing a peer before our own SESSION_HELLO can say what differs (build, ROM, CVars).
    memset(cfg.compat_key, 0, sizeof(cfg.compat_key));
    cfg.relay = PSNR_ROOM_RELAY_FALLBACK;
    cfg.fallback_ms = 0; // room kit default (6000 ms)
    cfg.timeout_ms = OPENNET_ROOM_TIMEOUT_MS;
    cfg.connect_ms = OPENNET_ROOM_TIMEOUT_MS;
    s->room = psnr_room_start(&cfg);
    if (s->room == NULL) {
        free(s);
        return NULL;
    }
    if (psnr_room_state(s->room) == PSNR_ROOM_FAILED) {
        psnr_room_close(s->room);
        free(s);
        return NULL;
    }
    if (host) {
        s->core = CoopNetCore_CreateHost(config, OpenNet_Tx, s);
    } else {
        nonce = (uint32_t) SDL_GetPerformanceCounter() * 2654435761u + SDL_GetTicks();
        s->core = CoopNetCore_CreateClient(config, OpenNet_Tx, s, OPENNET_CLIENT_HOST_ADDR, nonce, SDL_GetTicks());
    }
    if (s->core == NULL) {
        psnr_room_close(s->room);
        free(s);
        return NULL;
    }
    return s;
}

static bool OpenNet_ParseRoomId(const char* text, uint64_t* out) {
    char* end = NULL;
    unsigned long long id;

    if (text == NULL || text[0] == '\0') {
        return false;
    }
    for (const char* p = text; *p != '\0'; p++) {
        if (*p < '0' || *p > '9') {
            return false;
        }
    }
    errno = 0;
    id = strtoull(text, &end, 10);
    if (errno != 0 || end == text || *end != '\0' || id == 0 || id > PSNR_ROOM_MAX) {
        return false;
    }
    *out = (uint64_t) id;
    return true;
}

CoopTransport* CoopNetOpenNet_Host(const char* server, uint16_t port, const char* name, const CoopNetConfig* config) {
    OpenNetTransport* s = OpenNet_Open(server, port, name, NULL, 0, true, false, config);

    return s != NULL ? &s->base : NULL;
}

CoopTransport* CoopNetOpenNet_HostPublic(const char* server, uint16_t port, const char* name, const CoopNetConfig* config) {
    OpenNetTransport* s = OpenNet_Open(server, port, name, NULL, 0, true, true, config);

    return s != NULL ? &s->base : NULL;
}

CoopTransport* CoopNetOpenNet_Connect(const char* server, uint16_t port, const char* name, const char* room,
                                      const CoopNetConfig* config) {
    OpenNetTransport* s = OpenNet_Open(server, port, name, room, 0, false, false, config);

    return s != NULL ? &s->base : NULL;
}

CoopTransport* CoopNetOpenNet_ConnectRoom(const char* server, uint16_t port, const char* name, const char* roomId,
                                          const CoopNetConfig* config) {
    uint64_t id = 0;
    OpenNetTransport* s;

    if (!OpenNet_ParseRoomId(roomId, &id)) {
        return NULL;
    }
    s = OpenNet_Open(server, port, name, NULL, id, false, false, config);
    return s != NULL ? &s->base : NULL;
}

// Lists public rooms on the server through a short-lived psnr connection. The request body is start u16 and max u16
// (docs/api.md: SEARCH_ROOMS); one page holds up to COOP_OPENNET_ROOMS_MAX rooms and total says whether more follow.
// Full rooms are left out, so every room the browser shows can be joined.
bool CoopNetOpenNet_SearchPage(const char* server, uint16_t port, const char* name, uint16_t start, CoopOpenNetRoomList* out) {
    char ip[64];
    char searchName[PSNR_ONLINE_ID_MAX + 1];
    psnr_client* c;
    uint8_t body[4];
    psnr_msg reply;
    psnr_cursor cursor;
    psnr_room room;
    uint16_t total = 0;
    uint16_t raw = 0;
    int r;

    if (out == NULL) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->start = start;
    if (port == 0) {
        port = COOP_OPENNET_DEFAULT_PORT;
    }
    if (!OpenNet_Resolve(server, port, ip, sizeof(ip))) {
        snprintf(out->error, sizeof(out->error), "cannot resolve the Open Net server");
        return false;
    }
    OpenNet_Name(name, searchName);
    c = psnr_connect_timeout(ip, port, OPENNET_TITLE, searchName, 0, NULL, NULL, 3000);
    if (c == NULL) {
        snprintf(out->error, sizeof(out->error), "the Open Net server did not answer");
        return false;
    }
    psnr_put16(body, start);
    psnr_put16(body + 2, (uint16_t) COOP_OPENNET_ROOMS_MAX);
    r = psnr_call(c, PSNR_SEARCH_ROOMS, body, sizeof(body), &reply, 3000);
    if (r != 1) {
        psnr_close(c);
        snprintf(out->error, sizeof(out->error), "the room search failed");
        return false;
    }
    if (!psnr_room_list_parse(&reply, &cursor, &total)) {
        psnr_msg_free(&reply);
        psnr_close(c);
        snprintf(out->error, sizeof(out->error), "the server sent an invalid room list");
        return false;
    }
    while ((raw < COOP_OPENNET_ROOMS_MAX) && psnr_room_next(&cursor, &room)) {
        CoopOpenNetRoom* entry;

        raw++;
        if ((room.max != 0) && (room.cur >= room.max)) {
            continue; // full: not joinable
        }
        entry = &out->rooms[out->count];
        snprintf(entry->id, sizeof(entry->id), "%llu", (unsigned long long) room.room_id);
        snprintf(entry->owner, sizeof(entry->owner), "%s", room.owner);
        entry->cur = room.cur;
        entry->max = room.max;
        entry->flags = room.flags;
        out->count++;
    }
    out->total = total;
    out->fetched = raw;
    out->more = ((uint32_t) start + raw) < (uint32_t) total;
    psnr_msg_free(&reply);
    psnr_close(c);
    out->ok = true;
    return true;
}

bool CoopNetOpenNet_Search(const char* server, uint16_t port, const char* name, CoopOpenNetRoomList* out) {
    return CoopNetOpenNet_SearchPage(server, port, name, 0, out);
}

int CoopNetOpenNet_State(const CoopTransport* t) {
    const OpenNetTransport* s = OpenNet_From(t);

    if (s == NULL || s->room == NULL) {
        return COOP_OPENNET_PENDING;
    }
    if (s->closed) {
        return COOP_OPENNET_CLOSED;
    }
    if (s->incompatible) {
        return COOP_OPENNET_INCOMPATIBLE;
    }
    switch (psnr_room_state(s->room)) {
        case PSNR_ROOM_IN_ROOM:
            if (s->host && !s->publicRoom && psnr_room_code(s->room)[0] == '\0') {
                return COOP_OPENNET_NO_CODE;
            }
            return COOP_OPENNET_READY;
        case PSNR_ROOM_FAILED:
            return (int) OpenNet_MapError(psnr_room_error(s->room));
        default:
            return COOP_OPENNET_PENDING;
    }
}

const char* CoopNetOpenNet_Room(const CoopTransport* t) {
    const OpenNetTransport* s = OpenNet_From(t);

    if (s == NULL || s->room == NULL || psnr_room_state(s->room) != PSNR_ROOM_IN_ROOM) {
        return "";
    }
    if (psnr_room_text(s->room, (char*) s->roomText, sizeof(s->roomText)) == 0) {
        return "";
    }
    return s->roomText;
}

#endif
