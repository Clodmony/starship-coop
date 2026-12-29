// The co-op transport over UDP with SDL2_net (decision 0004). Sockets only; everything else is in net_core.c.

#ifdef USE_NETWORKING

#include "transport.h"

#include <stdlib.h>
#include <string.h>

#include <SDL2/SDL.h>
#include <SDL2/SDL_net.h>

#include "net_core.h"
#include "relay.h"

// Per poll, so that a flood on the port cannot hold up a game frame.
#define MAX_RECEIVES_PER_PUMP 256
// How often a relay host or client tells the relay server that it is still there. Also lets the relay keep the NAT
// mapping of a host open to the port of each client that joins its room.
#define RELAY_CONTROL_MS 1000
// Room for a HOST_STATE control packet: a count and one port per client.
#define RELAY_CONTROL_MAX 64

typedef struct {
    CoopTransport base;
    CoopNetCore* core;
    UDPsocket socket;
    UDPpacket* rx;
    UDPpacket* tx;
    uint16_t port;
    bool relay;
    bool relayHost;
    int relayHostState; // CoopRelayHostResult
    int relayJoinState; // CoopRelayJoinResult
    IPaddress relayAddress;
    char room[COOP_RELAY_CODE_LEN + 1];
    uint32_t nextControlMs;
} SdlTransport;

struct CoopRelayProbe {
    UDPsocket socket;
    SDLNet_SocketSet set;
    UDPpacket* rx;
    UDPpacket* tx;
    IPaddress address;
    char room[COOP_RELAY_CODE_LEN]; // what goes into the header: a code or COOP_RELAY_CHECK_NO_ROOM
    uint32_t startedMs;
    uint32_t nextSendMs;
    int sends;
    int result; // CoopRelayCheckResult
    int clients;
};

static CoopNetAddr Addr_Pack(const IPaddress* ip) {
    return ((CoopNetAddr) ip->host << 16) | ip->port;
}

static void Sdl_Tx(void* user, CoopNetAddr to, const uint8_t* data, uint16_t size) {
    SdlTransport* s = user;

    memcpy(s->tx->data, data, size);
    s->tx->len = size;
    s->tx->address.host = (Uint32) (to >> 16);
    s->tx->address.port = (Uint16) to;
    // A failed send is the same as a lost packet, and handled the same way.
    SDLNet_UDP_Send(s->socket, -1, s->tx);
}

// Sends one control datagram from the game's UDP socket to the relay server or to one of the relay's client ports.
static void Relay_Send(SdlTransport* s, uint8_t type, const IPaddress* to, const uint8_t* payload, uint16_t payloadSize) {
    uint8_t packet[COOP_RELAY_HEADER_SIZE + RELAY_CONTROL_MAX];

    if (payloadSize > RELAY_CONTROL_MAX) {
        return;
    }
    memcpy(packet, COOP_RELAY_MAGIC, COOP_RELAY_MAGIC_LEN);
    packet[COOP_RELAY_MAGIC_LEN] = type;
    memcpy(packet + COOP_RELAY_MAGIC_LEN + 1, s->room, COOP_RELAY_CODE_LEN);
    if (payloadSize > 0) {
        memcpy(packet + COOP_RELAY_HEADER_SIZE, payload, payloadSize);
    }
    memcpy(s->tx->data, packet, COOP_RELAY_HEADER_SIZE + payloadSize);
    s->tx->len = COOP_RELAY_HEADER_SIZE + payloadSize;
    s->tx->address = *to;
    SDLNet_UDP_Send(s->socket, -1, s->tx);
}

// The relay lists the port of each client socket in its answer to HOST_REGISTER. A short punch to each port opens the
// host's side of the NAT path to that client before the relay sends the client's first game datagram from it.
static void Relay_HostState(SdlTransport* s, const uint8_t* data, uint32_t size) {
    const uint8_t* payload;
    uint32_t payloadSize;
    uint32_t i;
    uint32_t count;

    if (!s->relayHost || size < COOP_RELAY_HEADER_SIZE + 1) {
        return;
    }
    payload = data + COOP_RELAY_HEADER_SIZE;
    payloadSize = size - COOP_RELAY_HEADER_SIZE;
    count = payload[0];
    if (count > (payloadSize - 1) / 2) {
        count = (payloadSize - 1) / 2;
    }
    if (count > COOP_RELAY_MAX_CLIENTS) {
        count = COOP_RELAY_MAX_CLIENTS;
    }
    for (i = 0; i < count; i++) {
        uint16_t port = (uint16_t) (payload[1 + i * 2] | ((uint16_t) payload[2 + i * 2] << 8));
        IPaddress target = s->relayAddress;
        Uint16 netPort;

        if (port == 0) {
            continue;
        }
        SDLNet_Write16(port, &netPort);
        target.port = netPort;
        Relay_Send(s, COOP_RELAY_TYPE_PUNCH, &target, NULL, 0);
    }
}

static bool Relay_IsControl(const SdlTransport* s, const uint8_t* data, uint32_t size) {
    return s->relay && size >= COOP_RELAY_HEADER_SIZE &&
           memcmp(data, COOP_RELAY_MAGIC, COOP_RELAY_MAGIC_LEN) == 0;
}

static void Relay_HandleControl(SdlTransport* s, const uint8_t* data, uint32_t size) {
    uint8_t type;

    if (size < COOP_RELAY_HEADER_SIZE ||
        memcmp(data + COOP_RELAY_MAGIC_LEN + 1, s->room, COOP_RELAY_CODE_LEN) != 0) {
        return;
    }
    type = data[COOP_RELAY_MAGIC_LEN];
    if (type == COOP_RELAY_TYPE_HOST_STATE && s->relayHost) {
        s->relayHostState = COOP_RELAY_HOST_REGISTERED;
        Relay_HostState(s, data, size);
    } else if (type == COOP_RELAY_TYPE_HOST_RESULT && s->relayHost && size >= COOP_RELAY_HEADER_SIZE + 1) {
        s->relayHostState = CoopRelay_HostResultFromWire(data[COOP_RELAY_HEADER_SIZE]);
    } else if (type == COOP_RELAY_TYPE_JOIN_RESULT && !s->relayHost && size >= COOP_RELAY_HEADER_SIZE + 1) {
        s->relayJoinState = CoopRelay_JoinResultFromWire(data[COOP_RELAY_HEADER_SIZE]);
    }
}

static void Sdl_Pump(SdlTransport* s) {
    int i;
    uint32_t now;

    for (i = 0; i < MAX_RECEIVES_PER_PUMP && SDLNet_UDP_Recv(s->socket, s->rx) > 0; i++) {
        now = SDL_GetTicks();
        if (Relay_IsControl(s, s->rx->data, (uint32_t) s->rx->len)) {
            Relay_HandleControl(s, s->rx->data, (uint32_t) s->rx->len);
        } else {
            CoopNetCore_Receive(s->core, Addr_Pack(&s->rx->address), s->rx->data, (uint32_t) s->rx->len, now);
        }
    }
    now = SDL_GetTicks();
    if (s->relay && (int32_t) (now - s->nextControlMs) >= 0) {
        Relay_Send(s, s->relayHost ? COOP_RELAY_TYPE_HOST_REGISTER : COOP_RELAY_TYPE_CLIENT_JOIN, &s->relayAddress,
                   NULL, 0);
        s->nextControlMs = now + RELAY_CONTROL_MS;
    }
    CoopNetCore_Update(s->core, now);
}

static bool Sdl_Send(CoopTransport* t, int peer, uint16_t msgId, const void* data, uint16_t size, CoopNetLane lane) {
    return CoopNetCore_Send(((SdlTransport*) t)->core, peer, msgId, data, size, lane, SDL_GetTicks());
}

static bool Sdl_Poll(CoopTransport* t, CoopNetEvent* ev) {
    SdlTransport* s = (SdlTransport*) t;

    if (CoopNetCore_Poll(s->core, ev)) {
        return true;
    }
    Sdl_Pump(s);
    return CoopNetCore_Poll(s->core, ev);
}

static void Sdl_Disconnect(CoopTransport* t, int peer) {
    CoopNetCore_Disconnect(((SdlTransport*) t)->core, peer);
}

static bool Sdl_Stats(CoopTransport* t, int peer, CoopNetStats* out) {
    return CoopNetCore_Stats(((SdlTransport*) t)->core, peer, out);
}

static void Sdl_Free(SdlTransport* s) {
    if (s->relay && s->relayHost && s->socket != NULL && s->tx != NULL) {
        // Tell the relay at once that the room is free, so another player can take the room code over without waiting
        // for it to expire. Send a few copies because UDP can lose one.
        int i;

        for (i = 0; i < 3; i++) {
            Relay_Send(s, COOP_RELAY_TYPE_HOST_RELEASE, &s->relayAddress, NULL, 0);
        }
    }
    CoopNetCore_Destroy(s->core);
    if (s->rx != NULL) {
        SDLNet_FreePacket(s->rx);
    }
    if (s->tx != NULL) {
        SDLNet_FreePacket(s->tx);
    }
    if (s->socket != NULL) {
        SDLNet_UDP_Close(s->socket);
    }
    SDLNet_Quit();
    free(s);
}

static void Sdl_Close(CoopTransport* t) {
    Sdl_Free((SdlTransport*) t);
}

static const CoopTransportOps sSdlOps = {
    Sdl_Send, Sdl_Poll, Sdl_Disconnect, Sdl_Stats, Sdl_Close,
};

static SdlTransport* Sdl_Open(uint16_t port) {
    SdlTransport* s;
    IPaddress* local;

    if (SDLNet_Init() != 0) {
        return NULL;
    }
    s = calloc(1, sizeof(SdlTransport));
    if (s == NULL) {
        SDLNet_Quit();
        return NULL;
    }
    s->base.ops = &sSdlOps;
    s->socket = SDLNet_UDP_Open(port);
    // One byte more than a datagram may have, so that an oversized one fails the size check instead of being cut.
    s->rx = SDLNet_AllocPacket(COOP_NET_MAX_DATAGRAM + 1);
    s->tx = SDLNet_AllocPacket(COOP_NET_MAX_DATAGRAM);
    if (s->socket == NULL || s->rx == NULL || s->tx == NULL) {
        Sdl_Free(s);
        return NULL;
    }
    local = SDLNet_UDP_GetPeerAddress(s->socket, -1);
    s->port = local != NULL ? SDLNet_Read16(&local->port) : port;
    return s;
}

CoopTransport* CoopNetSdl_Host(uint16_t port, const CoopNetConfig* config) {
    SdlTransport* s = Sdl_Open(port);

    if (s == NULL) {
        return NULL;
    }
    s->core = CoopNetCore_CreateHost(config, Sdl_Tx, s);
    if (s->core == NULL) {
        Sdl_Free(s);
        return NULL;
    }
    return &s->base;
}

CoopTransport* CoopNetSdl_Connect(const char* host, uint16_t port, const CoopNetConfig* config) {
    SdlTransport* s = Sdl_Open(0);
    IPaddress address;
    uint32_t nonce;

    if (s == NULL) {
        return NULL;
    }
    if (SDLNet_ResolveHost(&address, host, port) != 0) {
        Sdl_Free(s);
        return NULL;
    }
    // Only has to differ from the last connection on this address, so a clock is enough.
    nonce = (uint32_t) SDL_GetPerformanceCounter() * 2654435761u + SDL_GetTicks();
    s->core = CoopNetCore_CreateClient(config, Sdl_Tx, s, Addr_Pack(&address), nonce, SDL_GetTicks());
    if (s->core == NULL) {
        Sdl_Free(s);
        return NULL;
    }
    return &s->base;
}

static SdlTransport* Relay_Open(const char* server, uint16_t port, const char* room, bool host,
                                const CoopNetConfig* config) {
    SdlTransport* s;
    IPaddress address;
    uint32_t nonce;

    if (server == NULL || server[0] == '\0' || !CoopRelay_CodeValid(room)) {
        return NULL;
    }
    s = Sdl_Open(0);
    if (s == NULL) {
        return NULL;
    }
    if (SDLNet_ResolveHost(&address, server, port) != 0) {
        Sdl_Free(s);
        return NULL;
    }
    s->relay = true;
    s->relayHost = host;
    s->relayHostState = COOP_RELAY_HOST_PENDING;
    s->relayJoinState = COOP_RELAY_JOIN_PENDING;
    s->relayAddress = address;
    memcpy(s->room, room, COOP_RELAY_CODE_LEN);
    s->room[COOP_RELAY_CODE_LEN] = '\0';
    if (host) {
        s->core = CoopNetCore_CreateHost(config, Sdl_Tx, s);
    } else {
        nonce = (uint32_t) SDL_GetPerformanceCounter() * 2654435761u + SDL_GetTicks();
        s->core = CoopNetCore_CreateClient(config, Sdl_Tx, s, Addr_Pack(&address), nonce, SDL_GetTicks());
    }
    if (s->core == NULL) {
        Sdl_Free(s);
        return NULL;
    }
    Relay_Send(s, host ? COOP_RELAY_TYPE_HOST_REGISTER : COOP_RELAY_TYPE_CLIENT_JOIN, &s->relayAddress, NULL, 0);
    s->nextControlMs = SDL_GetTicks() + RELAY_CONTROL_MS;
    return s;
}

CoopTransport* CoopNetSdl_HostRelay(const char* server, uint16_t port, const char* room, const CoopNetConfig* config) {
    SdlTransport* s = Relay_Open(server, port, room, true, config);

    return s != NULL ? &s->base : NULL;
}

CoopTransport* CoopNetSdl_ConnectRelay(const char* server, uint16_t port, const char* room,
                                       const CoopNetConfig* config) {
    SdlTransport* s = Relay_Open(server, port, room, false, config);

    return s != NULL ? &s->base : NULL;
}

uint16_t CoopNetSdl_Port(CoopTransport* t) {
    return ((SdlTransport*) t)->port;
}

bool CoopNetSdl_RelayReady(const CoopTransport* t) {
    const SdlTransport* s = (const SdlTransport*) t;

    return s == NULL || !s->relay || !s->relayHost || s->relayHostState == COOP_RELAY_HOST_REGISTERED;
}

int CoopNetSdl_RelayJoinState(const CoopTransport* t) {
    const SdlTransport* s = (const SdlTransport*) t;

    return (s != NULL && s->relay && !s->relayHost) ? s->relayJoinState : COOP_RELAY_JOIN_PENDING;
}

int CoopNetSdl_RelayHostState(const CoopTransport* t) {
    const SdlTransport* s = (const SdlTransport*) t;

    return (s != NULL && s->relay && s->relayHost) ? s->relayHostState : COOP_RELAY_HOST_PENDING;
}

static void Probe_Close(CoopRelayProbe* probe) {
    if (probe == NULL) {
        return;
    }
    if (probe->set != NULL && probe->socket != NULL) {
        SDLNet_UDP_DelSocket(probe->set, probe->socket);
    }
    if (probe->set != NULL) {
        SDLNet_FreeSocketSet(probe->set);
        probe->set = NULL;
    }
    if (probe->rx != NULL) {
        SDLNet_FreePacket(probe->rx);
        probe->rx = NULL;
    }
    if (probe->tx != NULL) {
        SDLNet_FreePacket(probe->tx);
        probe->tx = NULL;
    }
    if (probe->socket != NULL) {
        SDLNet_UDP_Close(probe->socket);
        probe->socket = NULL;
    }
}

// Closes the probe's socket and matches its SDLNet_Init.
static void Probe_Shutdown(CoopRelayProbe* probe) {
    bool wasOpen = probe->socket != NULL;

    Probe_Close(probe);
    if (wasOpen) {
        SDLNet_Quit();
    }
}

CoopRelayProbe* CoopRelayProbe_Create(void) {
    CoopRelayProbe* probe = calloc(1, sizeof(CoopRelayProbe));

    if (probe != NULL) {
        probe->result = COOP_RELAY_CHECK_RUNNING;
        probe->socket = NULL;
    }
    return probe;
}

static bool Probe_Send(CoopRelayProbe* probe) {
    uint8_t packet[COOP_RELAY_HEADER_SIZE];

    if (probe->socket == NULL || probe->tx == NULL) {
        return false;
    }
    memcpy(packet, COOP_RELAY_MAGIC, COOP_RELAY_MAGIC_LEN);
    packet[COOP_RELAY_MAGIC_LEN] = COOP_RELAY_TYPE_CHECK;
    memcpy(packet + COOP_RELAY_MAGIC_LEN + 1, probe->room, COOP_RELAY_CODE_LEN);
    memcpy(probe->tx->data, packet, sizeof(packet));
    probe->tx->len = sizeof(packet);
    probe->tx->address = probe->address;
    return SDLNet_UDP_Send(probe->socket, -1, probe->tx) != 0;
}

bool CoopRelayProbe_Start(CoopRelayProbe* probe, const char* server, uint16_t port, const char* room) {
    bool hasRoom = (room != NULL) && (room[0] != '\0');

    if (probe == NULL || server == NULL || server[0] == '\0') {
        return false;
    }
    if (hasRoom && !CoopRelay_CodeValid(room)) {
        return false;
    }
    Probe_Shutdown(probe);
    probe->result = COOP_RELAY_CHECK_RUNNING;
    probe->clients = 0;
    probe->sends = 0;
    if (hasRoom) {
        memcpy(probe->room, room, COOP_RELAY_CODE_LEN);
    } else {
        memcpy(probe->room, COOP_RELAY_CHECK_NO_ROOM, COOP_RELAY_CODE_LEN);
    }
    if (SDLNet_Init() != 0) {
        return false;
    }
    if (SDLNet_ResolveHost(&probe->address, server, port) != 0) {
        SDLNet_Quit();
        return false;
    }
    probe->socket = SDLNet_UDP_Open(0);
    probe->rx = SDLNet_AllocPacket(COOP_RELAY_HEADER_SIZE + 8);
    probe->tx = SDLNet_AllocPacket(COOP_RELAY_HEADER_SIZE);
    probe->set = SDLNet_AllocSocketSet(1);
    if (probe->socket == NULL || probe->rx == NULL || probe->tx == NULL || probe->set == NULL ||
        SDLNet_UDP_AddSocket(probe->set, probe->socket) == -1) {
        Probe_Close(probe);
        SDLNet_Quit();
        probe->result = COOP_RELAY_CHECK_NO_ANSWER;
        return false;
    }
    probe->startedMs = SDL_GetTicks();
    probe->nextSendMs = probe->startedMs + 400;
    if (Probe_Send(probe)) {
        probe->sends = 1;
    }
    return true;
}

void CoopRelayProbe_Tick(CoopRelayProbe* probe, uint32_t nowMs) {
    uint8_t* data;
    uint32_t size;
    int status;

    if (probe == NULL || probe->result != COOP_RELAY_CHECK_RUNNING || probe->socket == NULL) {
        return;
    }
    if (SDLNet_CheckSockets(probe->set, 0) > 0 && SDLNet_SocketReady(probe->socket)) {
        while (SDLNet_UDP_Recv(probe->socket, probe->rx) > 0) {
            data = probe->rx->data;
            size = (uint32_t) probe->rx->len;
            if (size < COOP_RELAY_HEADER_SIZE + 2 || memcmp(data, COOP_RELAY_MAGIC, COOP_RELAY_MAGIC_LEN) != 0 ||
                data[COOP_RELAY_MAGIC_LEN] != COOP_RELAY_TYPE_CHECK_REPLY ||
                memcmp(data + COOP_RELAY_MAGIC_LEN + 1, probe->room, COOP_RELAY_CODE_LEN) != 0) {
                continue;
            }
            status = data[COOP_RELAY_HEADER_SIZE];
            if (status < 0 || status > 3) {
                continue;
            }
            probe->result = CoopRelay_CheckResultFromWire((uint8_t) status);
            probe->clients = data[COOP_RELAY_HEADER_SIZE + 1];
            Probe_Shutdown(probe);
            return;
        }
    }
    if ((int32_t) (nowMs - probe->nextSendMs) >= 0 && probe->sends < 3) {
        Probe_Send(probe);
        probe->sends++;
        probe->nextSendMs = nowMs + 400;
    }
    if ((int32_t) (nowMs - probe->startedMs) >= 2000) {
        probe->result = COOP_RELAY_CHECK_NO_ANSWER;
        Probe_Shutdown(probe);
    }
}

int CoopRelayProbe_Result(const CoopRelayProbe* probe) {
    return probe != NULL ? probe->result : COOP_RELAY_CHECK_NO_ANSWER;
}

int CoopRelayProbe_Clients(const CoopRelayProbe* probe) {
    return probe != NULL ? probe->clients : 0;
}

void CoopRelayProbe_Destroy(CoopRelayProbe* probe) {
    if (probe == NULL) {
        return;
    }
    Probe_Shutdown(probe);
    free(probe);
}

#endif
