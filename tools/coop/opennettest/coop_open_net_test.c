// Test program for the real Open Net transport: tools/coop/open_net_test.py starts an open-net server with the room
// kit on loopback and runs this program with its port. It hosts an invite-only room, joins by its room code, sends
// datagrams both ways, leaves, and joins the same room again by the typed room code. Prints one PASS line and exits 0
// on success, or FAIL and 1 on the first wrong result.

#define SDL_MAIN_HANDLED
#include <SDL2/SDL.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/coop/net/transport_open_net.h"

#define TEST_MSG_RELIABLE 0x7F01
#define TEST_MSG_UNRELIABLE 0x7F02
#define WAIT_MS 10000
#define DATAGRAM_WAIT_MS 5000

typedef struct {
    CoopTransport* t;
    const char* name;
    bool connected[COOP_NET_MAX_PEERS];
    bool disconnected[COOP_NET_MAX_PEERS];
    CoopNetEnd end[COOP_NET_MAX_PEERS];
    bool gotMessage;
    int messagePeer;
    uint16_t messageId;
    uint16_t messageSize;
    uint8_t messageData[COOP_NET_MAX_MESSAGE];
} Side;

static Side sHost;
static Side sClient;

static void Fail(const char* format, ...) {
    va_list args;

    fprintf(stderr, "FAIL open_net_loopback: ");
    va_start(args, format);
    vfprintf(stderr, format, args);
    va_end(args);
    fprintf(stderr, "\n");
    exit(1);
}

#define CHECK(cond, what) \
    do { \
        if (!(cond)) { \
            Fail("%s (line %d)", what, __LINE__); \
        } \
    } while (0)

static const char* StateName(int state) {
    switch (state) {
        case COOP_OPENNET_PENDING:
            return "PENDING";
        case COOP_OPENNET_READY:
            return "READY";
        case COOP_OPENNET_NOT_FOUND:
            return "NOT_FOUND";
        case COOP_OPENNET_FULL:
            return "FULL";
        case COOP_OPENNET_INCOMPATIBLE:
            return "INCOMPATIBLE";
        case COOP_OPENNET_NAME_TAKEN:
            return "NAME_TAKEN";
        case COOP_OPENNET_SERVER:
            return "SERVER";
        case COOP_OPENNET_TIMEOUT:
            return "TIMEOUT";
        case COOP_OPENNET_NO_RELAY:
            return "NO_RELAY";
        case COOP_OPENNET_KICKED:
            return "KICKED";
        case COOP_OPENNET_CLOSED:
            return "CLOSED";
        case COOP_OPENNET_REFUSED:
            return "REFUSED";
        case COOP_OPENNET_ARG:
            return "ARG";
        case COOP_OPENNET_SYSTEM:
            return "SYSTEM";
        case COOP_OPENNET_NO_CODE:
            return "NO_CODE";
        default:
            return "unknown";
    }
}

static const char* EndName(CoopNetEnd end) {
    switch (end) {
        case COOP_NET_END_NONE:
            return "NONE";
        case COOP_NET_END_CLOSED:
            return "CLOSED";
        case COOP_NET_END_TIMEOUT:
            return "TIMEOUT";
        case COOP_NET_END_REFUSED_FULL:
            return "REFUSED_FULL";
        case COOP_NET_END_REFUSED_VERSION:
            return "REFUSED_VERSION";
        default:
            return "unknown";
    }
}

static void PumpSide(Side* side) {
    CoopNetEvent ev;

    if (side->t == NULL) {
        return;
    }
    while (side->t->ops->poll(side->t, &ev)) {
        switch (ev.type) {
            case COOP_NET_EVENT_CONNECTED:
                if (ev.peer >= 0 && ev.peer < COOP_NET_MAX_PEERS) {
                    side->connected[ev.peer] = true;
                }
                break;
            case COOP_NET_EVENT_DISCONNECTED:
                if (ev.peer >= 0 && ev.peer < COOP_NET_MAX_PEERS) {
                    side->disconnected[ev.peer] = true;
                    side->end[ev.peer] = ev.end;
                }
                break;
            case COOP_NET_EVENT_MESSAGE:
                side->gotMessage = true;
                side->messagePeer = ev.peer;
                side->messageId = ev.msgId;
                side->messageSize = ev.size;
                if (ev.size <= sizeof(side->messageData)) {
                    memcpy(side->messageData, ev.data, ev.size);
                }
                break;
            default:
                break;
        }
    }
}

static void PumpBoth(void) {
    PumpSide(&sHost);
    PumpSide(&sClient);
}

static void ClearMessage(Side* side) {
    side->gotMessage = false;
    side->messagePeer = -1;
    side->messageId = 0;
    side->messageSize = 0;
}

static void WaitHostReady(void) {
    uint32_t start = SDL_GetTicks();

    for (;;) {
        int state;

        PumpSide(&sHost);
        state = CoopNetOpenNet_State(sHost.t);
        if (state == COOP_OPENNET_READY) {
            return;
        }
        if (state != COOP_OPENNET_PENDING) {
            Fail("the host room failed: %s (%d)", StateName(state), state);
        }
        if (SDL_GetTicks() - start >= WAIT_MS) {
            Fail("the host room did not become ready in %d ms (%s)", WAIT_MS, StateName(state));
        }
        SDL_Delay(2);
    }
}

static void WaitConnect(void) {
    uint32_t start = SDL_GetTicks();

    for (;;) {
        int hostState;
        int clientState;

        PumpBoth();
        hostState = CoopNetOpenNet_State(sHost.t);
        clientState = CoopNetOpenNet_State(sClient.t);
        if (hostState != COOP_OPENNET_READY && hostState != COOP_OPENNET_PENDING) {
            Fail("%s host room failed: %s (%d)", sClient.name, StateName(hostState), hostState);
        }
        if (clientState != COOP_OPENNET_READY && clientState != COOP_OPENNET_PENDING) {
            Fail("%s client room failed: %s (%d)", sClient.name, StateName(clientState), clientState);
        }
        if (hostState == COOP_OPENNET_READY && clientState == COOP_OPENNET_READY && sHost.connected[0] &&
            sClient.connected[0]) {
            return;
        }
        if (SDL_GetTicks() - start >= WAIT_MS) {
            Fail("%s did not connect in %d ms (host %s, client %s, host peer %d, client peer %d)", sClient.name,
                 WAIT_MS, StateName(hostState), StateName(clientState), (int) sHost.connected[0],
                 (int) sClient.connected[0]);
        }
        SDL_Delay(2);
    }
}

static void Fill(uint8_t* out, uint16_t size, uint8_t seed) {
    uint16_t i;

    for (i = 0; i < size; i++) {
        out[i] = (uint8_t) (i * 31 + seed * 17 + 5);
    }
}

static void SendAndCheck(Side* from, Side* to, uint16_t msgId, CoopNetLane lane, const uint8_t* data, uint16_t size,
                         const char* what) {
    uint32_t start;

    ClearMessage(to);
    if (!from->t->ops->send(from->t, 0, msgId, data, size, lane)) {
        Fail("%s: the send failed", what);
    }
    start = SDL_GetTicks();
    while (!to->gotMessage && SDL_GetTicks() - start < DATAGRAM_WAIT_MS) {
        PumpBoth();
        SDL_Delay(2);
    }
    if (!to->gotMessage) {
        Fail("%s: no datagram arrived in %d ms", what, DATAGRAM_WAIT_MS);
    }
    if (to->messagePeer != 0 || to->messageId != msgId || to->messageSize != size ||
        (size > 0 && memcmp(to->messageData, data, size) != 0)) {
        Fail("%s: got peer %d, msg 0x%04X, %u bytes; wanted peer 0, msg 0x%04X, %u bytes with the same bytes",
             what, to->messagePeer, (unsigned) to->messageId, (unsigned) to->messageSize, (unsigned) msgId,
             (unsigned) size);
    }
}

static void CloseClientAndWaitLeave(void) {
    uint32_t start;

    sClient.t->ops->close(sClient.t);
    sClient.t = NULL;
    start = SDL_GetTicks();
    while (!sHost.disconnected[0] && SDL_GetTicks() - start < DATAGRAM_WAIT_MS) {
        PumpSide(&sHost);
        SDL_Delay(2);
    }
    if (!sHost.disconnected[0]) {
        Fail("the host did not see the client leave in %d ms", DATAGRAM_WAIT_MS);
    }
    if (sHost.end[0] != COOP_NET_END_CLOSED) {
        Fail("the host saw the client leave as %s, wanted CLOSED", EndName(sHost.end[0]));
    }
    sHost.connected[0] = false;
    sHost.disconnected[0] = false;
    sHost.end[0] = COOP_NET_END_NONE;
}

static uint16_t ParsePort(const char* text) {
    char* end = NULL;
    long value;

    if (text == NULL || *text == '\0') {
        Fail("usage: coop_open_net_test PORT");
    }
    value = strtol(text, &end, 10);
    if (end == text || *end != '\0' || value < 1 || value > 65535) {
        Fail("bad port %s", text);
    }
    return (uint16_t) value;
}

static void Lowercase(char* text) {
    for (; *text != '\0'; text++) {
        if (*text >= 'A' && *text <= 'Z') {
            *text = (char) (*text - 'A' + 'a');
        }
    }
}

int main(int argc, char** argv) {
    CoopNetConfig config = { 10000, 0, 0 };
    uint16_t port;
    uint8_t reliable[64];
    uint8_t unreliable[64];
    uint8_t big[COOP_NET_MAX_MESSAGE];
    char code[COOP_OPENNET_CODE_LEN + 1];
    char formatted[COOP_OPENNET_CODE_TEXT_SIZE];
    char typed[COOP_OPENNET_CODE_TEXT_SIZE];
    char normalized[COOP_OPENNET_CODE_LEN + 1];
    char publicId[COOP_OPENNET_ROOM_TEXT_MAX];
    CoopOpenNetRoomList list;
    int i;
    int found;

    if (argc != 2) {
        Fail("usage: coop_open_net_test PORT");
    }
    port = ParsePort(argv[1]);
    if (SDL_Init(SDL_INIT_TIMER) != 0) {
        Fail("SDL_Init failed: %s", SDL_GetError());
    }

    sHost.t = CoopNetOpenNet_Host("127.0.0.1", port, "HOST", &config);
    if (sHost.t == NULL) {
        Fail("CoopNetOpenNet_Host returned NULL for 127.0.0.1:%u", (unsigned) port);
    }
    WaitHostReady();
    snprintf(code, sizeof(code), "%s", CoopNetOpenNet_Room(sHost.t));
    CHECK(strlen(code) == COOP_OPENNET_CODE_LEN, "the host's room code is not 8 characters");
    CoopOpenNet_FormatCode(code, formatted);
    CHECK(strlen(formatted) == COOP_OPENNET_CODE_TEXT_SIZE - 1 && formatted[4] == '-',
          "the host's room code did not format as XXXX-XXXX");
    CHECK(CoopOpenNet_NormalizeCode(formatted, normalized) && strcmp(normalized, code) == 0,
          "the formatted room code did not normalize back to the host's code");

    sClient.name = "client";
    sClient.t = CoopNetOpenNet_Connect("127.0.0.1", port, "CLIENT", code, &config);
    if (sClient.t == NULL) {
        Fail("CoopNetOpenNet_Connect returned NULL for room %s", formatted);
    }
    WaitConnect();
    CHECK(strcmp(CoopNetOpenNet_Room(sClient.t), code) == 0, "the client's room code differs from the host's");

    Fill(reliable, (uint16_t) sizeof(reliable), 1);
    Fill(unreliable, (uint16_t) sizeof(unreliable), 2);
    Fill(big, (uint16_t) sizeof(big), 3);
    SendAndCheck(&sClient, &sHost, TEST_MSG_RELIABLE, COOP_NET_RELIABLE, reliable, (uint16_t) sizeof(reliable),
                 "client reliable");
    SendAndCheck(&sHost, &sClient, TEST_MSG_UNRELIABLE, COOP_NET_UNRELIABLE, unreliable, (uint16_t) sizeof(unreliable),
                 "host unreliable");
    SendAndCheck(&sClient, &sHost, TEST_MSG_UNRELIABLE, COOP_NET_UNRELIABLE, unreliable,
                 (uint16_t) sizeof(unreliable), "client unreliable");
    SendAndCheck(&sHost, &sClient, TEST_MSG_RELIABLE, COOP_NET_RELIABLE, big, (uint16_t) sizeof(big),
                 "host largest reliable");

    CloseClientAndWaitLeave();
    CHECK(CoopNetOpenNet_State(sHost.t) == COOP_OPENNET_READY, "the host room was not ready after the client left");
    CHECK(strcmp(CoopNetOpenNet_Room(sHost.t), code) == 0, "the host's room code changed after the client left");

    // Rejoin the same room with the code as a player types it: lower case and with the dash.
    snprintf(typed, sizeof(typed), "%s", formatted);
    Lowercase(typed);
    memset(&sClient, 0, sizeof(sClient));
    sClient.name = "rejoin";
    sClient.t = CoopNetOpenNet_Connect("127.0.0.1", port, "CLIENT", typed, &config);
    if (sClient.t == NULL) {
        Fail("CoopNetOpenNet_Connect returned NULL for the rejoin room %s", typed);
    }
    WaitConnect();
    CHECK(strcmp(CoopNetOpenNet_Room(sClient.t), code) == 0, "the rejoined client's room code differs from the host's");
    SendAndCheck(&sClient, &sHost, TEST_MSG_RELIABLE, COOP_NET_RELIABLE, reliable, (uint16_t) sizeof(reliable),
                 "rejoined client reliable");
    SendAndCheck(&sHost, &sClient, TEST_MSG_UNRELIABLE, COOP_NET_UNRELIABLE, unreliable, (uint16_t) sizeof(unreliable),
                 "rejoined host unreliable");

    CloseClientAndWaitLeave();
    CHECK(CoopNetOpenNet_State(sHost.t) == COOP_OPENNET_READY, "the host room was not ready after the rejoined client left");
    sHost.t->ops->close(sHost.t);
    sHost.t = NULL;

    // Public room (follow-up item 6): host a room with no code, list it with SEARCH_ROOMS, join it by its room ID.
    memset(&sHost, 0, sizeof(sHost));
    sHost.name = "public host";
    sHost.t = CoopNetOpenNet_HostPublic("127.0.0.1", port, "PUBLIC", &config);
    if (sHost.t == NULL) {
        Fail("CoopNetOpenNet_HostPublic returned NULL for 127.0.0.1:%u", (unsigned) port);
    }
    WaitHostReady();
    snprintf(publicId, sizeof(publicId), "%s", CoopNetOpenNet_Room(sHost.t));
    CHECK(strlen(publicId) > 0 && strlen(publicId) < sizeof(publicId), "the public room has no room ID");
    for (i = 0; publicId[i] != 0; i++) {
        CHECK(publicId[i] >= '0' && publicId[i] <= '9', "the public room ID is not decimal digits");
    }
    CHECK(CoopNetOpenNet_Search("127.0.0.1", port, "browser", &list), "SEARCH_ROOMS failed on the public room");
    CHECK(list.ok, "the room list did not report OK");
    found = 0;
    for (i = 0; i < list.count; i++) {
        if (strcmp(list.rooms[i].id, publicId) == 0) {
            found = 1;
            CHECK(strcmp(list.rooms[i].owner, "PUBLIC") == 0, "the listed public room owner is wrong");
            CHECK(list.rooms[i].cur == 1 && list.rooms[i].max == COOP_NET_MAX_PEERS + 1,
                  "the listed public room player counts are wrong");
        }
    }
    CHECK(found, "the public room is missing from SEARCH_ROOMS");
    memset(&sClient, 0, sizeof(sClient));
    sClient.name = "public guest";
    sClient.t = CoopNetOpenNet_ConnectRoom("127.0.0.1", port, "GUEST", publicId, &config);
    if (sClient.t == NULL) {
        Fail("CoopNetOpenNet_ConnectRoom returned NULL for room ID %s", publicId);
    }
    WaitConnect();
    CHECK(strcmp(CoopNetOpenNet_Room(sClient.t), publicId) == 0, "the public client's room ID differs from the host's");
    SendAndCheck(&sClient, &sHost, TEST_MSG_RELIABLE, COOP_NET_RELIABLE, reliable, (uint16_t) sizeof(reliable),
                 "public client reliable");
    SendAndCheck(&sHost, &sClient, TEST_MSG_UNRELIABLE, COOP_NET_UNRELIABLE, unreliable, (uint16_t) sizeof(unreliable),
                 "public host unreliable");
    CloseClientAndWaitLeave();
    CHECK(CoopNetOpenNet_State(sHost.t) == COOP_OPENNET_READY, "the public host room was not ready after its client left");
    sHost.t->ops->close(sHost.t);
    sHost.t = NULL;
    SDL_Quit();

    printf("PASS open_net_loopback: host room %s, join by code, reliable and unreliable datagrams both ways "
           "(largest %u bytes), leave CLOSED, rejoin by typed code %s, datagrams both ways; public room %s listed "
           "by SEARCH_ROOMS and joined by room ID\n",
           formatted, (unsigned) COOP_NET_MAX_MESSAGE, typed, publicId);
    return 0;
}
