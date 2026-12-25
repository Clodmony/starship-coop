// Test program for the co-op session handshake (WP-21). tools/coop/session_test.py drives it; see docs/coop/QA.md.
//
//   coop_session_test sim
//       The session over the real transport core in a seeded virtual network: no sockets, no real time. Every
//       mismatch, a match, lossy links, two clients, broken and silent peers, raw peers that push game messages
//       before the welcome, three clients picking characters and starting a level. Then the session on a scripted
//       transport: every failure and time-out on demand, to the millisecond. Prints one line, exits 0 on PASS.
//   coop_session_test host --port-file F [--clients N] [--players N] [identity options] [--out FILE] [--max-seconds S]
//                          [--eager N] [--start-level N] [--start-with N]
//   coop_session_test client --connect HOST:PORT [--pick NAME]... [--players N] [identity options] [--out FILE]
//                            [--max-seconds S] [--eager N] [--pick-delay-ms N] [--wait-level 1]
//       Real processes over UDP. Each writes what happened as JSON. --eager sends N game messages straight into the
//       transport, past CoopSession_Send, as soon as it has a connection; the session on the other side must drop
//       them. --pick names a character (falco, slippy, peppy, fox) to ask for after the welcome; several go in order,
//       the next one after each refusal. With --players a client stays until the first N players all hold a
//       character, and the JSON has that roster. --pick-delay-ms waits that long before each pick. --start-level has
//       the host try to start that level on every loop once --start-with clients (default: all of them) have joined,
//       and count the tries that fail. --wait-level has a client stay until a level has started. The JSON has the
//       side's own UDP port, so a test can tell which client's packets a relay dropped (#309).
//
// Identity options: --build TEXT --platform TEXT --rom HEX (repeat for several archives) --cvar NAME=VALUE (repeat).
// Defaults: build "test-build", this machine's platform, ROM US 1.0, every CVar at its default.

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
#include "port/coop/session/sim_cvars.h"

#define ROM_US10 0x76924CA9u
#define ROM_OTHER 0x94F1D5A7u
#define TEST_PAYLOAD "session test"

#define NO_PLAYER COOP_CHARACTER_NO_PLAYER
#define UNPICKED COOP_CHARACTER_UNPICKED
#define FOX COOP_CHARACTER_FOX
#define FALCO COOP_CHARACTER_FALCO
#define SLIPPY COOP_CHARACTER_SLIPPY
#define PEPPY COOP_CHARACTER_PEPPY

static void Fail(const char* scenario, const char* what) {
    printf("sim: FAIL %s: %s\n", scenario, what);
    exit(1);
}

#define EXPECT(cond, scenario, what) \
    do {                             \
        if (!(cond)) {               \
            Fail(scenario, what);    \
        }                            \
    } while (0)

// ---- Identities ----

static int32_t Default_Int(const char* name, int32_t defaultValue) {
    (void) name;
    return defaultValue;
}

static float Default_Float(const char* name, float defaultValue) {
    (void) name;
    return defaultValue;
}

static void Id_Default(CoopIdentity* id) {
    memset(id, 0, sizeof(*id));
    snprintf(id->build, sizeof(id->build), "test-build");
    CoopIdentity_Platform(id->platform, sizeof(id->platform));
    id->romCount = 1;
    id->roms[0] = ROM_US10;
    id->cvarTable = CoopSimCvars_TableHash();
    id->cvarCount = CoopSimCvars_Count();
    CoopSimCvars_Read(id->cvars, Default_Int, Default_Float);
}

static bool Id_SetCvar(CoopIdentity* id, const char* name, int32_t value) {
    char each[64];
    uint16_t i;

    for (i = 0; i < id->cvarCount; i++) {
        CoopSimCvars_Name(i, each, sizeof(each));
        if (strcmp(each, name) == 0) {
            id->cvars[i] = value;
            return true;
        }
    }
    return false;
}

// ---- Virtual network: the real transport core, a fake clock, a lossy queue ----

#define SIM_HOST 1
#define SIM_NODES 6
#define SIM_MAX_PACKETS 8192
#define SIM_STEP_MS 5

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
    uint64_t rng;
    uint32_t lossPercent;
    uint32_t latencyMs;
    uint32_t dropped;
    CoopNetCore* cores[SIM_NODES];
} sNet;

static uint32_t Sim_Random(void) {
    // SplitMix64
    uint64_t z = (sNet.rng += 0x9E3779B97F4A7C15ull);

    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return (uint32_t) ((z ^ (z >> 31)) >> 32);
}

static void Sim_Tx(void* user, CoopNetAddr to, const uint8_t* data, uint16_t size) {
    SimPacket* p;

    if (Sim_Random() % 100 < sNet.lossPercent) {
        sNet.dropped++;
        return;
    }
    if (sNet.count == SIM_MAX_PACKETS) {
        Fail("network", "the virtual network ran out of room");
    }
    p = &sNet.packets[sNet.count++];
    p->due = sNet.now + sNet.latencyMs + (sNet.latencyMs ? Sim_Random() % (sNet.latencyMs + 1) : 0);
    p->from = (CoopNetAddr) (uintptr_t) user;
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

static CoopTransport* Sim_Transport(int addr) {
    CoopNetConfig config = { 0 };
    SimTransport* st = calloc(1, sizeof(*st));

    st->base.ops = &sSimOps;
    st->addr = addr;
    if (addr == SIM_HOST) {
        st->core = CoopNetCore_CreateHost(&config, Sim_Tx, (void*) (uintptr_t) addr);
    } else {
        st->core = CoopNetCore_CreateClient(&config, Sim_Tx, (void*) (uintptr_t) addr, SIM_HOST,
                                            (uint32_t) (addr * 7919u + Sim_Random()), sNet.now);
    }
    sNet.cores[addr] = st->core;
    return &st->base;
}

static void Sim_Reset(uint64_t seed, uint32_t lossPercent, uint32_t latencyMs) {
    if (sNet.packets == NULL) {
        sNet.packets = malloc(sizeof(SimPacket) * SIM_MAX_PACKETS);
    }
    sNet.count = 0;
    sNet.now = (uint32_t) (seed * 1000003u); // also wraps the 32-bit clock for some seeds
    sNet.rng = seed;
    sNet.lossPercent = lossPercent;
    sNet.latencyMs = latencyMs;
    sNet.dropped = 0;
    memset(sNet.cores, 0, sizeof(sNet.cores));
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

// ---- What one side saw ----

typedef struct {
    uint32_t events;
    uint32_t joined;
    uint32_t refused;
    uint32_t ended;
    uint32_t left;
    uint32_t diff;
    CoopSessionEnd end;
    CoopSessionEnd refusedEnd; // of the REFUSED event; on a client ENDED follows with an end of its own
    uint8_t playerIndex;
    uint8_t seatCount; // JOINED: 1, or 2 for a split-screen pair
    uint32_t messages;      // TEST_SESSION with its payload
    uint32_t otherMessages; // anything else above the session range
    uint32_t rosters;       // ROSTER events. Not in `events`: they come along with JOINED and LEFT.
    uint32_t pickRefused;
    uint8_t refusedCharacter;
    uint32_t levelStarts;
    CoopLevelStart levelStart; // of the last LEVEL_START
    char text[COOP_SESSION_TEXT];
    char endText[COOP_SESSION_TEXT]; // of the last LEFT or ENDED
    // Of the last PICK_REFUSED.
    char pickText[COOP_SESSION_TEXT];
    // The session survives: RECOVER events, the last one's reason, player and text; LEFT with `away`; JOINED with
    // `rejoined`.
    uint32_t recovers;
    uint8_t recoverReason;
    uint8_t recoverPlayer;
    char recoverText[COOP_SESSION_TEXT];
    uint32_t leftAway;
    uint32_t rejoined;
    uint32_t resumed; // JOINED with `resume` (decision 0016 part A)
} Side;

static void Side_Record(Side* side, const CoopSessionEvent* ev) {
    EXPECT(ev->text != NULL, "events", "an event has no text");
    EXPECT(ev->type == COOP_SESSION_EV_JOINED || ev->type == COOP_SESSION_EV_RECOVER || ev->playerIndex == 0, "events",
           "a stale field in an event");
    EXPECT(ev->type == COOP_SESSION_EV_RECOVER || ev->reason == 0, "events", "a stale reason in an event");
    EXPECT(ev->type == COOP_SESSION_EV_LEFT || !ev->away, "events", "a stale away flag in an event");
    EXPECT(ev->type == COOP_SESSION_EV_JOINED || !ev->rejoined, "events", "a stale rejoined flag in an event");
    EXPECT((ev->type == COOP_SESSION_EV_JOINED && ev->rejoined) || !ev->resume, "events", "a stale resume flag in an event");
    EXPECT(ev->type == COOP_SESSION_EV_JOINED || ev->seatCount == 0, "events", "a stale seat count in an event");
    EXPECT(ev->type == COOP_SESSION_EV_MESSAGE || (ev->msgId == 0 && ev->size == 0 && ev->data == NULL), "events",
           "a stale field in an event");
    EXPECT(ev->type == COOP_SESSION_EV_PICK_REFUSED || ev->character == 0, "events", "a stale field in an event");
    EXPECT((ev->type == COOP_SESSION_EV_LEVEL_START) == (ev->levelStart != NULL), "events",
           "a level start without its level, or a stale field in an event");
    if (ev->type == COOP_SESSION_EV_ROSTER) {
        side->rosters++;
        return;
    }
    side->events++;
    switch (ev->type) {
        case COOP_SESSION_EV_JOINED:
            side->joined++;
            side->rejoined += ev->rejoined;
            side->resumed += ev->resume;
            side->playerIndex = ev->playerIndex;
            side->seatCount = ev->seatCount;
            side->diff = ev->diff;
            snprintf(side->text, sizeof(side->text), "%s", ev->text);
            break;
        case COOP_SESSION_EV_REFUSED:
            side->refused++;
            side->diff = ev->diff;
            side->end = ev->end;
            side->refusedEnd = ev->end;
            snprintf(side->text, sizeof(side->text), "%s", ev->text);
            break;
        case COOP_SESSION_EV_LEFT:
            side->left++;
            side->leftAway += ev->away;
            side->end = ev->end;
            snprintf(side->endText, sizeof(side->endText), "%s", ev->text);
            break;
        case COOP_SESSION_EV_ENDED:
            side->ended++;
            side->end = ev->end;
            snprintf(side->endText, sizeof(side->endText), "%s", ev->text);
            if (!side->refused) {
                snprintf(side->text, sizeof(side->text), "%s", ev->text);
            }
            break;
        case COOP_SESSION_EV_MESSAGE:
            if (ev->msgId == COOP_MSG_TEST_SESSION && ev->size == sizeof(TEST_PAYLOAD) &&
                memcmp(ev->data, TEST_PAYLOAD, sizeof(TEST_PAYLOAD)) == 0) {
                side->messages++;
            } else {
                side->otherMessages++;
            }
            break;
        case COOP_SESSION_EV_PICK_REFUSED:
            side->pickRefused++;
            side->refusedCharacter = ev->character;
            snprintf(side->pickText, sizeof(side->pickText), "%s", ev->text);
            break;
        case COOP_SESSION_EV_LEVEL_START:
            side->levelStarts++;
            side->levelStart = *ev->levelStart;
            break;
        case COOP_SESSION_EV_RECOVER:
            side->recovers++;
            side->recoverReason = ev->reason;
            side->recoverPlayer = ev->playerIndex;
            snprintf(side->recoverText, sizeof(side->recoverText), "%s", ev->text);
            break;
        case COOP_SESSION_EV_ROSTER:
            break;
    }
}

// One poll of a session: every event goes to the side of its peer. A session that never stops talking is a failure,
// not a hang.
static uint32_t Drain(CoopSession* s, uint32_t now, Side* sides) {
    CoopSessionEvent ev;
    uint32_t n = 0;

    while (CoopSession_Poll(s, now, &ev)) {
        EXPECT(++n < 16, "events", "the session keeps producing events");
        Side_Record(&sides[ev.peer < 0 ? 0 : ev.peer], &ev);
    }
    return n;
}

// ---- Scenarios with sessions on both ends ----

#define MAX_CLIENTS 3

typedef struct {
    const CoopIdentity* host;
    const CoopIdentity* clients[MAX_CLIENTS];
    int clientCount;
    uint32_t lossPercent;
    uint32_t latencyMs;
    uint64_t seed;
    bool eager; // both ends push game messages into the transport without waiting for the handshake
} Setup;

typedef struct {
    Side host[COOP_NET_MAX_PEERS];
    Side client[MAX_CLIENTS];
    uint32_t hostIgnored;
    uint32_t clientIgnored[MAX_CLIENTS];
    bool lossy;
} Outcome;

// Enough to have one in flight before the hello and others behind it.
#define EAGER_MESSAGES 3

// Straight into the transport, past CoopSession_Send: what a broken or changed peer could do. Failing is normal while
// there is no connection yet.
static void Sim_Eager(CoopNetCore* core, int peer, uint32_t* sent) {
    if (core != NULL && *sent < EAGER_MESSAGES &&
        CoopNetCore_Send(core, peer, COOP_MSG_TEST_SESSION, TEST_PAYLOAD, sizeof(TEST_PAYLOAD), COOP_NET_RELIABLE,
                         sNet.now)) {
        (*sent)++;
    }
}

static void Sim_Run(const Setup* in, Outcome* out) {
    CoopSession* host;
    CoopSession* clients[MAX_CLIENTS];
    bool done[MAX_CLIENTS];
    uint32_t hostEager[MAX_CLIENTS] = { 0 };
    uint32_t clientEager[MAX_CLIENTS] = { 0 };
    uint32_t start;
    uint32_t quietSince = 0;
    int i;

    memset(out, 0, sizeof(*out));
    out->lossy = in->lossPercent > 0;
    Sim_Reset(in->seed, in->lossPercent, in->latencyMs);
    start = sNet.now;
    host = CoopSession_Host(Sim_Transport(SIM_HOST), in->host);
    for (i = 0; i < in->clientCount; i++) {
        clients[i] = CoopSession_Join(Sim_Transport(2 + i), in->clients[i], sNet.now);
        done[i] = false;
    }

    // 60 s of virtual time is far past every timeout in the session and the transport.
    while (sNet.now - start < 60000) {
        CoopSessionEvent ev;
        bool allDone = true;
        uint32_t burst = 0;

        Sim_Step();
        // Before the polls: the first message goes out before the session has a chance to say hello.
        for (i = 0; in->eager && i < in->clientCount; i++) {
            Sim_Eager(sNet.cores[SIM_HOST], i, &hostEager[i]);
            Sim_Eager(sNet.cores[2 + i], 0, &clientEager[i]);
        }
        while (CoopSession_Poll(host, sNet.now, &ev)) {
            EXPECT(++burst < 16, "events", "the host keeps producing events");
            Side_Record(&out->host[ev.peer], &ev);
            if (ev.type == COOP_SESSION_EV_JOINED) {
                CoopSession_Send(host, ev.peer, COOP_MSG_TEST_SESSION, TEST_PAYLOAD, sizeof(TEST_PAYLOAD),
                                 COOP_NET_RELIABLE);
            }
        }
        for (i = 0; i < in->clientCount; i++) {
            Side* side = &out->client[i];

            if (done[i]) {
                continue;
            }
            while (!done[i] && CoopSession_Poll(clients[i], sNet.now, &ev)) {
                Side_Record(side, &ev);
                if (ev.type == COOP_SESSION_EV_JOINED) {
                    CoopSession_Send(clients[i], 0, COOP_MSG_TEST_SESSION, TEST_PAYLOAD, sizeof(TEST_PAYLOAD),
                                     COOP_NET_RELIABLE);
                }
                if (side->ended) {
                    done[i] = true;
                }
            }
            // A client that got in leaves once its test message is answered and its own one has arrived.
            if (!done[i] && side->joined && side->messages > 0) {
                CoopNetStats stats;

                if (CoopNetCore_Stats(sNet.cores[2 + i], 0, &stats) && stats.pending == 0) {
                    CoopSession_Close(clients[i]);
                    clients[i] = NULL;
                    done[i] = true;
                }
            }
            allDone = allDone && done[i];
        }
        if (allDone) {
            // Give the host time to see each client go and to drop the refused ones.
            if (quietSince == 0) {
                quietSince = sNet.now | 1;
            } else if (sNet.now - quietSince > COOP_SESSION_REFUSE_LINGER_MS + 8000) {
                break;
            }
        }
    }
    out->hostIgnored = CoopSession_Ignored(host);
    for (i = 0; i < in->clientCount; i++) {
        if (clients[i] != NULL) {
            out->clientIgnored[i] = CoopSession_Ignored(clients[i]);
            CoopSession_Close(clients[i]);
        }
    }
    CoopSession_Close(host);
}

// What Run_Pair expects the host to refuse, apart from the session's own idea of it (decision 0010: not the platform).
#define REFUSES (COOP_ID_DIFF_BUILD | COOP_ID_DIFF_ROM | COOP_ID_DIFF_CVARS)

static void Run_Pair(const char* name, const CoopIdentity* host, const CoopIdentity* client, uint32_t loss,
                     uint64_t seed, Outcome* out) {
    Setup s;

    (void) name;
    memset(&s, 0, sizeof(s));
    s.host = host;
    s.clients[0] = client;
    s.clientCount = 1;
    s.lossPercent = loss;
    s.latencyMs = loss ? 40 : 5;
    s.seed = seed;
    // In a run that ends in a refusal, nothing may get through at all. A match may let the last ones in.
    s.eager = (CoopIdentity_Compare(host, client) & REFUSES) != 0;
    Sim_Run(&s, out);
}

// Both sides refused, with the same text naming what differs, and no game message got through.
static void Check_Refused(const char* name, const Outcome* o, uint32_t diff, const char* needle) {
    const Side* h = &o->host[0];
    const Side* c = &o->client[0];

    EXPECT(h->refused && !h->joined, name, "host did not refuse");
    EXPECT(c->refused && !c->joined, name, "client was not told it was refused");
    EXPECT(c->ended && c->end == COOP_SESSION_END_REFUSED, name, "client did not end with the refusal");
    EXPECT(h->end == COOP_SESSION_END_REFUSED, name, "host event does not say it refused");
    EXPECT(h->diff == diff && c->diff == diff, name, "wrong reasons");
    EXPECT(strcmp(h->text, c->text) == 0, name, "host and client got different texts");
    EXPECT(strstr(c->text, needle) != NULL, name, "the text does not say what differs");
    EXPECT(h->messages == 0 && c->messages == 0, name, "a game message passed a refused handshake");
    // Both ends pushed game messages. On a clean link each session must have dropped some, or the line above proves
    // nothing. On a lossy one the other side can be gone before they arrive.
    EXPECT(o->lossy || (o->hostIgnored > 0 && o->clientIgnored[0] > 0), name, "nothing was held back");
    EXPECT(!h->left, name, "a refused client counted as one that left");
}

// On a lossy link all three goodbyes can be lost, so the host may only see the client leave by timeout.
static void Check_Joined(const char* name, const Outcome* o, uint32_t diff, bool lossy) {
    const Side* h = &o->host[0];
    const Side* c = &o->client[0];

    EXPECT(h->joined && c->joined, name, "the handshake did not let a matching client in");
    EXPECT(!h->refused && !c->refused, name, "a matching client was refused");
    EXPECT(h->diff == diff && c->diff == diff, name, "wrong warnings");
    EXPECT(c->playerIndex == 1, name, "the first client is not player 1");
    EXPECT(h->messages == 1 && c->messages == 1, name, "game messages did not pass after the welcome");
    EXPECT(h->left && (h->end == COOP_SESSION_END_CLOSED || (lossy && h->end == COOP_SESSION_END_TIMEOUT)), name,
           "host did not see the client leave");
    EXPECT(strcmp(h->text, c->text) == 0, name, "host and client got different texts");
}

static void Sim_Mismatches(void) {
    CoopIdentity a, b;
    Outcome o;
    uint16_t i;

    Id_Default(&a);

    b = a;
    Run_Pair("match", &a, &b, 0, 1, &o);
    Check_Joined("match", &o, 0, false);
    EXPECT(o.client[0].text[0] == '\0', "match", "a match produced a message");

    b = a;
    snprintf(b.build, sizeof(b.build), "other-build");
    Run_Pair("build", &a, &b, 0, 2, &o);
    Check_Refused("build", &o, COOP_ID_DIFF_BUILD,
                  "Different game builds: host test-build, joining player other-build");

    b = a;
    b.roms[0] = ROM_OTHER;
    Run_Pair("rom", &a, &b, 0, 3, &o);
    Check_Refused("rom", &o, COOP_ID_DIFF_ROM, "host US 1.0 (76924CA9), joining player US (94F1D5A7)");

    b = a;
    b.romCount = 2;
    b.roms[1] = 0x12345678;
    Run_Pair("rom_extra", &a, &b, 0, 4, &o);
    Check_Refused("rom_extra", &o, COOP_ID_DIFF_ROM, "unknown ROM (12345678)");

    b = a;
    EXPECT(Id_SetCvar(&b, "gInvincible", 1), "cvar", "gInvincible is not in the table");
    Run_Pair("cvar", &a, &b, 0, 5, &o);
    Check_Refused("cvar", &o, COOP_ID_DIFF_CVARS, "Setting \"Invincible\" (gInvincible): host 0, joining player 1.");

    b = a;
    EXPECT(Id_SetCvar(&b, "gSkipBriefing", 1), "cvar_skip_briefing", "gSkipBriefing is not in the table");
    Run_Pair("cvar_skip_briefing", &a, &b, 0, 11, &o);
    Check_Refused("cvar_skip_briefing", &o, COOP_ID_DIFF_CVARS,
                  "Setting \"Skip briefing\" (gSkipBriefing): host 0, joining player 1.");

    b = a;
    EXPECT(Id_SetCvar(&b, "gCoopDebugPlayerCount", 2), "cvar_player_count",
           "gCoopDebugPlayerCount is not in the table");
    Run_Pair("cvar_player_count", &a, &b, 0, 12, &o);
    Check_Refused("cvar_player_count", &o, COOP_ID_DIFF_CVARS,
                  "Setting \"Debug: player count\" (gCoopDebugPlayerCount): host 1, joining player 2.");

    b = a;
    for (i = 0; i < 9; i++) {
        b.cvars[i] ^= 1;
    }
    Run_Pair("many_cvars", &a, &b, 0, 6, &o);
    Check_Refused("many_cvars", &o, COOP_ID_DIFF_CVARS, "And 3 more settings differ.");

    b = a;
    b.cvarTable ^= 1;
    Run_Pair("cvar_table", &a, &b, 0, 7, &o);
    Check_Refused("cvar_table", &o, COOP_ID_DIFF_CVARS, "Different lists of game settings");

    b = a;
    EXPECT(Id_SetCvar(&b, "gCheckpoint.0.Set", 1), "checkpoint", "checkpoints are not in the table");
    Run_Pair("checkpoint", &a, &b, 0, 8, &o);
    Check_Refused("checkpoint", &o, COOP_ID_DIFF_CVARS, "Setting \"Checkpoint\" (gCheckpoint.0.Set)");

    // A difference in platform alone gets in, with a warning both players read (decision 0010). With a build
    // difference on top it refuses, and the refusal names the platform too.
    b = a;
    snprintf(b.platform, sizeof(b.platform), "Linux x86-64 GCC 13.2");
    snprintf(a.platform, sizeof(a.platform), "Windows x86-64 MSVC 1944");
    Run_Pair("platform", &a, &b, 0, 9, &o);
    Check_Joined("platform", &o, COOP_ID_DIFF_PLATFORM, false);
    EXPECT(strstr(o.client[0].text, "Different platforms: host Windows x86-64 MSVC 1944, joining player Linux x86-64 "
                                    "GCC 13.2.") != NULL,
           "platform", "both players should read what differs");

    snprintf(b.build, sizeof(b.build), "other-build");
    Run_Pair("platform_build", &a, &b, 0, 10, &o);
    Check_Refused("platform_build", &o, COOP_ID_DIFF_BUILD | COOP_ID_DIFF_PLATFORM, "Different platforms: host");
}

// The outcome must not depend on the link: a refusal arrives through loss too, and so does a welcome. The one limit
// is the linger time: a refusal gets about five tries in it, and a bad enough link can lose them all. Then the client
// only sees the host go, which still lets nothing through.
static uint32_t Sim_Lossy(uint32_t seeds) {
    CoopIdentity a, b;
    Outcome o;
    uint32_t seed;
    uint32_t dropped = 0;
    uint32_t unheard = 0;

    Id_Default(&a);
    for (seed = 1; seed <= seeds; seed++) {
        uint32_t loss = 10 + seed % 31; // 10 to 40 percent

        b = a;
        Run_Pair("lossy_match", &a, &b, loss, 1000 + seed, &o);
        Check_Joined("lossy_match", &o, 0, true);
        dropped += sNet.dropped;

        snprintf(b.build, sizeof(b.build), "other-build");
        Run_Pair("lossy_refuse", &a, &b, loss, 2000 + seed, &o);
        if (o.client[0].refused == 0 && o.client[0].end == COOP_SESSION_END_CLOSED) {
            EXPECT(o.host[0].refused == 1 && o.client[0].joined == 0, "lossy_refuse", "a client got past a refusal");
            EXPECT(o.host[0].messages == 0 && o.client[0].messages == 0, "lossy_refuse", "a game message got through");
            unheard++;
        } else {
            Check_Refused("lossy_refuse", &o, COOP_ID_DIFF_BUILD, "Different game builds");
        }
        dropped += sNet.dropped;
    }
    EXPECT(dropped > 0, "lossy", "the virtual network dropped nothing, so this run proves nothing");
    EXPECT(unheard * 10 <= seeds, "lossy", "too many refusals never arrived");
    return dropped;
}

// One client matches and one does not: the host takes the one and refuses the other.
static void Sim_TwoClients(void) {
    CoopIdentity a, good, bad;
    Setup s;
    Outcome o;
    int i;
    int joined = 0, refused = 0;

    Id_Default(&a);
    good = a;
    bad = a;
    Id_SetCvar(&bad, "gRapidFire", 1);
    memset(&s, 0, sizeof(s));
    s.host = &a;
    s.clients[0] = &bad;
    s.clients[1] = &good;
    s.clientCount = 2;
    s.latencyMs = 10;
    s.seed = 77;
    Sim_Run(&s, &o);
    for (i = 0; i < COOP_NET_MAX_PEERS; i++) {
        joined += o.host[i].joined;
        refused += o.host[i].refused;
    }
    EXPECT(joined == 1 && refused == 1, "two_clients", "host did not take one client and refuse the other");
    EXPECT(o.client[0].refused && strstr(o.client[0].text, "Rapid fire") != NULL, "two_clients",
           "the client with other settings was not refused");
    EXPECT(o.client[1].joined && o.client[1].messages == 1, "two_clients", "the matching client did not get in");
}

// ---- Scenarios with a raw transport on one end ----

// Runs the virtual network until cond or limit ms; polls the session each step and records into side.
typedef bool (*CondFn)(void* user);

static void Pump(CoopSession* s, Side* sides, uint32_t limitMs, CondFn cond, void* user) {
    uint32_t start = sNet.now;

    while (sNet.now - start < limitMs && !(cond && cond(user))) {
        Sim_Step();
        if (s != NULL) {
            Drain(s, sNet.now, sides);
        }
    }
}

// Waits for one event on a raw transport. Returns false on timeout.
static bool Raw_Wait(CoopTransport* t, CoopSession* s, Side* sides, CoopNetEventType type, uint16_t msgId,
                     CoopNetEvent* out, uint32_t limitMs) {
    uint32_t start = sNet.now;

    while (sNet.now - start < limitMs) {
        Sim_Step();
        if (s != NULL) {
            Drain(s, sNet.now, sides);
        }
        while (t->ops->poll(t, out)) {
            if (out->type == type && (type != COOP_NET_EVENT_MESSAGE || out->msgId == msgId)) {
                return true;
            }
        }
    }
    return false;
}

// A hello that cannot be read is refused as malformed; a game message before the hello is ignored.
static void Sim_BrokenClients(void) {
    CoopIdentity a;
    CoopSession* host;
    CoopTransport* raw;
    CoopNetEvent net;
    Side sides[COOP_NET_MAX_PEERS];
    uint8_t junk[40];
    uint32_t reasons;

    Id_Default(&a);
    Sim_Reset(5, 0, 5);
    memset(sides, 0, sizeof(sides));
    host = CoopSession_Host(Sim_Transport(SIM_HOST), &a);
    raw = Sim_Transport(2);
    EXPECT(Raw_Wait(raw, host, sides, COOP_NET_EVENT_CONNECTED, 0, &net, 3000), "malformed", "no connection");
    EXPECT(raw->ops->send(raw, 0, COOP_MSG_TEST_SESSION, TEST_PAYLOAD, sizeof(TEST_PAYLOAD), COOP_NET_RELIABLE),
           "malformed", "send failed");
    memset(junk, 0xEE, sizeof(junk));
    EXPECT(raw->ops->send(raw, 0, COOP_MSG_SESSION_HELLO, junk, sizeof(junk), COOP_NET_RELIABLE), "malformed",
           "send failed");
    EXPECT(Raw_Wait(raw, host, sides, COOP_NET_EVENT_MESSAGE, COOP_MSG_SESSION_REFUSE, &net, 3000), "malformed",
           "no refusal for a broken hello");
    reasons = (uint32_t) net.data[0] | ((uint32_t) net.data[1] << 8);
    EXPECT(reasons == COOP_SESSION_REFUSE_MALFORMED, "malformed", "refusal does not say the hello was broken");
    EXPECT(sides[0].refused && strstr(sides[0].text, "cannot read") != NULL, "malformed", "host text is wrong");
    EXPECT(sides[0].messages == 0 && CoopSession_Ignored(host) == 1, "malformed",
           "a game message before the hello was not ignored");
    // The host lets go of the refused client by itself.
    EXPECT(Raw_Wait(raw, host, sides, COOP_NET_EVENT_DISCONNECTED, 0, &net, COOP_SESSION_REFUSE_LINGER_MS + 6000),
           "malformed", "host kept the refused client");
    raw->ops->close(raw);
    CoopSession_Close(host);

    // A client that never says hello is refused after the handshake time.
    Sim_Reset(6, 0, 5);
    memset(sides, 0, sizeof(sides));
    host = CoopSession_Host(Sim_Transport(SIM_HOST), &a);
    raw = Sim_Transport(2);
    EXPECT(Raw_Wait(raw, host, sides, COOP_NET_EVENT_CONNECTED, 0, &net, 3000), "silent_client", "no connection");
    EXPECT(!Raw_Wait(raw, host, sides, COOP_NET_EVENT_MESSAGE, COOP_MSG_SESSION_REFUSE, &net,
                     COOP_SESSION_HANDSHAKE_MS - 500),
           "silent_client", "refused before the handshake time");
    EXPECT(Raw_Wait(raw, host, sides, COOP_NET_EVENT_MESSAGE, COOP_MSG_SESSION_REFUSE, &net, 2000), "silent_client",
           "a silent client was not refused");
    EXPECT(sides[0].refused && strstr(sides[0].text, "did not finish in time") != NULL, "silent_client",
           "host text is wrong");
    raw->ops->close(raw);
    CoopSession_Close(host);
}

// A host that accepts the connection but never answers the hello: the client gives up with a clear reason.
static void Sim_SilentHost(void) {
    CoopIdentity a;
    CoopSession* client;
    CoopTransport* raw;
    CoopNetEvent net;
    Side sides[1];

    Id_Default(&a);
    Sim_Reset(7, 0, 5);
    memset(sides, 0, sizeof(sides));
    raw = Sim_Transport(SIM_HOST);
    client = CoopSession_Join(Sim_Transport(2), &a, sNet.now);
    EXPECT(Raw_Wait(raw, client, sides, COOP_NET_EVENT_MESSAGE, COOP_MSG_SESSION_HELLO, &net, 3000), "silent_host",
           "the client sent no hello");
    Pump(client, sides, COOP_SESSION_HANDSHAKE_MS + 1000, NULL, NULL);
    EXPECT(sides[0].ended && sides[0].end == COOP_SESSION_END_NO_HANDSHAKE, "silent_host",
           "client did not give up on a silent host");
    EXPECT(strstr(sides[0].text, "older build") != NULL, "silent_host", "client text is wrong");
    CoopSession_Close(client);
    raw->ops->close(raw);
}

// ---- Game messages before the welcome: a raw peer on the real transport core ----

// The same game message is sent before and after the welcome, so a count that stays at 0 before and goes to 1 after
// shows the session held it back, and not that it went missing.
static void Raw_Send(CoopTransport* raw, const char* name, uint16_t msgId, const void* data, uint16_t size) {
    EXPECT(raw->ops->send(raw, 0, msgId, data, size, COOP_NET_RELIABLE), name, "send failed");
}

static void Raw_Game(CoopTransport* raw, const char* name) {
    Raw_Send(raw, name, COOP_MSG_TEST_SESSION, TEST_PAYLOAD, sizeof(TEST_PAYLOAD));
}

// The handshake messages as a peer would send them. Return the size.
// The session id a raw host's welcome carries, low byte first; the tests of a client that comes back set it.
#define WELCOME_HEAD 10
static uint64_t sWireId = 0;

static uint16_t Wire_WelcomePair(const CoopIdentity* id, uint8_t player, uint8_t player2, uint8_t* out) {
    int i;

    out[0] = player;
    for (i = 0; i < 8; i++) {
        out[1 + i] = (uint8_t) (sWireId >> (8 * i));
    }
    out[9] = player2;
    return (uint16_t) (WELCOME_HEAD + CoopIdentity_Write(id, out + WELCOME_HEAD, COOP_NET_MAX_MESSAGE - WELCOME_HEAD));
}

static uint16_t Wire_Welcome(const CoopIdentity* id, uint8_t player, uint8_t* out) {
    return Wire_WelcomePair(id, player, 0, out);
}

static uint16_t Wire_Refuse(const CoopIdentity* id, uint32_t reasons, uint8_t* out) {
    out[0] = (uint8_t) reasons;
    out[1] = (uint8_t) (reasons >> 8);
    out[2] = (uint8_t) (reasons >> 16);
    out[3] = (uint8_t) (reasons >> 24);
    return (uint16_t) (4 + CoopIdentity_Write(id, out + 4, COOP_NET_MAX_MESSAGE - 4));
}

// A client session against a raw host, up to the point where the client has said hello.
static CoopSession* Raw_HostUp(CoopTransport** raw, const CoopIdentity* id, uint64_t seed, Side* side,
                               const char* name) {
    CoopSession* client;
    CoopNetEvent net;

    Sim_Reset(seed, 0, 5);
    memset(side, 0, sizeof(*side));
    *raw = Sim_Transport(SIM_HOST);
    client = CoopSession_Join(Sim_Transport(2), id, sNet.now);
    EXPECT(Raw_Wait(*raw, client, side, COOP_NET_EVENT_MESSAGE, COOP_MSG_SESSION_HELLO, &net, 3000), name,
           "the client sent no hello");
    return client;
}

// The client holds back game messages until the welcome, and for good after a refusal.
static void Sim_RawHost(void) {
    const char* name = "raw_host";
    CoopIdentity a, other;
    CoopSession* client;
    CoopTransport* raw;
    CoopNetEvent net;
    Side side;
    uint8_t buf[COOP_NET_MAX_MESSAGE];
    uint16_t size;

    Id_Default(&a);
    client = Raw_HostUp(&raw, &a, 8, &side, name);
    EXPECT(!CoopSession_Send(client, 0, COOP_MSG_TEST_SESSION, TEST_PAYLOAD, sizeof(TEST_PAYLOAD), COOP_NET_RELIABLE),
           name, "the client could send before the welcome");
    Raw_Game(raw, name);
    Pump(client, &side, 300, NULL, NULL);
    EXPECT(side.messages == 0, name, "a game message reached a client before the welcome");
    EXPECT(CoopSession_Ignored(client) == 1, name, "the client did not count the message it dropped");

    size = Wire_Welcome(&a, 1, buf);
    Raw_Send(raw, name, COOP_MSG_SESSION_WELCOME, buf, size);
    Pump(client, &side, 300, NULL, NULL);
    EXPECT(side.joined == 1 && side.playerIndex == 1, name, "the client did not take the welcome");
    Raw_Game(raw, name);
    Pump(client, &side, 300, NULL, NULL);
    EXPECT(side.messages == 1 && CoopSession_Ignored(client) == 1, name, "the game message did not pass the welcome");
    EXPECT(CoopSession_Send(client, 0, COOP_MSG_TEST_SESSION, TEST_PAYLOAD, sizeof(TEST_PAYLOAD), COOP_NET_RELIABLE),
           name, "the client could not send after the welcome");
    EXPECT(Raw_Wait(raw, client, &side, COOP_NET_EVENT_MESSAGE, COOP_MSG_TEST_SESSION, &net, 3000), name,
           "the client's game message did not arrive");
    CoopSession_Close(client);
    raw->ops->close(raw);

    // A message either side of the refusal: neither gets in.
    other = a;
    snprintf(other.build, sizeof(other.build), "other-build");
    client = Raw_HostUp(&raw, &a, 9, &side, name);
    Raw_Game(raw, name);
    size = Wire_Refuse(&other, COOP_ID_DIFF_BUILD, buf);
    Raw_Send(raw, name, COOP_MSG_SESSION_REFUSE, buf, size);
    Raw_Game(raw, name);
    Pump(client, &side, 300, NULL, NULL);
    EXPECT(side.refused == 1 && side.ended == 1 && !side.joined, name, "the client did not take the refusal");
    EXPECT(side.messages == 0 && side.otherMessages == 0, name, "a game message reached a refused client");
    EXPECT(CoopSession_Ignored(client) == 1, name, "the message before the refusal was not dropped");
    CoopSession_Close(client);
    raw->ops->close(raw);
}

// A host session against a raw client, up to the connection.
static CoopSession* Raw_ClientUp(CoopTransport** raw, const CoopIdentity* id, uint64_t seed, Side* sides,
                                 const char* name) {
    CoopSession* host;
    CoopNetEvent net;

    Sim_Reset(seed, 0, 5);
    memset(sides, 0, sizeof(Side) * COOP_NET_MAX_PEERS);
    host = CoopSession_Host(Sim_Transport(SIM_HOST), id);
    *raw = Sim_Transport(2);
    EXPECT(Raw_Wait(*raw, host, sides, COOP_NET_EVENT_CONNECTED, 0, &net, 3000), name, "no connection");
    return host;
}

// The host holds back game messages until the hello matched, and from a refused client for good.
static void Sim_RawClient(void) {
    const char* name = "raw_client";
    CoopIdentity a, other;
    CoopSession* host;
    CoopTransport* raw;
    CoopNetEvent net;
    Side sides[COOP_NET_MAX_PEERS];
    uint8_t buf[COOP_NET_MAX_MESSAGE];
    uint16_t size;

    Id_Default(&a);
    memset(buf, 0, 9);
    buf[0] = 0;
    size = (uint16_t) (9 + CoopIdentity_Write(&a, buf + 9, sizeof(buf) - 9));
    host = Raw_ClientUp(&raw, &a, 10, sides, name);
    EXPECT(!CoopSession_Send(host, 0, COOP_MSG_TEST_SESSION, TEST_PAYLOAD, sizeof(TEST_PAYLOAD), COOP_NET_RELIABLE),
           name, "the host could send before the hello");
    Raw_Game(raw, name);
    Pump(host, sides, 300, NULL, NULL);
    EXPECT(sides[0].messages == 0 && CoopSession_Ignored(host) == 1, name, "a game message reached the host early");

    Raw_Send(raw, name, COOP_MSG_SESSION_HELLO, buf, size);
    EXPECT(Raw_Wait(raw, host, sides, COOP_NET_EVENT_MESSAGE, COOP_MSG_SESSION_WELCOME, &net, 3000), name,
           "no welcome for a matching hello");
    EXPECT(sides[0].joined == 1 && net.data[0] == 1, name, "the host did not take the client as player 1");
    Raw_Game(raw, name);
    Pump(host, sides, 300, NULL, NULL);
    EXPECT(sides[0].messages == 1 && CoopSession_Ignored(host) == 1, name, "the game message did not pass the hello");
    CoopSession_Close(host);
    raw->ops->close(raw);

    // A message behind a hello that gets refused does not get in, and the host stays silent towards this client.
    other = a;
    snprintf(other.build, sizeof(other.build), "other-build");
    memset(buf, 0, 9);
    buf[0] = 0;
    size = (uint16_t) (9 + CoopIdentity_Write(&other, buf + 9, sizeof(buf) - 9));
    host = Raw_ClientUp(&raw, &a, 11, sides, name);
    Raw_Send(raw, name, COOP_MSG_SESSION_HELLO, buf, size);
    Raw_Game(raw, name);
    EXPECT(Raw_Wait(raw, host, sides, COOP_NET_EVENT_MESSAGE, COOP_MSG_SESSION_REFUSE, &net, 3000), name,
           "no refusal for another build");
    Pump(host, sides, 300, NULL, NULL);
    EXPECT(sides[0].refused == 1 && !sides[0].joined, name, "the host did not refuse");
    EXPECT(sides[0].messages == 0 && CoopSession_Ignored(host) == 1, name, "a game message got past a refusal");
    EXPECT(!CoopSession_Send(host, 0, COOP_MSG_TEST_SESSION, TEST_PAYLOAD, sizeof(TEST_PAYLOAD), COOP_NET_RELIABLE),
           name, "the host could send to a refused client");
    CoopSession_Close(host);
    raw->ops->close(raw);
}

// ---- A scripted transport: any event, any failure, and a record of every call ----

#define SCRIPT_T0 0xFFFFFC00u // scripted clocks start here, so the time-outs run across the 32-bit wrap
#define SCRIPT_EVENTS 8
#define SCRIPT_SENDS 64

typedef struct {
    int peer;
    uint16_t msgId;
    uint16_t size;
    CoopNetLane lane;
    uint8_t data[COOP_NET_MAX_MESSAGE];
} ScriptSent;

typedef struct {
    CoopTransport base;
    CoopNetEvent events[SCRIPT_EVENTS];
    uint32_t eventCount;
    uint32_t eventNext;
    uint8_t* given;     // payload of the last event, gone at the next poll as transport.h allows
    uint32_t skipSends; // this many sends go through first, then failSends counts
    uint32_t failSends; // this many sends fail, starting with the next one (after skipSends)
    ScriptSent sent[SCRIPT_SENDS];
    uint32_t sentCount;
    uint32_t disconnects[COOP_NET_MAX_PEERS];
    uint32_t pending; // what stats reports
    uint32_t closes;
} Script;

static bool Script_Send(CoopTransport* transport, int peer, uint16_t msgId, const void* data, uint16_t size,
                        CoopNetLane lane) {
    Script* t = (Script*) transport;
    ScriptSent* m;

    if (t->skipSends > 0) {
        t->skipSends--;
    } else if (t->failSends > 0) {
        t->failSends--;
        return false;
    }
    EXPECT(t->sentCount < SCRIPT_SENDS, "script", "more sends than the script has room for");
    m = &t->sent[t->sentCount++];
    m->peer = peer;
    m->msgId = msgId;
    m->size = size;
    m->lane = lane;
    if (size != 0) {
        memcpy(m->data, data, size);
    }
    return true;
}

static bool Script_Poll(CoopTransport* transport, CoopNetEvent* ev) {
    Script* t = (Script*) transport;

    free(t->given);
    t->given = NULL;
    if (t->eventNext == t->eventCount) {
        memset(ev, 0, sizeof(*ev));
        return false;
    }
    *ev = t->events[t->eventNext++];
    t->given = (uint8_t*) ev->data;
    return true;
}

static void Script_Disconnect(CoopTransport* transport, int peer) {
    Script* t = (Script*) transport;

    EXPECT(peer >= 0 && peer < COOP_NET_MAX_PEERS, "script", "disconnect of a peer that cannot exist");
    t->disconnects[peer]++;
}

static bool Script_Stats(CoopTransport* transport, int peer, CoopNetStats* out) {
    (void) peer;
    memset(out, 0, sizeof(*out));
    out->pending = ((Script*) transport)->pending;
    return true;
}

static void Script_Close(CoopTransport* transport) {
    Script* t = (Script*) transport;

    free(t->given);
    t->given = NULL;
    while (t->eventNext < t->eventCount) {
        free((void*) t->events[t->eventNext++].data);
    }
    t->closes++;
}

static const CoopTransportOps sScriptOps = { Script_Send, Script_Poll, Script_Disconnect, Script_Stats, Script_Close };

static void Script_Init(Script* t) {
    memset(t, 0, sizeof(*t));
    t->base.ops = &sScriptOps;
}

// Each payload gets a block of exactly its size and an empty one none at all, so a read past the end shows: at once
// for an empty payload, in the sanitizer run for the others.
static void Script_Add(Script* t, CoopNetEventType type, int peer, CoopNetEnd end, uint16_t msgId, const void* data,
                       uint16_t size) {
    CoopNetEvent* ev;
    uint8_t* copy = NULL;

    if (t->eventNext == t->eventCount) {
        t->eventNext = t->eventCount = 0;
    }
    EXPECT(t->eventCount < SCRIPT_EVENTS, "script", "more events than the script has room for");
    if (size != 0) {
        copy = malloc(size);
        memcpy(copy, data, size);
    }
    ev = &t->events[t->eventCount++];
    memset(ev, 0, sizeof(*ev));
    ev->type = type;
    ev->peer = peer;
    ev->end = end;
    ev->msgId = msgId;
    ev->size = size;
    ev->data = copy;
}

static void Script_Connected(Script* t, int peer) {
    Script_Add(t, COOP_NET_EVENT_CONNECTED, peer, COOP_NET_END_NONE, 0, NULL, 0);
}

static void Script_Gone(Script* t, int peer, CoopNetEnd end) {
    Script_Add(t, COOP_NET_EVENT_DISCONNECTED, peer, end, 0, NULL, 0);
}

static void Script_Message(Script* t, int peer, uint16_t msgId, const void* data, uint16_t size) {
    Script_Add(t, COOP_NET_EVENT_MESSAGE, peer, COOP_NET_END_NONE, msgId, data, size);
}

static void Script_Game(Script* t, int peer) {
    Script_Message(t, peer, COOP_MSG_TEST_SESSION, TEST_PAYLOAD, sizeof(TEST_PAYLOAD));
}

// Follow-up item 5: HELLO is one flags byte, 8 bytes of join code (zero padded), then the identity.
#define TEST_HELLO_HEAD 9

static void Script_HelloCode(Script* t, int peer, const CoopIdentity* id, uint8_t flags, const char* code) {
    uint8_t buf[COOP_NET_MAX_MESSAGE];

    memset(buf, 0, TEST_HELLO_HEAD);
    buf[0] = flags;
    if (code != NULL) {
        size_t n = strlen(code);

        EXPECT(n <= COOP_SESSION_JOIN_CODE_LEN, "script", "test join code too long");
        memcpy(buf + 1, code, n);
    }
    Script_Message(t, peer, COOP_MSG_SESSION_HELLO, buf,
                   (uint16_t) (TEST_HELLO_HEAD + CoopIdentity_Write(id, buf + TEST_HELLO_HEAD,
                                                                    sizeof(buf) - TEST_HELLO_HEAD)));
}

static void Script_HelloFlags(Script* t, int peer, const CoopIdentity* id, uint8_t flags) {
    Script_HelloCode(t, peer, id, flags, NULL);
}

static void Script_Hello(Script* t, int peer, const CoopIdentity* id) {
    Script_HelloFlags(t, peer, id, 0);
}

static void Script_Welcome(Script* t, const CoopIdentity* id, uint8_t player) {
    uint8_t buf[COOP_NET_MAX_MESSAGE];

    Script_Message(t, 0, COOP_MSG_SESSION_WELCOME, buf, Wire_Welcome(id, player, buf));
}

static void Script_WelcomePair(Script* t, const CoopIdentity* id, uint8_t player, uint8_t player2) {
    uint8_t buf[COOP_NET_MAX_MESSAGE];

    Script_Message(t, 0, COOP_MSG_SESSION_WELCOME, buf, Wire_WelcomePair(id, player, player2, buf));
}

static void Script_Refuse(Script* t, const CoopIdentity* id, uint32_t reasons) {
    uint8_t buf[COOP_NET_MAX_MESSAGE];

    Script_Message(t, 0, COOP_MSG_SESSION_REFUSE, buf, Wire_Refuse(id, reasons, buf));
}

static const ScriptSent* Last_Sent(const Script* t, uint16_t msgId) {
    uint32_t i;

    for (i = t->sentCount; i > 0; i--) {
        if (t->sent[i - 1].msgId == msgId) {
            return &t->sent[i - 1];
        }
    }
    return NULL;
}

// The last msgId sent: to peer on the reliable lane, with the identity id behind the first skip bytes.
static void Expect_Sent(const char* name, const Script* t, int peer, uint16_t msgId, uint16_t skip,
                        const CoopIdentity* id) {
    const ScriptSent* m = Last_Sent(t, msgId);
    CoopIdentity got;

    EXPECT(m != NULL, name, "nothing was sent");
    EXPECT(m->peer == peer && m->lane == COOP_NET_RELIABLE, name, "the wrong message was sent");
    EXPECT(m->size > skip, name, "a handshake message without an identity");
    EXPECT(CoopIdentity_Read(&got, m->data + skip, (uint16_t) (m->size - skip)) == m->size - skip, name,
           "the identity sent cannot be read");
    EXPECT(CoopIdentity_Compare(&got, id) == 0, name, "the wrong identity was sent");
}

static bool Session_CanSend(CoopSession* s, int peer) {
    return CoopSession_Send(s, peer, COOP_MSG_TEST_SESSION, TEST_PAYLOAD, sizeof(TEST_PAYLOAD), COOP_NET_RELIABLE);
}

// An identity with another build, so a hello with it gets refused.
static void Id_Other(CoopIdentity* id) {
    Id_Default(id);
    snprintf(id->build, sizeof(id->build), "other-build");
}

static CoopSession* Script_Host(Script* t, Side* sides, const CoopIdentity* id) {
    Script_Init(t);
    memset(sides, 0, sizeof(Side) * COOP_NET_MAX_PEERS);
    return CoopSession_Host(&t->base, id);
}

// A client session at SCRIPT_T0: connected, hello sent.
static CoopSession* Script_Client(Script* t, Side* side, const CoopIdentity* id) {
    CoopSession* s;

    Script_Init(t);
    memset(side, 0, sizeof(*side));
    s = CoopSession_Join(&t->base, id, SCRIPT_T0);
    Script_Connected(t, 0);
    Drain(s, SCRIPT_T0, side);
    return s;
}

// Follow-up item 8: a split-screen pair client at SCRIPT_T0: connected, hello with the pair flag sent.
static CoopSession* Script_ClientPair(Script* t, Side* side, const CoopIdentity* id) {
    CoopSession* s;

    Script_Init(t);
    memset(side, 0, sizeof(*side));
    s = CoopSession_JoinPair(&t->base, id, SCRIPT_T0);
    Script_Connected(t, 0);
    Drain(s, SCRIPT_T0, side);
    return s;
}

static void Script_Lifetime(void) {
    const char* name = "lifetime";
    CoopIdentity a;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    CoopSession* s;

    Id_Default(&a);
    EXPECT(CoopSession_Host(NULL, &a) == NULL && CoopSession_Join(NULL, &a, 0) == NULL, name,
           "a session without a transport");
    CoopSession_Close(NULL);
    s = Script_Host(&t, sides, &a);
    CoopSession_Close(s);
    EXPECT(t.closes == 1, name, "the session did not close its transport");
}

// The counters are for peers that have joined, and they are the transport's own.
static void Script_PeerStats(void) {
    const char* name = "peer_stats";
    CoopIdentity a;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    CoopNetStats stats;
    CoopSession* s;

    Id_Default(&a);
    s = Script_Host(&t, sides, &a);
    EXPECT(!CoopSession_Stats(s, 0, &stats), name, "counters for a peer that has not joined");
    Script_Connected(&t, 0);
    Script_Hello(&t, 0, &a);
    Drain(s, SCRIPT_T0, sides);
    t.pending = 7;
    memset(&stats, 0, sizeof(stats));
    EXPECT(CoopSession_Stats(s, 0, &stats) && stats.pending == 7, name, "not the counters of a joined peer");
    EXPECT(!CoopSession_Stats(s, 1, &stats), name, "counters for a free slot");
    EXPECT(!CoopSession_Stats(s, COOP_NET_MAX_PEERS, &stats), name, "counters for a peer that cannot exist");
    CoopSession_Close(s);
}

static void Script_EndTexts(void) {
    static const struct {
        CoopSessionEnd end;
        const char* needle;
    } cases[] = {
        { COOP_SESSION_END_REFUSED, "refused this game" },
        { COOP_SESSION_END_CLOSED, "closed the connection" },
        { COOP_SESSION_END_TIMEOUT, "timed out" },
        { COOP_SESSION_END_HOST_FULL, "host is full" },
        { COOP_SESSION_END_PROTOCOL, "another version of the co-op protocol" },
        { COOP_SESSION_END_NO_HANDSHAKE, "older build" },
        { COOP_SESSION_END_BAD_MESSAGE, "cannot read" },
    };
    static const struct {
        CoopNetEnd net;
        CoopSessionEnd session;
    } ends[] = {
        { COOP_NET_END_REFUSED_VERSION, COOP_SESSION_END_PROTOCOL },
        { COOP_NET_END_REFUSED_FULL, COOP_SESSION_END_HOST_FULL },
        { COOP_NET_END_TIMEOUT, COOP_SESSION_END_TIMEOUT },
        { COOP_NET_END_CLOSED, COOP_SESSION_END_CLOSED },
    };
    CoopIdentity a;
    size_t i;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        EXPECT(strstr(CoopSession_EndText(cases[i].end), cases[i].needle) != NULL, "end_text", "wrong text");
    }
    EXPECT(CoopSession_EndText(COOP_SESSION_END_NONE)[0] == '\0', "end_text", "text for no ending");

    // A transport ending before the handshake, on a client; the same ending for a joined peer, on a host.
    Id_Default(&a);
    for (i = 0; i < sizeof(ends) / sizeof(ends[0]); i++) {
        Script t;
        Side side;
        Side sides[COOP_NET_MAX_PEERS];
        CoopSession* s;

        s = Script_Client(&t, &side, &a);
        Script_Gone(&t, 0, ends[i].net);
        Drain(s, SCRIPT_T0 + 1, &side);
        EXPECT(side.ended == 1 && side.end == ends[i].session, "transport_end", "a transport ending was not passed on");
        EXPECT(strcmp(side.endText, CoopSession_EndText(ends[i].session)) == 0, "transport_end", "wrong text");
        EXPECT(Drain(s, SCRIPT_T0 + 2, &side) == 0, "transport_end", "an event after the end");
        CoopSession_Close(s);

        s = Script_Host(&t, sides, &a);
        Script_Connected(&t, 0);
        Script_Hello(&t, 0, &a);
        Script_Gone(&t, 0, ends[i].net);
        Drain(s, SCRIPT_T0, sides);
        EXPECT(sides[0].left == 1 && sides[0].end == ends[i].session, "host_left",
               "a transport ending was not passed on");
        EXPECT(strcmp(sides[0].endText, CoopSession_EndText(ends[i].session)) == 0, "host_left", "wrong text");
        CoopSession_Close(s);
    }
}

// A silent client gets HANDSHAKE_MS to the millisecond, and its refusal REFUSE_LINGER_MS to arrive.
static void Script_HostSilentClient(void) {
    const char* name = "host_silent_client";
    uint32_t refusedAt = SCRIPT_T0 + COOP_SESSION_HANDSHAKE_MS;
    CoopIdentity a;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    CoopSession* s;

    Id_Default(&a);
    s = Script_Host(&t, sides, &a);
    Script_Connected(&t, 0);
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0 + 1, sides);
    Drain(s, refusedAt - 1, sides);
    EXPECT(sides[0].events == 0 && t.sentCount == 0, name, "refused before the handshake time");
    t.pending = 1;
    Drain(s, refusedAt, sides);
    EXPECT(sides[0].refused == 1 && sides[0].diff == 0, name, "no refusal at the handshake time");
    EXPECT(sides[0].end == COOP_SESSION_END_REFUSED, name, "host event does not say it refused");
    EXPECT(strstr(sides[0].text, "did not finish in time") != NULL, name, "host text is wrong");
    Expect_Sent(name, &t, 0, COOP_MSG_SESSION_REFUSE, 4, &a);
    EXPECT(memcmp(t.sent[0].data, "\0\0\0\0", 4) == 0, name, "a time-out has no reasons");

    Drain(s, refusedAt + COOP_SESSION_REFUSE_LINGER_MS - 1, sides);
    EXPECT(t.disconnects[0] == 0, name, "dropped before the refusal could arrive");
    Drain(s, refusedAt + COOP_SESSION_REFUSE_LINGER_MS, sides);
    EXPECT(t.disconnects[0] == 1, name, "kept past the linger time");
    Drain(s, refusedAt + COOP_SESSION_REFUSE_LINGER_MS + 1, sides);
    EXPECT(t.disconnects[0] == 1 && sides[0].events == 1 && t.sentCount == 1, name, "dropped twice");
    CoopSession_Close(s);
}

// A refused peer stays until the refusal is acknowledged, the client goes or the linger time from the refusal is up.
static void Script_HostRefusal(void) {
    const char* name = "host_refusal";
    uint32_t late = SCRIPT_T0 + COOP_SESSION_HANDSHAKE_MS - 1000;
    CoopIdentity a, other;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    CoopSession* s;

    Id_Default(&a);
    Id_Other(&other);

    // Acknowledged.
    s = Script_Host(&t, sides, &a);
    t.pending = 1;
    Script_Connected(&t, 0);
    Script_Hello(&t, 0, &other);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[0].refused == 1 && sides[0].end == COOP_SESSION_END_REFUSED, name, "another build was not refused");
    Expect_Sent(name, &t, 0, COOP_MSG_SESSION_REFUSE, 4, &a);
    EXPECT(t.sent[0].data[0] == COOP_ID_DIFF_BUILD, name, "the refusal does not give the reason");
    Drain(s, SCRIPT_T0 + 1, sides);
    Drain(s, SCRIPT_T0 + COOP_SESSION_REFUSE_LINGER_MS - 1, sides);
    EXPECT(t.disconnects[0] == 0, name, "dropped with the refusal still on its way");
    t.pending = 0;
    Drain(s, SCRIPT_T0 + COOP_SESSION_REFUSE_LINGER_MS - 1, sides);
    EXPECT(t.disconnects[0] == 1, name, "not dropped once the refusal had arrived");
    CoopSession_Close(s);

    // Linger time from the refusal, not from the connection.
    s = Script_Host(&t, sides, &a);
    t.pending = 1;
    Script_Connected(&t, 0);
    Drain(s, SCRIPT_T0, sides);
    Script_Hello(&t, 0, &other);
    Drain(s, late, sides);
    EXPECT(sides[0].refused == 1 && t.disconnects[0] == 0, name, "a late hello was not refused");
    Drain(s, late + 1, sides);
    Drain(s, late + COOP_SESSION_REFUSE_LINGER_MS - 1, sides);
    EXPECT(t.disconnects[0] == 0, name, "the linger time ran from the connection");
    Drain(s, late + COOP_SESSION_REFUSE_LINGER_MS, sides);
    EXPECT(t.disconnects[0] == 1 && sides[0].refused == 1, name, "kept past the linger time");
    CoopSession_Close(s);

    // The client goes first: no goodbye of ours, no "left" for someone who never joined.
    s = Script_Host(&t, sides, &a);
    t.pending = 1;
    Script_Connected(&t, 0);
    Script_Hello(&t, 0, &other);
    Drain(s, SCRIPT_T0, sides);
    Script_Gone(&t, 0, COOP_NET_END_CLOSED);
    Drain(s, SCRIPT_T0 + 1, sides);
    Drain(s, SCRIPT_T0 + COOP_SESSION_REFUSE_LINGER_MS + 1, sides);
    EXPECT(sides[0].left == 0 && t.disconnects[0] == 0, name, "a refused client that went was treated as joined");
    CoopSession_Close(s);

    // A client that goes before its hello is forgotten too.
    s = Script_Host(&t, sides, &a);
    Script_Connected(&t, 0);
    Script_Gone(&t, 0, COOP_NET_END_CLOSED);
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0 + COOP_SESSION_HANDSHAKE_MS + 1, sides);
    EXPECT(sides[0].events == 0 && t.sentCount == 0, name, "a client that went was refused all the same");
    CoopSession_Close(s);
}

static void Expect_BadHello(const char* name, const uint8_t* data, uint16_t size) {
    CoopIdentity a;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    CoopSession* s;

    Id_Default(&a);
    s = Script_Host(&t, sides, &a);
    Script_Connected(&t, 0);
    Script_Message(&t, 0, COOP_MSG_SESSION_HELLO, data, size);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[0].refused == 1 && sides[0].joined == 0, name, "a hello that cannot be read was not refused");
    EXPECT(sides[0].diff == COOP_SESSION_REFUSE_MALFORMED, name, "the refusal does not say the hello was broken");
    EXPECT(strstr(sides[0].text, "cannot read") != NULL, name, "host text is wrong");
    Expect_Sent(name, &t, 0, COOP_MSG_SESSION_REFUSE, 4, &a);
    EXPECT(memcmp(t.sent[0].data, "\0\1\0\0", 4) == 0, name, "the reason bytes are wrong");
    CoopSession_Close(s);
}

static void Script_HostBadHellos(void) {
    CoopIdentity a;
    uint8_t buf[COOP_NET_MAX_MESSAGE] = { 0 };
    uint16_t size;

    Id_Default(&a);
    memset(buf, 0, 9);
    size = (uint16_t) (9 + CoopIdentity_Write(&a, buf + 9, sizeof(buf) - 9));
    Expect_BadHello("hello_empty", NULL, 0);
    Expect_BadHello("hello_cut", buf, (uint16_t) (size - 1));
    Expect_BadHello("hello_trailing", buf, (uint16_t) (size + 1));
    buf[4] = 'a';
    Expect_BadHello("hello_code_lower", buf, size);
    buf[4] = 0;
    buf[5] = 'A';
    Expect_BadHello("hello_code_gap", buf, size);
    buf[5] = 0;
    buf[1] = '-';
    Expect_BadHello("hello_code_char", buf, size);
}

// The transport can refuse a send at any moment; a peer must not be left half in.
static void Script_HostSendFails(void) {
    const char* name = "host_send_fails";
    CoopIdentity a, other;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    CoopSession* s;

    Id_Default(&a);
    Id_Other(&other);

    // The refusal cannot go out: the peer is dropped at once and nothing further happens.
    s = Script_Host(&t, sides, &a);
    t.failSends = 1;
    Script_Connected(&t, 0);
    Script_Hello(&t, 0, &other);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[0].refused == 1 && t.disconnects[0] == 1, name, "a refusal that failed kept the peer");
    Drain(s, SCRIPT_T0 + COOP_SESSION_HANDSHAKE_MS + 1, sides);
    EXPECT(sides[0].events == 1 && t.disconnects[0] == 1, name, "a dropped peer still had a state");
    CoopSession_Close(s);

    // The welcome cannot go out: no join; the refusal that takes its place can.
    s = Script_Host(&t, sides, &a);
    t.failSends = 1;
    t.pending = 1;
    Script_Connected(&t, 0);
    Script_Hello(&t, 0, &a);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[0].refused == 1 && sides[0].joined == 0, name, "joined although the welcome failed");
    EXPECT(sides[0].diff == 0 && t.disconnects[0] == 0, name, "wrong refusal after a welcome that failed");
    Expect_Sent(name, &t, 0, COOP_MSG_SESSION_REFUSE, 4, &a);
    EXPECT(CoopSession_PeerIdentity(s, 0) == NULL && !Session_CanSend(s, 0), name, "a refused peer counts as joined");
    CoopSession_Close(s);

    // Neither can go out.
    s = Script_Host(&t, sides, &a);
    t.failSends = 2;
    Script_Connected(&t, 0);
    Script_Hello(&t, 0, &a);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[0].refused == 1 && t.disconnects[0] == 1 && t.sentCount == 0, name, "a peer stayed with nothing sent");
    CoopSession_Close(s);

    // The host's own identity does not fit the wire form: no refusal without one.
    other = a;
    other.cvarCount = COOP_SIM_CVARS_MAX + 1;
    s = Script_Host(&t, sides, &other);
    Script_Connected(&t, 0);
    Script_Hello(&t, 0, &a);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[0].refused == 1 && t.sentCount == 0 && t.disconnects[0] == 1, name, "a refusal without an identity");
    CoopSession_Close(s);
}

// What may reach the game on a host, and what may leave it, in each state of a peer.
static void Script_HostHoldBack(void) {
    const char* name = "host_hold_back";
    CoopIdentity a, other;
    const CoopIdentity* seen;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    CoopSession* s;
    uint32_t sent;

    Id_Default(&a);
    Id_Other(&other);
    other.cvars[0] = 7; // still refused, but a read identity must be the one that was sent

    // Waiting for the hello.
    s = Script_Host(&t, sides, &a);
    EXPECT(CoopSession_PeerIdentity(s, 0) == NULL && !Session_CanSend(s, 0), name, "a free slot counts as joined");
    Script_Connected(&t, 0);
    Script_Game(&t, 0);
    Script_Message(&t, 0, COOP_MSG_SESSION_WELCOME, NULL, 0);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[0].events == 0 && CoopSession_Ignored(s) == 2, name, "a message passed before the hello");
    EXPECT(CoopSession_PeerIdentity(s, 0) == NULL, name, "an identity before the hello");
    EXPECT(!Session_CanSend(s, 0) && t.sentCount == 0, name, "a message left before the hello");

    // Joined: game messages pass in both directions, from the first id above the session range; session ids do not.
    Script_Hello(&t, 0, &a);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[0].joined == 1 && sides[0].events == 1, name, "a matching hello was not taken");
    seen = CoopSession_PeerIdentity(s, 0);
    EXPECT(seen != NULL && CoopIdentity_Compare(seen, &a) == 0, name, "the joined peer's identity is wrong");
    Script_Hello(&t, 0, &a);
    Script_Message(&t, 0, COOP_MSG_SESSION_END - 1, TEST_PAYLOAD, sizeof(TEST_PAYLOAD));
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[0].joined == 1 && sides[0].otherMessages == 0 && CoopSession_Ignored(s) == 4, name,
           "a session message reached the game");
    Script_Message(&t, 0, COOP_MSG_SESSION_END, TEST_PAYLOAD, sizeof(TEST_PAYLOAD));
    Script_Game(&t, 0);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[0].otherMessages == 1 && sides[0].messages == 1 && CoopSession_Ignored(s) == 4, name,
           "a game message did not pass");

    sent = t.sentCount;
    EXPECT(!CoopSession_Send(s, 0, COOP_MSG_SESSION_END - 1, TEST_PAYLOAD, sizeof(TEST_PAYLOAD), COOP_NET_RELIABLE) &&
               t.sentCount == sent,
           name, "the game could send a session message");
    EXPECT(CoopSession_Send(s, 0, COOP_MSG_SESSION_END, TEST_PAYLOAD, sizeof(TEST_PAYLOAD), COOP_NET_UNRELIABLE), name,
           "the first game id could not be sent");
    EXPECT(t.sentCount == sent + 1 && t.sent[sent].peer == 0 && t.sent[sent].msgId == COOP_MSG_SESSION_END &&
               t.sent[sent].size == sizeof(TEST_PAYLOAD) && t.sent[sent].lane == COOP_NET_UNRELIABLE &&
               memcmp(t.sent[sent].data, TEST_PAYLOAD, sizeof(TEST_PAYLOAD)) == 0,
           name, "the message sent is not the one asked for");
    t.failSends = 1;
    EXPECT(!Session_CanSend(s, 0), name, "a failed send was reported as sent");
    EXPECT(!Session_CanSend(s, 1) && !Session_CanSend(s, -1) && !Session_CanSend(s, COOP_NET_MAX_PEERS), name,
           "a send to a peer that is not there");
    EXPECT(CoopSession_PeerIdentity(s, 1) == NULL, name, "an identity for a free slot");

    // The handshake time is over once joined.
    Drain(s, SCRIPT_T0 + COOP_SESSION_HANDSHAKE_MS + 1, sides);
    EXPECT(sides[0].refused == 0 && t.disconnects[0] == 0, name, "the handshake time ended a joined client");
    CoopSession_Close(s);

    // Refused: nothing comes in, nothing goes out, and a good hello is too late.
    s = Script_Host(&t, sides, &a);
    t.pending = 1;
    Script_Connected(&t, 0);
    Script_Hello(&t, 0, &other);
    Drain(s, SCRIPT_T0, sides);
    sent = t.sentCount;
    Script_Game(&t, 0);
    Script_Hello(&t, 0, &a);
    Drain(s, SCRIPT_T0 + 1, sides);
    EXPECT(sides[0].events == 1 && CoopSession_Ignored(s) == 2, name, "a refused peer got through");
    EXPECT(CoopSession_PeerIdentity(s, 0) == NULL, name, "an identity for a refused peer");
    EXPECT(!Session_CanSend(s, 0) && t.sentCount == sent, name, "a message left for a refused peer");
    CoopSession_Close(s);
}

// Slots: each peer its own player, and only peers that can exist.
static void Script_HostSlots(void) {
    const char* name = "host_slots";
    CoopIdentity a, other;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    CoopSession* s;
    int peer;

    Id_Default(&a);
    Id_Other(&other);
    s = Script_Host(&t, sides, &a);
    for (peer = 0; peer < COOP_NET_MAX_PEERS; peer++) {
        Script_Connected(&t, peer);
        Script_Hello(&t, peer, &a);
        Drain(s, SCRIPT_T0, sides);
        EXPECT(sides[peer].joined == 1 && sides[peer].playerIndex == peer + 1, name,
               "the host event has the wrong slot");
        Expect_Sent(name, &t, peer, COOP_MSG_SESSION_WELCOME, WELCOME_HEAD, &a);
        EXPECT(Last_Sent(&t, COOP_MSG_SESSION_WELCOME)->data[0] == peer + 1, name, "the welcome has the wrong slot");
    }

    // Events for a peer that cannot exist change nothing, not even a counter.
    Script_Connected(&t, -1);
    Script_Game(&t, -1);
    Script_Connected(&t, COOP_NET_MAX_PEERS);
    Script_Game(&t, COOP_NET_MAX_PEERS);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(CoopSession_Ignored(s) == 0, name, "an event for a peer that cannot exist was looked at");
    EXPECT(CoopSession_PeerIdentity(s, -1) == NULL && CoopSession_PeerIdentity(s, COOP_NET_MAX_PEERS) == NULL, name,
           "an identity for a peer that cannot exist");

    // Everything is told about the right peer.
    Script_Game(&t, 1);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[1].messages == 1 && sides[0].messages == 0, name, "a message came from the wrong peer");
    Script_Gone(&t, 1, COOP_NET_END_CLOSED);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[1].left == 1 && sides[0].left == 0, name, "the wrong peer left");

    // The welcomes left their bytes in the session's buffer; a refusal must write all of its reason bytes.
    t.pending = 1;
    Script_Connected(&t, 1);
    Script_Hello(&t, 1, &other);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[1].refused == 1 && sides[0].refused == 0, name, "the wrong peer was refused");
    Expect_Sent(name, &t, 1, COOP_MSG_SESSION_REFUSE, 4, &a);
    EXPECT(memcmp(t.sent[t.sentCount - 1].data, "\1\0\0\0", 4) == 0, name, "the reason bytes are wrong");
    t.pending = 0;
    Drain(s, SCRIPT_T0 + 1, sides);
    EXPECT(t.disconnects[1] == 1 && t.disconnects[0] == 0, name, "the wrong peer was dropped");
    CoopSession_Close(s);
}

static void Script_HostLeft(void) {
    const char* name = "host_left";
    uint32_t back = SCRIPT_T0 + 5000;
    CoopIdentity a;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    CoopSession* s;

    Id_Default(&a);
    s = Script_Host(&t, sides, &a);
    Script_Connected(&t, 0);
    Script_Hello(&t, 0, &a);
    Drain(s, SCRIPT_T0, sides);
    Script_Gone(&t, 0, COOP_NET_END_CLOSED);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[0].left == 1, name, "the host did not see a joined client go");
    EXPECT(CoopSession_PeerIdentity(s, 0) == NULL && !Session_CanSend(s, 0), name, "a client that left still counts");

    // The slot starts over: its handshake time runs from the new connection.
    Script_Connected(&t, 0);
    Drain(s, back, sides);
    Drain(s, back + COOP_SESSION_HANDSHAKE_MS - 1, sides);
    EXPECT(sides[0].refused == 0, name, "the handshake time ran from the old connection");
    Drain(s, back + COOP_SESSION_HANDSHAKE_MS, sides);
    EXPECT(sides[0].refused == 1, name, "the new connection had no handshake time");
    CoopSession_Close(s);
}

static void Script_ClientHello(void) {
    const char* name = "client_hello";
    CoopIdentity a;
    Script t;
    Side side;
    CoopSession* s;

    Id_Default(&a);
    s = Script_Client(&t, &side, &a);
    EXPECT(side.events == 0 && t.sentCount == 1, name, "the client did not say hello once");
    Expect_Sent(name, &t, 0, COOP_MSG_SESSION_HELLO, TEST_HELLO_HEAD, &a);
    EXPECT(t.sent[0].data[0] == 0 && memcmp(t.sent[0].data + 1, "\0\0\0\0\0\0\0\0", 8) == 0, name,
           "a single client did not send flags 0 and an open join code");
    CoopSession_Close(s);

    // The hello cannot go out.
    Script_Init(&t);
    memset(&side, 0, sizeof(side));
    t.failSends = 1;
    s = CoopSession_Join(&t.base, &a, SCRIPT_T0);
    Script_Connected(&t, 0);
    Drain(s, SCRIPT_T0, &side);
    EXPECT(side.ended == 1 && side.end == COOP_SESSION_END_BAD_MESSAGE, name, "a hello that failed went unnoticed");
    EXPECT(t.disconnects[0] == 1, name, "the client stayed after its hello failed");
    CoopSession_Close(s);

    // This game's own identity does not fit the wire form.
    Script_Init(&t);
    memset(&side, 0, sizeof(side));
    a.cvarCount = COOP_SIM_CVARS_MAX + 1;
    s = CoopSession_Join(&t.base, &a, SCRIPT_T0);
    Script_Connected(&t, 0);
    Drain(s, SCRIPT_T0, &side);
    EXPECT(side.ended == 1 && side.end == COOP_SESSION_END_BAD_MESSAGE && t.sentCount == 0, name,
           "an identity that cannot be written went out");
    EXPECT(t.disconnects[0] == 1, name, "the client stayed without a hello");
    CoopSession_Close(s);
}

static void Script_ClientTimes(void) {
    const char* name = "client_times";
    uint32_t connectedAt = SCRIPT_T0 + 60000;
    CoopIdentity a;
    Script t;
    Side side;
    CoopSession* s;

    Id_Default(&a);

    // While connecting only the transport's timeout counts; the wait for the answer starts at the connection.
    Script_Init(&t);
    memset(&side, 0, sizeof(side));
    s = CoopSession_Join(&t.base, &a, SCRIPT_T0);
    Drain(s, connectedAt - 1, &side);
    EXPECT(side.events == 0 && t.disconnects[0] == 0, name, "the session timed out a connection attempt");
    Script_Connected(&t, 0);
    Drain(s, connectedAt, &side);
    Drain(s, connectedAt + COOP_SESSION_HANDSHAKE_MS - 1, &side);
    EXPECT(side.events == 0 && t.disconnects[0] == 0, name, "gave up on the host before the handshake time");
    Drain(s, connectedAt + COOP_SESSION_HANDSHAKE_MS, &side);
    EXPECT(side.ended == 1 && side.end == COOP_SESSION_END_NO_HANDSHAKE, name, "no end at the handshake time");
    EXPECT(strcmp(side.text, CoopSession_EndText(COOP_SESSION_END_NO_HANDSHAKE)) == 0, name, "wrong text");
    EXPECT(t.disconnects[0] == 1, name, "the client did not leave a silent host");
    EXPECT(Drain(s, connectedAt + COOP_SESSION_HANDSHAKE_MS + 1, &side) == 0 && t.disconnects[0] == 1, name,
           "an event after the end");
    EXPECT(CoopSession_PeerIdentity(s, 0) == NULL, name, "an identity after the end");
    CoopSession_Close(s);

    // Across the wrap of the clock.
    s = Script_Client(&t, &side, &a);
    Drain(s, SCRIPT_T0 + 1, &side);
    Drain(s, SCRIPT_T0 + COOP_SESSION_HANDSHAKE_MS - 1, &side);
    EXPECT(side.events == 0, name, "gave up early when the clock wrapped");
    Drain(s, SCRIPT_T0 + COOP_SESSION_HANDSHAKE_MS, &side);
    EXPECT(side.ended == 1, name, "never gave up when the clock wrapped");
    CoopSession_Close(s);
}

static void Expect_BadAnswer(const char* name, uint16_t msgId, const uint8_t* data, uint16_t size) {
    CoopIdentity a;
    Script t;
    Side side;
    CoopSession* s;

    Id_Default(&a);
    s = Script_Client(&t, &side, &a);
    Script_Message(&t, 0, msgId, data, size);
    Drain(s, SCRIPT_T0 + 1, &side);
    EXPECT(side.ended == 1 && side.end == COOP_SESSION_END_BAD_MESSAGE, name,
           "a broken answer did not end the session");
    EXPECT(side.joined == 0 && side.refused == 0, name, "a broken answer was taken for an answer");
    EXPECT(strcmp(side.text, CoopSession_EndText(COOP_SESSION_END_BAD_MESSAGE)) == 0, name, "wrong text");
    EXPECT(t.disconnects[0] == 1, name, "the client did not leave once");
    EXPECT(CoopSession_PeerIdentity(s, 0) == NULL && !Session_CanSend(s, 0), name, "a broken answer let the client in");
    CoopSession_Close(s);
}

static void Script_ClientBadAnswers(void) {
    CoopIdentity a;
    uint8_t buf[COOP_NET_MAX_MESSAGE] = { 0 };
    uint16_t size;

    Id_Default(&a);
    size = Wire_Welcome(&a, 1, buf);
    Expect_BadAnswer("welcome_empty", COOP_MSG_SESSION_WELCOME, NULL, 0);
    Expect_BadAnswer("welcome_no_identity", COOP_MSG_SESSION_WELCOME, buf, 1);
    Expect_BadAnswer("welcome_cut", COOP_MSG_SESSION_WELCOME, buf, (uint16_t) (size - 1));
    Expect_BadAnswer("welcome_trailing", COOP_MSG_SESSION_WELCOME, buf, (uint16_t) (size + 1));
    buf[0] = 0;
    Expect_BadAnswer("welcome_player_0", COOP_MSG_SESSION_WELCOME, buf, size);
    buf[0] = COOP_NET_MAX_PEERS + 1;
    Expect_BadAnswer("welcome_player_high", COOP_MSG_SESSION_WELCOME, buf, size);

    memset(buf, 0, sizeof(buf));
    size = Wire_Refuse(&a, COOP_ID_DIFF_BUILD, buf);
    Expect_BadAnswer("refuse_empty", COOP_MSG_SESSION_REFUSE, NULL, 0);
    Expect_BadAnswer("refuse_short", COOP_MSG_SESSION_REFUSE, buf, 3);
    Expect_BadAnswer("refuse_no_identity", COOP_MSG_SESSION_REFUSE, buf, 4);
    Expect_BadAnswer("refuse_cut", COOP_MSG_SESSION_REFUSE, buf, (uint16_t) (size - 1));
    Expect_BadAnswer("refuse_trailing", COOP_MSG_SESSION_REFUSE, buf, (uint16_t) (size + 1));
}

static void Script_ClientRefused(void) {
    static const struct {
        uint32_t reasons;
        const char* needle;
    } cases[] = {
        { COOP_ID_DIFF_BUILD, "Different game builds: host other-build, joining player test-build" },
        { COOP_ID_DIFF_PLATFORM, "Different platforms: host " },
        { COOP_SESSION_REFUSE_MALFORMED, "could not read this game's handshake" },
        { 0, "did not finish in time" },
        // All four bytes count: bit 2 is a reason, and the others are not ours to drop (bits 11 and 12 are the
        // closed-room and full-room refusal bits now, so this uses bits 16, 18 and 26).
        { 0x04050004u, "These settings change the game" },
    };
    const char* name = "client_refused";
    CoopIdentity a, other;
    size_t i;

    Id_Default(&a);
    Id_Other(&other);
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        Script t;
        Side side;
        CoopSession* s = Script_Client(&t, &side, &a);

        Script_Refuse(&t, &other, cases[i].reasons);
        // What the transport has left after the refusal must not count any more.
        Script_Game(&t, 0);
        Script_Welcome(&t, &a, 1);
        Script_Gone(&t, 0, COOP_NET_END_CLOSED);
        Drain(s, SCRIPT_T0 + 1, &side);
        EXPECT(side.refused == 1 && side.ended == 1 && side.events == 2, name, "a refusal is one REFUSED, one ENDED");
        EXPECT(side.diff == cases[i].reasons, name, "the reasons were not passed on");
        EXPECT(side.end == COOP_SESSION_END_REFUSED, name, "the client did not end with the refusal");
        EXPECT(side.refusedEnd == COOP_SESSION_END_REFUSED, name, "the refused event has no end");
        EXPECT(strstr(side.text, cases[i].needle) != NULL, name, "the text does not say why");
        EXPECT(strcmp(side.endText, CoopSession_EndText(COOP_SESSION_END_REFUSED)) == 0, name, "wrong ending text");
        EXPECT(t.disconnects[0] == 1, name, "the client did not leave once");
        EXPECT(Drain(s, SCRIPT_T0 + COOP_SESSION_HANDSHAKE_MS, &side) == 0, name, "an event after the end");
        EXPECT(CoopSession_PeerIdentity(s, 0) == NULL && !Session_CanSend(s, 0), name,
               "a refused client counts as joined");
        CoopSession_Close(s);
    }
}

// What may reach the game on a client before the host's answer.
static void Script_ClientHoldBack(void) {
    const char* name = "client_hold_back";
    CoopIdentity a;
    Script t;
    Side side;
    CoopSession* s;

    Id_Default(&a);

    // Still connecting: not even an answer counts.
    Script_Init(&t);
    memset(&side, 0, sizeof(side));
    s = CoopSession_Join(&t.base, &a, SCRIPT_T0);
    Script_Game(&t, 0);
    Script_Welcome(&t, &a, 1);
    Drain(s, SCRIPT_T0, &side);
    EXPECT(side.events == 0 && CoopSession_Ignored(s) == 2, name, "a message counted before the connection");
    EXPECT(CoopSession_PeerIdentity(s, 0) == NULL && !Session_CanSend(s, 0), name, "joined before the connection");
    CoopSession_Close(s);

    // Waiting for the answer: anything but the two answers is dropped, and the wait goes on.
    s = Script_Client(&t, &side, &a);
    Script_Game(&t, 0);
    Script_Message(&t, 0, COOP_MSG_SESSION_HELLO, NULL, 0);
    Drain(s, SCRIPT_T0 + 1, &side);
    EXPECT(side.events == 0 && CoopSession_Ignored(s) == 2 && t.disconnects[0] == 0, name,
           "a message was taken for the answer");
    EXPECT(CoopSession_PeerIdentity(s, 0) == NULL && !Session_CanSend(s, 0), name, "joined without a welcome");
    Script_Welcome(&t, &a, 1);
    Drain(s, SCRIPT_T0 + 1, &side);
    EXPECT(side.joined == 1, name, "the welcome after the dropped messages was not taken");
    CoopSession_Close(s);
}

// After the welcome.
static void Script_ClientJoined(void) {
    const char* name = "client_joined";
    CoopIdentity a, host;
    const CoopIdentity* seen;
    Script t;
    Side side;
    CoopSession* s;
    uint32_t sent;
    uint8_t player;

    Id_Default(&a);
    host = a;
    snprintf(host.platform, sizeof(host.platform), "Other platform");
    for (player = 1; player <= COOP_NET_MAX_PEERS; player++) {
        s = Script_Client(&t, &side, &a);
        Script_Welcome(&t, &host, player);
        Drain(s, SCRIPT_T0 + 1, &side);
        EXPECT(side.joined == 1 && side.playerIndex == player, name, "the client did not take its player index");
        EXPECT(side.diff == COOP_ID_DIFF_PLATFORM, name, "the client did not compare the host's identity");
        EXPECT(strstr(side.text, "Different platforms: host Other platform, joining player ") != NULL, name,
               "wrong text");
        seen = CoopSession_PeerIdentity(s, 0);
        EXPECT(seen != NULL && CoopIdentity_Compare(seen, &host) == 0, name, "the host's identity is wrong");
        EXPECT(CoopSession_PeerIdentity(s, 1) == NULL, name, "a client has one peer");
        EXPECT(CoopSession_PeerIdentity(s, -1) == NULL && CoopSession_PeerIdentity(s, COOP_NET_MAX_PEERS) == NULL, name,
               "an identity for a peer that cannot exist");
        CoopSession_Close(s);
    }

    s = Script_Client(&t, &side, &a);
    Script_Welcome(&t, &a, 1);
    Drain(s, SCRIPT_T0 + 1, &side);
    EXPECT(side.joined == 1 && side.diff == 0 && side.text[0] == '\0', name, "a match produced a message");

    // The handshake time is over once joined.
    Drain(s, SCRIPT_T0 + COOP_SESSION_HANDSHAKE_MS + 1, &side);
    EXPECT(side.events == 1 && t.disconnects[0] == 0, name, "the handshake time ended a joined client");

    // Another answer is out of place, session ids do not reach the game, game ids from the first one up do.
    Script_Welcome(&t, &a, 2);
    Script_Refuse(&t, &a, COOP_ID_DIFF_BUILD);
    Script_Message(&t, 0, COOP_MSG_SESSION_END - 1, TEST_PAYLOAD, sizeof(TEST_PAYLOAD));
    Drain(s, SCRIPT_T0 + 2, &side);
    EXPECT(side.events == 1 && CoopSession_Ignored(s) == 3 && t.disconnects[0] == 0, name,
           "a session message counted after the welcome");
    Script_Message(&t, 0, COOP_MSG_SESSION_END, TEST_PAYLOAD, sizeof(TEST_PAYLOAD));
    Script_Game(&t, 0);
    Drain(s, SCRIPT_T0 + 2, &side);
    EXPECT(side.otherMessages == 1 && side.messages == 1 && CoopSession_Ignored(s) == 3, name,
           "a game message did not pass");

    sent = t.sentCount;
    EXPECT(!CoopSession_Send(s, 0, COOP_MSG_SESSION_END - 1, TEST_PAYLOAD, sizeof(TEST_PAYLOAD), COOP_NET_RELIABLE) &&
               t.sentCount == sent,
           name, "the game could send a session message");
    EXPECT(Session_CanSend(s, 0) && t.sentCount == sent + 1, name, "the client could not send");
    EXPECT(!Session_CanSend(s, 1) && t.sentCount == sent + 1, name, "a client has one peer to send to");

    // The end.
    Script_Gone(&t, 0, COOP_NET_END_TIMEOUT);
    Drain(s, SCRIPT_T0 + 3, &side);
    EXPECT(side.ended == 1 && side.end == COOP_SESSION_END_TIMEOUT, name, "the end of a joined client got lost");
    EXPECT(CoopSession_PeerIdentity(s, 0) == NULL && !Session_CanSend(s, 0), name, "an ended client counts as joined");
    CoopSession_Close(s);
}

// ---- Characters on a scripted transport ----

static void Expect_Roster(const char* name, const CoopRoster* r, uint8_t p0, uint8_t p1, uint8_t p2, uint8_t p3) {
    const uint8_t want[COOP_SESSION_PLAYERS] = { p0, p1, p2, p3 };

    EXPECT(r != NULL, name, "no roster");
    EXPECT(memcmp(r->character, want, sizeof(want)) == 0, name, "the roster is wrong");
}

static uint32_t Sent_Since(const Script* t, uint32_t from, uint16_t msgId) {
    uint32_t n = 0;

    for (; from < t->sentCount; from++) {
        n += t->sent[from].msgId == msgId;
    }
    return n;
}

// Since from, peer got the roster exactly once: on the reliable lane, with the bytes of want.
static void Expect_RosterTo(const char* name, const Script* t, uint32_t from, int peer, const CoopRoster* want) {
    uint32_t n = 0;

    for (; from < t->sentCount; from++) {
        const ScriptSent* m = &t->sent[from];

        if (m->peer == peer && m->msgId == COOP_MSG_SESSION_ROSTER) {
            n++;
            EXPECT(m->lane == COOP_NET_RELIABLE, name, "a roster on the unreliable lane");
            EXPECT(m->size == sizeof(want->character) && memcmp(m->data, want->character, m->size) == 0, name,
                   "the roster sent is not the host's");
        }
    }
    EXPECT(n == 1, name, "a peer did not get the roster exactly once");
}

static void Script_PickSeat(Script* t, int peer, uint8_t slot, uint8_t character) {
    uint8_t data[2] = { slot, character };

    Script_Message(t, peer, COOP_MSG_SESSION_PICK, data, sizeof(data));
}

static void Script_Pick(Script* t, int peer, uint8_t character) {
    Script_PickSeat(t, peer, (uint8_t) (peer + 1), character);
}

static void Script_RosterMsg(Script* t, uint8_t p0, uint8_t p1, uint8_t p2, uint8_t p3) {
    const uint8_t bytes[COOP_SESSION_PLAYERS] = { p0, p1, p2, p3 };

    Script_Message(t, 0, COOP_MSG_SESSION_ROSTER, bytes, sizeof(bytes));
}

// A host with joined clients at peers 0 to clients - 1.
static CoopSession* Script_HostWith(Script* t, Side* sides, const CoopIdentity* id, int clients) {
    CoopSession* s = Script_Host(t, sides, id);
    int peer;

    for (peer = 0; peer < clients; peer++) {
        Script_Connected(t, peer);
        Script_Hello(t, peer, id);
        Drain(s, SCRIPT_T0, sides);
    }
    return s;
}

// A client that the host welcomed as player.
static CoopSession* Script_Joined(Script* t, Side* side, const CoopIdentity* id, uint8_t player) {
    CoopSession* s = Script_Client(t, side, id);

    Script_Welcome(t, id, player);
    Drain(s, SCRIPT_T0 + 1, side);
    return s;
}

static void Script_CharacterNames(void) {
    static const struct {
        uint8_t character;
        const char* text;
    } cases[] = {
        { FOX, "Fox" },    { FALCO, "Falco" }, { SLIPPY, "Slippy" },         { PEPPY, "Peppy" },
        { NO_PLAYER, "" }, { UNPICKED, "" },   { COOP_CHARACTER_COUNT, "" }, { 0xFF, "" },
    };
    size_t i;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        EXPECT(strcmp(CoopSession_CharacterName(cases[i].character), cases[i].text) == 0, "character_names",
               "wrong name");
    }
}

// Who is in the roster: the host from the start, a client from its welcome until it goes.
static void Script_HostRoster(void) {
    const char* name = "host_roster";
    CoopIdentity a, other;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    CoopSession* s;
    const CoopRoster* r;
    uint32_t sent;

    Id_Default(&a);
    Id_Other(&other);
    s = Script_Host(&t, sides, &a);
    r = CoopSession_Roster(s);
    Expect_Roster(name, r, FOX, NO_PLAYER, NO_PLAYER, NO_PLAYER);

    // Not yet at the connection.
    Script_Connected(&t, 0);
    Drain(s, SCRIPT_T0, sides);
    Expect_Roster(name, r, FOX, NO_PLAYER, NO_PLAYER, NO_PLAYER);
    EXPECT(sides[0].rosters == 0 && t.sentCount == 0, name, "a roster for a client that has not joined");

    // Joined: in the roster without a character, and the client hears of it after its welcome.
    Script_Hello(&t, 0, &a);
    Drain(s, SCRIPT_T0, sides);
    Expect_Roster(name, r, FOX, UNPICKED, NO_PLAYER, NO_PLAYER);
    EXPECT(sides[0].rosters == 1, name, "the host's game did not hear of the roster");
    EXPECT(t.sentCount == 2 && t.sent[0].msgId == COOP_MSG_SESSION_WELCOME, name, "no roster right after the welcome");
    Expect_RosterTo(name, &t, 0, 0, r);

    // By slot: a client gets the first free player slot, not its peer index, and everyone who joined hears of it.
    sent = t.sentCount;
    Script_Connected(&t, 2);
    Script_Hello(&t, 2, &a);
    Drain(s, SCRIPT_T0, sides);
    Expect_Roster(name, r, FOX, UNPICKED, UNPICKED, NO_PLAYER);
    EXPECT(sides[0].rosters == 2, name, "the host's game did not hear of the second client");
    Expect_RosterTo(name, &t, sent, 0, r);
    Expect_RosterTo(name, &t, sent, 2, r);

    // A refused client never was a player, so nothing changes when it comes or goes.
    sent = t.sentCount;
    t.pending = 1;
    Script_Connected(&t, 1);
    Script_Hello(&t, 1, &other);
    Drain(s, SCRIPT_T0, sides);
    Script_Gone(&t, 1, COOP_NET_END_CLOSED);
    Drain(s, SCRIPT_T0, sides);
    Expect_Roster(name, r, FOX, UNPICKED, UNPICKED, NO_PLAYER);
    EXPECT(sides[0].rosters == 2 && Sent_Since(&t, sent, COOP_MSG_SESSION_ROSTER) == 0, name,
           "a refused client changed the roster");
    CoopSession_Close(s);
}

// Each character once: what the host takes, what it refuses and who hears of which.
static void Script_HostPicks(void) {
    const char* name = "host_picks";
    CoopIdentity a;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    CoopSession* s;
    const CoopRoster* r;
    const ScriptSent* m;
    uint32_t sent;
    uint32_t rosters;
    int peer;

    Id_Default(&a);
    s = Script_HostWith(&t, sides, &a, COOP_NET_MAX_PEERS);
    r = CoopSession_Roster(s);
    Expect_Roster(name, r, FOX, UNPICKED, UNPICKED, UNPICKED);

    // Free: the client gets it and everyone hears of it.
    sent = t.sentCount;
    rosters = sides[0].rosters;
    Script_Pick(&t, 0, FALCO);
    Drain(s, SCRIPT_T0, sides);
    Expect_Roster(name, r, FOX, FALCO, UNPICKED, UNPICKED);
    for (peer = 0; peer < COOP_NET_MAX_PEERS; peer++) {
        Expect_RosterTo(name, &t, sent, peer, r);
    }
    EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_PICK_REFUSE) == 0, name, "a free character was refused");
    EXPECT(sides[0].rosters == rosters + 1 && sides[0].pickRefused == 0, name, "the host's game heard the wrong thing");

    // Taken: only the one who asked hears of it, and it stays.
    sent = t.sentCount;
    rosters = sides[0].rosters;
    Script_Pick(&t, 1, FALCO);
    Drain(s, SCRIPT_T0, sides);
    Expect_Roster(name, r, FOX, FALCO, UNPICKED, UNPICKED);
    EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_PICK_REFUSE) == 1, name, "a taken character was not refused once");
    EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_ROSTER) == 0 && sides[0].rosters == rosters, name,
           "a refusal changed the roster");
    m = Last_Sent(&t, COOP_MSG_SESSION_PICK_REFUSE);
    EXPECT(m->peer == 1 && m->lane == COOP_NET_RELIABLE && m->size == 1 && m->data[0] == FALCO, name,
           "the refusal sent is wrong");
    EXPECT(sides[1].pickRefused == 1 && sides[1].refusedCharacter == FALCO && sides[0].pickRefused == 0, name,
           "the host's event has the wrong peer or character");
    EXPECT(strcmp(sides[1].pickText, "Falco is already taken.") == 0, name, "wrong text");
    EXPECT(sides[1].left == 0 && t.disconnects[1] == 0 && Session_CanSend(s, 1), name,
           "a refused pick ended the client");

    // Fox is player 0's, whatever it asks.
    sent = t.sentCount;
    Script_Pick(&t, 1, FOX);
    Drain(s, SCRIPT_T0, sides);
    Expect_Roster(name, r, FOX, FALCO, UNPICKED, UNPICKED);
    EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_PICK_REFUSE) == 1 && sides[1].refusedCharacter == FOX, name,
           "Fox was not refused");

    // A refused client may pick again.
    Script_Pick(&t, 1, PEPPY);
    Drain(s, SCRIPT_T0, sides);
    Expect_Roster(name, r, FOX, FALCO, PEPPY, UNPICKED);

    // What it already holds: not refused, nothing to tell.
    sent = t.sentCount;
    rosters = sides[0].rosters;
    Script_Pick(&t, 1, PEPPY);
    Drain(s, SCRIPT_T0, sides);
    Expect_Roster(name, r, FOX, FALCO, PEPPY, UNPICKED);
    EXPECT(t.sentCount == sent && sides[0].rosters == rosters && sides[1].pickRefused == 2, name,
           "picking your own character did something");

    // Another pick frees the old one at once.
    Script_Pick(&t, 0, SLIPPY);
    Script_Pick(&t, 2, FALCO);
    Drain(s, SCRIPT_T0, sides);
    Expect_Roster(name, r, FOX, SLIPPY, PEPPY, FALCO);
    EXPECT(sides[2].pickRefused == 0, name, "the character given up was still taken");

    // A refused pick keeps what the client holds.
    Script_Pick(&t, 0, FALCO);
    Drain(s, SCRIPT_T0, sides);
    Expect_Roster(name, r, FOX, SLIPPY, PEPPY, FALCO);
    EXPECT(sides[0].pickRefused == 1, name, "the last taken character was not refused");

    // Gone: the character is free at once, and only those still here hear of it.
    sent = t.sentCount;
    rosters = sides[0].rosters;
    Script_Gone(&t, 2, COOP_NET_END_CLOSED);
    Drain(s, SCRIPT_T0, sides);
    Expect_Roster(name, r, FOX, SLIPPY, PEPPY, NO_PLAYER);
    EXPECT(sides[2].left == 1 && sides[0].rosters == rosters + 1, name, "the host's game did not hear of the change");
    Expect_RosterTo(name, &t, sent, 0, r);
    Expect_RosterTo(name, &t, sent, 1, r);
    EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_ROSTER) == 2, name, "a roster went to a client that left");
    Script_Pick(&t, 0, FALCO);
    Drain(s, SCRIPT_T0, sides);
    Expect_Roster(name, r, FOX, FALCO, PEPPY, NO_PLAYER);
    EXPECT(sides[0].pickRefused == 1, name, "the character of a client that left was still taken");

    // Whoever comes next into the slot starts with nothing.
    Script_Connected(&t, 2);
    Script_Hello(&t, 2, &a);
    Drain(s, SCRIPT_T0, sides);
    Expect_Roster(name, r, FOX, FALCO, PEPPY, UNPICKED);
    CoopSession_Close(s);
}

// Two picks of one character in the same frame: the first to arrive has it, and the other client is told.
static void Script_HostRace(void) {
    const char* name = "host_race";
    CoopIdentity a;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    CoopSession* s;
    const CoopRoster* r;
    uint32_t sent;

    Id_Default(&a);
    s = Script_HostWith(&t, sides, &a, 2);
    r = CoopSession_Roster(s);
    sent = t.sentCount;
    Script_Pick(&t, 1, SLIPPY);
    Script_Pick(&t, 0, SLIPPY);
    Drain(s, SCRIPT_T0, sides);
    Expect_Roster(name, r, FOX, UNPICKED, SLIPPY, NO_PLAYER);
    EXPECT(sides[0].pickRefused == 1 && sides[1].pickRefused == 0, name, "the second pick was not the one refused");
    EXPECT(Last_Sent(&t, COOP_MSG_SESSION_PICK_REFUSE)->peer == 0, name, "the refusal went to the wrong client");
    Expect_RosterTo(name, &t, sent, 0, r);
    Expect_RosterTo(name, &t, sent, 1, r);
    CoopSession_Close(s);
}

// A pick that cannot be read is a broken peer, as a hello that cannot be read is: it goes, and its character with it.
static void Expect_BadPick(const char* name, const uint8_t* data, uint16_t size) {
    CoopIdentity a;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    CoopSession* s;
    const CoopRoster* r;
    uint32_t sent;
    uint32_t rosters;

    Id_Default(&a);
    s = Script_HostWith(&t, sides, &a, 2);
    r = CoopSession_Roster(s);
    Script_Pick(&t, 0, FALCO);
    Script_Pick(&t, 1, PEPPY);
    Drain(s, SCRIPT_T0, sides);
    Expect_Roster(name, r, FOX, FALCO, PEPPY, NO_PLAYER);

    sent = t.sentCount;
    rosters = sides[0].rosters;
    Script_Message(&t, 1, COOP_MSG_SESSION_PICK, data, size);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[1].left == 1 && sides[1].end == COOP_SESSION_END_BAD_MESSAGE, name,
           "a pick that cannot be read did not end the client");
    EXPECT(strcmp(sides[1].endText, CoopSession_EndText(COOP_SESSION_END_BAD_MESSAGE)) == 0, name, "wrong text");
    EXPECT(t.disconnects[1] == 1 && t.disconnects[0] == 0, name, "the wrong peer was dropped");
    EXPECT(sides[1].pickRefused == 0 && Sent_Since(&t, sent, COOP_MSG_SESSION_PICK_REFUSE) == 0, name,
           "a pick that cannot be read counted as a pick");
    Expect_Roster(name, r, FOX, FALCO, NO_PLAYER, NO_PLAYER);
    EXPECT(sides[0].rosters == rosters + 1, name, "the host's game did not hear of the change");
    Expect_RosterTo(name, &t, sent, 0, r);
    EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_ROSTER) == 1, name, "a roster went to the dropped client");
    EXPECT(CoopSession_PeerIdentity(s, 1) == NULL && !Session_CanSend(s, 1), name, "a dropped client counts as joined");
    EXPECT(Drain(s, SCRIPT_T0 + COOP_SESSION_HANDSHAKE_MS + 1, sides) == 0 && t.disconnects[1] == 1, name,
           "a dropped client still had a state");
    CoopSession_Close(s);
}

static void Script_HostBadPicks(void) {
    static const uint8_t noCharacter[] = { NO_PLAYER, UNPICKED, COOP_CHARACTER_COUNT, 0xFF };
    const uint8_t two[2] = { SLIPPY, SLIPPY };
    size_t i;

    Expect_BadPick("pick_empty", NULL, 0);
    Expect_BadPick("pick_trailing", two, sizeof(two));
    for (i = 0; i < sizeof(noCharacter); i++) {
        Expect_BadPick("pick_no_character", &noCharacter[i], 1);
    }
}

// Picks from someone who is no player, and the host's own messages from a client: dropped and counted, nothing else.
static void Script_HostPicksOutOfPlace(void) {
    const char* name = "host_picks_out_of_place";
    const uint8_t falco = FALCO;
    const uint8_t roster[COOP_SESSION_PLAYERS] = { FOX, FALCO, NO_PLAYER, NO_PLAYER };
    CoopIdentity a, other;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    CoopSession* s;
    const CoopRoster* r;
    uint32_t sent;

    Id_Default(&a);
    Id_Other(&other);

    // Before the hello; it does not count later either.
    s = Script_Host(&t, sides, &a);
    r = CoopSession_Roster(s);
    Script_Connected(&t, 0);
    Script_Pick(&t, 0, FALCO);
    Drain(s, SCRIPT_T0, sides);
    Expect_Roster(name, r, FOX, NO_PLAYER, NO_PLAYER, NO_PLAYER);
    EXPECT(CoopSession_Ignored(s) == 1 && t.sentCount == 0 && sides[0].events == 0, name,
           "a pick before the hello counted");
    Script_Hello(&t, 0, &a);
    Drain(s, SCRIPT_T0, sides);
    Expect_Roster(name, r, FOX, UNPICKED, NO_PLAYER, NO_PLAYER);

    // A client has no say in the roster.
    sent = t.sentCount;
    Script_Message(&t, 0, COOP_MSG_SESSION_ROSTER, roster, sizeof(roster));
    Script_Message(&t, 0, COOP_MSG_SESSION_PICK_REFUSE, &falco, 1);
    Drain(s, SCRIPT_T0, sides);
    Expect_Roster(name, r, FOX, UNPICKED, NO_PLAYER, NO_PLAYER);
    EXPECT(CoopSession_Ignored(s) == 3 && t.sentCount == sent && sides[0].left == 0 && t.disconnects[0] == 0, name,
           "a host's message from a client counted");
    CoopSession_Close(s);

    // After a refusal.
    s = Script_Host(&t, sides, &a);
    r = CoopSession_Roster(s);
    t.pending = 1;
    Script_Connected(&t, 0);
    Script_Hello(&t, 0, &other);
    Drain(s, SCRIPT_T0, sides);
    sent = t.sentCount;
    Script_Pick(&t, 0, FALCO);
    Drain(s, SCRIPT_T0, sides);
    Expect_Roster(name, r, FOX, NO_PLAYER, NO_PLAYER, NO_PLAYER);
    EXPECT(CoopSession_Ignored(s) == 1 && t.sentCount == sent, name, "a pick from a refused client counted");
    CoopSession_Close(s);
}

// The transport refuses a send while its window is full. All clients have to end up with the same roster anyway.
static void Script_HostFullWindow(void) {
    const char* name = "host_full_window";
    CoopIdentity a;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    CoopSession* s;
    const CoopRoster* r;
    uint32_t sent;

    Id_Default(&a);
    s = Script_HostWith(&t, sides, &a, 2);
    r = CoopSession_Roster(s);

    // One peer's roster fails: that one is sent again on the next poll, the other one is not.
    sent = t.sentCount;
    t.failSends = 1;
    Script_Pick(&t, 0, FALCO);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_ROSTER) == 1, name, "the peer with room did not get the roster");
    Drain(s, SCRIPT_T0, sides);
    Expect_RosterTo(name, &t, sent, 0, r);
    Expect_RosterTo(name, &t, sent, 1, r);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_ROSTER) == 2, name, "a roster was sent again after it went out");

    // Several changes behind a full window: what goes out is the last roster.
    sent = t.sentCount;
    t.failSends = 100;
    Script_Pick(&t, 0, SLIPPY);
    Script_Pick(&t, 1, PEPPY);
    Drain(s, SCRIPT_T0, sides);
    t.failSends = 0;
    Drain(s, SCRIPT_T0, sides);
    Expect_Roster(name, r, FOX, SLIPPY, PEPPY, NO_PLAYER);
    Expect_RosterTo(name, &t, sent, 0, r);
    Expect_RosterTo(name, &t, sent, 1, r);

    // A refusal waits the same way, and it goes out once.
    sent = t.sentCount;
    t.failSends = 1;
    Script_Pick(&t, 0, PEPPY);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_PICK_REFUSE) == 0 && sides[0].pickRefused == 1, name,
           "the refusal should have failed");
    Drain(s, SCRIPT_T0, sides);
    EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_PICK_REFUSE) == 1, name, "a refusal that failed was not sent again");
    EXPECT(Last_Sent(&t, COOP_MSG_SESSION_PICK_REFUSE)->peer == 0 &&
               Last_Sent(&t, COOP_MSG_SESSION_PICK_REFUSE)->data[0] == PEPPY,
           name, "the wrong refusal was sent");
    Drain(s, SCRIPT_T0, sides);
    EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_PICK_REFUSE) == 1, name, "a refusal was sent twice");

    // Whoever goes meanwhile gets nothing, and the slot's next client owes nothing from the last one.
    sent = t.sentCount;
    t.failSends = 100;
    Script_Pick(&t, 1, FOX);
    Script_Pick(&t, 0, FALCO);
    Script_Gone(&t, 1, COOP_NET_END_CLOSED);
    Drain(s, SCRIPT_T0, sides);
    t.failSends = 0;
    Drain(s, SCRIPT_T0, sides);
    Expect_Roster(name, r, FOX, FALCO, NO_PLAYER, NO_PLAYER);
    EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_PICK_REFUSE) == 0, name, "a refusal went to a client that left");
    EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_ROSTER) == 1, name, "a roster went to a client that left");
    Expect_RosterTo(name, &t, sent, 0, r);
    sent = t.sentCount;
    Script_Connected(&t, 1);
    Script_Hello(&t, 1, &a);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_PICK_REFUSE) == 0, name, "a new client got the last one's refusal");
    CoopSession_Close(s);
}

static void Script_ClientPick(void) {
    static const uint8_t wingmen[] = { FALCO, SLIPPY, PEPPY };
    const char* name = "client_pick";
    CoopIdentity a;
    Script t;
    Side side;
    Side sides[COOP_NET_MAX_PEERS];
    CoopSession* s;
    uint32_t sent;
    size_t i;

    Id_Default(&a);

    // Not before the welcome: nothing but the hello goes out.
    s = Script_Client(&t, &side, &a);
    EXPECT(!CoopSession_Pick(s, FALCO) && t.sentCount == 1, name, "a pick before the welcome");
    Script_Welcome(&t, &a, 1);
    Drain(s, SCRIPT_T0 + 1, &side);

    // The wingmen, and nothing else.
    sent = t.sentCount;
    EXPECT(!CoopSession_Pick(s, NO_PLAYER) && !CoopSession_Pick(s, UNPICKED) && !CoopSession_Pick(s, FOX) &&
               !CoopSession_Pick(s, COOP_CHARACTER_COUNT) && t.sentCount == sent,
           name, "only a wingman can be picked");
    for (i = 0; i < sizeof(wingmen); i++) {
        const ScriptSent* m;

        EXPECT(CoopSession_Pick(s, (CoopCharacter) wingmen[i]), name, "a wingman could not be picked");
        m = &t.sent[t.sentCount - 1];
        EXPECT(m->peer == 0 && m->msgId == COOP_MSG_SESSION_PICK && m->lane == COOP_NET_RELIABLE && m->size == 2 &&
                   m->data[0] == 1 && m->data[1] == wingmen[i],
               name, "the pick sent is wrong");
    }

    // The answer comes from the host, not from what this client saw last: a taken character still goes out.
    Script_RosterMsg(&t, FOX, FALCO, NO_PLAYER, NO_PLAYER);
    Drain(s, SCRIPT_T0 + 1, &side);
    sent = t.sentCount;
    EXPECT(CoopSession_Pick(s, FALCO) && t.sentCount == sent + 1, name, "the client decided a pick itself");

    t.failSends = 1;
    EXPECT(!CoopSession_Pick(s, FALCO), name, "a pick that failed was reported as sent");

    // Not after the end.
    Script_Gone(&t, 0, COOP_NET_END_CLOSED);
    Drain(s, SCRIPT_T0 + 2, &side);
    sent = t.sentCount;
    EXPECT(!CoopSession_Pick(s, FALCO) && t.sentCount == sent, name, "a pick after the end");
    CoopSession_Close(s);

    // Player 0 is Fox: a host has nothing to pick, whoever has joined.
    s = Script_HostWith(&t, sides, &a, 1);
    sent = t.sentCount;
    EXPECT(!CoopSession_Pick(s, FALCO) && t.sentCount == sent, name, "a host picked");
    Expect_Roster(name, CoopSession_Roster(s), FOX, UNPICKED, NO_PLAYER, NO_PLAYER);
    CoopSession_Close(s);
}

// What a client knows and when.
static void Script_ClientRoster(void) {
    const char* name = "client_roster";
    const uint8_t falco = FALCO;
    CoopIdentity a;
    Script t;
    Side side;
    CoopSession* s;

    Id_Default(&a);

    // Nothing before the welcome, and the wait for the answer goes on.
    Script_Init(&t);
    memset(&side, 0, sizeof(side));
    s = CoopSession_Join(&t.base, &a, SCRIPT_T0);
    Script_RosterMsg(&t, FOX, UNPICKED, NO_PLAYER, NO_PLAYER);
    Drain(s, SCRIPT_T0, &side);
    EXPECT(side.rosters == 0 && CoopSession_Ignored(s) == 1, name, "a roster before the connection counted");
    CoopSession_Close(s);

    s = Script_Client(&t, &side, &a);
    Script_RosterMsg(&t, FOX, UNPICKED, NO_PLAYER, NO_PLAYER);
    Script_Message(&t, 0, COOP_MSG_SESSION_PICK_REFUSE, &falco, 1);
    Drain(s, SCRIPT_T0 + 1, &side);
    EXPECT(side.rosters == 0 && side.pickRefused == 0 && side.events == 0, name,
           "an answer before the welcome counted");
    EXPECT(CoopSession_Ignored(s) == 2 && t.disconnects[0] == 0, name, "not dropped and counted");
    EXPECT(CoopSession_Roster(s) == NULL, name, "a roster before the welcome");

    // The welcome says nothing about the roster.
    Script_Welcome(&t, &a, 1);
    Drain(s, SCRIPT_T0 + 1, &side);
    EXPECT(side.joined == 1 && CoopSession_Roster(s) == NULL, name, "a roster nobody sent");

    // Every form a host can send: free slots, players without a character, each wingman.
    Script_RosterMsg(&t, FOX, UNPICKED, NO_PLAYER, NO_PLAYER);
    Drain(s, SCRIPT_T0 + 1, &side);
    EXPECT(side.rosters == 1, name, "a roster was not passed on");
    Expect_Roster(name, CoopSession_Roster(s), FOX, UNPICKED, NO_PLAYER, NO_PLAYER);
    Script_RosterMsg(&t, FOX, UNPICKED, UNPICKED, UNPICKED);
    Drain(s, SCRIPT_T0 + 1, &side);
    Expect_Roster(name, CoopSession_Roster(s), FOX, UNPICKED, UNPICKED, UNPICKED);
    Script_RosterMsg(&t, FOX, FALCO, NO_PLAYER, UNPICKED);
    Drain(s, SCRIPT_T0 + 1, &side);
    Expect_Roster(name, CoopSession_Roster(s), FOX, FALCO, NO_PLAYER, UNPICKED);
    Script_RosterMsg(&t, FOX, PEPPY, SLIPPY, FALCO);
    Drain(s, SCRIPT_T0 + 1, &side);
    Expect_Roster(name, CoopSession_Roster(s), FOX, PEPPY, SLIPPY, FALCO);
    EXPECT(side.rosters == 4 && CoopSession_Ignored(s) == 2 && t.disconnects[0] == 0, name,
           "a good roster was dropped");

    // A pick is the client's own message.
    Script_Pick(&t, 0, FALCO);
    Drain(s, SCRIPT_T0 + 1, &side);
    EXPECT(CoopSession_Ignored(s) == 3 && side.rosters == 4 && t.disconnects[0] == 0, name,
           "a pick from the host counted");

    // Gone with the session.
    Script_Gone(&t, 0, COOP_NET_END_CLOSED);
    Drain(s, SCRIPT_T0 + 2, &side);
    EXPECT(CoopSession_Roster(s) == NULL, name, "a roster after the end");
    CoopSession_Close(s);
}

static void Expect_BadRoster(const char* name, uint8_t player, const uint8_t* data, uint16_t size) {
    CoopIdentity a;
    Script t;
    Side side;
    CoopSession* s;

    Id_Default(&a);
    s = Script_Joined(&t, &side, &a, player);
    Script_Message(&t, 0, COOP_MSG_SESSION_ROSTER, data, size);
    Drain(s, SCRIPT_T0 + 2, &side);
    EXPECT(side.ended == 1 && side.end == COOP_SESSION_END_BAD_MESSAGE, name,
           "a broken roster did not end the session");
    EXPECT(side.rosters == 0, name, "a broken roster was taken for a roster");
    EXPECT(strcmp(side.endText, CoopSession_EndText(COOP_SESSION_END_BAD_MESSAGE)) == 0, name, "wrong text");
    EXPECT(t.disconnects[0] == 1, name, "the client did not leave once");
    EXPECT(CoopSession_Roster(s) == NULL && !Session_CanSend(s, 0), name, "a broken roster left something behind");
    CoopSession_Close(s);
}

static void Script_ClientBadRosters(void) {
    static const struct {
        const char* name;
        uint8_t player;
        uint8_t bytes[COOP_SESSION_PLAYERS];
    } cases[] = {
        { "roster_host_not_fox", 1, { UNPICKED, UNPICKED, NO_PLAYER, NO_PLAYER } },
        { "roster_host_wingman", 1, { FALCO, UNPICKED, NO_PLAYER, NO_PLAYER } },
        { "roster_host_missing", 1, { NO_PLAYER, UNPICKED, NO_PLAYER, NO_PLAYER } },
        { "roster_second_fox", 1, { FOX, FOX, NO_PLAYER, NO_PLAYER } },
        { "roster_last_fox", 1, { FOX, UNPICKED, NO_PLAYER, FOX } },
        { "roster_past_the_end", 1, { FOX, COOP_CHARACTER_COUNT, NO_PLAYER, NO_PLAYER } },
        { "roster_last_past_the_end", 1, { FOX, UNPICKED, NO_PLAYER, COOP_CHARACTER_COUNT } },
        { "roster_unknown", 1, { FOX, 0xFF, NO_PLAYER, NO_PLAYER } },
        { "roster_twice", 1, { FOX, FALCO, FALCO, NO_PLAYER } },
        { "roster_twice_apart", 1, { FOX, PEPPY, UNPICKED, PEPPY } },
        { "roster_twice_at_the_end", 1, { FOX, UNPICKED, SLIPPY, SLIPPY } },
        { "roster_without_us_1", 1, { FOX, NO_PLAYER, UNPICKED, NO_PLAYER } },
        { "roster_without_us_3", 3, { FOX, UNPICKED, UNPICKED, NO_PLAYER } },
    };
    const uint8_t good[COOP_SESSION_PLAYERS + 1] = { FOX, UNPICKED, NO_PLAYER, NO_PLAYER, NO_PLAYER };
    size_t i;

    Expect_BadRoster("roster_empty", 1, NULL, 0);
    Expect_BadRoster("roster_short", 1, good, COOP_SESSION_PLAYERS - 1);
    Expect_BadRoster("roster_trailing", 1, good, COOP_SESSION_PLAYERS + 1);
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        Expect_BadRoster(cases[i].name, cases[i].player, cases[i].bytes, COOP_SESSION_PLAYERS);
    }
}

static void Expect_BadPickRefuse(const char* name, const uint8_t* data, uint16_t size) {
    CoopIdentity a;
    Script t;
    Side side;
    CoopSession* s;

    Id_Default(&a);
    s = Script_Joined(&t, &side, &a, 1);
    Script_Message(&t, 0, COOP_MSG_SESSION_PICK_REFUSE, data, size);
    Drain(s, SCRIPT_T0 + 2, &side);
    EXPECT(side.ended == 1 && side.end == COOP_SESSION_END_BAD_MESSAGE, name,
           "a broken refusal did not end the session");
    EXPECT(side.pickRefused == 0 && t.disconnects[0] == 1, name, "a broken refusal was taken for a refusal");
    CoopSession_Close(s);
}

static void Script_ClientPickRefused(void) {
    static const uint8_t noCharacter[] = { NO_PLAYER, UNPICKED, COOP_CHARACTER_COUNT, 0xFF };
    static const uint8_t refusable[] = { FOX, FALCO, SLIPPY, PEPPY };
    const char* name = "client_pick_refused";
    const uint8_t two[2] = { FALCO, FALCO };
    CoopIdentity a;
    Script t;
    Side side;
    CoopSession* s;
    size_t i;

    Id_Default(&a);

    // Told, still connected, roster untouched, free to go on.
    s = Script_Joined(&t, &side, &a, 2);
    Script_RosterMsg(&t, FOX, FALCO, UNPICKED, NO_PLAYER);
    Drain(s, SCRIPT_T0 + 2, &side);
    for (i = 0; i < sizeof(refusable); i++) {
        Script_Message(&t, 0, COOP_MSG_SESSION_PICK_REFUSE, &refusable[i], 1);
        Drain(s, SCRIPT_T0 + 2, &side);
        EXPECT(side.pickRefused == i + 1 && side.refusedCharacter == refusable[i], name,
               "the refusal was not passed on");
    }
    EXPECT(strcmp(side.pickText, "Peppy is already taken.") == 0, name, "wrong text");
    EXPECT(side.ended == 0 && t.disconnects[0] == 0 && side.rosters == 1, name, "a refused pick changed the session");
    Expect_Roster(name, CoopSession_Roster(s), FOX, FALCO, UNPICKED, NO_PLAYER);
    EXPECT(CoopSession_Pick(s, PEPPY) && Session_CanSend(s, 0), name, "a refused client could not go on");
    CoopSession_Close(s);

    Expect_BadPickRefuse("pick_refuse_empty", NULL, 0);
    Expect_BadPickRefuse("pick_refuse_trailing", two, sizeof(two));
    for (i = 0; i < sizeof(noCharacter); i++) {
        Expect_BadPickRefuse("pick_refuse_no_character", &noCharacter[i], 1);
    }
}

// ---- Level start on a scripted transport ----

#define LEVEL_HEAD 3 // level, phase, run
#define LEVEL_BYTES (LEVEL_HEAD + COOP_SESSION_PLAYERS + 4 * COOP_LEVEL_START_VALUES)
#define TEST_LEVEL 5
#define TEST_PHASE 1

// One value for each position, with all four bytes in use and negative ones among them, so that a lost or a swapped
// byte shows. session_test.py computes the same.
static int32_t Level_Value(int i) {
    return (int32_t) (0x9E3779B1u * (uint32_t) (i + 1));
}

// One byte for each position of the save, none of them 0, so that a lost, a shifted or a cleared byte shows.
// session_test.py computes the same.
static uint8_t Save_Value(int i) {
    return (uint8_t) (1 + (i * 37 + 11) % 255);
}

// The host's save as PROTOCOL.md gives it: 256 bytes, sent as they are.
static void Save_Bytes(uint8_t* out) {
    int i;

    for (i = 0; i < COOP_SAVE_SIZE; i++) {
        out[i] = Save_Value(i);
    }
}

// The host's save, from the host: what a client needs ahead of any level start.
static void Script_SaveMsg(Script* t) {
    uint8_t bytes[COOP_SAVE_SIZE];

    Save_Bytes(bytes);
    Script_Message(t, 0, COOP_MSG_SESSION_SAVE, bytes, sizeof(bytes));
}

static void Level_Fill(CoopLevelStart* start, uint8_t level, uint8_t phase) {
    int i;

    memset(start, 0xEE, sizeof(*start)); // the roster is the session's to fill in
    start->level = level;
    start->phase = phase;
    for (i = 0; i < COOP_LEVEL_START_VALUES; i++) {
        start->values[i] = Level_Value(i);
    }
    Save_Bytes(start->save);
}

// The run number of a level start as Level_Bytes wrote it.
static void Level_Run(uint8_t* bytes, uint8_t run) {
    bytes[2] = run;
}

// The message as PROTOCOL.md gives it, written apart from the session's own code.
static void Level_Bytes(uint8_t* out, uint8_t level, uint8_t phase, uint8_t p0, uint8_t p1, uint8_t p2, uint8_t p3) {
    int i;

    out[0] = level;
    out[1] = phase;
    out[2] = 1; // the first level start of a session; Level_Run changes it
    out[3] = p0;
    out[4] = p1;
    out[5] = p2;
    out[6] = p3;
    for (i = 0; i < COOP_LEVEL_START_VALUES; i++) {
        uint32_t v = (uint32_t) Level_Value(i);

        out[7 + 4 * i] = (uint8_t) v;
        out[8 + 4 * i] = (uint8_t) (v >> 8);
        out[9 + 4 * i] = (uint8_t) (v >> 16);
        out[10 + 4 * i] = (uint8_t) (v >> 24);
    }
}

static void Expect_Level(const char* name, const Side* side, uint8_t level, uint8_t phase, uint8_t p0, uint8_t p1,
                         uint8_t p2, uint8_t p3) {
    const CoopLevelStart* got = &side->levelStart;
    int i;

    EXPECT(side->levelStarts == 1, name, "not exactly one level start");
    EXPECT(got->level == level && got->phase == phase, name, "the wrong level or phase");
    EXPECT(got->roster[0] == p0 && got->roster[1] == p1 && got->roster[2] == p2 && got->roster[3] == p3, name,
           "the level start holds the wrong roster");
    for (i = 0; i < COOP_LEVEL_START_VALUES; i++) {
        EXPECT(got->values[i] == Level_Value(i), name, "a value did not arrive as it was");
    }
    for (i = 0; i < COOP_SAVE_SIZE; i++) {
        EXPECT(got->save[i] == Save_Value(i), name, "a byte of the save did not arrive as it was");
    }
}

// Since from, peer got the save and then the level start, each exactly once, on the reliable lane, with these bytes
// for the level start and the host's save ahead of it.
static void Expect_LevelTo(const char* name, const Script* t, uint32_t from, int peer, const uint8_t* want) {
    uint8_t save[COOP_SAVE_SIZE];
    uint32_t n = 0;
    uint32_t saves = 0;

    Save_Bytes(save);
    for (; from < t->sentCount; from++) {
        const ScriptSent* m = &t->sent[from];

        if (m->peer == peer && m->msgId == COOP_MSG_SESSION_SAVE) {
            saves++;
            EXPECT(n == 0, name, "the save came after the level start");
            EXPECT(m->lane == COOP_NET_RELIABLE, name, "the save on the unreliable lane");
            EXPECT(m->size == COOP_SAVE_SIZE && memcmp(m->data, save, COOP_SAVE_SIZE) == 0, name,
                   "the save sent is not the host's");
        }
        if (m->peer == peer && m->msgId == COOP_MSG_SESSION_LEVEL_START) {
            n++;
            EXPECT(saves == 1, name, "a level start without the save ahead of it");
            EXPECT(m->lane == COOP_NET_RELIABLE, name, "a level start on the unreliable lane");
            EXPECT(m->size == LEVEL_BYTES && memcmp(m->data, want, LEVEL_BYTES) == 0, name,
                   "the level start sent is not what PROTOCOL.md says");
        }
    }
    EXPECT(n == 1, name, "a peer did not get the level start exactly once");
    EXPECT(saves == 1, name, "a peer did not get the save exactly once");
}

// Who may start, and when: everyone who joined has to hold a character.
static void Script_HostStartGuards(void) {
    const char* name = "host_start_guards";
    uint8_t bytes[LEVEL_BYTES];
    CoopIdentity a;
    CoopIdentity other;
    CoopLevelStart want;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    Side clientSide;
    CoopSession* s;
    uint32_t sent;

    Id_Default(&a);
    Id_Other(&other);
    Level_Fill(&want, TEST_LEVEL, TEST_PHASE);

    // Each client that holds nothing holds the start up, whichever slot it has.
    s = Script_HostWith(&t, sides, &a, 3);
    sent = t.sentCount;
    EXPECT(!CoopSession_CanStart(s), name, "start offered with three clients without a character");
    EXPECT(!CoopSession_StartLevel(s, &want), name, "started with three clients without a character");
    Script_Pick(&t, 0, FALCO);
    Script_Pick(&t, 1, SLIPPY);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(!CoopSession_CanStart(s), name, "start offered with the last client without a character");
    EXPECT(!CoopSession_StartLevel(s, &want), name, "started with the last client without a character");
    Script_Pick(&t, 2, PEPPY);
    Script_Gone(&t, 0, COOP_NET_END_CLOSED);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_LEVEL_START) == 0 && sides[0].levelStarts == 0, name,
           "a start that was turned down went out");
    Script_Connected(&t, 0);
    Script_Hello(&t, 0, &a);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(!CoopSession_CanStart(s), name, "start offered with the first client without a character");
    EXPECT(!CoopSession_StartLevel(s, &want), name, "started with the first client without a character");
    CoopSession_Close(s);

    // A client in the handshake waits for it to end; one that was refused does not count.
    s = Script_HostWith(&t, sides, &a, 1);
    Script_Pick(&t, 0, FALCO);
    Script_Connected(&t, 1);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(!CoopSession_CanStart(s), name, "start offered while a client was in the handshake");
    EXPECT(!CoopSession_StartLevel(s, &want), name, "started while a client was in the handshake");
    t.pending = 1;
    Script_Hello(&t, 1, &other);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[1].refused == 1, name, "the other build was not refused");
    sent = t.sentCount;
    EXPECT(CoopSession_CanStart(s), name, "a refused client held the offer up");
    EXPECT(CoopSession_StartLevel(s, &want), name, "a refused client held the start up");
    EXPECT(!CoopSession_CanStart(s), name, "start offered once a level has started");
    Drain(s, SCRIPT_T0, sides);
    Level_Bytes(bytes, TEST_LEVEL, TEST_PHASE, FOX, FALCO, NO_PLAYER, NO_PLAYER);
    Expect_LevelTo(name, &t, sent, 0, bytes);
    EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_LEVEL_START) == 1, name, "a refused client got the level start");
    CoopSession_Close(s);

    // The level has to be one that can be started: the last one is, the next one is not.
    s = Script_Host(&t, sides, &a);
    Level_Fill(&want, COOP_LEVEL_START_LEVELS, 0);
    EXPECT(CoopSession_CanStart(s), name, "no start offered to a host alone");
    EXPECT(!CoopSession_StartLevel(s, &want), name, "started a level that cannot be started");
    Level_Fill(&want, COOP_LEVEL_START_LEVELS - 1, 0);
    EXPECT(CoopSession_StartLevel(s, &want), name, "the last level did not start, or a host alone cannot start");
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[0].levelStarts == 1 && t.sentCount == 0, name, "a host alone did not start cleanly");
    CoopSession_Close(s);

    // Only a host starts.
    s = Script_Joined(&t, &clientSide, &a, 1);
    Script_RosterMsg(&t, FOX, FALCO, NO_PLAYER, NO_PLAYER);
    Drain(s, SCRIPT_T0 + 2, &clientSide);
    sent = t.sentCount;
    EXPECT(!CoopSession_CanStart(s), name, "start offered to a client");
    EXPECT(!CoopSession_StartLevel(s, &want), name, "a client started a level");
    Drain(s, SCRIPT_T0 + 2, &clientSide);
    EXPECT(t.sentCount == sent && clientSide.levelStarts == 0, name, "a client's start did something");
    CoopSession_Close(s);
}

// What goes out, once, and what is over after it.
static void Script_HostStart(void) {
    const char* name = "host_start";
    const uint8_t two[2] = { PEPPY, PEPPY };
    uint8_t bytes[LEVEL_BYTES];
    CoopIdentity a;
    CoopIdentity other;
    CoopLevelStart want;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    CoopSession* s;
    const CoopRoster* r;
    uint32_t sent;
    uint32_t ignored;
    uint32_t rosters;

    Id_Default(&a);
    Id_Other(&other);
    Level_Fill(&want, TEST_LEVEL, TEST_PHASE);
    Level_Bytes(bytes, TEST_LEVEL, TEST_PHASE, FOX, FALCO, SLIPPY, NO_PLAYER);
    s = Script_HostWith(&t, sides, &a, 2);
    r = CoopSession_Roster(s);
    Script_Pick(&t, 0, FALCO);
    Script_Pick(&t, 1, SLIPPY);
    Drain(s, SCRIPT_T0, sides);
    sent = t.sentCount;
    EXPECT(CoopSession_StartLevel(s, &want), name, "everyone holds a character, and still no start");

    // The session keeps its own copy.
    memset(&want, 0, sizeof(want));
    Drain(s, SCRIPT_T0, sides);
    Expect_LevelTo(name, &t, sent, 0, bytes);
    Expect_LevelTo(name, &t, sent, 1, bytes);
    Expect_Level(name, &sides[0], TEST_LEVEL, TEST_PHASE, FOX, FALCO, SLIPPY, NO_PLAYER);
    EXPECT(sides[1].levelStarts == 0 && sides[2].levelStarts == 0, name, "the host's event has the wrong peer");

    // Once is once.
    Level_Fill(&want, TEST_LEVEL, TEST_PHASE);
    EXPECT(!CoopSession_StartLevel(s, &want), name, "a second level start was taken");
    Drain(s, SCRIPT_T0, sides);
    EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_LEVEL_START) == 2 && sides[0].levelStarts == 1, name,
           "the level start went out again");

    // Picks are closed: free, taken or broken, the pick is dropped and counted, and the roster stays.
    sent = t.sentCount;
    ignored = CoopSession_Ignored(s);
    rosters = sides[0].rosters;
    Script_Pick(&t, 0, PEPPY);
    Script_Pick(&t, 1, FALCO);
    Script_Message(&t, 1, COOP_MSG_SESSION_PICK, two, sizeof(two));
    Drain(s, SCRIPT_T0, sides);
    EXPECT(CoopSession_Ignored(s) == ignored + 3, name, "a pick after the level start was not dropped");
    Expect_Roster(name, r, FOX, FALCO, SLIPPY, NO_PLAYER);
    EXPECT(t.sentCount == sent && sides[0].rosters == rosters && sides[0].pickRefused == 0 && sides[1].pickRefused == 0,
           name, "a pick after the level start was answered");
    EXPECT(sides[1].left == 0 && t.disconnects[1] == 0, name, "a pick after the level start ended a client");

    // Someone who goes still goes, and the others hear of it.
    sent = t.sentCount;
    Script_Gone(&t, 0, COOP_NET_END_CLOSED);
    Drain(s, SCRIPT_T0, sides);
    Expect_Roster(name, r, FOX, NO_PLAYER, SLIPPY, NO_PLAYER);
    Expect_RosterTo(name, &t, sent, 1, r);
    EXPECT(sides[0].left == 1, name, "a client that left after the level start was not reported");

    // The level goes on, so the slot stays empty: a new client is told why, even one the identity would refuse.
    sent = t.sentCount;
    Script_Connected(&t, 0);
    Script_Hello(&t, 0, &other);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[0].diff == COOP_SESSION_REFUSE_STARTED, name, "the build came before the level start");
    Script_Gone(&t, 0, COOP_NET_END_CLOSED);
    Drain(s, SCRIPT_T0, sides);
    sides[0].refused = 0;
    Script_Connected(&t, 0);
    Script_Hello(&t, 0, &a);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[0].refused == 1 && sides[0].joined == 1, name, "a client got in after the level start");
    EXPECT(sides[0].diff == COOP_SESSION_REFUSE_STARTED, name, "the wrong reason for a client after the level start");
    EXPECT(strstr(sides[0].text, "already started") != NULL, name, "the text does not say that the level started");
    EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_WELCOME) == 0, name, "a welcome after the level start");
    Expect_Sent(name, &t, 0, COOP_MSG_SESSION_REFUSE, 4, &a);
    {
        const ScriptSent* m = Last_Sent(&t, COOP_MSG_SESSION_REFUSE);

        EXPECT(m->data[0] == 0 && m->data[1] == 2 && m->data[2] == 0 && m->data[3] == 0, name,
               "the refusal does not carry bit 9");
    }
    Expect_Roster(name, r, FOX, NO_PLAYER, SLIPPY, NO_PLAYER);
    CoopSession_Close(s);
}

// What a full window holds back stays owed, and the level start keeps the roster of the moment it was taken.
static void Script_HostStartOwed(void) {
    const char* name = "host_start_owed";
    uint8_t bytes[LEVEL_BYTES];
    uint8_t bytes1[LEVEL_BYTES];
    CoopIdentity a;
    CoopLevelStart want;
    CoopSessionEvent ev;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    CoopSession* s;
    uint32_t sent;

    Id_Default(&a);
    Level_Fill(&want, TEST_LEVEL, TEST_PHASE);
    Level_Bytes(bytes, TEST_LEVEL, TEST_PHASE, FOX, FALCO, SLIPPY, NO_PLAYER);
    Level_Bytes(bytes1, TEST_LEVEL, TEST_PHASE, FOX, FALCO, NO_PLAYER, NO_PLAYER);

    // One peer's send fails: that one goes on the next poll, the other one does not go twice.
    s = Script_HostWith(&t, sides, &a, 2);
    Script_Pick(&t, 0, FALCO);
    Script_Pick(&t, 1, SLIPPY);
    Drain(s, SCRIPT_T0, sides);
    sent = t.sentCount;
    EXPECT(CoopSession_StartLevel(s, &want), name, "no start");
    t.failSends = 1;
    EXPECT(CoopSession_Poll(s, SCRIPT_T0, &ev) && ev.type == COOP_SESSION_EV_LEVEL_START, name,
           "the host waited for the window");
    Side_Record(&sides[0], &ev);
    EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_LEVEL_START) == 1, name, "the peer with room did not get the level");
    Drain(s, SCRIPT_T0, sides);
    Expect_LevelTo(name, &t, sent, 0, bytes);
    Expect_LevelTo(name, &t, sent, 1, bytes);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_LEVEL_START) == 2, name, "a level start was sent again");
    EXPECT(sides[0].levelStarts == 1, name, "the host's game heard of the level twice");
    CoopSession_Close(s);

    // The level start itself fails, behind a save that went out: the save does not go twice, the level start goes on the
    // next poll, once. (A single failing send, as above, hits the save, which goes first.)
    s = Script_HostWith(&t, sides, &a, 1);
    Script_Pick(&t, 0, FALCO);
    Drain(s, SCRIPT_T0, sides);
    sent = t.sentCount;
    EXPECT(CoopSession_StartLevel(s, &want), name, "no start");
    t.skipSends = 1; // the save
    t.failSends = 1; // the level start
    EXPECT(CoopSession_Poll(s, SCRIPT_T0, &ev) && ev.type == COOP_SESSION_EV_LEVEL_START, name,
           "the host waited for the window");
    Side_Record(&sides[0], &ev);
    EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_SAVE) == 1, name, "the save did not go out ahead of the level start");
    EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_LEVEL_START) == 0, name, "the level start did not fail");
    Drain(s, SCRIPT_T0, sides);
    Expect_LevelTo(name, &t, sent, 0, bytes1);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_SAVE) == 1 && Sent_Since(&t, sent, COOP_MSG_SESSION_LEVEL_START) == 1,
           name, "the save or the level start went out again");
    CoopSession_Close(s);

    // Behind a full window a roster and the level start both stay owed.
    s = Script_HostWith(&t, sides, &a, 2);
    Script_Pick(&t, 0, FALCO);
    Script_Pick(&t, 1, SLIPPY);
    t.failSends = 100;
    Drain(s, SCRIPT_T0, sides);
    EXPECT(CoopSession_StartLevel(s, &want), name, "no start behind a full window");
    Drain(s, SCRIPT_T0, sides);
    sent = t.sentCount;
    t.failSends = 0;
    Drain(s, SCRIPT_T0, sides);
    Expect_RosterTo(name, &t, sent, 0, CoopSession_Roster(s));
    Expect_LevelTo(name, &t, sent, 0, bytes);
    Expect_LevelTo(name, &t, sent, 1, bytes);
    CoopSession_Close(s);

    // Whoever goes before it could be told gets nothing, and the level start that was taken with it never goes out:
    // the level starts again for those who stay (the session survives), so the one who stays gets one level start, the
    // second of the session, with the roster of now. Everyone comes to the same player count.
    s = Script_HostWith(&t, sides, &a, 2);
    Script_Pick(&t, 0, FALCO);
    Script_Pick(&t, 1, SLIPPY);
    Drain(s, SCRIPT_T0, sides);
    sent = t.sentCount;
    EXPECT(CoopSession_StartLevel(s, &want), name, "no start");
    Script_Gone(&t, 1, COOP_NET_END_CLOSED);
    t.failSends = 100;
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    t.failSends = 0;
    Drain(s, SCRIPT_T0, sides);
    {
        uint32_t i;

        for (i = sent; i < t.sentCount; i++) {
            EXPECT(t.sent[i].peer == 0, name, "a client that left was sent something");
        }
        Level_Run(bytes1, 2);
        Expect_LevelTo(name, &t, sent, 0, bytes1);
    }
    EXPECT(sides[0].levelStarts == 2 && sides[0].levelStart.run == 2, name, "the host's game did not start again");
    Expect_Roster(name, CoopSession_Roster(s), FOX, FALCO, NO_PLAYER, NO_PLAYER);
    CoopSession_Close(s);
}

// ---- The session survives: recovery, the session id, a player who comes back ----

static void Expect_BadLevel(const char* name, const uint8_t* data, uint16_t size, uint8_t self);

#define TEST_ID 0x0123456789ABCDEFull

static void Script_RejoinMsgPair(Script* t, int peer, uint64_t id, uint8_t character, uint8_t character2,
                                 const CoopIdentity* identity) {
    uint8_t buf[COOP_NET_MAX_MESSAGE];
    uint16_t size;
    int i;

    for (i = 0; i < 8; i++) {
        buf[i] = (uint8_t) (id >> (8 * i));
    }
    buf[8] = character;
    buf[9] = character2;
    size = (uint16_t) (10 + CoopIdentity_Write(identity, buf + 10, sizeof(buf) - 10));
    Script_Message(t, peer, COOP_MSG_SESSION_REJOIN, buf, size);
}

static void Script_RejoinMsg(Script* t, int peer, uint64_t id, uint8_t character, const CoopIdentity* identity) {
    Script_RejoinMsgPair(t, peer, id, character, 0, identity);
}

// A host with an id, `clients` clients holding Falco, Slippy, Peppy in that order, and the level started and sent.
static CoopSession* Script_HostInLevel(Script* t, Side* sides, const CoopIdentity* id, int clients,
                                       uint64_t sessionId) {
    static const uint8_t picks[3] = { FALCO, SLIPPY, PEPPY };
    CoopLevelStart want;
    CoopSession* s = Script_Host(t, sides, id);
    int peer;

    CoopSession_SetId(s, sessionId);
    for (peer = 0; peer < clients; peer++) {
        Script_Connected(t, peer);
        Script_Hello(t, peer, id);
        Drain(s, SCRIPT_T0, sides);
        Script_Pick(t, peer, picks[peer]);
        Drain(s, SCRIPT_T0, sides);
    }
    Level_Fill(&want, TEST_LEVEL, TEST_PHASE);
    EXPECT(CoopSession_StartLevel(s, &want), "host_in_level", "no start");
    Drain(s, SCRIPT_T0, sides);
    return s;
}

// Since from, peer got exactly: SESSION_RECOVER with reason and player (if recover), then the save, then the level
// start `want`, in that order on the reliable lane, and no other of the three.
static void Expect_RestartTo(const char* name, const Script* t, uint32_t from, int peer, bool recover, uint8_t reason,
                             uint8_t player, const uint8_t* want) {
    int step = recover ? 0 : 1;

    for (; from < t->sentCount; from++) {
        const ScriptSent* m = &t->sent[from];

        if (m->peer != peer) {
            continue;
        }
        if (m->msgId == COOP_MSG_SESSION_RECOVER) {
            EXPECT(step == 0, name, "SESSION_RECOVER out of place, or twice");
            EXPECT(m->lane == COOP_NET_RELIABLE && m->size == 2 && m->data[0] == reason && m->data[1] == player, name,
                   "SESSION_RECOVER is not what PROTOCOL.md says");
            step = 1;
        } else if (m->msgId == COOP_MSG_SESSION_SAVE) {
            EXPECT(step == 1, name, "the save out of place: before SESSION_RECOVER, or twice");
            EXPECT(m->lane == COOP_NET_RELIABLE && m->size == COOP_SAVE_SIZE, name, "the save is not the host's");
            step = 2;
        } else if (m->msgId == COOP_MSG_SESSION_LEVEL_START) {
            EXPECT(step == 2, name, "the level start out of place: before its save, or twice");
            EXPECT(m->lane == COOP_NET_RELIABLE && m->size == LEVEL_BYTES && memcmp(m->data, want, LEVEL_BYTES) == 0,
                   name, "the new level start is not what PROTOCOL.md says");
            step = 3;
        }
    }
    EXPECT(step == 3, name, "a peer did not get the recovery whole");
}

// A client goes in a level: with someone else there the level starts again, with nobody the session is the owner's
// to end, as it was.
static void Script_HostRecoverLeft(void) {
    const char* name = "host_recover_left";
    uint8_t bytes[LEVEL_BYTES];
    CoopIdentity a;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    CoopSession* s;
    uint32_t sent;

    Id_Default(&a);
    s = Script_HostInLevel(&t, sides, &a, 2, 0);
    EXPECT(!CoopSession_Recovering(s), name, "recovering in a level that runs");
    sent = t.sentCount;
    Script_Gone(&t, 1, COOP_NET_END_CLOSED);
    {
        CoopSessionEvent ev;

        EXPECT(CoopSession_Poll(s, SCRIPT_T0, &ev) && ev.type == COOP_SESSION_EV_LEFT && ev.peer == 1 && !ev.away, name,
               "no LEFT for the client that went");
        EXPECT(CoopSession_Recovering(s), name, "not recovering at the LEFT event, with another client there");
        Side_Record(&sides[1], &ev);
    }
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[0].recovers == 1 && sides[0].recoverReason == COOP_RECOVER_LEFT && sides[0].recoverPlayer == 2, name,
           "the owner did not hear RECOVER with the reason and the player");
    EXPECT(strstr(sides[0].recoverText, "Player 3 left") != NULL, name, "the text does not name who left");
    Level_Bytes(bytes, TEST_LEVEL, TEST_PHASE, FOX, FALCO, NO_PLAYER, NO_PLAYER);
    Level_Run(bytes, 2);
    Expect_RestartTo(name, &t, sent, 0, true, COOP_RECOVER_LEFT, 2, bytes);
    EXPECT(sides[0].levelStarts == 2 && sides[0].levelStart.run == 2 && sides[0].levelStart.roster[2] == NO_PLAYER,
           name, "the host's game did not start the level again without the player who left");
    EXPECT(!CoopSession_Recovering(s), name, "still recovering after the new level start");
    Drain(s, SCRIPT_T0 + 60000, sides);
    EXPECT(sides[0].levelStarts == 2 && Sent_Since(&t, sent, COOP_MSG_SESSION_LEVEL_START) == 1, name,
           "the level started a third time");
    CoopSession_Close(s);

    // The last client goes: nothing to recover, nothing sent, and the owner is told so at the LEFT event.
    s = Script_HostInLevel(&t, sides, &a, 1, 0);
    sent = t.sentCount;
    Script_Gone(&t, 0, COOP_NET_END_CLOSED);
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0 + 60000, sides);
    EXPECT(sides[0].left == 1 && sides[0].recovers == 0 && sides[0].levelStarts == 1 && !CoopSession_Recovering(s),
           name, "a host left alone recovered");
    EXPECT(t.sentCount == sent, name, "a host left alone sent something");
    Expect_Roster(name, CoopSession_Roster(s), FOX, NO_PLAYER, NO_PLAYER, NO_PLAYER);
    CoopSession_Close(s);

    // A client that says goodbye is not waited for, with a session id either.
    s = Script_HostInLevel(&t, sides, &a, 2, TEST_ID);
    Script_Gone(&t, 1, COOP_NET_END_CLOSED);
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[1].leftAway == 0 && sides[0].recoverReason == COOP_RECOVER_LEFT && sides[0].levelStarts == 2, name,
           "a client that said goodbye was waited for");
    Expect_Roster(name, CoopSession_Roster(s), FOX, FALCO, NO_PLAYER, NO_PLAYER);
    CoopSession_Close(s);

    // Before the level nothing is kept for anyone, lost or not, and nothing recovers.
    s = Script_HostWith(&t, sides, &a, 2);
    CoopSession_SetId(s, TEST_ID);
    Script_Pick(&t, 0, FALCO);
    Script_Pick(&t, 1, SLIPPY);
    Script_Gone(&t, 1, COOP_NET_END_TIMEOUT);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[1].left == 1 && sides[1].leftAway == 0 && sides[0].recovers == 0 && !CoopSession_Recovering(s), name,
           "a slot was kept before the level");
    Expect_Roster(name, CoopSession_Roster(s), FOX, FALCO, NO_PLAYER, NO_PLAYER);
    CoopSession_Close(s);

    // A connection that timed out without a session id is a client that left: nobody could come back.
    s = Script_HostInLevel(&t, sides, &a, 2, 0);
    Script_Gone(&t, 1, COOP_NET_END_TIMEOUT);
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[1].leftAway == 0 && sides[0].recoverReason == COOP_RECOVER_LEFT && sides[0].levelStarts == 2, name,
           "a slot was kept in a session without an id");
    CoopSession_Close(s);
}

// A connection lost in a level: the slot and the character are kept for COOP_SESSION_REJOIN_MS, to the millisecond.
static void Script_HostAway(void) {
    const char* name = "host_away";
    uint8_t bytes[LEVEL_BYTES];
    CoopIdentity a;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    CoopSession* s;
    uint32_t sent;

    Id_Default(&a);

    // Two clients, one lost: the other is told at once, and the level starts again only when the wait is over.
    s = Script_HostInLevel(&t, sides, &a, 2, TEST_ID);
    sent = t.sentCount;
    Script_Gone(&t, 1, COOP_NET_END_TIMEOUT);
    Drain(s, SCRIPT_T0 + 100, sides);
    Drain(s, SCRIPT_T0 + 100, sides);
    EXPECT(sides[1].left == 1 && sides[1].leftAway == 1, name, "a lost connection was not reported as away");
    EXPECT(sides[0].recovers == 1 && sides[0].recoverReason == COOP_RECOVER_LOST && sides[0].recoverPlayer == 2, name,
           "no RECOVER for the lost player");
    EXPECT(strstr(sides[0].recoverText, "Player 3 lost the connection") != NULL &&
               strstr(sides[0].recoverText, "15 s") != NULL,
           name, "the text does not say who was lost and how long the wait is");
    Expect_Roster(name, CoopSession_Roster(s), FOX, FALCO, SLIPPY, NO_PLAYER);
    EXPECT(CoopSession_Recovering(s), name, "not recovering while a player is waited for");
    EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_RECOVER) == 1 && Sent_Since(&t, sent, COOP_MSG_SESSION_SAVE) == 0 &&
               Sent_Since(&t, sent, COOP_MSG_SESSION_LEVEL_START) == 0,
           name, "the level started again before the wait was over");
    Drain(s, SCRIPT_T0 + 100 + COOP_SESSION_REJOIN_MS - 1, sides);
    EXPECT(sides[1].left == 1 && Sent_Since(&t, sent, COOP_MSG_SESSION_LEVEL_START) == 0, name,
           "the wait ended a millisecond early");
    Drain(s, SCRIPT_T0 + 100 + COOP_SESSION_REJOIN_MS, sides);
    Drain(s, SCRIPT_T0 + 100 + COOP_SESSION_REJOIN_MS, sides);
    EXPECT(sides[1].left == 2 && sides[1].leftAway == 1 && sides[1].end == COOP_SESSION_END_TIMEOUT, name,
           "no second LEFT when the wait was over");
    Level_Bytes(bytes, TEST_LEVEL, TEST_PHASE, FOX, FALCO, NO_PLAYER, NO_PLAYER);
    Level_Run(bytes, 2);
    Expect_RestartTo(name, &t, sent, 0, true, COOP_RECOVER_LOST, 2, bytes);
    Expect_Roster(name, CoopSession_Roster(s), FOX, FALCO, NO_PLAYER, NO_PLAYER);
    EXPECT(sides[0].levelStarts == 2 && !CoopSession_Recovering(s), name,
           "the level did not start again after the wait");
    // Too late now: the player is refused as anyone is once a level has started.
    Script_Connected(&t, 1);
    Script_RejoinMsg(&t, 1, TEST_ID, SLIPPY, &a);
    Drain(s, SCRIPT_T0 + 100 + COOP_SESSION_REJOIN_MS, sides);
    EXPECT(sides[1].refused == 1 && sides[1].diff == COOP_SESSION_REFUSE_STARTED, name,
           "a player who came back after the wait was not refused as started");
    CoopSession_Close(s);

    // The only client is lost and does not come back: the wait, then the LEFT that leaves the host alone.
    s = Script_HostInLevel(&t, sides, &a, 1, TEST_ID);
    sent = t.sentCount;
    Script_Gone(&t, 0, COOP_NET_END_TIMEOUT);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[0].left == 1 && sides[0].leftAway == 1 && sides[0].recovers == 1 && CoopSession_Recovering(s), name,
           "the only client's slot was not kept");
    Drain(s, SCRIPT_T0 + COOP_SESSION_REJOIN_MS - 1, sides);
    EXPECT(sides[0].left == 1 && CoopSession_Recovering(s), name, "the wait for the only client ended early");
    {
        CoopSessionEvent ev;

        EXPECT(CoopSession_Poll(s, SCRIPT_T0 + COOP_SESSION_REJOIN_MS, &ev) && ev.type == COOP_SESSION_EV_LEFT &&
                   ev.peer == 0 && !ev.away,
               name, "no LEFT when the only client did not come back");
        EXPECT(!CoopSession_Recovering(s), name, "recovering with nobody left: the owner could not end the session");
    }
    Drain(s, SCRIPT_T0 + COOP_SESSION_REJOIN_MS, sides);
    EXPECT(sides[0].levelStarts == 1 && t.sentCount == sent, name, "a host left alone started the level again");
    Expect_Roster(name, CoopSession_Roster(s), FOX, NO_PLAYER, NO_PLAYER, NO_PLAYER);
    CoopSession_Close(s);

    // A connection in its handshake holds the end of the wait up: it may be the player.
    s = Script_HostInLevel(&t, sides, &a, 2, TEST_ID);
    sent = t.sentCount;
    Script_Gone(&t, 1, COOP_NET_END_TIMEOUT);
    Drain(s, SCRIPT_T0, sides);
    Script_Connected(&t, 1);
    Drain(s, SCRIPT_T0 + COOP_SESSION_REJOIN_MS - 1, sides);
    Drain(s, SCRIPT_T0 + COOP_SESSION_REJOIN_MS, sides);
    EXPECT(sides[1].left == 1 && Sent_Since(&t, sent, COOP_MSG_SESSION_LEVEL_START) == 0, name,
           "the wait ended under a connection in its handshake");
    Script_RejoinMsg(&t, 1, TEST_ID, SLIPPY, &a);
    Drain(s, SCRIPT_T0 + COOP_SESSION_REJOIN_MS, sides);
    Drain(s, SCRIPT_T0 + COOP_SESSION_REJOIN_MS, sides);
    EXPECT(sides[1].rejoined == 1 && sides[0].levelStarts == 2, name,
           "the player in the handshake did not get back in");
    CoopSession_Close(s);
}

// A player comes back: its character, in the slot of the connection it comes on.
// Decision 0016 part A: in a session that resumes a lost connection starts nothing again. The slot is kept for
// COOP_SESSION_RESUME_MS to the millisecond; a player who comes back in its own slot is told to go on (JOINED with
// `resume`), one who comes back while a recovery is under way, or after the wait, starts the level again as before.
static void Script_HostResume(void) {
    const char* name = "host_resume";
    uint8_t bytes[LEVEL_BYTES];
    CoopIdentity a;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    CoopSession* s;
    uint32_t sent;

    Id_Default(&a);

    // Back in its own slot: no RECOVER, no new save or level start, and the event says the games can go on.
    s = Script_HostInLevel(&t, sides, &a, 2, TEST_ID);
    CoopSession_SetResume(s, true);
    sent = t.sentCount;
    Script_Gone(&t, 1, COOP_NET_END_TIMEOUT);
    Drain(s, SCRIPT_T0 + 100, sides);
    Drain(s, SCRIPT_T0 + 100, sides);
    EXPECT(sides[1].left == 1 && sides[1].leftAway == 1, name, "a lost connection was not reported as away");
    EXPECT(sides[0].recovers == 0 && !CoopSession_Recovering(s) && Sent_Since(&t, sent, COOP_MSG_SESSION_RECOVER) == 0,
           name, "something started again while the player is waited for");
    EXPECT(CoopSession_IsAway(s, 2) && !CoopSession_IsAway(s, 1) && !CoopSession_IsAway(s, 0), name,
           "the lost player is not away, or another one is");
    Expect_Roster(name, CoopSession_Roster(s), FOX, FALCO, SLIPPY, NO_PLAYER);
    Script_Connected(&t, 1);
    Script_RejoinMsg(&t, 1, TEST_ID, SLIPPY, &a);
    Drain(s, SCRIPT_T0 + 20000, sides);
    Drain(s, SCRIPT_T0 + 20000, sides);
    EXPECT(sides[1].joined == 2 && sides[1].rejoined == 1 && sides[1].resumed == 1 && sides[1].playerIndex == 2, name,
           "the player who came back in its slot was not told to go on");

    EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_RECOVER) == 0 && Sent_Since(&t, sent, COOP_MSG_SESSION_SAVE) == 0 &&
               Sent_Since(&t, sent, COOP_MSG_SESSION_LEVEL_START) == 0 && sides[0].levelStarts == 1 &&
               !CoopSession_Recovering(s),
           name, "the level started again though the player came back");
    EXPECT(!CoopSession_IsAway(s, 2), name, "the player is still away after it came back");
    Script_Gone(&t, 1, COOP_NET_END_TIMEOUT); // and a second loss in the same level is a loss like the first
    Drain(s, SCRIPT_T0 + 21000, sides);
    EXPECT(sides[1].left == 2 && sides[1].leftAway == 2 && CoopSession_IsAway(s, 2) && sides[0].recovers == 0, name,
           "a second loss was not waited for");
    CoopSession_Close(s);

    // A player who comes back while a recovery is already under way does not resume; the level starts again.
    s = Script_HostInLevel(&t, sides, &a, 2, TEST_ID);
    CoopSession_SetResume(s, true);
    Script_Gone(&t, 0, COOP_NET_END_TIMEOUT);
    Drain(s, SCRIPT_T0 + 100, sides);
    Drain(s, SCRIPT_T0 + 100, sides);
    EXPECT(sides[0].leftAway == 1 && !CoopSession_Recovering(s), name,
           "the lost player was not just waited for");
    Script_Gone(&t, 1, COOP_NET_END_CLOSED);
    Drain(s, SCRIPT_T0 + 200, sides);
    Drain(s, SCRIPT_T0 + 200, sides);
    EXPECT(sides[1].left == 1 && CoopSession_Recovering(s), name,
           "the second player leaving did not start a recovery");
    Script_Connected(&t, 0);
    Script_RejoinMsg(&t, 0, TEST_ID, FALCO, &a);
    Drain(s, SCRIPT_T0 + 300, sides);
    Drain(s, SCRIPT_T0 + 300, sides);
    Drain(s, SCRIPT_T0 + 400, sides);
    Drain(s, SCRIPT_T0 + 400, sides);
    EXPECT(sides[0].rejoined == 1 && sides[0].resumed == 0 && sides[0].playerIndex == 1, name,
           "a rejoin during a recovery said it could go on");
    EXPECT(!CoopSession_Recovering(s) && sides[0].levelStarts == 2, name,
           "the level did not start again after a rejoin during a recovery");
    CoopSession_Close(s);

    // The wait is over: to the millisecond, and then the others start the level again, saying the player is gone.
    s = Script_HostInLevel(&t, sides, &a, 2, TEST_ID);
    CoopSession_SetResume(s, true);
    sent = t.sentCount;
    Script_Gone(&t, 1, COOP_NET_END_TIMEOUT);
    Drain(s, SCRIPT_T0 + 100, sides);
    Drain(s, SCRIPT_T0 + 100 + COOP_SESSION_RESUME_MS - 1, sides);
    EXPECT(sides[1].left == 1 && sides[0].recovers == 0 && Sent_Since(&t, sent, COOP_MSG_SESSION_RECOVER) == 0, name,
           "the wait ended a millisecond early");
    Drain(s, SCRIPT_T0 + 100 + COOP_SESSION_RESUME_MS, sides);
    Drain(s, SCRIPT_T0 + 100 + COOP_SESSION_RESUME_MS, sides);
    Drain(s, SCRIPT_T0 + 100 + COOP_SESSION_RESUME_MS, sides);
    EXPECT(sides[1].left == 2 && sides[1].leftAway == 1 && sides[1].end == COOP_SESSION_END_TIMEOUT, name,
           "no LEFT when the wait was over, or it said away");
    EXPECT(sides[0].recovers == 1 && sides[0].recoverReason == COOP_RECOVER_GONE && sides[0].recoverPlayer == 2, name,
           "no RECOVER for the player who did not come back");
    EXPECT(strstr(sides[0].recoverText, "Player 3 did not come back") != NULL, name, "the text does not say who");
    Level_Bytes(bytes, TEST_LEVEL, TEST_PHASE, FOX, FALCO, NO_PLAYER, NO_PLAYER);
    Level_Run(bytes, 2);
    Expect_RestartTo(name, &t, sent, 0, true, COOP_RECOVER_GONE, 2, bytes);
    Expect_Roster(name, CoopSession_Roster(s), FOX, FALCO, NO_PLAYER, NO_PLAYER);
    EXPECT(sides[0].levelStarts == 2 && !CoopSession_Recovering(s) && !CoopSession_IsAway(s, 2), name,
           "the level did not start again after the wait");
    CoopSession_Close(s);

    // Seats are explicit: the player whose character is SLIPPY comes back to seat 2 on the first connection, not to the
    // seat of the connection it comes on, so the games go on.
    s = Script_HostInLevel(&t, sides, &a, 2, TEST_ID);
    CoopSession_SetResume(s, true);
    Script_Gone(&t, 0, COOP_NET_END_TIMEOUT);
    Script_Gone(&t, 1, COOP_NET_END_TIMEOUT);
    Drain(s, SCRIPT_T0 + 100, sides);
    Drain(s, SCRIPT_T0 + 100, sides);
    EXPECT(sides[0].recovers == 0 && sides[1].leftAway == 1 && sides[0].leftAway == 1, name,
           "two lost players were not both waited for");
    sent = t.sentCount;
    Script_Connected(&t, 0);
    Script_RejoinMsg(&t, 0, TEST_ID, SLIPPY, &a); // the second player comes back first, on the first connection
    Drain(s, SCRIPT_T0 + 5000, sides);
    Drain(s, SCRIPT_T0 + 5000, sides);
    EXPECT(sides[0].rejoined == 1 && sides[0].resumed == 1, name, "a player in its own seat was not told to go on");
    EXPECT(sides[0].recovers == 0 && Sent_Since(&t, sent, COOP_MSG_SESSION_RECOVER) == 0 &&
               !CoopSession_Recovering(s),
           name, "a RECOVER for a player who came back in its own seat");
    CoopSession_Close(s);

    // A player who says its old connection is dead while the host still holds it: that one is dropped, the new one takes
    // the same seat, and the games go on.
    s = Script_HostInLevel(&t, sides, &a, 1, TEST_ID);
    CoopSession_SetResume(s, true);
    Script_Connected(&t, 1);
    Script_RejoinMsg(&t, 1, TEST_ID, FALCO, &a);
    Drain(s, SCRIPT_T0 + 100, sides);
    Drain(s, SCRIPT_T0 + 100, sides);
    Drain(s, SCRIPT_T0 + 100, sides);
    EXPECT(sides[1].rejoined == 1 && sides[1].resumed == 1, name, "a player on another peer was not told to go on");
    EXPECT(sides[0].recovers == 0 && CoopSession_PeerPlayer(s, 1) == 1, name,
           "the level did not stay as it was for a player whose old connection was still held");
    CoopSession_Close(s);

    // Nobody is left to start the level again for: when the wait is over the owner hears it on LEFT, and nothing else.
    s = Script_HostInLevel(&t, sides, &a, 1, TEST_ID);
    CoopSession_SetResume(s, true);
    Script_Gone(&t, 0, COOP_NET_END_TIMEOUT);
    Drain(s, SCRIPT_T0 + 100, sides);
    Drain(s, SCRIPT_T0 + 100 + COOP_SESSION_RESUME_MS, sides);
    Drain(s, SCRIPT_T0 + 100 + COOP_SESSION_RESUME_MS, sides);
    EXPECT(sides[0].left == 2 && sides[0].leftAway == 1 && sides[0].recovers == 0 && !CoopSession_Recovering(s), name,
           "a lone host started a recovery for nobody");
    CoopSession_Close(s);

    // A player who sends no input is dropped as lost (CoopSession_Kick): in a session that resumes it is waited for too.
    s = Script_HostInLevel(&t, sides, &a, 2, TEST_ID);
    CoopSession_SetResume(s, true);
    sent = t.sentCount;
    EXPECT(CoopSession_Kick(s, 1, SCRIPT_T0 + 100), name, "a player that sends no input was not dropped");
    Drain(s, SCRIPT_T0 + 100, sides);
    Drain(s, SCRIPT_T0 + 100, sides);
    EXPECT(sides[1].left == 1 && sides[1].leftAway == 1 && CoopSession_IsAway(s, 2) && sides[0].recovers == 0 &&
               Sent_Since(&t, sent, COOP_MSG_SESSION_RECOVER) == 0,
           name, "a dropped player was not waited for in a session that resumes");
    CoopSession_Close(s);

    // Off, as it is by default: the first loss starts the recovery at once, as before.
    s = Script_HostInLevel(&t, sides, &a, 2, TEST_ID);
    Script_Gone(&t, 1, COOP_NET_END_TIMEOUT);
    Drain(s, SCRIPT_T0 + 100, sides);
    Drain(s, SCRIPT_T0 + 100, sides);
    EXPECT(sides[0].recovers == 1 && sides[0].recoverReason == COOP_RECOVER_LOST, name,
           "a session that does not resume did not start the recovery at once");
    CoopSession_Close(s);
}

static void Script_HostRejoin(void) {
    const char* name = "host_rejoin";
    uint8_t bytes[LEVEL_BYTES];
    CoopIdentity a;
    CoopIdentity other;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    CoopSession* s;
    const ScriptSent* m;
    uint32_t sent;
    int i;

    Id_Default(&a);
    Id_Other(&other);
    Level_Bytes(bytes, TEST_LEVEL, TEST_PHASE, FOX, FALCO, SLIPPY, NO_PLAYER);
    Level_Run(bytes, 2);

    // The same slot: the welcome carries the player index and the session id, and the level starts again at once.
    s = Script_HostInLevel(&t, sides, &a, 2, TEST_ID);
    m = Last_Sent(&t, COOP_MSG_SESSION_WELCOME);
    EXPECT(m != NULL && m->size > WELCOME_HEAD, name, "no welcome");
    for (i = 0; i < 8; i++) {
        EXPECT(m->data[1 + i] == (uint8_t) (TEST_ID >> (8 * i)), name, "the welcome does not carry the session id");
    }
    EXPECT(CoopSession_Id(s) == TEST_ID, name, "the host does not hold its id");
    Script_Gone(&t, 1, COOP_NET_END_TIMEOUT);
    Drain(s, SCRIPT_T0, sides);
    sent = t.sentCount;
    Script_Connected(&t, 1);
    Script_RejoinMsg(&t, 1, TEST_ID, SLIPPY, &a);
    Drain(s, SCRIPT_T0 + 5000, sides);
    Drain(s, SCRIPT_T0 + 5000, sides);
    EXPECT(sides[1].joined == 2 && sides[1].rejoined == 1 && sides[1].resumed == 0 && sides[1].playerIndex == 2 &&
               sides[1].refused == 0,
           name, "the player who came back was not let in as player 3");
    m = Last_Sent(&t, COOP_MSG_SESSION_WELCOME);
    EXPECT(m->peer == 1 && m->data[0] == 2 && m->data[1] == (uint8_t) TEST_ID, name, "the wrong welcome for a rejoin");
    Expect_Sent(name, &t, 1, COOP_MSG_SESSION_WELCOME, WELCOME_HEAD, &a);
    Expect_Roster(name, CoopSession_Roster(s), FOX, FALCO, SLIPPY, NO_PLAYER);
    Expect_RestartTo(name, &t, sent, 1, false, 0, 0, bytes);
    Expect_RestartTo(name, &t, sent, 0, false, 0, 0, bytes); // its SESSION_RECOVER went before `sent`
    EXPECT(sides[0].levelStarts == 2 && !CoopSession_Recovering(s), name,
           "no new level start once the player was back");
    EXPECT(CoopSession_PeerPlayer(s, 1) == 2 && Session_CanSend(s, 1), name, "the player who came back is no peer");
    CoopSession_Close(s);

    // Two are lost and come back in reverse order: each gets the seat of the character it names, not its peer index.
    s = Script_HostInLevel(&t, sides, &a, 3, TEST_ID);
    Script_Gone(&t, 0, COOP_NET_END_TIMEOUT);
    Script_Gone(&t, 1, COOP_NET_END_TIMEOUT);
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    Expect_Roster(name, CoopSession_Roster(s), FOX, FALCO, SLIPPY, PEPPY);
    sent = t.sentCount;
    Script_Connected(&t, 0);
    Script_RejoinMsg(&t, 0, TEST_ID, SLIPPY, &a);
    Drain(s, SCRIPT_T0 + 1000, sides);
    Expect_Roster(name, CoopSession_Roster(s), FOX, FALCO, SLIPPY, PEPPY);
    EXPECT(sides[0].rejoined == 1 && sides[0].playerIndex == 2, name, "Slippy did not come back as player 2");
    EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_LEVEL_START) == 0 && CoopSession_Recovering(s), name,
           "the level started again while Falco was still waited for");
    Script_Connected(&t, 1);
    Script_RejoinMsg(&t, 1, TEST_ID, FALCO, &a);
    Drain(s, SCRIPT_T0 + 2000, sides);
    Drain(s, SCRIPT_T0 + 2000, sides);
    Expect_Roster(name, CoopSession_Roster(s), FOX, FALCO, SLIPPY, PEPPY);
    EXPECT(sides[1].rejoined == 1 && sides[1].playerIndex == 1, name, "Falco did not come back as player 1");
    Level_Bytes(bytes, TEST_LEVEL, TEST_PHASE, FOX, FALCO, SLIPPY, PEPPY);
    Level_Run(bytes, 2);
    Expect_RestartTo(name, &t, sent, 0, false, 0, 0, bytes);
    Expect_RestartTo(name, &t, sent, 1, false, 0, 0, bytes);
    Expect_RestartTo(name, &t, sent, 2, false, 0, 0, bytes);
    CoopSession_Close(s);

    // The host has not noticed yet that the old connection is dead: the player's word counts, the old one is dropped.
    s = Script_HostInLevel(&t, sides, &a, 1, TEST_ID);
    sent = t.sentCount;
    Script_Connected(&t, 1);
    Script_RejoinMsg(&t, 1, TEST_ID, FALCO, &a);
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(t.disconnects[0] == 1 && sides[0].left == 1 && sides[0].leftAway == 1, name,
           "the old connection of a player who came back was not dropped");
    EXPECT(sides[1].rejoined == 1 && sides[1].playerIndex == 1 && sides[0].recovers == 1, name,
           "the player was not let in on its new connection");
    Expect_Roster(name, CoopSession_Roster(s), FOX, FALCO, NO_PLAYER, NO_PLAYER);
    EXPECT(CoopSession_PeerPlayer(s, 0) < 0 && CoopSession_PeerPlayer(s, 1) == 1, name, "the old peer still counts");
    Level_Bytes(bytes, TEST_LEVEL, TEST_PHASE, FOX, FALCO, NO_PLAYER, NO_PLAYER);
    Level_Run(bytes, 2);
    Expect_RestartTo(name, &t, sent, 1, false, 0, 0, bytes);
    CoopSession_Close(s);

    // Who does not get back in, and why.
    {
        static const struct {
            uint64_t id;
            uint8_t character;
            bool otherBuild;
            uint32_t reasons;
            const char* needle;
        } cases[] = {
            { TEST_ID + 1, SLIPPY, false, COOP_SESSION_REFUSE_UNKNOWN, "not running the session" },
            { 0, SLIPPY, false, COOP_SESSION_REFUSE_UNKNOWN, "not running the session" },
            { TEST_ID, PEPPY, false, COOP_SESSION_REFUSE_STARTED, "already started" }, // nobody flew Peppy
            { TEST_ID, FOX, false, COOP_SESSION_REFUSE_STARTED, "already started" },
            { TEST_ID, NO_PLAYER, false, COOP_SESSION_REFUSE_STARTED, "already started" },
            { TEST_ID, 200, false, COOP_SESSION_REFUSE_STARTED, "already started" },
            { TEST_ID, SLIPPY, true, COOP_ID_DIFF_BUILD, "Different game builds" },
        };
        size_t c;

        for (c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
            s = Script_HostInLevel(&t, sides, &a, 2, TEST_ID);
            Script_Gone(&t, 1, COOP_NET_END_TIMEOUT);
            Drain(s, SCRIPT_T0, sides);
            sent = t.sentCount;
            Script_Connected(&t, 1);
            Script_RejoinMsg(&t, 1, cases[c].id, cases[c].character, cases[c].otherBuild ? &other : &a);
            Drain(s, SCRIPT_T0, sides);
            EXPECT(sides[1].refused == 1 && sides[1].joined == 1 && sides[1].diff == cases[c].reasons, name,
                   "a rejoin that does not fit was not refused with its reason");
            EXPECT(strstr(sides[1].text, cases[c].needle) != NULL, name, "the refusal of a rejoin does not say why");
            EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_WELCOME) == 0, name, "a welcome for a refused rejoin");
            Expect_Roster(name, CoopSession_Roster(s), FOX, FALCO, SLIPPY, NO_PLAYER);
            EXPECT(CoopSession_Recovering(s), name, "a refused rejoin ended the wait");
            CoopSession_Close(s);
        }
    }

    // A session without an id has no id to come back with: 0 is no id, also when the client says 0.
    s = Script_HostInLevel(&t, sides, &a, 2, 0);
    Script_Gone(&t, 1, COOP_NET_END_TIMEOUT);
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    Script_Connected(&t, 1);
    Script_RejoinMsg(&t, 1, 0, FALCO, &a);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[1].refused == 1 && sides[1].diff == COOP_SESSION_REFUSE_UNKNOWN, name,
           "a rejoin with id 0 was taken by a session without an id");
    EXPECT(t.disconnects[0] == 0 && CoopSession_PeerPlayer(s, 0) == 1, name,
           "a rejoin with id 0 dropped the player whose character it named");
    CoopSession_Close(s);

    // A rejoin that cannot be read, one before any level, and one in a session without an id.
    s = Script_HostInLevel(&t, sides, &a, 2, TEST_ID);
    Script_Gone(&t, 1, COOP_NET_END_TIMEOUT);
    Drain(s, SCRIPT_T0, sides);
    Script_Connected(&t, 1);
    Script_Message(&t, 1, COOP_MSG_SESSION_REJOIN, "12345678", 8);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[1].refused == 1 && sides[1].diff == COOP_SESSION_REFUSE_MALFORMED, name,
           "a rejoin too short for its head was not refused as malformed");
    CoopSession_Close(s);
    s = Script_Host(&t, sides, &a);
    CoopSession_SetId(s, TEST_ID);
    Script_Connected(&t, 0);
    Script_RejoinMsg(&t, 0, TEST_ID, FALCO, &a);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[0].refused == 1 && sides[0].joined == 0 && sides[0].diff == COOP_SESSION_REFUSE_UNKNOWN, name,
           "a rejoin before any level was not refused");
    CoopSession_Close(s);
    // A second rejoin from a peer that is in is no handshake any more.
    s = Script_HostInLevel(&t, sides, &a, 1, TEST_ID);
    i = (int) CoopSession_Ignored(s);
    Script_RejoinMsg(&t, 0, TEST_ID, FALCO, &a);
    Drain(s, SCRIPT_T0, sides);
    EXPECT((int) CoopSession_Ignored(s) == i + 1 && sides[0].joined == 1, name,
           "a rejoin from a joined peer was taken");
    CoopSession_Close(s);
}

// The owner's own recovery (a desync), a client dropped for sending no input, and the restart point.
static void Script_HostRecoverCalls(void) {
    const char* name = "host_recover_calls";
    uint8_t bytes[LEVEL_BYTES];
    CoopIdentity a;
    CoopLevelStart other;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    CoopSession* s;
    uint32_t sent;
    int i;

    Id_Default(&a);

    // Not before a level, not with a reason there is none of, not alone.
    s = Script_HostWith(&t, sides, &a, 2);
    CoopSession_SetId(s, TEST_ID);
    EXPECT(!CoopSession_Recover(s, COOP_RECOVER_DESYNC, SCRIPT_T0), name, "a recovery before any level");
    EXPECT(!CoopSession_Kick(s, 0, SCRIPT_T0) && t.disconnects[0] == 0, name, "a client dropped before any level");
    CoopSession_Close(s);
    s = Script_HostInLevel(&t, sides, &a, 0, TEST_ID);
    EXPECT(!CoopSession_Recover(s, COOP_RECOVER_DESYNC, SCRIPT_T0), name, "a host alone recovered");
    CoopSession_Close(s);
    s = Script_HostInLevel(&t, sides, &a, 1, 0);
    EXPECT(!CoopSession_Kick(s, 0, SCRIPT_T0) && t.disconnects[0] == 0 && !CoopSession_Recovering(s), name,
           "the only client of a session without an id was dropped: that session ends, it does not recover");
    CoopSession_Close(s);
    s = Script_HostInLevel(&t, sides, &a, 1, TEST_ID);
    EXPECT(!CoopSession_Recover(s, 0, SCRIPT_T0) && !CoopSession_Recover(s, COOP_RECOVER_REASONS, SCRIPT_T0), name,
           "a recovery for no reason");
    EXPECT(!CoopSession_Kick(s, 1, SCRIPT_T0) && !CoopSession_Kick(s, -1, SCRIPT_T0) &&
               !CoopSession_Kick(s, COOP_NET_MAX_PEERS, SCRIPT_T0),
           name, "a peer that is not there was dropped");

    // A desync: everyone is told, with nobody named, and the level starts again from the restart point.
    Level_Fill(&other, 7, 0);
    for (i = 0; i < COOP_LEVEL_START_VALUES; i++) {
        other.values[i] = ~Level_Value(i);
    }
    CoopSession_SetRestart(s, &other);
    sent = t.sentCount;
    EXPECT(CoopSession_Recover(s, COOP_RECOVER_DESYNC, SCRIPT_T0) && CoopSession_Recovering(s), name,
           "no recovery for a desync");
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[0].recovers == 1 && sides[0].recoverReason == COOP_RECOVER_DESYNC && sides[0].recoverPlayer == 0xFF,
           name, "the owner did not hear of its own recovery");
    EXPECT(strstr(sides[0].recoverText, "The games parted") != NULL, name, "the text does not say the games parted");
    EXPECT(sides[0].levelStarts == 2 && sides[0].levelStart.level == 7 && sides[0].levelStart.run == 2 &&
               sides[0].levelStart.values[3] == ~Level_Value(3) && sides[0].levelStart.roster[1] == FALCO,
           name, "the level did not start again from the restart point, with the roster of now");
    {
        const ScriptSent* m = Last_Sent(&t, COOP_MSG_SESSION_LEVEL_START);
        const ScriptSent* r = Last_Sent(&t, COOP_MSG_SESSION_RECOVER);
        uint32_t v = (uint32_t) ~Level_Value(0);

        EXPECT(r != NULL && r->size == 2 && r->data[0] == COOP_RECOVER_DESYNC && r->data[1] == 0xFF, name,
               "SESSION_RECOVER for a desync is not what PROTOCOL.md says");
        EXPECT(m != NULL && m->data[0] == 7 && m->data[1] == 0 && m->data[2] == 2 && m->data[3] == FOX &&
                   m->data[4] == FALCO && m->data[7] == (uint8_t) v && m->data[10] == (uint8_t) (v >> 24),
               name, "the level start sent is not the restart point");
        EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_SAVE) == 1 &&
                   Sent_Since(&t, sent, COOP_MSG_SESSION_LEVEL_START) == 1,
               name, "the recovery did not send one save and one level start");
    }
    // And again: the third level start of the session.
    EXPECT(CoopSession_Recover(s, COOP_RECOVER_DESYNC, SCRIPT_T0), name, "no second recovery");
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[0].levelStarts == 3 && sides[0].levelStart.run == 3, name, "the third level start is not run 3");
    CoopSession_Close(s);

    // The run number is one byte: after 255 comes 1, never 0, which is no level start.
    s = Script_HostInLevel(&t, sides, &a, 1, TEST_ID);
    for (i = 2; i <= 257; i++) {
        t.sentCount = 0;
        EXPECT(CoopSession_Recover(s, COOP_RECOVER_DESYNC, SCRIPT_T0), name, "no recovery");
        Drain(s, SCRIPT_T0, sides);
        Drain(s, SCRIPT_T0, sides);
        EXPECT(sides[0].levelStart.run == ((i <= 255) ? i : i - 255), name, "the run did not count on, or went to 0");
        EXPECT(Last_Sent(&t, COOP_MSG_SESSION_LEVEL_START)->data[2] == sides[0].levelStart.run, name,
               "the run sent is not the run started");
    }
    CoopSession_Close(s);

    // A client is not the one to set the restart point, and a host only in a level.
    s = Script_HostWith(&t, sides, &a, 1);
    Script_Pick(&t, 0, FALCO);
    Drain(s, SCRIPT_T0, sides);
    CoopSession_SetRestart(s, &other); // before the level: dropped, the level start sets it
    Level_Fill(&other, TEST_LEVEL, TEST_PHASE);
    EXPECT(CoopSession_StartLevel(s, &other), name, "no start");
    Drain(s, SCRIPT_T0, sides);
    EXPECT(CoopSession_Recover(s, COOP_RECOVER_DESYNC, SCRIPT_T0), name, "no recovery");
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    Level_Bytes(bytes, TEST_LEVEL, TEST_PHASE, FOX, FALCO, NO_PLAYER, NO_PLAYER);
    Level_Run(bytes, 2);
    EXPECT(memcmp(Last_Sent(&t, COOP_MSG_SESSION_LEVEL_START)->data, bytes, LEVEL_BYTES) == 0, name,
           "without a restart point the level that was started does not start again");
    CoopSession_Close(s);

    // A client that sends no input is dropped, and without an id the others start again at once; a full window keeps
    // the order.
    s = Script_HostInLevel(&t, sides, &a, 2, 0);
    sent = t.sentCount;
    t.failSends = 100;
    EXPECT(CoopSession_Kick(s, 1, SCRIPT_T0), name, "a client could not be dropped with another one there");
    EXPECT(t.disconnects[1] == 1 && CoopSession_PeerPlayer(s, 1) < 0, name, "the dropped client is still connected");
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_LEVEL_START) == 0, name, "a send that failed went out");
    {
        CoopSessionEvent ev;

        t.skipSends = 1; // the roster
        t.failSends = 1; // SESSION_RECOVER fails once more: the save must wait for it
        if (CoopSession_Poll(s, SCRIPT_T0, &ev)) {
            Side_Record(&sides[ev.peer], &ev);
        }
        EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_RECOVER) == 0 && Sent_Since(&t, sent, COOP_MSG_SESSION_SAVE) == 0,
               name, "the save went ahead of SESSION_RECOVER");
    }
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[1].left == 1 && sides[1].leftAway == 0 && sides[1].end == COOP_SESSION_END_TIMEOUT, name,
           "no LEFT for the client that was dropped");
    EXPECT(sides[0].recovers == 1 && sides[0].recoverReason == COOP_RECOVER_LEFT && sides[0].recoverPlayer == 2, name,
           "no RECOVER for the client that was dropped");
    Level_Bytes(bytes, TEST_LEVEL, TEST_PHASE, FOX, FALCO, NO_PLAYER, NO_PLAYER);
    Level_Run(bytes, 2);
    Expect_RestartTo(name, &t, sent, 0, true, COOP_RECOVER_LEFT, 2, bytes);
    CoopSession_Close(s);

    // With an id the dropped client's slot is kept, the only client's too: it comes back, and the level starts again.
    s = Script_HostInLevel(&t, sides, &a, 1, TEST_ID);
    sent = t.sentCount;
    EXPECT(CoopSession_Kick(s, 0, SCRIPT_T0 + 7) && t.disconnects[0] == 1, name, "the only client was not dropped");
    Drain(s, SCRIPT_T0 + 7, sides);
    EXPECT(sides[0].left == 1 && sides[0].leftAway == 1 && sides[0].recoverReason == COOP_RECOVER_LOST &&
               sides[0].recoverPlayer == 1 && CoopSession_Recovering(s),
           name, "the dropped client's slot was not kept");
    Expect_Roster(name, CoopSession_Roster(s), FOX, FALCO, NO_PLAYER, NO_PLAYER);
    Drain(s, SCRIPT_T0 + 7 + COOP_SESSION_REJOIN_MS - 1, sides);
    EXPECT(sides[0].left == 1, name, "the wait for a dropped client does not count from the drop");
    Script_Connected(&t, 0);
    Script_RejoinMsg(&t, 0, TEST_ID, FALCO, &a);
    Drain(s, SCRIPT_T0 + 7 + COOP_SESSION_REJOIN_MS - 1, sides);
    Drain(s, SCRIPT_T0 + 7 + COOP_SESSION_REJOIN_MS - 1, sides);
    EXPECT(sides[0].rejoined == 1 && sides[0].levelStarts == 2, name, "a dropped client did not get back in");
    CoopSession_Close(s);

    // The game drops a client from inside its session tick, with a clock read after the tick's own (#293). The tick
    // polls on with its older time: the slot is kept for COOP_SESSION_REJOIN_MS from the drop all the same.
    s = Script_HostInLevel(&t, sides, &a, 1, TEST_ID);
    Drain(s, SCRIPT_T0 + 4, sides);
    EXPECT(CoopSession_Kick(s, 0, SCRIPT_T0 + 7), name, "the only client was not dropped");
    Drain(s, SCRIPT_T0 + 4, sides);
    EXPECT(sides[0].left == 1 && sides[0].leftAway == 1 && CoopSession_Recovering(s), name,
           "a slot kept after the tick's own time was given up at once");
    Drain(s, SCRIPT_T0 + 7 + COOP_SESSION_REJOIN_MS - 1, sides);
    EXPECT(sides[0].left == 1, name, "a slot kept after the tick's own time was given up early");
    Drain(s, SCRIPT_T0 + 7 + COOP_SESSION_REJOIN_MS, sides);
    EXPECT(sides[0].left == 2, name, "a slot kept after the tick's own time was never given up");
    CoopSession_Close(s);
}

// A client in a level that is told the level starts again, or sees so itself.
static void Script_ClientRecover(void) {
    const char* name = "client_recover";
    static const uint8_t parted[2] = { COOP_RECOVER_DESYNC, 0xFF };
    static const uint8_t lost[2] = { COOP_RECOVER_LOST, 2 };
    static const uint8_t bad[][3] = {
        { 2, 0, 0xFF },
        { 2, COOP_RECOVER_REASONS, 0xFF },
        { 2, COOP_RECOVER_LOST, 4 },
        { 2, COOP_RECOVER_LOST, 0xFE },
        { 1, COOP_RECOVER_LOST, 0 },
        { 3, COOP_RECOVER_LOST, 1 },
        { 0, 0, 0 },
    };
    uint8_t bytes[LEVEL_BYTES];
    CoopIdentity a;
    Script t;
    Side side;
    CoopSession* s;
    uint32_t ignored;
    size_t i;
    int run;

    Id_Default(&a);
    Level_Bytes(bytes, TEST_LEVEL, TEST_PHASE, FOX, FALCO, SLIPPY, NO_PLAYER);

    // Before any level SESSION_RECOVER is out of place, and CoopSession_Recover does nothing.
    s = Script_Joined(&t, &side, &a, 1);
    Script_Message(&t, 0, COOP_MSG_SESSION_RECOVER, parted, sizeof(parted));
    Drain(s, SCRIPT_T0 + 2, &side);
    EXPECT(side.recovers == 0 && CoopSession_Ignored(s) == 1 && side.ended == 0, name,
           "SESSION_RECOVER before any level was not dropped and counted");
    EXPECT(!CoopSession_Recover(s, COOP_RECOVER_DESYNC, SCRIPT_T0 + 2) && !CoopSession_Recovering(s), name,
           "a client recovered before any level");
    Script_SaveMsg(&t);
    Script_Message(&t, 0, COOP_MSG_SESSION_LEVEL_START, bytes, sizeof(bytes));
    Drain(s, SCRIPT_T0 + 2, &side);
    EXPECT(side.levelStarts == 1, name, "no level");

    // Told: the event with reason, player and the line; then the save and the next level start are taken, once.
    Script_Message(&t, 0, COOP_MSG_SESSION_RECOVER, lost, sizeof(lost));
    Drain(s, SCRIPT_T0 + 10, &side);
    EXPECT(side.recovers == 1 && side.recoverReason == COOP_RECOVER_LOST && side.recoverPlayer == 2 &&
               strstr(side.recoverText, "Player 3 lost the connection") != NULL,
           name, "SESSION_RECOVER did not reach the owner as it was sent");
    EXPECT(CoopSession_Recovering(s) && side.ended == 0, name, "not recovering after SESSION_RECOVER");
    Level_Run(bytes, 2);
    ignored = CoopSession_Ignored(s);
    Script_Message(&t, 0, COOP_MSG_SESSION_LEVEL_START, bytes, sizeof(bytes));
    Drain(s, SCRIPT_T0 + 10, &side);
    EXPECT(side.ended == 1 && side.end == COOP_SESSION_END_BAD_MESSAGE && side.levelStarts == 1, name,
           "a second level start without its save did not end the client");
    CoopSession_Close(s);

    for (run = 0; run < 4; run++) {
        // 2 is the next run and the only one that fits; 0 is none, 1 is the one that ran, 3 skips one.
        s = Script_Joined(&t, &side, &a, 1);
        Level_Run(bytes, 1);
        Script_SaveMsg(&t);
        Script_Message(&t, 0, COOP_MSG_SESSION_LEVEL_START, bytes, sizeof(bytes));
        Drain(s, SCRIPT_T0 + 2, &side);
        Script_Message(&t, 0, COOP_MSG_SESSION_RECOVER, parted, sizeof(parted));
        Script_SaveMsg(&t);
        Level_Run(bytes, (uint8_t) run);
        Script_Message(&t, 0, COOP_MSG_SESSION_LEVEL_START, bytes, sizeof(bytes));
        Drain(s, SCRIPT_T0 + 10, &side);
        if (run == 2) {
            EXPECT(side.levelStarts == 2 && side.levelStart.run == 2 && side.ended == 0, name,
                   "the next level start after SESSION_RECOVER was not taken");
            EXPECT(!CoopSession_Recovering(s), name, "still recovering after the new level start");
            // The door is shut again: one more of each is dropped and counted, as before any recovery.
            ignored = CoopSession_Ignored(s);
            Script_SaveMsg(&t);
            Level_Run(bytes, 3);
            Script_Message(&t, 0, COOP_MSG_SESSION_LEVEL_START, bytes, sizeof(bytes));
            Drain(s, SCRIPT_T0 + 10, &side);
            EXPECT(side.levelStarts == 2 && CoopSession_Ignored(s) == ignored + 2 && side.ended == 0, name,
                   "a level start nobody announced was not dropped and counted");
            // No time-out is left over from the recovery.
            Drain(s, SCRIPT_T0 + 10 + COOP_SESSION_RECOVER_MS, &side);
            EXPECT(side.ended == 0, name, "the wait for the host ran on after the level start");
        } else {
            EXPECT(side.levelStarts == 1 && side.ended == 1 && side.end == COOP_SESSION_END_BAD_MESSAGE, name,
                   "a level start with a run that is not the next one did not end the client");
        }
        CoopSession_Close(s);
    }

    // After run 255 comes run 1.
    s = Script_Joined(&t, &side, &a, 1);
    for (run = 1; run <= 257; run++) {
        if (run > 1) {
            Script_Message(&t, 0, COOP_MSG_SESSION_RECOVER, parted, sizeof(parted));
        }
        Script_SaveMsg(&t);
        Level_Run(bytes, (uint8_t) ((run <= 255) ? run : run - 255));
        Script_Message(&t, 0, COOP_MSG_SESSION_LEVEL_START, bytes, sizeof(bytes));
        Drain(s, SCRIPT_T0 + 2, &side);
        EXPECT(side.levelStarts == (uint32_t) run && side.ended == 0, name,
               "the runs do not count on through 255 to 1");
    }
    CoopSession_Close(s);

    // Run 0 is no level start, as the first one either.
    Level_Run(bytes, 0);
    Expect_BadLevel("level_run_0", bytes, LEVEL_BYTES, 1);
    Level_Run(bytes, 1);

    // A second save after SESSION_RECOVER and before the level start is dropped, as before the first level.
    s = Script_Joined(&t, &side, &a, 1);
    Level_Run(bytes, 1);
    Script_SaveMsg(&t);
    Script_Message(&t, 0, COOP_MSG_SESSION_LEVEL_START, bytes, sizeof(bytes));
    Script_Message(&t, 0, COOP_MSG_SESSION_RECOVER, parted, sizeof(parted));
    Script_SaveMsg(&t);
    Script_SaveMsg(&t);
    Drain(s, SCRIPT_T0 + 2, &side);
    EXPECT(CoopSession_Ignored(s) == 1 && side.ended == 0, name, "a second save in a recovery was not dropped");
    CoopSession_Close(s);

    // SESSION_RECOVER that cannot be read ends the client, as any session message does.
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        s = Script_Joined(&t, &side, &a, 1);
        Script_SaveMsg(&t);
        Script_Message(&t, 0, COOP_MSG_SESSION_LEVEL_START, bytes, sizeof(bytes));
        Drain(s, SCRIPT_T0 + 2, &side);
        Script_Message(&t, 0, COOP_MSG_SESSION_RECOVER, &bad[i][1], bad[i][0]);
        Drain(s, SCRIPT_T0 + 2, &side);
        EXPECT(side.recovers == 0 && side.ended == 1 && side.end == COOP_SESSION_END_BAD_MESSAGE &&
                   t.disconnects[0] == 1,
               name, "a SESSION_RECOVER that cannot be read did not end the client");
        CoopSession_Close(s);
    }

    // The host says it and then nothing comes: COOP_SESSION_RECOVER_MS from the message, to the millisecond.
    s = Script_Joined(&t, &side, &a, 1);
    Script_SaveMsg(&t);
    Script_Message(&t, 0, COOP_MSG_SESSION_LEVEL_START, bytes, sizeof(bytes));
    Drain(s, SCRIPT_T0 + 2, &side);
    Script_Message(&t, 0, COOP_MSG_SESSION_RECOVER, parted, sizeof(parted));
    Drain(s, SCRIPT_T0 + 100, &side);
    Drain(s, SCRIPT_T0 + 100 + COOP_SESSION_RECOVER_MS - 1, &side);
    EXPECT(side.ended == 0 && t.disconnects[0] == 0, name, "the wait for the host ended a millisecond early");
    Drain(s, SCRIPT_T0 + 100 + COOP_SESSION_RECOVER_MS, &side);
    EXPECT(side.ended == 1 && side.end == COOP_SESSION_END_NO_RECOVERY && t.disconnects[0] == 1, name,
           "a host that never started the level again did not end the client");
    EXPECT(strstr(side.endText, "did not start the level again") != NULL, name, "the end does not say why");
    CoopSession_Close(s);

    // The client sees it itself (a desync): the event, with nobody named, and the wait from then; the host's
    // SESSION_RECOVER starts the wait again.
    s = Script_Joined(&t, &side, &a, 1);
    Script_SaveMsg(&t);
    Script_Message(&t, 0, COOP_MSG_SESSION_LEVEL_START, bytes, sizeof(bytes));
    Drain(s, SCRIPT_T0 + 2, &side);
    EXPECT(!CoopSession_Recover(s, 0, SCRIPT_T0 + 50), name, "a recovery for no reason");
    EXPECT(CoopSession_Recover(s, COOP_RECOVER_DESYNC, SCRIPT_T0 + 50) && CoopSession_Recovering(s), name,
           "a client in a level could not wait for the host");
    Drain(s, SCRIPT_T0 + 50, &side);
    EXPECT(side.recovers == 1 && side.recoverReason == COOP_RECOVER_DESYNC && side.recoverPlayer == 0xFF, name,
           "no RECOVER event for the client's own");
    {
        uint32_t sentBefore = t.sentCount;

        Drain(s, SCRIPT_T0 + 50 + COOP_SESSION_RECOVER_MS - 1, &side);
        EXPECT(side.ended == 0 && t.sentCount == sentBefore, name,
               "the client's own wait ended early, or sent something");
    }
    Script_Message(&t, 0, COOP_MSG_SESSION_RECOVER, lost, sizeof(lost));
    Drain(s, SCRIPT_T0 + 50 + COOP_SESSION_RECOVER_MS - 1, &side);
    Drain(s, SCRIPT_T0 + 50 + 2 * COOP_SESSION_RECOVER_MS - 2, &side);
    EXPECT(side.recovers == 2 && side.ended == 0, name, "the host's word did not start the wait again");
    Drain(s, SCRIPT_T0 + 50 + 2 * COOP_SESSION_RECOVER_MS - 1, &side);
    EXPECT(side.ended == 1 && side.end == COOP_SESSION_END_NO_RECOVERY, name, "the wait did not end");
    CoopSession_Close(s);

    // The game calls from inside its session tick, with a clock read after the tick's own (#293: a desync that is
    // complete on a message of this tick). The tick then polls on with its older time: the wait is not over, it has
    // just begun, and it still ends COOP_SESSION_RECOVER_MS after the call.
    s = Script_Joined(&t, &side, &a, 1);
    Script_SaveMsg(&t);
    Script_Message(&t, 0, COOP_MSG_SESSION_LEVEL_START, bytes, sizeof(bytes));
    Drain(s, SCRIPT_T0 + 50, &side);
    EXPECT(CoopSession_Recover(s, COOP_RECOVER_DESYNC, SCRIPT_T0 + 53), name, "a client in a level could not wait");
    Drain(s, SCRIPT_T0 + 50, &side);
    EXPECT(side.recovers == 1 && side.ended == 0 && t.disconnects[0] == 0, name,
           "a wait that began after the tick's own time ended at once");
    Drain(s, SCRIPT_T0 + 53 + COOP_SESSION_RECOVER_MS - 1, &side);
    EXPECT(side.ended == 0, name, "a wait that began after the tick's own time ended early");
    Drain(s, SCRIPT_T0 + 53 + COOP_SESSION_RECOVER_MS, &side);
    EXPECT(side.ended == 1 && side.end == COOP_SESSION_END_NO_RECOVERY, name,
           "a wait that began after the tick's own time did not end");
    CoopSession_Close(s);
}

// A client that comes back: SESSION_REJOIN in place of the hello, and only its own session will do.
static void Script_ClientRejoin(void) {
    const char* name = "client_rejoin";
    uint8_t bytes[LEVEL_BYTES];
    uint8_t buf[COOP_NET_MAX_MESSAGE];
    CoopIdentity a;
    CoopIdentity got;
    Script t;
    Side side;
    CoopSession* s;
    const ScriptSent* m;
    int i;

    Id_Default(&a);

    // A client that joins holds the id of its welcome.
    sWireId = TEST_ID;
    s = Script_Joined(&t, &side, &a, 2);
    EXPECT(CoopSession_Id(s) == TEST_ID && side.rejoined == 0, name, "the client does not hold the welcome's id");
    CoopSession_SetId(s, 5);
    EXPECT(CoopSession_Id(s) == TEST_ID, name, "a client set the session id");
    CoopSession_Close(s);

    // What goes out: the id low byte first, the character, the second character (0 for one player), the identity; no
    // hello.
    Script_Init(&t);
    memset(&side, 0, sizeof(side));
    s = CoopSession_Rejoin(&t.base, &a, SCRIPT_T0, TEST_ID, SLIPPY);
    EXPECT(s != NULL, name, "no session");
    Script_Connected(&t, 0);
    Drain(s, SCRIPT_T0, &side);
    m = Last_Sent(&t, COOP_MSG_SESSION_REJOIN);
    EXPECT(m != NULL && t.sentCount == 1 && m->peer == 0 && m->lane == COOP_NET_RELIABLE && m->size > 10, name,
           "a client that comes back did not send SESSION_REJOIN, or sent more");
    for (i = 0; i < 8; i++) {
        EXPECT(m->data[i] == (uint8_t) (TEST_ID >> (8 * i)), name, "the rejoin does not carry the session id");
    }
    EXPECT(m->data[8] == SLIPPY && m->data[9] == 0, name, "the rejoin does not carry the characters");
    EXPECT(CoopIdentity_Read(&got, m->data + 10, (uint16_t) (m->size - 10)) == m->size - 10 &&
               CoopIdentity_Compare(&got, &a) == 0,
           name, "the rejoin does not carry the identity");

    // Its own session, in another slot: in, as `rejoined`, and the first level start it sees may be any run.
    Script_Welcome(&t, &a, 3);
    Drain(s, SCRIPT_T0 + 1, &side);
    EXPECT(side.joined == 1 && side.rejoined == 1 && side.playerIndex == 3 && CoopSession_Self(s) == 3, name,
           "the client did not come back as the player the welcome names");
    Level_Bytes(bytes, TEST_LEVEL, TEST_PHASE, FOX, NO_PLAYER, FALCO, SLIPPY);
    Level_Run(bytes, 7);
    Script_SaveMsg(&t);
    Script_Message(&t, 0, COOP_MSG_SESSION_LEVEL_START, bytes, sizeof(bytes));
    Drain(s, SCRIPT_T0 + 1, &side);
    EXPECT(side.levelStarts == 1 && side.levelStart.run == 7 && side.ended == 0, name,
           "a client that came back did not take the level start of a later run");
    CoopSession_Close(s);

    // A client that came back and was not asked to go on takes the host's SESSION_RECOVER and can start a recovery itself:
    // it is in a level, though it saw no level start of its own yet (decision 0016 part A).
    Script_Init(&t);
    memset(&side, 0, sizeof(side));
    s = CoopSession_Rejoin(&t.base, &a, SCRIPT_T0, TEST_ID, SLIPPY);
    Script_Connected(&t, 0);
    Script_Welcome(&t, &a, 2);
    Drain(s, SCRIPT_T0 + 1, &side);
    EXPECT(CoopSession_Recover(s, COOP_RECOVER_DESYNC, SCRIPT_T0 + 2), name,
           "a client that came back could not wait for a recovery");
    buf[0] = COOP_RECOVER_LOST;
    buf[1] = 0xFF;
    Script_Message(&t, 0, COOP_MSG_SESSION_RECOVER, buf, 2);
    Drain(s, SCRIPT_T0 + 3, &side);
    EXPECT(side.recovers >= 1 && side.recoverReason == COOP_RECOVER_LOST && side.ended == 0 &&
               strstr(side.recoverText, "could not go on where it was") != NULL,
           name, "a client that came back did not take SESSION_RECOVER, or its text names a player nobody is");
    CoopSession_Close(s);

    // A client on its way back, before the host's answer (#262): its game stands in the level it lost the connection in
    // and can find that the level cannot go on (a repair that gave up meanwhile). That is a wait for the host's level
    // start, not the end of its session: the RECOVER event comes at once, before it is connected and while it waits for
    // the welcome alike, and the welcome and the level start are taken after it.
    Script_Init(&t);
    memset(&side, 0, sizeof(side));
    s = CoopSession_Rejoin(&t.base, &a, SCRIPT_T0, TEST_ID, SLIPPY);
    EXPECT(CoopSession_Recover(s, COOP_RECOVER_DESYNC, SCRIPT_T0) && CoopSession_Recovering(s), name,
           "a client on its way back could not wait for a recovery before it was connected");
    Drain(s, SCRIPT_T0, &side);
    EXPECT(side.recovers == 1 && side.recoverReason == COOP_RECOVER_DESYNC && side.ended == 0, name,
           "a client on its way back got no RECOVER event for its own recovery, or its session ended");
    CoopSession_Close(s);
    Script_Init(&t);
    memset(&side, 0, sizeof(side));
    s = CoopSession_Rejoin(&t.base, &a, SCRIPT_T0, TEST_ID, SLIPPY);
    Script_Connected(&t, 0);
    Drain(s, SCRIPT_T0, &side);
    EXPECT(CoopSession_Recover(s, COOP_RECOVER_DESYNC, SCRIPT_T0 + 1) && CoopSession_Recovering(s), name,
           "a client on its way back could not wait for a recovery while it waited for the host's answer");
    Script_Welcome(&t, &a, 2);
    Drain(s, SCRIPT_T0 + 1, &side);
    EXPECT(side.recovers == 1 && side.joined == 1 && side.rejoined == 1 && side.ended == 0 && CoopSession_Recovering(s),
           name, "a client that asked for a recovery on its way back did not come back, or forgot the recovery");
    Level_Bytes(bytes, TEST_LEVEL, TEST_PHASE, FOX, FALCO, SLIPPY, NO_PLAYER);
    Level_Run(bytes, 2);
    Script_SaveMsg(&t);
    Script_Message(&t, 0, COOP_MSG_SESSION_LEVEL_START, bytes, sizeof(bytes));
    Drain(s, SCRIPT_T0 + 2, &side);
    EXPECT(side.levelStarts == 1 && side.levelStart.run == 2 && side.ended == 0 && !CoopSession_Recovering(s), name,
           "a client that asked for a recovery on its way back did not take the host's level start");
    CoopSession_Close(s);

    // Another session on that host: the welcome is not taken.
    Script_Init(&t);
    memset(&side, 0, sizeof(side));
    s = CoopSession_Rejoin(&t.base, &a, SCRIPT_T0, TEST_ID + 1, SLIPPY);
    Script_Connected(&t, 0);
    Script_Welcome(&t, &a, 2);
    Drain(s, SCRIPT_T0 + 1, &side);
    EXPECT(side.joined == 0 && side.ended == 1 && side.end == COOP_SESSION_END_OTHER_SESSION && t.disconnects[0] == 1,
           name, "a client came back into another session");
    // Its session is over: nothing waits for a recovery there (the level would wait for a level start that cannot
    // come).
    EXPECT(!CoopSession_Recover(s, COOP_RECOVER_DESYNC, SCRIPT_T0 + 2) && !CoopSession_Recovering(s), name,
           "a client whose way back had ended could wait for a recovery");
    EXPECT(strstr(side.endText, "another session") != NULL, name, "the end does not say why");
    CoopSession_Close(s);

    // The host's refusal, read: the same words as the host has.
    {
        Side hostSides[COOP_NET_MAX_PEERS];
        Script ht;
        CoopSession* host = Script_HostInLevel(&ht, hostSides, &a, 1, TEST_ID);

        Script_Connected(&ht, 1);
        Script_RejoinMsg(&ht, 1, TEST_ID + 9, FALCO, &a);
        Drain(host, SCRIPT_T0, hostSides);
        m = Last_Sent(&ht, COOP_MSG_SESSION_REFUSE);
        EXPECT(m != NULL && m->data[0] == 0 && m->data[1] == 4 && m->data[2] == 0 && m->data[3] == 0, name,
               "the refusal does not carry bit 10");
        memcpy(buf, m->data, m->size);
        Script_Init(&t);
        memset(&side, 0, sizeof(side));
        s = CoopSession_Rejoin(&t.base, &a, SCRIPT_T0, TEST_ID + 9, FALCO);
        Script_Connected(&t, 0);
        Script_Message(&t, 0, COOP_MSG_SESSION_REFUSE, buf, m->size);
        Drain(s, SCRIPT_T0, &side);
        Drain(s, SCRIPT_T0, &side);
        EXPECT(side.refused == 1 && side.ended == 1 && side.diff == COOP_SESSION_REFUSE_UNKNOWN, name,
               "the client did not read the refusal of its rejoin");
        EXPECT(strcmp(side.text, hostSides[1].text) == 0 && strstr(side.text, "not running the session") != NULL, name,
               "host and client got different texts for a refused rejoin");
        CoopSession_Close(s);
        CoopSession_Close(host);
    }
    sWireId = 0;
}

// The wrong side, and the wrong moment.
static void Script_LevelOutOfPlace(void) {
    const char* name = "level_out_of_place";
    uint8_t bytes[LEVEL_BYTES];
    CoopIdentity a;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    Side side;
    CoopSession* s;
    uint32_t sent;

    Id_Default(&a);
    Level_Bytes(bytes, TEST_LEVEL, TEST_PHASE, FOX, FALCO, NO_PLAYER, NO_PLAYER);

    // Clients do not tell a host to start: the first one that tries is a joined client, the second one is not.
    s = Script_HostWith(&t, sides, &a, 1);
    Script_Pick(&t, 0, FALCO);
    Drain(s, SCRIPT_T0, sides);
    sent = t.sentCount;
    Script_Message(&t, 0, COOP_MSG_SESSION_LEVEL_START, bytes, sizeof(bytes));
    Script_Connected(&t, 1);
    Script_Message(&t, 1, COOP_MSG_SESSION_LEVEL_START, bytes, sizeof(bytes));
    Drain(s, SCRIPT_T0, sides);
    EXPECT(CoopSession_Ignored(s) == 2, name, "a level start from a client was not dropped and counted");
    EXPECT(sides[0].levelStarts == 0 && sides[1].levelStarts == 0 && t.sentCount == sent, name,
           "a client started a level");
    Script_SaveMsg(&t); // from player 2, which is no host
    Drain(s, SCRIPT_T0, sides);
    EXPECT(CoopSession_Ignored(s) == 3 && sides[0].left == 0 && t.sentCount == sent, name,
           "a save from a client was not dropped and counted");
    CoopSession_Close(s);

    // Before the welcome nothing is real.
    s = Script_Client(&t, &side, &a);
    Script_SaveMsg(&t);
    Script_Message(&t, 0, COOP_MSG_SESSION_LEVEL_START, bytes, sizeof(bytes));
    Drain(s, SCRIPT_T0, &side);
    EXPECT(CoopSession_Ignored(s) == 2 && side.levelStarts == 0 && side.ended == 0, name,
           "a save and a level start before the welcome were not dropped and counted");
    CoopSession_Close(s);
}

static void Expect_BadLevel(const char* name, const uint8_t* data, uint16_t size, uint8_t self) {
    CoopIdentity a;
    Script t;
    Side side;
    CoopSession* s;

    Id_Default(&a);
    s = Script_Joined(&t, &side, &a, self);
    Script_SaveMsg(&t); // so that it is the level start that is bad
    Script_Message(&t, 0, COOP_MSG_SESSION_LEVEL_START, data, size);
    Drain(s, SCRIPT_T0 + 2, &side);
    EXPECT(side.ended == 1 && side.end == COOP_SESSION_END_BAD_MESSAGE, name,
           "a bad level start did not end the client");
    EXPECT(side.levelStarts == 0, name, "a bad level start reached the game");
    EXPECT(t.disconnects[0] == 1, name, "a bad level start left the connection up");
    CoopSession_Close(s);
}

static void Expect_GoodLevel(const char* name, const uint8_t* data, uint8_t self) {
    CoopIdentity a;
    Script t;
    Side side;
    CoopSession* s;

    Id_Default(&a);
    s = Script_Joined(&t, &side, &a, self);
    Script_SaveMsg(&t);
    Script_Message(&t, 0, COOP_MSG_SESSION_LEVEL_START, data, LEVEL_BYTES);
    Drain(s, SCRIPT_T0 + 2, &side);
    EXPECT(side.levelStarts == 1 && side.ended == 0, name, "a good level start was not taken");
    CoopSession_Close(s);
}

// A save the client cannot take, or a level start without one ahead of it, ends the client as a bad level start does.
static void Expect_BadSave(const char* name, const uint8_t* save, uint16_t size, bool levelStart) {
    uint8_t bytes[LEVEL_BYTES];
    CoopIdentity a;
    Script t;
    Side side;
    CoopSession* s;

    Id_Default(&a);
    Level_Bytes(bytes, TEST_LEVEL, TEST_PHASE, FOX, FALCO, NO_PLAYER, NO_PLAYER);
    s = Script_Joined(&t, &side, &a, 1);
    if (save != NULL || size != 0) {
        Script_Message(&t, 0, COOP_MSG_SESSION_SAVE, save, size);
    }
    if (levelStart) {
        Script_Message(&t, 0, COOP_MSG_SESSION_LEVEL_START, bytes, sizeof(bytes));
    }
    Drain(s, SCRIPT_T0 + 2, &side);
    EXPECT(side.ended == 1 && side.end == COOP_SESSION_END_BAD_MESSAGE, name, "a bad save did not end the client");
    EXPECT(side.levelStarts == 0, name, "a level started without the host's save");
    EXPECT(t.disconnects[0] == 1, name, "a bad save left the connection up");
    CoopSession_Close(s);
}

static void Script_ClientStart(void) {
    const char* name = "client_start";
    uint8_t bytes[LEVEL_BYTES];
    uint8_t longer[LEVEL_BYTES + 1];
    CoopIdentity a;
    Script t;
    Side side;
    CoopSession* s;
    uint32_t sent;
    uint32_t events;

    Id_Default(&a);
    Level_Bytes(bytes, TEST_LEVEL, TEST_PHASE, FOX, FALCO, SLIPPY, NO_PLAYER);
    s = Script_Joined(&t, &side, &a, 2);
    Script_RosterMsg(&t, FOX, FALCO, SLIPPY, NO_PLAYER);
    Drain(s, SCRIPT_T0 + 2, &side);
    EXPECT(CoopSession_Pick(s, PEPPY), name, "a pick before the level start did not go out");
    sent = t.sentCount;

    // The save alone is no event: the game takes it with the level start.
    events = side.events;
    Script_SaveMsg(&t);
    Drain(s, SCRIPT_T0 + 2, &side);
    EXPECT(side.levelStarts == 0 && side.ended == 0 && side.events == events && CoopSession_Ignored(s) == 0, name,
           "the save alone did something");
    Script_Message(&t, 0, COOP_MSG_SESSION_LEVEL_START, bytes, sizeof(bytes));
    Drain(s, SCRIPT_T0 + 2, &side);
    Expect_Level(name, &side, TEST_LEVEL, TEST_PHASE, FOX, FALCO, SLIPPY, NO_PLAYER);
    EXPECT(side.ended == 0 && t.disconnects[0] == 0 && Session_CanSend(s, 0), name, "a level start ended the session");
    sent = t.sentCount;
    EXPECT(!CoopSession_Pick(s, PEPPY), name, "a pick went out after the level start");
    EXPECT(t.sentCount == sent, name, "a pick after the level start was sent");

    // One level start per session: another one is out of place, not a new level, and so is another save.
    Script_Message(&t, 0, COOP_MSG_SESSION_LEVEL_START, bytes, sizeof(bytes));
    Drain(s, SCRIPT_T0 + 2, &side);
    EXPECT(side.levelStarts == 1 && CoopSession_Ignored(s) == 1 && side.ended == 0, name,
           "a second level start was not dropped and counted");
    {
        uint8_t other[COOP_SAVE_SIZE];

        memset(other, 0x5A, sizeof(other));
        Script_Message(&t, 0, COOP_MSG_SESSION_SAVE, other, sizeof(other));
        Drain(s, SCRIPT_T0 + 2, &side);
        EXPECT(CoopSession_Ignored(s) == 2 && side.ended == 0, name, "a save after the level start was not dropped");
        Expect_Level(name, &side, TEST_LEVEL, TEST_PHASE, FOX, FALCO, SLIPPY, NO_PLAYER);
    }

    // The roster lives on; what the level started from does not change with it.
    Script_RosterMsg(&t, FOX, NO_PLAYER, SLIPPY, NO_PLAYER);
    Drain(s, SCRIPT_T0 + 2, &side);
    Expect_Roster(name, CoopSession_Roster(s), FOX, NO_PLAYER, SLIPPY, NO_PLAYER);
    Expect_Level(name, &side, TEST_LEVEL, TEST_PHASE, FOX, FALCO, SLIPPY, NO_PLAYER);
    CoopSession_Close(s);

    // The refusal for a client that came too late: the same words on both sides.
    {
        Side hostSides[COOP_NET_MAX_PEERS];
        CoopLevelStart want;
        const ScriptSent* m;
        Script ht;
        CoopSession* host = Script_Host(&ht, hostSides, &a);

        Level_Fill(&want, TEST_LEVEL, TEST_PHASE);
        EXPECT(CoopSession_StartLevel(host, &want), name, "no start");
        Drain(host, SCRIPT_T0, hostSides);
        Script_Connected(&ht, 0);
        Script_Hello(&ht, 0, &a);
        Drain(host, SCRIPT_T0, hostSides);
        m = Last_Sent(&ht, COOP_MSG_SESSION_REFUSE);
        EXPECT(m != NULL, name, "no refusal");
        s = Script_Client(&t, &side, &a);
        Script_Message(&t, 0, COOP_MSG_SESSION_REFUSE, m->data, m->size);
        Drain(s, SCRIPT_T0, &side);
        Drain(s, SCRIPT_T0, &side);
        EXPECT(side.refused == 1 && side.ended == 1 && side.diff == COOP_SESSION_REFUSE_STARTED, name,
               "the client did not read the refusal");
        EXPECT(strcmp(side.text, hostSides[0].text) == 0, name, "host and client got different texts");
        CoopSession_Close(s);
        CoopSession_Close(host);
    }

    // What can be read: the last level, a free slot next to ours, and every wingman.
    Level_Bytes(bytes, COOP_LEVEL_START_LEVELS - 1, 0, FOX, NO_PLAYER, PEPPY, NO_PLAYER);
    Expect_GoodLevel(name, bytes, 2);
    Level_Bytes(bytes, 0, 255, FOX, FALCO, SLIPPY, PEPPY);
    Expect_GoodLevel(name, bytes, 3);

    // What cannot.
    Level_Bytes(bytes, TEST_LEVEL, TEST_PHASE, FOX, FALCO, NO_PLAYER, NO_PLAYER);
    Expect_BadLevel("level_empty", NULL, 0, 1);
    Expect_BadLevel("level_short", bytes, LEVEL_BYTES - 1, 1);
    memcpy(longer, bytes, LEVEL_BYTES);
    longer[LEVEL_BYTES] = 0;
    Expect_BadLevel("level_trailing", longer, sizeof(longer), 1);
    Level_Bytes(bytes, COOP_LEVEL_START_LEVELS, 0, FOX, FALCO, NO_PLAYER, NO_PLAYER);
    Expect_BadLevel("level_too_high", bytes, LEVEL_BYTES, 1);
    Level_Bytes(bytes, TEST_LEVEL, TEST_PHASE, FALCO, FALCO, NO_PLAYER, NO_PLAYER);
    Expect_BadLevel("level_no_fox", bytes, LEVEL_BYTES, 1);
    Level_Bytes(bytes, TEST_LEVEL, TEST_PHASE, FOX, FALCO, FALCO, NO_PLAYER);
    Expect_BadLevel("level_wingman_twice", bytes, LEVEL_BYTES, 1);
    Level_Bytes(bytes, TEST_LEVEL, TEST_PHASE, FOX, NO_PLAYER, FALCO, NO_PLAYER);
    Expect_BadLevel("level_own_slot_free", bytes, LEVEL_BYTES, 1);
    Level_Bytes(bytes, TEST_LEVEL, TEST_PHASE, FOX, UNPICKED, FALCO, NO_PLAYER);
    Expect_BadLevel("level_we_hold_nothing", bytes, LEVEL_BYTES, 1);
    Level_Bytes(bytes, TEST_LEVEL, TEST_PHASE, FOX, FALCO, NO_PLAYER, UNPICKED);
    Expect_BadLevel("level_last_holds_nothing", bytes, LEVEL_BYTES, 1);
    Level_Bytes(bytes, TEST_LEVEL, TEST_PHASE, FOX, FALCO, UNPICKED, NO_PLAYER);
    Expect_BadLevel("level_other_holds_nothing", bytes, LEVEL_BYTES, 1);

    // The save: of another size, or none ahead of the level start.
    {
        uint8_t save[COOP_SAVE_SIZE + 1];

        Save_Bytes(save);
        save[COOP_SAVE_SIZE] = 0;
        Expect_BadSave("save_none", NULL, 0, true);
        Expect_BadSave("save_empty", save, 0, false);
        Expect_BadSave("save_short", save, COOP_SAVE_SIZE - 1, false);
        Expect_BadSave("save_trailing", save, COOP_SAVE_SIZE + 1, false);
    }

    // A second save before the level start is out of place: the level starts from the first.
    {
        uint8_t other[COOP_SAVE_SIZE];

        memset(other, 0x5A, sizeof(other));
        Level_Bytes(bytes, TEST_LEVEL, TEST_PHASE, FOX, FALCO, NO_PLAYER, NO_PLAYER);
        s = Script_Joined(&t, &side, &a, 1);
        Script_SaveMsg(&t);
        Script_Message(&t, 0, COOP_MSG_SESSION_SAVE, other, sizeof(other));
        Script_Message(&t, 0, COOP_MSG_SESSION_LEVEL_START, bytes, sizeof(bytes));
        Drain(s, SCRIPT_T0 + 2, &side);
        EXPECT(CoopSession_Ignored(s) == 1, "save_twice", "a second save was not dropped and counted");
        Expect_Level("save_twice", &side, TEST_LEVEL, TEST_PHASE, FOX, FALCO, NO_PLAYER, NO_PLAYER);
        CoopSession_Close(s);
    }
}

// ---- Characters over the real transport core: three clients, each going down its list on every refusal ----

#define PARTY_CLIENTS (MAX_CLIENTS + 1) // one more than fit at once, for a client that comes after another left

typedef struct {
    CoopSession* host;
    CoopSession* clients[PARTY_CLIENTS];
    const uint8_t* picks[PARTY_CLIENTS]; // the next one to ask for; NO_PLAYER ends the list
    Side hostSides[COOP_NET_MAX_PEERS];
    Side sides[PARTY_CLIENTS];
} Party;

static void Party_Start(Party* p, uint64_t seed, uint32_t lossPercent, uint32_t latencyMs, const CoopIdentity* id) {
    memset(p, 0, sizeof(*p));
    Sim_Reset(seed, lossPercent, latencyMs);
    p->host = CoopSession_Host(Sim_Transport(SIM_HOST), id);
}

static void Party_Join(Party* p, int i, const CoopIdentity* id, const uint8_t* picks) {
    p->picks[i] = picks;
    p->clients[i] = CoopSession_Join(Sim_Transport(2 + i), id, sNet.now);
}

static void Party_Step(Party* p, const char* name) {
    int i;

    Sim_Step();
    Drain(p->host, sNet.now, p->hostSides);
    for (i = 0; i < PARTY_CLIENTS; i++) {
        CoopSessionEvent ev;

        while (p->clients[i] != NULL && CoopSession_Poll(p->clients[i], sNet.now, &ev)) {
            Side_Record(&p->sides[i], &ev);
            if ((ev.type == COOP_SESSION_EV_JOINED || ev.type == COOP_SESSION_EV_PICK_REFUSED) &&
                *p->picks[i] != NO_PLAYER) {
                EXPECT(CoopSession_Pick(p->clients[i], (CoopCharacter) *p->picks[i]), name, "a pick could not be sent");
                p->picks[i]++;
            }
        }
    }
}

// True when every client there has the host's roster, and that one has `held` clients with a character.
static bool Party_Agrees(const Party* p, int held) {
    const CoopRoster* r = CoopSession_Roster(p->host);
    int n = 0;
    int i;

    for (i = 1; i < COOP_SESSION_PLAYERS; i++) {
        n += r->character[i] >= COOP_CHARACTER_FOX;
    }
    if (n != held) {
        return false;
    }
    for (i = 0; i < PARTY_CLIENTS; i++) {
        const CoopRoster* seen = p->clients[i] != NULL ? CoopSession_Roster(p->clients[i]) : NULL;

        if (p->clients[i] != NULL && (seen == NULL || memcmp(seen, r, sizeof(*r)) != 0)) {
            return false;
        }
    }
    return true;
}

// Runs until everyone agrees, then a while longer: agreeing for a moment is not enough.
static void Party_Settle(Party* p, const char* name, int held) {
    uint32_t start = sNet.now;

    while (!Party_Agrees(p, held)) {
        EXPECT(sNet.now - start < 30000, name, "the clients and the host did not come to agree");
        Party_Step(p, name);
    }
    start = sNet.now;
    while (sNet.now - start < 1000) {
        Party_Step(p, name);
    }
    EXPECT(Party_Agrees(p, held), name, "the clients and the host did not stay in agreement");
}

static uint32_t Party_Refused(const Party* p, const char* name) {
    uint32_t onHost = 0;
    uint32_t onClients = 0;
    int i;

    for (i = 0; i < COOP_NET_MAX_PEERS; i++) {
        onHost += p->hostSides[i].pickRefused;
    }
    for (i = 0; i < PARTY_CLIENTS; i++) {
        onClients += p->sides[i].pickRefused;
    }
    EXPECT(onHost == onClients, name, "the host refused other picks than the clients heard of");
    return onClients;
}

static void Party_Close(Party* p) {
    int i;

    for (i = 0; i < PARTY_CLIENTS; i++) {
        CoopSession_Close(p->clients[i]);
    }
    CoopSession_Close(p->host);
}

// Fox, then each wingman once.
static void Expect_Full(const char* name, const CoopRoster* r) {
    uint32_t seen = 0;
    int i;

    EXPECT(r->character[0] == FOX, name, "player 0 is not Fox");
    for (i = 1; i < COOP_SESSION_PLAYERS; i++) {
        EXPECT(r->character[i] > FOX && r->character[i] < COOP_CHARACTER_COUNT, name, "a client holds no wingman");
        seen |= 1u << r->character[i];
    }
    EXPECT(seen == ((1u << FALCO) | (1u << SLIPPY) | (1u << PEPPY)), name, "a wingman is held twice");
}

static const uint8_t sJustFalco[] = { FALCO, NO_PLAYER };
static const uint8_t sJustSlippy[] = { SLIPPY, NO_PLAYER };
static const uint8_t sJustPeppy[] = { PEPPY, NO_PLAYER };
static const uint8_t sAllWingmen[] = { FALCO, SLIPPY, PEPPY, NO_PLAYER };
static const uint8_t sNobody[] = { NO_PLAYER };

static void Sim_Characters(void) {
    const char* name = "characters";
    static const uint8_t lateComer[] = { SLIPPY, PEPPY, NO_PLAYER };
    const CoopRoster* r;
    CoopIdentity a;
    Party p;
    int i;

    Id_Default(&a);

    // Everyone gets their wish and everyone knows.
    Party_Start(&p, 21, 0, 5, &a);
    Party_Join(&p, 0, &a, sJustFalco);
    Party_Join(&p, 1, &a, sJustSlippy);
    Party_Join(&p, 2, &a, sJustPeppy);
    Party_Settle(&p, name, 3);
    r = CoopSession_Roster(p.host);
    Expect_Full(name, r);
    EXPECT(Party_Refused(&p, name) == 0, name, "a pick of a free character was refused");
    EXPECT(r->character[p.sides[0].playerIndex] == FALCO && r->character[p.sides[1].playerIndex] == SLIPPY &&
               r->character[p.sides[2].playerIndex] == PEPPY,
           name, "a client did not get what it picked");

    // The holder of Falco goes: free at once for those who stay, and the slot for whoever comes next.
    {
        int slot = p.sides[0].playerIndex;

        CoopSession_Close(p.clients[0]);
        p.clients[0] = NULL;
        Party_Settle(&p, name, 2);
        EXPECT(CoopSession_Roster(p.host)->character[slot] == NO_PLAYER, name,
               "the slot of a client that left is taken");
        EXPECT(CoopSession_Pick(p.clients[1], FALCO), name, "a pick could not be sent");
        while (CoopSession_Roster(p.host)->character[p.sides[1].playerIndex] != FALCO) {
            EXPECT(p.hostSides[p.sides[1].playerIndex - 1].pickRefused == 0, name, "the freed character was refused");
            Party_Step(&p, name);
        }
        Party_Settle(&p, name, 2);

        // Slippy is free again after that, Peppy is not: the new client's first wish goes through.
        Party_Join(&p, 3, &a, lateComer);
        Party_Settle(&p, name, 3);
        EXPECT(p.sides[3].playerIndex == slot, name, "the new client did not get the free slot");
        Expect_Full(name, CoopSession_Roster(p.host));
        EXPECT(CoopSession_Roster(p.host)->character[slot] == SLIPPY, name, "the new client did not get what was free");
    }
    Party_Close(&p);

    // All three want the same: one gets it, the others are told and go on, and the count of refusals is known.
    Party_Start(&p, 22, 0, 5, &a);
    for (i = 0; i < MAX_CLIENTS; i++) {
        Party_Join(&p, i, &a, sAllWingmen);
    }
    Party_Settle(&p, name, 3);
    Expect_Full(name, CoopSession_Roster(p.host));
    EXPECT(Party_Refused(&p, name) == 3, name, "not one refusal for each pick of a taken character");
    for (i = 0; i < MAX_CLIENTS; i++) {
        EXPECT(p.sides[i].left == 0 && p.sides[i].ended == 0, name, "a refused pick ended a client");
        EXPECT(strstr(p.sides[i].pickText, "already taken") != NULL || p.sides[i].pickRefused == 0, name, "wrong text");
    }
    Party_Close(&p);
}

// Rosters and refusals are reliable, so a bad link only takes longer.
static uint32_t Sim_CharactersLossy(uint32_t seeds) {
    const char* name = "characters_lossy";
    CoopIdentity a;
    Party p;
    uint32_t seed;
    uint32_t dropped = 0;
    int i;

    Id_Default(&a);
    for (seed = 1; seed <= seeds; seed++) {
        Party_Start(&p, 3000 + seed, 10 + seed % 31, 40, &a);
        for (i = 0; i < MAX_CLIENTS; i++) {
            Party_Join(&p, i, &a, sAllWingmen);
        }
        Party_Settle(&p, name, 3);
        Expect_Full(name, CoopSession_Roster(p.host));
        EXPECT(Party_Refused(&p, name) == 3, name, "not one refusal for each pick of a taken character");
        dropped += sNet.dropped;
        Party_Close(&p);
    }
    EXPECT(dropped > 0, name, "the virtual network dropped nothing, so this run proves nothing");
    return dropped;
}

// Every client there saw exactly one level start, the host's. A level start is reliable, so a bad link only takes
// longer.
static void Party_LevelArrives(Party* p, const char* name, uint8_t p1, uint8_t p2, uint8_t p3) {
    uint32_t start = sNet.now;
    int i;

    for (;;) {
        bool all = p->hostSides[0].levelStarts == 1;

        for (i = 0; i < PARTY_CLIENTS; i++) {
            all = all && (p->clients[i] == NULL || p->sides[i].levelStarts == 1);
        }
        if (all) {
            break;
        }
        EXPECT(sNet.now - start < 30000, name, "the level start did not reach everyone");
        Party_Step(p, name);
    }
    start = sNet.now;
    while (sNet.now - start < 1000) {
        Party_Step(p, name);
    }
    Expect_Level(name, &p->hostSides[0], TEST_LEVEL, TEST_PHASE, FOX, p1, p2, p3);
    for (i = 0; i < PARTY_CLIENTS; i++) {
        if (p->clients[i] != NULL) {
            Expect_Level(name, &p->sides[i], TEST_LEVEL, TEST_PHASE, FOX, p1, p2, p3);
            EXPECT(p->sides[i].ended == 0, name, "a level start ended a client");
        }
    }
}

static void Sim_LevelStart(void) {
    const char* name = "level_start";
    const CoopRoster* r;
    CoopIdentity a;
    CoopLevelStart want;
    Party p;
    int i;

    Id_Default(&a);
    Level_Fill(&want, TEST_LEVEL, TEST_PHASE);

    // Three clients walk down one list, and the level starts from what came of it.
    Party_Start(&p, 23, 0, 5, &a);
    for (i = 0; i < MAX_CLIENTS; i++) {
        Party_Join(&p, i, &a, sAllWingmen);
    }
    Party_Settle(&p, name, 3);
    r = CoopSession_Roster(p.host);
    EXPECT(CoopSession_StartLevel(p.host, &want), name, "no start with everyone holding a character");
    Party_LevelArrives(&p, name, r->character[1], r->character[2], r->character[3]);
    Party_Close(&p);

    // A client changes its mind while the host starts: the host has the last word, and the client hears it.
    Party_Start(&p, 24, 0, 5, &a);
    Party_Join(&p, 0, &a, sJustFalco);
    Party_Settle(&p, name, 1);
    EXPECT(CoopSession_Pick(p.clients[0], PEPPY), name, "a pick could not be sent");
    EXPECT(CoopSession_StartLevel(p.host, &want), name, "no start");
    Party_LevelArrives(&p, name, FALCO, NO_PLAYER, NO_PLAYER);
    EXPECT(CoopSession_Ignored(p.host) == 1, name, "the late pick was not dropped and counted");
    Expect_Roster(name, CoopSession_Roster(p.host), FOX, FALCO, NO_PLAYER, NO_PLAYER);
    Expect_Roster(name, CoopSession_Roster(p.clients[0]), FOX, FALCO, NO_PLAYER, NO_PLAYER);
    Party_Close(&p);

    // Nobody starts past a client that holds nothing, and it can still pick and go on.
    Party_Start(&p, 25, 0, 5, &a);
    Party_Join(&p, 0, &a, sJustFalco);
    Party_Join(&p, 1, &a, sNobody);
    Party_Settle(&p, name, 1);
    EXPECT(!CoopSession_StartLevel(p.host, &want), name, "started with a client that holds nothing");
    EXPECT(CoopSession_Pick(p.clients[1], FALCO), name, "a pick could not be sent");
    while (p.sides[1].pickRefused == 0) {
        Party_Step(&p, name);
    }
    EXPECT(!CoopSession_StartLevel(p.host, &want), name, "a refused pick opened the start");
    EXPECT(CoopSession_Pick(p.clients[1], SLIPPY), name, "a pick could not be sent");
    Party_Settle(&p, name, 2);
    EXPECT(CoopSession_StartLevel(p.host, &want), name, "no start with everyone holding a character");
    Party_LevelArrives(&p, name, CoopSession_Roster(p.host)->character[1], CoopSession_Roster(p.host)->character[2],
                       NO_PLAYER);
    Party_Close(&p);

    // A client that comes late hears why on both ends, over the real transport.
    Party_Start(&p, 26, 0, 5, &a);
    Party_Join(&p, 0, &a, sJustFalco);
    Party_Settle(&p, name, 1);
    EXPECT(CoopSession_StartLevel(p.host, &want), name, "no start");
    Party_LevelArrives(&p, name, FALCO, NO_PLAYER, NO_PLAYER);
    Party_Join(&p, 1, &a, sNobody);
    while (p.sides[1].ended == 0) {
        Party_Step(&p, name);
    }
    EXPECT(p.sides[1].refused == 1 && p.sides[1].joined == 0, name, "a client got in after the level start");
    EXPECT(p.sides[1].diff == COOP_SESSION_REFUSE_STARTED, name, "the wrong reason on the client");
    EXPECT(p.hostSides[1].refused == 1 && strcmp(p.hostSides[1].text, p.sides[1].text) == 0, name,
           "the host's text is not the client's");
    Party_Close(&p);
}

static uint32_t Sim_LevelStartLossy(uint32_t seeds) {
    const char* name = "level_start_lossy";
    CoopIdentity a;
    CoopLevelStart want;
    Party p;
    uint32_t seed;
    uint32_t dropped = 0;
    int i;

    Id_Default(&a);
    Level_Fill(&want, TEST_LEVEL, TEST_PHASE);
    for (seed = 1; seed <= seeds; seed++) {
        const CoopRoster* r;

        Party_Start(&p, 4000 + seed, 10 + seed % 31, 40, &a);
        for (i = 0; i < MAX_CLIENTS; i++) {
            Party_Join(&p, i, &a, sAllWingmen);
        }
        Party_Settle(&p, name, 3);
        r = CoopSession_Roster(p.host);
        EXPECT(CoopSession_StartLevel(p.host, &want), name, "no start with everyone holding a character");
        Party_LevelArrives(&p, name, r->character[1], r->character[2], r->character[3]);
        dropped += sNet.dropped;
        Party_Close(&p);
    }
    EXPECT(dropped > 0, name, "the virtual network dropped nothing, so this run proves nothing");
    return dropped;
}

// ---- Identity wire form ----

static void Sim_Identity(void) {
    CoopIdentity a, b, big;
    uint8_t buf[COOP_NET_MAX_MESSAGE];
    char names[COOP_SIM_CVARS_MAX][64];
    uint16_t size, n, i, j;
    uint32_t round;

    EXPECT(CoopSimCvars_Count() <= COOP_SIM_CVARS_MAX, "identity", "the CVar table is larger than its room");
    for (i = 0; i < CoopSimCvars_Count(); i++) {
        CoopSimCvars_Name(i, names[i], sizeof(names[i]));
        for (j = 0; j < i; j++) {
            EXPECT(strcmp(names[i], names[j]) != 0, "identity", "a CVar is in the table twice");
        }
    }

    // The largest identity still fits a refusal (4 bytes of reasons in front).
    memset(&big, 'x', sizeof(big));
    big.build[COOP_ID_TEXT - 1] = '\0';
    big.platform[COOP_ID_TEXT - 1] = '\0';
    big.romCount = COOP_ID_MAX_ROMS;
    big.cvarCount = COOP_SIM_CVARS_MAX;
    EXPECT(CoopIdentity_Write(&big, buf, COOP_NET_MAX_MESSAGE - 4) != 0, "identity",
           "the largest identity does not fit a message");

    Id_Default(&a);
    Id_SetCvar(&a, "gCheckpoint.3.Set", 1);
    Id_SetCvar(&a, "gLaserRangeMult", 250);
    size = CoopIdentity_Write(&a, buf, sizeof(buf));
    EXPECT(size != 0 && CoopIdentity_Read(&b, buf, size) == size, "identity", "round trip failed");
    EXPECT(CoopIdentity_Compare(&a, &b) == 0, "identity", "round trip changed the identity");
    for (n = 0; n < size; n++) {
        EXPECT(CoopIdentity_Read(&b, buf, n) == 0, "identity", "a cut identity was accepted");
    }

    // Damaged bytes: never a crash, never text the player cannot read.
    sNet.rng = 99;
    for (round = 0; round < 20000; round++) {
        uint8_t copy[COOP_NET_MAX_MESSAGE];
        uint16_t got;

        memcpy(copy, buf, size);
        copy[Sim_Random() % size] ^= (uint8_t) (1 << (Sim_Random() % 8));
        if (round % 3 == 0) {
            for (n = 0; n < size; n++) {
                copy[n] = (uint8_t) Sim_Random();
            }
        }
        got = CoopIdentity_Read(&b, copy, size);
        if (got != 0) {
            for (n = 0; b.build[n]; n++) {
                EXPECT(b.build[n] >= 0x20 && b.build[n] <= 0x7E, "identity", "unprintable text accepted");
            }
            EXPECT(b.romCount <= COOP_ID_MAX_ROMS && b.cvarCount <= COOP_SIM_CVARS_MAX, "identity",
                   "counts past the arrays accepted");
        }
    }
}

// ---- Players' names (#258) ----

// The one rule for a name.
static void Script_NamesClean(void) {
    static const struct {
        const char* in;
        const char* out;
    } cases[] = {
        { "sam", "SAM" },          { "Captain Fox", "CAPTAIN" }, { "  a  b  ", "A  B" },  { "x\xc3\xb6y", "XY" },
        { "a,b;c_d", "ABCD" },     { "12345678901", "12345678" }, { "-.!:", "-.!:" },     { "", "" },
        { "   ", "" },             { "\t\nZ", "Z" },               { "ab\xff", "AB" },     { "ABCDEFGH", "ABCDEFGH" },
    };
    char out[COOP_NAME_MAX + 1];
    size_t i;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        memset(out, 'x', sizeof(out));
        CoopSession_CleanName(cases[i].in, out);
        EXPECT(strcmp(out, cases[i].out) == 0, "names_clean", cases[i].in);
    }
    CoopSession_CleanName(NULL, out);
    EXPECT(out[0] == '\0', "names_clean", "NULL is no name");
}

// SESSION_NAME as it goes on the wire: count entries for the players from first on.
static uint16_t Wire_Names(uint8_t* out, int first, int count, const char* const* names) {
    uint16_t size = 0;
    int i;

    out[size++] = (uint8_t) count;
    for (i = 0; i < count; i++) {
        size_t n = strlen(names[i]);

        out[size++] = (uint8_t) (first + i);
        out[size++] = (uint8_t) n;
        memcpy(out + size, names[i], n);
        size += (uint16_t) n;
    }
    return size;
}

static void Script_NameMsg(Script* t, int peer, uint8_t player, const char* name) {
    uint8_t buf[64];

    Script_Message(t, peer, COOP_MSG_SESSION_NAME, buf, Wire_Names(buf, player, 1, &name));
}

static void Expect_Names(const char* test, const CoopSessionNames* got, const char* a, const char* b, const char* c,
                         const char* d) {
    const char* want[COOP_SESSION_PLAYERS] = { a, b, c, d };
    int i;

    EXPECT(got != NULL, test, "no names");
    for (i = 0; i < COOP_SESSION_PLAYERS; i++) {
        EXPECT(strcmp(got->name[i], want[i]) == 0, test, "a name is wrong");
    }
}

// Since from, peer got the host's list exactly `times` times, the last one with these names, on the reliable lane.
static void Expect_NamesTo(const char* test, const Script* t, uint32_t from, int peer, uint32_t times, const char* a,
                           const char* b, const char* c, const char* d) {
    const char* want[COOP_SESSION_PLAYERS] = { a, b, c, d };
    uint8_t bytes[64];
    uint16_t size = (times > 0) ? Wire_Names(bytes, 0, COOP_SESSION_PLAYERS, want) : 0;
    const ScriptSent* last = NULL;
    uint32_t n = 0;

    for (; from < t->sentCount; from++) {
        if (t->sent[from].peer == peer && t->sent[from].msgId == COOP_MSG_SESSION_NAME) {
            n++;
            last = &t->sent[from];
            EXPECT(last->lane == COOP_NET_RELIABLE, test, "names on the unreliable lane");
        }
    }
    EXPECT(n == times, test, "a peer did not get the names as often as it should");
    if (times > 0 && last != NULL) {
        EXPECT(last->size == size && memcmp(last->data, bytes, size) == 0, test, "the names sent are not the host's");
    }
}

// The host holds every name and shares the list: from a client's join on, and again whenever a name changes.
static void Script_HostNames(void) {
    const char* name = "host_names";
    CoopIdentity a;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    CoopSession* s;
    uint32_t sent;

    Id_Default(&a);

    // Nobody has a name: nothing about names goes out, so a session without them sends what it always did.
    s = Script_HostWith(&t, sides, &a, 2);
    Script_NameMsg(&t, 0, 1, "");
    Drain(s, SCRIPT_T0, sides);
    EXPECT(Sent_Since(&t, 0, COOP_MSG_SESSION_NAME) == 0, name, "names went out where nobody has one");
    Expect_Names(name, CoopSession_Names(s), "", "", "", "");
    CoopSession_Close(s);

    s = Script_Host(&t, sides, &a);
    CoopSession_SetName(s, "  host one");
    Expect_Names(name, CoopSession_Names(s), "HOST ONE", "", "", "");
    Drain(s, SCRIPT_T0, sides);
    EXPECT(t.sentCount == 0, name, "a host with nobody joined sent something");

    // A client that joins gets the list after its welcome.
    Script_Connected(&t, 0);
    Script_Hello(&t, 0, &a);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(t.sent[0].msgId == COOP_MSG_SESSION_WELCOME, name, "the welcome is not first");
    Expect_NamesTo(name, &t, 0, 0, 1, "HOST ONE", "", "", "");

    // Its own name: the host takes it, and everyone hears, from the next poll on, as with every message owed.
    sent = t.sentCount;
    Script_NameMsg(&t, 0, 1, "SAM");
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    Expect_Names(name, CoopSession_Names(s), "HOST ONE", "SAM", "", "");
    Expect_NamesTo(name, &t, sent, 0, 1, "HOST ONE", "SAM", "", "");
    EXPECT(sides[0].events == 1 && sides[0].left == 0, name, "a name made an event");

    // The same name again changes nothing.
    sent = t.sentCount;
    Script_NameMsg(&t, 0, 1, "SAM");
    Drain(s, SCRIPT_T0, sides);
    EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_NAME) == 0, name, "an unchanged name went out again");

    // A second client gets the whole list; a full window keeps it owed.
    sent = t.sentCount;
    Script_Connected(&t, 2);
    Script_Hello(&t, 2, &a);
    Drain(s, SCRIPT_T0, sides);
    Expect_NamesTo(name, &t, sent, 2, 1, "HOST ONE", "SAM", "", "");
    Expect_NamesTo(name, &t, sent, 0, 0, NULL, NULL, NULL, NULL);
    sent = t.sentCount;
    t.failSends = 1;
    Script_NameMsg(&t, 2, 2, "AL");
    Drain(s, SCRIPT_T0, sides);
    Expect_NamesTo(name, &t, sent, 0, 0, NULL, NULL, NULL, NULL);
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    Expect_NamesTo(name, &t, sent, 0, 1, "HOST ONE", "SAM", "AL", "");
    Expect_NamesTo(name, &t, sent, 2, 1, "HOST ONE", "SAM", "AL", "");

    // One who goes takes its name along.
    sent = t.sentCount;
    Script_Gone(&t, 0, COOP_NET_END_CLOSED);
    Drain(s, SCRIPT_T0, sides);
    Expect_Names(name, CoopSession_Names(s), "HOST ONE", "", "AL", "");
    Expect_NamesTo(name, &t, sent, 2, 1, "HOST ONE", "", "AL", "");
    CoopSession_Close(s);
}

// A client's name that does not hold to the rule, or one for a slot that is not its own: the client is dropped.
static void Expect_BadName(const char* test, const uint8_t* data, uint16_t size) {
    CoopIdentity a;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    CoopSession* s;

    Id_Default(&a);
    s = Script_HostWith(&t, sides, &a, 2);
    Script_NameMsg(&t, 0, 1, "OK");
    Drain(s, SCRIPT_T0, sides);
    Script_Message(&t, 1, COOP_MSG_SESSION_NAME, data, size);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[1].left == 1 && sides[1].end == COOP_SESSION_END_BAD_MESSAGE, test,
           "a name that cannot be read did not end the client");
    EXPECT(t.disconnects[1] == 1 && t.disconnects[0] == 0, test, "the wrong peer was dropped");
    EXPECT(CoopSession_PeerIdentity(s, 1) == NULL, test, "a dropped client counts as joined");
    Expect_Names(test, CoopSession_Names(s), "", "OK", "", "");
    CoopSession_Close(s);
}

static void Script_HostBadNames(void) {
    const char* two[2] = { "A", "B" };
    uint8_t buf[64];
    uint16_t size;

    Expect_BadName("name_empty", NULL, 0);
    Expect_BadName("name_other_slot", buf, Wire_Names(buf, 1, 1, two));
    Expect_BadName("name_host_slot", buf, Wire_Names(buf, 0, 1, two));
    Expect_BadName("name_two", buf, Wire_Names(buf, 2, 2, two));
    {
        const char* bad[] = { "sam", "A,B", "TOOLONGXX", " A", "A ", "\xc3\xb6" };
        size_t i;

        for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
            Expect_BadName("name_not_clean", buf, Wire_Names(buf, 2, 1, &bad[i]));
        }
    }
    size = Wire_Names(buf, 2, 1, two);
    buf[size] = 0;
    Expect_BadName("name_trailing", buf, (uint16_t) (size + 1));
    Expect_BadName("name_short", buf, (uint16_t) (size - 1));
    buf[0] = 1;
    buf[1] = 2;
    buf[2] = 4; // four characters, two there
    buf[3] = 'A';
    buf[4] = 'B';
    Expect_BadName("name_past_end", buf, 5);
}

// A name goes with its player (#258) when the host drops a client that sent no input, without a session id: the slot
// is free, so is the name. With an id the slot is kept for the player to come back, and so is its name.
static void Script_HostKickNames(void) {
    const char* name = "host_kick_names";
    CoopIdentity a;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    CoopSession* s;

    Id_Default(&a);
    s = Script_HostInLevel(&t, sides, &a, 2, 0);
    Script_NameMsg(&t, 1, 2, "SAM");
    Drain(s, SCRIPT_T0, sides);
    Expect_Names(name, CoopSession_Names(s), "", "", "SAM", "");
    EXPECT(CoopSession_Kick(s, 1, SCRIPT_T0), name, "a client could not be dropped with another one there");
    Drain(s, SCRIPT_T0, sides);
    Expect_Names(name, CoopSession_Names(s), "", "", "", "");
    CoopSession_Close(s);

    s = Script_HostInLevel(&t, sides, &a, 2, TEST_ID);
    Script_NameMsg(&t, 1, 2, "SAM");
    Drain(s, SCRIPT_T0, sides);
    EXPECT(CoopSession_Kick(s, 1, SCRIPT_T0), name, "a client could not be dropped");
    Drain(s, SCRIPT_T0, sides);
    Expect_Names(name, CoopSession_Names(s), "", "", "SAM", "");
    CoopSession_Close(s);

    // Two players come back with each other's characters: explicit seats keep each character in its own seat, with the
    // name that was there, and the new connections are owed the list.
    {
        uint32_t sent;

        s = Script_HostInLevel(&t, sides, &a, 2, TEST_ID);
        Script_NameMsg(&t, 0, 1, "AL");
        Script_NameMsg(&t, 1, 2, "SAM");
        Drain(s, SCRIPT_T0, sides);
        Expect_Names(name, CoopSession_Names(s), "", "AL", "SAM", "");
        Script_Gone(&t, 0, COOP_NET_END_TIMEOUT);
        Script_Gone(&t, 1, COOP_NET_END_TIMEOUT);
        Drain(s, SCRIPT_T0, sides);
        Drain(s, SCRIPT_T0, sides);
        Expect_Names(name, CoopSession_Names(s), "", "AL", "SAM", "");
        sent = t.sentCount;
        Script_Connected(&t, 0);
        Script_Connected(&t, 1);
        Script_RejoinMsg(&t, 0, TEST_ID, SLIPPY, &a);
        Script_RejoinMsg(&t, 1, TEST_ID, FALCO, &a);
        Drain(s, SCRIPT_T0 + 5000, sides);
        Drain(s, SCRIPT_T0 + 5000, sides);
        Drain(s, SCRIPT_T0 + 5000, sides);
        Expect_Roster(name, CoopSession_Roster(s), FOX, FALCO, SLIPPY, NO_PLAYER);
        Expect_Names(name, CoopSession_Names(s), "", "AL", "SAM", "");
        EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_NAME) >= 2, name, "the players who came back were not sent the names");
        CoopSession_Close(s);
    }
}

// A client sends its own name once it is let in, again only when it changes, and holds the host's list.
static void Script_ClientNames(void) {
    const char* name = "client_names";
    const char* own[1] = { "SAM" };
    const char* list[COOP_SESSION_PLAYERS] = { "HOST ONE", "", "SAM", "" };
    uint8_t want[64];
    uint8_t buf[64];
    CoopIdentity a;
    Script t;
    Side side;
    CoopSession* s;
    const ScriptSent* m;
    uint32_t sent;

    Id_Default(&a);

    // Without a name nothing goes out.
    s = Script_Joined(&t, &side, &a, 2);
    Drain(s, SCRIPT_T0 + 2, &side);
    EXPECT(Sent_Since(&t, 0, COOP_MSG_SESSION_NAME) == 0, name, "a client without a name sent one");
    CoopSession_Close(s);

    s = Script_Client(&t, &side, &a);
    CoopSession_SetName(s, "sam");
    Drain(s, SCRIPT_T0, &side);
    EXPECT(Sent_Since(&t, 0, COOP_MSG_SESSION_NAME) == 0, name, "a name went out before the welcome");
    Script_Welcome(&t, &a, 2);
    Drain(s, SCRIPT_T0 + 1, &side);
    Drain(s, SCRIPT_T0 + 2, &side);
    m = Last_Sent(&t, COOP_MSG_SESSION_NAME);
    EXPECT(m != NULL && m->peer == 0 && m->lane == COOP_NET_RELIABLE, name, "no name went to the host");
    EXPECT(m != NULL && m->size == Wire_Names(want, 2, 1, own) && memcmp(m->data, want, m->size) == 0, name,
           "the name sent is not ours, for our slot");
    EXPECT(Sent_Since(&t, 0, COOP_MSG_SESSION_NAME) == 1, name, "the name went out more than once");

    // The same again: nothing. Another: once, and a full window keeps it owed.
    sent = t.sentCount;
    CoopSession_SetName(s, "SAM");
    Drain(s, SCRIPT_T0 + 3, &side);
    EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_NAME) == 0, name, "an unchanged name went out again");
    t.failSends = 1;
    CoopSession_SetName(s, "al");
    Drain(s, SCRIPT_T0 + 3, &side);
    EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_NAME) == 0, name, "a failed send counted as sent");
    Drain(s, SCRIPT_T0 + 3, &side);
    Drain(s, SCRIPT_T0 + 3, &side);
    EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_NAME) == 1, name, "a name held back by a full window was lost");

    // The host's list.
    Expect_Names(name, CoopSession_Names(s), "", "", "", "");
    Script_Message(&t, 0, COOP_MSG_SESSION_NAME, buf, Wire_Names(buf, 0, COOP_SESSION_PLAYERS, list));
    Drain(s, SCRIPT_T0 + 4, &side);
    Expect_Names(name, CoopSession_Names(s), "HOST ONE", "", "SAM", "");
    EXPECT(side.ended == 0 && side.events == 1, name, "a list of names made an event");
    CoopSession_Close(s);
}

static void Expect_BadNames(const char* test, const uint8_t* data, uint16_t size) {
    CoopIdentity a;
    Script t;
    Side side;
    CoopSession* s;

    Id_Default(&a);
    s = Script_Joined(&t, &side, &a, 1);
    Script_Message(&t, 0, COOP_MSG_SESSION_NAME, data, size);
    Drain(s, SCRIPT_T0 + 2, &side);
    EXPECT(side.ended == 1 && side.end == COOP_SESSION_END_BAD_MESSAGE, test, "a broken list did not end the session");
    EXPECT(t.disconnects[0] == 1, test, "the client did not leave once");
    Expect_Names(test, CoopSession_Names(s), "", "", "", "");
    CoopSession_Close(s);
}

static void Script_ClientBadNames(void) {
    const char* good[COOP_SESSION_PLAYERS] = { "A", "B", "", "" };
    const char* lower[COOP_SESSION_PLAYERS] = { "A", "b", "", "" };
    const char* longer[COOP_SESSION_PLAYERS] = { "A", "ABCDEFGHI", "", "" };
    uint8_t buf[64];
    uint16_t size;

    Expect_BadNames("names_empty", NULL, 0);
    Expect_BadNames("names_one", buf, Wire_Names(buf, 0, 1, good));
    Expect_BadNames("names_from_1", buf, Wire_Names(buf, 1, 3, good));
    Expect_BadNames("names_lower", buf, Wire_Names(buf, 0, COOP_SESSION_PLAYERS, lower));
    Expect_BadNames("names_long", buf, Wire_Names(buf, 0, COOP_SESSION_PLAYERS, longer));
    size = Wire_Names(buf, 0, COOP_SESSION_PLAYERS, good);
    buf[size] = 0;
    Expect_BadNames("names_trailing", buf, (uint16_t) (size + 1));
    Expect_BadNames("names_short", buf, (uint16_t) (size - 1));
    buf[4] = 2; // player 1 written as 2
    Expect_BadNames("names_order", buf, size);
}

// ---- Players' pictures ----

static void Script_AvatarMsg(Script* t, int peer, uint8_t player, uint8_t chunk, uint8_t count, const uint8_t* rgb) {
    uint8_t buf[COOP_NET_MAX_MESSAGE];
    uint16_t off, left, len;

    buf[0] = player;
    buf[1] = chunk;
    buf[2] = count;
    if (count == 0) {
        Script_Message(t, peer, COOP_MSG_SESSION_AVATAR, buf, 3);
        return;
    }
    off = (uint16_t) (chunk * COOP_SESSION_AVATAR_CHUNK);
    left = (uint16_t) (COOP_AVATAR_BYTES - off);
    len = (left > COOP_SESSION_AVATAR_CHUNK) ? (uint16_t) COOP_SESSION_AVATAR_CHUNK : left;
    memcpy(buf + 3, rgb + off, len);
    Script_Message(t, peer, COOP_MSG_SESSION_AVATAR, buf, (uint16_t) (3 + len));
}

static uint32_t Avatar_SentTo(const Script* t, uint32_t from, int peer) {
    uint32_t n = 0, i;

    for (i = from; i < t->sentCount; i++) {
        if (t->sent[i].peer == peer && t->sent[i].msgId == COOP_MSG_SESSION_AVATAR) {
            n++;
        }
    }
    return n;
}

// Since from, peer got one whole picture for player (or one clear when rgb is NULL), on the reliable lane, in order.
static void Expect_AvatarTo(const char* test, const Script* t, uint32_t from, int peer, uint8_t player,
                            const uint8_t* rgb) {
    uint8_t got[COOP_AVATAR_BYTES];
    uint8_t chunk = 0;
    uint8_t count = (rgb != NULL) ? (uint8_t) COOP_SESSION_AVATAR_CHUNKS : 0;
    uint32_t n = 0, i;

    memset(got, 0, sizeof(got));
    for (i = from; i < t->sentCount; i++) {
        const ScriptSent* m = &t->sent[i];
        uint16_t off, left, len;

        if (m->peer != peer || m->msgId != COOP_MSG_SESSION_AVATAR) {
            continue;
        }
        EXPECT(m->lane == COOP_NET_RELIABLE, test, "avatar on the unreliable lane");
        EXPECT(m->size >= 3, test, "avatar message too short");
        if (m->size < 3 || m->data[0] != player) {
            continue;
        }
        EXPECT(m->data[1] == chunk && m->data[2] == count, test, "avatar chunk out of order");
        if (count == 0) {
            EXPECT(m->size == 3, test, "clear has a payload");
        } else {
            off = (uint16_t) (chunk * COOP_SESSION_AVATAR_CHUNK);
            left = (uint16_t) (COOP_AVATAR_BYTES - off);
            len = (left > COOP_SESSION_AVATAR_CHUNK) ? (uint16_t) COOP_SESSION_AVATAR_CHUNK : left;
            EXPECT(m->size == (uint16_t) (3 + len), test, "avatar chunk size wrong");
            if (m->size == (uint16_t) (3 + len)) {
                memcpy(got + off, m->data + 3, len);
            }
            chunk++;
        }
        n++;
    }
    EXPECT(n == (uint32_t) ((count == 0) ? 1 : count), test, "wrong avatar message count");
    if (rgb != NULL) {
        EXPECT(n == count && memcmp(got, rgb, COOP_AVATAR_BYTES) == 0, test, "avatar bytes wrong");
    }
}

static void Script_Avatars(void) {
    const char* name = "avatars";
    static uint8_t A[COOP_AVATAR_BYTES], B[COOP_AVATAR_BYTES], C[COOP_AVATAR_BYTES];
    CoopIdentity id;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    CoopSession* s;
    const CoopSessionAvatars* av;
    uint32_t sent, i;

    for (i = 0; i < COOP_AVATAR_BYTES; i++) {
        A[i] = (uint8_t) (i * 3 + 1);
        B[i] = (uint8_t) (i * 5 + 2);
        C[i] = (uint8_t) (255 - (i & 255));
    }
    Id_Default(&id);

    // The host's picture is held, and goes out to a client only once it has joined. A second client gets it too; the
    // first gets nothing new.
    s = Script_Host(&t, sides, &id);
    CoopSession_SetAvatar(s, A);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(t.sentCount == 0, name, "host sent a picture to nobody");
    av = CoopSession_Avatars(s);
    EXPECT(av != NULL && av->present[0] && memcmp(av->rgb[0], A, COOP_AVATAR_BYTES) == 0, name,
           "host picture not held");
    Script_Connected(&t, 0);
    Script_Hello(&t, 0, &id);
    for (i = 0; i < 5; i++) {
        Drain(s, SCRIPT_T0, sides);
    }
    sent = 0;
    for (i = 0; i < t.sentCount; i++) {
        if (t.sent[i].msgId == COOP_MSG_SESSION_AVATAR) {
            sent = i;
            break;
        }
    }
    Expect_AvatarTo(name, &t, sent, 0, 0, A);
    sent = t.sentCount;
    Script_Connected(&t, 1);
    Script_Hello(&t, 1, &id);
    for (i = 0; i < 5; i++) {
        Drain(s, SCRIPT_T0, sides);
    }
    Expect_AvatarTo(name, &t, sent, 1, 0, A);
    EXPECT(Avatar_SentTo(&t, sent, 0) == 0, name, "a joined client got the picture again");

    // Client 0's picture: the host holds it and shares it with client 1, not back to client 0. Then client 0 clears it.
    sent = t.sentCount;
    for (i = 0; i < COOP_SESSION_AVATAR_CHUNKS; i++) {
        Script_AvatarMsg(&t, 0, 1, (uint8_t) i, (uint8_t) COOP_SESSION_AVATAR_CHUNKS, B);
    }
    for (i = 0; i < 6; i++) {
        Drain(s, SCRIPT_T0, sides);
    }
    av = CoopSession_Avatars(s);
    EXPECT(av->present[1] && memcmp(av->rgb[1], B, COOP_AVATAR_BYTES) == 0, name, "client picture not held");
    Expect_AvatarTo(name, &t, sent, 1, 1, B);
    EXPECT(Avatar_SentTo(&t, sent, 0) == 0, name, "client got its own picture back");
    sent = t.sentCount;
    Script_AvatarMsg(&t, 0, 1, 0, 0, NULL);
    for (i = 0; i < 3; i++) {
        Drain(s, SCRIPT_T0, sides);
    }
    EXPECT(!CoopSession_Avatars(s)->present[1], name, "cleared picture still held");
    Expect_AvatarTo(name, &t, sent, 1, 1, NULL);
    EXPECT(Avatar_SentTo(&t, sent, 0) == 0, name, "clearing client got a clear");

    // The host clears its own picture: both clients are told.
    sent = t.sentCount;
    CoopSession_SetAvatar(s, NULL);
    for (i = 0; i < 3; i++) {
        Drain(s, SCRIPT_T0, sides);
    }
    EXPECT(!CoopSession_Avatars(s)->present[0], name, "host clear not held");
    Expect_AvatarTo(name, &t, sent, 0, 0, NULL);
    Expect_AvatarTo(name, &t, sent, 1, 0, NULL);
    CoopSession_Close(s);

    // A chunk out of order from a client ends it with BAD_MESSAGE.
    {
        uint8_t data[3 + COOP_SESSION_AVATAR_CHUNK];

        s = Script_HostWith(&t, sides, &id, 2);
        data[0] = 1;
        data[1] = 1;
        data[2] = (uint8_t) COOP_SESSION_AVATAR_CHUNKS;
        memset(data + 3, 0, COOP_SESSION_AVATAR_CHUNK);
        Script_Message(&t, 0, COOP_MSG_SESSION_AVATAR, data, (uint16_t) (3 + COOP_SESSION_AVATAR_CHUNK));
        Drain(s, SCRIPT_T0, sides);
        EXPECT(sides[0].left == 1 && sides[0].end == COOP_SESSION_END_BAD_MESSAGE && t.disconnects[0] == 1, name,
               "a bad chunk did not end the client");
        CoopSession_Close(s);
    }

    // Client side: own picture goes to the host, the host's picture is held and cleared, a bad chunk ends the session.
    {
        Side side;
        CoopSession* c = Script_Joined(&t, &side, &id, 2);

        CoopSession_SetAvatar(c, C);
        for (i = 0; i < 10; i++) {
            Drain(c, SCRIPT_T0 + 2 + i, &side);
        }
        Expect_AvatarTo(name, &t, 0, 0, 2, C);
        for (i = 0; i < COOP_SESSION_AVATAR_CHUNKS; i++) {
            Script_AvatarMsg(&t, 0, 0, (uint8_t) i, (uint8_t) COOP_SESSION_AVATAR_CHUNKS, B);
        }
        Drain(c, SCRIPT_T0 + 30, &side);
        av = CoopSession_Avatars(c);
        EXPECT(av->present[0] && memcmp(av->rgb[0], B, COOP_AVATAR_BYTES) == 0, name,
               "client did not take the host picture");
        Script_AvatarMsg(&t, 0, 0, 0, 0, NULL);
        Drain(c, SCRIPT_T0 + 31, &side);
        EXPECT(!av->present[0], name, "client did not clear the host picture");
        Script_AvatarMsg(&t, 0, 0, 2, (uint8_t) COOP_SESSION_AVATAR_CHUNKS, B);
        Drain(c, SCRIPT_T0 + 32, &side);
        EXPECT(side.ended == 1 && side.end == COOP_SESSION_END_BAD_MESSAGE && t.disconnects[0] == 1, name,
               "a bad host chunk did not end the session");
        CoopSession_Close(c);
    }
}

// ---- Ship colors ----

static uint32_t Ship_SentTo(const Script* t, uint32_t from, int peer) {
    uint32_t n = 0, i;

    for (i = from; i < t->sentCount; i++) {
        if (t->sent[i].peer == peer && t->sent[i].msgId == COOP_MSG_SESSION_SHIP) {
            n++;
        }
    }
    return n;
}

static void Expect_ShipList(const char* test, const Script* t, uint32_t from, int peer, const uint8_t* want) {
    uint32_t n = 0, i;

    for (i = from; i < t->sentCount; i++) {
        const ScriptSent* m = &t->sent[i];

        if (m->peer != peer || m->msgId != COOP_MSG_SESSION_SHIP) {
            continue;
        }
        EXPECT(m->lane == COOP_NET_RELIABLE, test, "ship color on the unreliable lane");
        {
            uint32_t k;
            bool ok = m->size == COOP_SESSION_SHIP_LIST_SIZE && memcmp(m->data, want, COOP_SESSION_PLAYERS * 3) == 0;

            for (k = COOP_SESSION_PLAYERS * 3; ok && (k < COOP_SESSION_SHIP_LIST_SIZE); k++) {
                ok = m->data[k] == 0;
            }
            if (!ok) {
                fprintf(stderr, "%s: ship list peer %d size %u got", test, peer, (unsigned) m->size);
                for (k = 0; (k < m->size) && (k < COOP_SESSION_SHIP_LIST_SIZE); k++) {
                    fprintf(stderr, " %u", (unsigned) m->data[k]);
                }
                fprintf(stderr, ", want");
                for (k = 0; k < COOP_SESSION_PLAYERS * 3; k++) {
                    fprintf(stderr, " %u", (unsigned) want[k]);
                }
                fprintf(stderr, "\n");
            }
            EXPECT(ok, test, "ship color list wrong");
        }
        n++;
    }
    EXPECT(n == 1, test, "wrong ship color message count");
}

static void Script_Ships(void) {
    const char* name = "ships";
    CoopIdentity id;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    CoopSession* s;
    const uint8_t list1[12] = { 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    const uint8_t list2[12] = { 2, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    const uint8_t list3[12] = { 4, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    const uint8_t list4[12] = { 4, 3, 5, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    const uint8_t list5[12] = { 4, 0, 5, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    const uint8_t list7[12] = { 4, 0, 5, 0, 5, 0, 0, 0, 0, 0, 0, 0 };
    const uint8_t list8[12] = { 4, 0, 5, 0, 5, 0, 6, 0, 0, 0, 0, 0 };
    const uint8_t list9[12] = { 4, 0, 0, 0, 5, 0, 0, 0, 0, 0, 0, 0 };
    uint8_t one[COOP_SESSION_SHIP_ONE_SIZE] = { 0 };
    uint8_t list[COOP_SESSION_SHIP_LIST_SIZE] = { 0 };
    uint32_t sent, i;

    Id_Default(&id);
    s = Script_Host(&t, sides, &id);
    CoopSession_SetShip(s, 2);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(t.sentCount == 0, name, "host sent a ship color to nobody");
    EXPECT(CoopSession_Ships(s)->scheme[0] == 2, name, "host ship color not held");
    Script_Connected(&t, 0);
    Script_Hello(&t, 0, &id);
    for (i = 0; i < 5; i++) {
        Drain(s, SCRIPT_T0, sides);
    }
    Expect_ShipList(name, &t, 0, 0, list1);

    sent = t.sentCount;
    one[0] = 1;
    one[1] = 3;
    one[2] = 0;
    Script_Message(&t, 0, COOP_MSG_SESSION_SHIP, one, COOP_SESSION_SHIP_ONE_SIZE);
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(CoopSession_Ships(s)->scheme[1] == 3, name, "client ship color not held");
    Expect_ShipList(name, &t, sent, 0, list2);

    // A second client gets the current list once it joins; the first gets nothing new.
    sent = t.sentCount;
    Script_Connected(&t, 1);
    Script_Hello(&t, 1, &id);
    for (i = 0; i < 5; i++) {
        Drain(s, SCRIPT_T0, sides);
    }
    Expect_ShipList(name, &t, sent, 1, list2);
    EXPECT(Ship_SentTo(&t, sent, 0) == 0, name, "a joined client got the ship colors again");

    // The host's own change goes to every joined client; a second client's change goes to both and a client changing
    // back to Standard sends 0.
    sent = t.sentCount;
    CoopSession_SetShip(s, 4);
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    Expect_ShipList(name, &t, sent, 0, list3);
    Expect_ShipList(name, &t, sent, 1, list3);
    sent = t.sentCount;
    one[0] = 2;
    one[1] = 5;
    one[2] = 0;
    Script_Message(&t, 1, COOP_MSG_SESSION_SHIP, one, COOP_SESSION_SHIP_ONE_SIZE);
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    Expect_ShipList(name, &t, sent, 0, list4);
    Expect_ShipList(name, &t, sent, 1, list4);
    sent = t.sentCount;
    one[0] = 1;
    one[1] = COOP_SHIP_SCHEME_DEFAULT;
    one[2] = 0;
    Script_Message(&t, 0, COOP_MSG_SESSION_SHIP, one, COOP_SESSION_SHIP_ONE_SIZE);
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(CoopSession_Ships(s)->scheme[1] == COOP_SHIP_SCHEME_DEFAULT, name, "client did not go back to Standard");
    Expect_ShipList(name, &t, sent, 0, list5);
    Expect_ShipList(name, &t, sent, 1, list5);

    // Two-color vehicles: the accent camera travels in the second half of the host list and in byte 3 of a client's
    // message. The host's own accent goes to every joined client.
    sent = t.sentCount;
    CoopSession_SetShipAccent(s, 5);
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(CoopSession_Ships(s)->accent[0] == 5, name, "host accent not held");
    Expect_ShipList(name, &t, sent, 0, list7);
    Expect_ShipList(name, &t, sent, 1, list7);
    sent = t.sentCount;
    one[0] = 2;
    one[1] = 5;
    one[2] = 6;
    Script_Message(&t, 1, COOP_MSG_SESSION_SHIP, one, COOP_SESSION_SHIP_ONE_SIZE);
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(CoopSession_Ships(s)->accent[2] == 6, name, "client accent not held");
    Expect_ShipList(name, &t, sent, 0, list8);
    Expect_ShipList(name, &t, sent, 1, list8);

    // A client that leaves takes its colors along, and the others get the cleared list.
    sent = t.sentCount;
    Script_Gone(&t, 1, COOP_NET_END_CLOSED);
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(CoopSession_Ships(s)->scheme[3] == COOP_SHIP_SCHEME_DEFAULT, name, "left client's ship color stayed");
    EXPECT(CoopSession_Ships(s)->accent[3] == COOP_SHIP_ACCENT_MATCH, name, "left client's accent stayed");
    Expect_ShipList(name, &t, sent, 0, list9);

    // A bad scheme or a wrong slot from a client ends it with BAD_MESSAGE.
    {
        uint32_t disc = t.disconnects[0];

        one[1] = (uint8_t) COOP_SHIP_SCHEME_COUNT;
        Script_Message(&t, 0, COOP_MSG_SESSION_SHIP, one, COOP_SESSION_SHIP_ONE_SIZE);
        Drain(s, SCRIPT_T0, sides);
        EXPECT(sides[0].left == 1 && sides[0].end == COOP_SESSION_END_BAD_MESSAGE &&
                   t.disconnects[0] == disc + 1,
               name, "a bad ship color did not end the client");
    }
    CoopSession_Close(s);

    // A client's wrong slot or short ship color ends it too.
    {
        uint32_t disc;

        s = Script_Host(&t, sides, &id);
        Script_Connected(&t, 0);
        Script_Hello(&t, 0, &id);
        for (i = 0; i < 5; i++) {
            Drain(s, SCRIPT_T0, sides);
        }
        disc = t.disconnects[0];
        one[0] = 2;
        one[1] = 3;
        one[2] = 0;
        Script_Message(&t, 0, COOP_MSG_SESSION_SHIP, one, COOP_SESSION_SHIP_ONE_SIZE);
        Drain(s, SCRIPT_T0, sides);
        EXPECT(sides[0].left == 1 && sides[0].end == COOP_SESSION_END_BAD_MESSAGE &&
                   t.disconnects[0] == disc + 1,
               name, "a ship color for another slot did not end the client");
        CoopSession_Close(s);
        s = Script_Host(&t, sides, &id);
        Script_Connected(&t, 0);
        Script_Hello(&t, 0, &id);
        for (i = 0; i < 5; i++) {
            Drain(s, SCRIPT_T0, sides);
        }
        disc = t.disconnects[0];
        one[0] = 1;
        Script_Message(&t, 0, COOP_MSG_SESSION_SHIP, one, 1);
        Drain(s, SCRIPT_T0, sides);
        EXPECT(sides[0].left == 1 && sides[0].end == COOP_SESSION_END_BAD_MESSAGE &&
                   t.disconnects[0] == disc + 1,
               name, "a short ship color did not end the client");
        CoopSession_Close(s);
        s = Script_Host(&t, sides, &id);
        Script_Connected(&t, 0);
        Script_Hello(&t, 0, &id);
        for (i = 0; i < 5; i++) {
            Drain(s, SCRIPT_T0, sides);
        }
        disc = t.disconnects[0];
        one[0] = 1;
        one[1] = 2;
        one[2] = (uint8_t) COOP_SHIP_ACCENT_COUNT;
        Script_Message(&t, 0, COOP_MSG_SESSION_SHIP, one, COOP_SESSION_SHIP_ONE_SIZE);
        Drain(s, SCRIPT_T0, sides);
        EXPECT(sides[0].left == 1 && sides[0].end == COOP_SESSION_END_BAD_MESSAGE &&
                   t.disconnects[0] == disc + 1,
               name, "a bad ship accent did not end the client");
        CoopSession_Close(s);
    }

    // Client side: own scheme goes to the host, the host's list is held, a bad list ends the session.
    {
        Side side;
        CoopSession* c = Script_Joined(&t, &side, &id, 2);
        uint32_t from = t.sentCount;

        CoopSession_SetShip(c, 4);
        for (i = 0; i < 3; i++) {
            Drain(c, SCRIPT_T0 + 2 + i, &side);
        }
        one[0] = 2;
        one[1] = 4;
        one[2] = 0;
        for (i = from; i < t.sentCount; i++) {
            if (t.sent[i].peer == 0 && t.sent[i].msgId == COOP_MSG_SESSION_SHIP) {
                EXPECT(t.sent[i].lane == COOP_NET_RELIABLE && t.sent[i].size == COOP_SESSION_SHIP_ONE_SIZE &&
                           memcmp(t.sent[i].data, one, COOP_SESSION_SHIP_ONE_SIZE) == 0,
                       name, "client ship color message wrong");
                break;
            }
        }
        EXPECT(i < t.sentCount, name, "client sent no ship color");
        EXPECT(CoopSession_Ships(c)->scheme[2] == 4, name, "client own ship color not shown at once");
        from = t.sentCount;
        CoopSession_SetShipAccent(c, 7);
        for (i = 0; i < 3; i++) {
            Drain(c, SCRIPT_T0 + 4 + i, &side);
        }
        one[1] = 4;
        one[2] = 7;
        for (i = from; i < t.sentCount; i++) {
            if (t.sent[i].peer == 0 && t.sent[i].msgId == COOP_MSG_SESSION_SHIP) {
                EXPECT(t.sent[i].size == COOP_SESSION_SHIP_ONE_SIZE &&
                           memcmp(t.sent[i].data, one, COOP_SESSION_SHIP_ONE_SIZE) == 0,
                       name,
                       "client ship accent message wrong");
                break;
            }
        }
        EXPECT(i < t.sentCount, name, "client sent no ship accent");
        EXPECT(CoopSession_Ships(c)->accent[2] == 7, name, "client own ship accent not shown at once");
        list[0] = 1;
        list[1] = 4;
        list[2] = 4;
        list[3] = 0;
        list[4] = 0;
        list[5] = 2;
        list[6] = 3;
        list[7] = 0;
        Script_Message(&t, 0, COOP_MSG_SESSION_SHIP, list, COOP_SESSION_SHIP_LIST_SIZE);
        Drain(c, SCRIPT_T0 + 10, &side);
        EXPECT(CoopSession_Ships(c)->scheme[0] == 1 && CoopSession_Ships(c)->scheme[1] == 4 &&
                   CoopSession_Ships(c)->scheme[2] == 4,
               name, "client did not take the host ship colors");
        EXPECT(CoopSession_Ships(c)->accent[1] == 2 && CoopSession_Ships(c)->accent[2] == 7 &&
                   CoopSession_Ships(c)->accent[3] == 0,
               name, "client did not take the host ship accents or keep its own");
        from = t.sentCount;
        CoopSession_SetShip(c, COOP_SHIP_SCHEME_DEFAULT);
        for (i = 0; i < 3; i++) {
            Drain(c, SCRIPT_T0 + 7 + i, &side);
        }
        one[1] = COOP_SHIP_SCHEME_DEFAULT;
        one[2] = 7;
        for (i = from; i < t.sentCount; i++) {
            if (t.sent[i].peer == 0 && t.sent[i].msgId == COOP_MSG_SESSION_SHIP) {
                EXPECT(t.sent[i].size == COOP_SESSION_SHIP_ONE_SIZE &&
                           memcmp(t.sent[i].data, one, COOP_SESSION_SHIP_ONE_SIZE) == 0,
                       name,
                       "client Standard reset message wrong");
                break;
            }
        }
        EXPECT(i < t.sentCount, name, "client sent no Standard reset");
        list[1] = (uint8_t) COOP_SHIP_SCHEME_COUNT;
        {
            uint32_t disc = t.disconnects[0];

            Script_Message(&t, 0, COOP_MSG_SESSION_SHIP, list, COOP_SESSION_SHIP_LIST_SIZE);
            Drain(c, SCRIPT_T0 + 11, &side);
            EXPECT(side.ended == 1 && side.end == COOP_SESSION_END_BAD_MESSAGE &&
                       t.disconnects[0] == disc + 1,
                   name, "a bad host ship color list did not end the session");
        }
        CoopSession_Close(c);
    }
}

// Ship models (protocol 26): the ship model id travels in SESSION_SHIP next to the ship colors. The host holds one per
// slot, sends the 36-byte list on a change and to a new joiner when a slot is not the Arwing; a client sends its 10-byte
// choice after the welcome and on a change; a slot that leaves goes back to the Arwing; bad sizes and ids end the
// session.
static void Script_ShipModels(void) {
    const char* name = "ship_models";
    CoopIdentity id;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    CoopSession* s;
    // The first 12 bytes of the host's list: 4 schemes, 4 accents, 4 ship models.
    const uint8_t listZero[12] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    const uint8_t list1[12] = { 0, 0, 0, 0, 0, 0, 0, 0, 4, 0, 0, 0 };
    const uint8_t list2[12] = { 0, 0, 0, 0, 0, 0, 0, 0, 4, 3, 0, 0 };
    const uint8_t list3[12] = { 0, 0, 0, 0, 0, 0, 0, 0, 4, 3, 5, 0 };
    const uint8_t list4[12] = { 0, 0, 0, 0, 0, 0, 0, 0, 4, 0, 5, 0 };
    const uint8_t list5[12] = { 0, 0, 0, 0, 0, 0, 0, 0, 4, 0, 0, 0 };
    uint8_t one[COOP_SESSION_SHIP_ONE_SIZE] = { 0 };
    uint8_t list[COOP_SESSION_SHIP_LIST_SIZE] = { 0 };
    uint32_t sent, from, i;
    int saw;

    Id_Default(&id);
    s = Script_Host(&t, sides, &id);
    Script_Connected(&t, 0);
    Script_Hello(&t, 0, &id);
    for (i = 0; i < 5; i++) {
        Drain(s, SCRIPT_T0, sides);
    }
    EXPECT(Ship_SentTo(&t, 0, 0) == 0, name, "a new joiner got a ship list with every slot on the Arwing");

    // The host holds its own model; its change goes to every joined client. A value that is no model becomes the
    // Arwing. The host has only local seat 0.
    sent = t.sentCount;
    CoopSession_SetShipModel(s, 4);
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(CoopSession_Ships(s)->model[0] == 4, name, "host ship model not held");
    Expect_ShipList(name, &t, sent, 0, list1);
    CoopSession_SetSeatShipModel(s, 1, 5);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(CoopSession_Ships(s)->model[0] == 4 && CoopSession_Ships(s)->model[1] == 0, name,
           "the host took a ship model for a local seat it does not have");
    sent = t.sentCount;
    CoopSession_SetShipModel(s, (uint8_t) COOP_SHIP_MODEL_COUNT);
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(CoopSession_Ships(s)->model[0] == COOP_SHIP_MODEL_ARWING, name,
           "an unknown ship model did not become the Arwing");
    Expect_ShipList(name, &t, sent, 0, listZero);
    CoopSession_SetShipModel(s, 4);
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);

    // A client's model is held for its slot, sent to both clients and repeated only on a change.
    sent = t.sentCount;
    one[0] = 1;
    one[3] = 3;
    Script_Message(&t, 0, COOP_MSG_SESSION_SHIP, one, COOP_SESSION_SHIP_ONE_SIZE);
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(CoopSession_Ships(s)->model[1] == 3, name, "client ship model not held");
    Expect_ShipList(name, &t, sent, 0, list2);
    sent = t.sentCount;
    Script_Connected(&t, 1);
    Script_Hello(&t, 1, &id);
    for (i = 0; i < 5; i++) {
        Drain(s, SCRIPT_T0, sides);
    }
    Expect_ShipList(name, &t, sent, 1, list2);
    EXPECT(Ship_SentTo(&t, sent, 0) == 0, name, "a joined client got the ship models again");
    sent = t.sentCount;
    one[0] = 2;
    one[3] = 5;
    Script_Message(&t, 1, COOP_MSG_SESSION_SHIP, one, COOP_SESSION_SHIP_ONE_SIZE);
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(CoopSession_Ships(s)->model[2] == 5, name, "the second client's ship model not held");
    Expect_ShipList(name, &t, sent, 0, list3);
    Expect_ShipList(name, &t, sent, 1, list3);
    sent = t.sentCount;
    Script_Message(&t, 1, COOP_MSG_SESSION_SHIP, one, COOP_SESSION_SHIP_ONE_SIZE);
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(Ship_SentTo(&t, sent, 0) == 0 && Ship_SentTo(&t, sent, 1) == 0, name,
           "the same ship model sent the list again");
    sent = t.sentCount;
    one[0] = 1;
    one[3] = COOP_SHIP_MODEL_ARWING;
    Script_Message(&t, 0, COOP_MSG_SESSION_SHIP, one, COOP_SESSION_SHIP_ONE_SIZE);
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(CoopSession_Ships(s)->model[1] == COOP_SHIP_MODEL_ARWING, name, "client did not go back to the Arwing");
    Expect_ShipList(name, &t, sent, 0, list4);
    Expect_ShipList(name, &t, sent, 1, list4);
    sent = t.sentCount;
    CoopSession_SetShipModel(s, 4);
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(Ship_SentTo(&t, sent, 0) == 0 && Ship_SentTo(&t, sent, 1) == 0, name,
           "setting the same ship model again sent the list");

    // A client that leaves takes its model along, and the others get the cleared list.
    sent = t.sentCount;
    Script_Gone(&t, 1, COOP_NET_END_CLOSED);
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(CoopSession_Ships(s)->model[2] == COOP_SHIP_MODEL_ARWING, name, "the left client's ship model stayed");
    Expect_ShipList(name, &t, sent, 0, list5);

    // A bad model id or an old 9-byte message from a client ends it with BAD_MESSAGE.
    {
        uint32_t disc = t.disconnects[0];

        one[0] = 1;
        one[1] = 0;
        one[2] = 0;
        one[3] = (uint8_t) COOP_SHIP_MODEL_COUNT;
        Script_Message(&t, 0, COOP_MSG_SESSION_SHIP, one, COOP_SESSION_SHIP_ONE_SIZE);
        Drain(s, SCRIPT_T0, sides);
        EXPECT(sides[0].left == 1 && sides[0].end == COOP_SESSION_END_BAD_MESSAGE && t.disconnects[0] == disc + 1,
               name, "a bad ship model did not end the client");
    }
    CoopSession_Close(s);
    {
        uint32_t disc;

        s = Script_Host(&t, sides, &id);
        Script_Connected(&t, 0);
        Script_Hello(&t, 0, &id);
        for (i = 0; i < 5; i++) {
            Drain(s, SCRIPT_T0, sides);
        }
        disc = t.disconnects[0];
        one[0] = 1;
        one[1] = 0;
        one[2] = 0;
        one[3] = 0;
        Script_Message(&t, 0, COOP_MSG_SESSION_SHIP, one, COOP_SESSION_SHIP_ONE_SIZE - 1);
        Drain(s, SCRIPT_T0, sides);
        EXPECT(sides[0].left == 1 && sides[0].end == COOP_SESSION_END_BAD_MESSAGE && t.disconnects[0] == disc + 1,
               name, "a 9-byte ship message did not end the client");
        CoopSession_Close(s);
    }

    // Client side: own model goes to the host, the host's list is held for other seats, bad lists end the session.
    {
        Side side;
        CoopSession* c = Script_Joined(&t, &side, &id, 2);

        from = t.sentCount;
        CoopSession_SetShipModel(c, 5);
        for (i = 0; i < 3; i++) {
            Drain(c, SCRIPT_T0 + 2 + i, &side);
        }
        one[0] = 2;
        one[1] = 0;
        one[2] = 0;
        one[3] = 5;
        saw = 0;
        for (i = from; i < t.sentCount; i++) {
            if (t.sent[i].peer == 0 && t.sent[i].msgId == COOP_MSG_SESSION_SHIP) {
                EXPECT(t.sent[i].lane == COOP_NET_RELIABLE && t.sent[i].size == COOP_SESSION_SHIP_ONE_SIZE &&
                           memcmp(t.sent[i].data, one, COOP_SESSION_SHIP_ONE_SIZE) == 0,
                       name, "client ship model message wrong");
                saw++;
            }
        }
        EXPECT(saw == 1, name, "client did not send its ship model once");
        EXPECT(CoopSession_Ships(c)->model[2] == 5, name, "client own ship model not shown at once");
        from = t.sentCount;
        CoopSession_SetShipModel(c, 5);
        for (i = 0; i < 3; i++) {
            Drain(c, SCRIPT_T0 + 5 + i, &side);
        }
        EXPECT(Ship_SentTo(&t, from, 0) == 0, name, "the client sent the same ship model again");
        from = t.sentCount;
        CoopSession_SetShipModel(c, COOP_SHIP_MODEL_ARWING);
        for (i = 0; i < 3; i++) {
            Drain(c, SCRIPT_T0 + 8 + i, &side);
        }
        one[3] = COOP_SHIP_MODEL_ARWING;
        saw = 0;
        for (i = from; i < t.sentCount; i++) {
            if (t.sent[i].peer == 0 && t.sent[i].msgId == COOP_MSG_SESSION_SHIP) {
                EXPECT(t.sent[i].size == COOP_SESSION_SHIP_ONE_SIZE &&
                           memcmp(t.sent[i].data, one, COOP_SESSION_SHIP_ONE_SIZE) == 0,
                       name, "client Arwing reset message wrong");
                saw++;
            }
        }
        EXPECT(saw == 1, name, "client did not send the Arwing reset once");

        // The host's list carries a model per slot: other seats take it, our own seat keeps our pick.
        list[0] = 1;
        list[1] = 4;
        list[2] = 4;
        list[3] = 0;
        list[4] = 0;
        list[5] = 2;
        list[6] = 3;
        list[7] = 0;
        list[8] = 2;
        list[9] = 3;
        list[10] = 5;
        list[11] = 1;
        Script_Message(&t, 0, COOP_MSG_SESSION_SHIP, list, COOP_SESSION_SHIP_LIST_SIZE);
        Drain(c, SCRIPT_T0 + 12, &side);
        EXPECT(CoopSession_Ships(c)->model[0] == 2 && CoopSession_Ships(c)->model[1] == 3 &&
                   CoopSession_Ships(c)->model[2] == COOP_SHIP_MODEL_ARWING &&
                   CoopSession_Ships(c)->model[3] == 1,
               name, "client did not take the host ship models or keep its own");
        CoopSession_SetShipModel(c, 6);
        Drain(c, SCRIPT_T0 + 13, &side);
        Drain(c, SCRIPT_T0 + 14, &side);
        EXPECT(CoopSession_Ships(c)->model[2] == 6, name, "client own ship model not shown after the host list");
        list[8] = (uint8_t) COOP_SHIP_MODEL_COUNT;
        {
            uint32_t disc = t.disconnects[0];

            Script_Message(&t, 0, COOP_MSG_SESSION_SHIP, list, COOP_SESSION_SHIP_LIST_SIZE);
            Drain(c, SCRIPT_T0 + 15, &side);
            EXPECT(side.ended == 1 && side.end == COOP_SESSION_END_BAD_MESSAGE && t.disconnects[0] == disc + 1,
                   name, "a bad host ship model list did not end the session");
        }
        CoopSession_Close(c);
        c = Script_Joined(&t, &side, &id, 2);
        {
            uint32_t disc;

            memset(list, 0, sizeof(list));
            list[9] = (uint8_t) COOP_SHIP_MODEL_COUNT;
            disc = t.disconnects[0];
            Script_Message(&t, 0, COOP_MSG_SESSION_SHIP, list, COOP_SESSION_SHIP_LIST_SIZE - 4);
            Drain(c, SCRIPT_T0 + 2, &side);
            EXPECT(side.ended == 1 && side.end == COOP_SESSION_END_BAD_MESSAGE && t.disconnects[0] == disc + 1,
                   name, "a 32-byte host ship list did not end the session");
        }
        CoopSession_Close(c);
    }
}

// Follow-up item 5: private room join code. HELLO carries it, a wrong code is refused with its own bit before room
// state is checked, an open host takes any code, and a client sends its code in its hello.
static void Script_JoinCode(void) {
    const char* name = "join_code";
    CoopIdentity a;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    Side side;
    CoopSession* s;
    CoopSession* c;
    char clean[COOP_SESSION_JOIN_CODE_LEN + 1];

    Id_Default(&a);
    EXPECT(CoopSession_CleanJoinCode("ab-12 34", clean) && strcmp(clean, "AB1234") == 0, name,
           "join code was not cleaned");
    EXPECT(CoopSession_CleanJoinCode("", clean) && clean[0] == '\0', name, "an empty join code is not open");
    EXPECT(!CoopSession_CleanJoinCode("ABC!D", clean) && !CoopSession_CleanJoinCode("123456789", clean),
           name, "a bad join code was accepted");

    s = Script_Host(&t, sides, &a);
    EXPECT(CoopSession_SetJoinCode(s, "abc-2345"), name, "the host could not set a join code");
    EXPECT(strcmp(CoopSession_JoinCode(s), "ABC2345") == 0, name, "the host join code is not normalized");
    Script_Connected(&t, 0);
    Script_Hello(&t, 0, &a);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[0].refused == 1 && sides[0].joined == 0, name, "a hello without the code was let in");
    EXPECT(sides[0].diff == COOP_SESSION_REFUSE_JOIN_CODE, name, "the refusal does not name the join code");
    EXPECT(strstr(sides[0].text, "join code") != NULL, name, "the join code refusal text is wrong");
    CoopSession_Close(s);

    s = Script_Host(&t, sides, &a);
    CoopSession_SetJoinCode(s, "ABC2345");
    Script_Connected(&t, 0);
    Script_HelloCode(&t, 0, &a, 0, "ABC2346");
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[0].refused == 1 && sides[0].diff == COOP_SESSION_REFUSE_JOIN_CODE, name,
           "a wrong code was let in");
    CoopSession_Close(s);

    s = Script_Host(&t, sides, &a);
    CoopSession_SetJoinCode(s, "ABC2345");
    Script_Connected(&t, 0);
    Script_HelloCode(&t, 0, &a, 0, "ABC2345");
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[0].joined == 1 && sides[0].playerIndex == 1, name, "the right code was refused");
    // A public host takes any code, and clearing a join code opens the room.
    CoopSession_SetJoinCode(s, "");
    Script_Connected(&t, 1);
    Script_HelloCode(&t, 1, &a, 0, "ZZZZ");
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[1].joined == 1 && sides[1].playerIndex == 2, name, "an open room refused a hello with a code");
    CoopSession_Close(s);

    // Client: the join code goes into its hello, and a join code refusal is readable.
    Script_Init(&t);
    memset(&side, 0, sizeof(side));
    c = CoopSession_Join(&t.base, &a, SCRIPT_T0);
    EXPECT(CoopSession_SetJoinCode(c, "abc-2345"), name, "the client could not set a join code");
    Script_Connected(&t, 0);
    Drain(c, SCRIPT_T0, &side);
    EXPECT(t.sentCount == 1 && t.sent[0].msgId == COOP_MSG_SESSION_HELLO && t.sent[0].size > TEST_HELLO_HEAD,
           name, "the client hello is wrong");
    EXPECT(t.sent[0].data[1] == 'A' && memcmp(t.sent[0].data + 1, "ABC2345\0", 8) == 0, name,
           "the client join code is not in the hello");
    Script_Refuse(&t, &a, COOP_SESSION_REFUSE_JOIN_CODE);
    Drain(c, SCRIPT_T0 + 1, &side);
    EXPECT(side.refused == 1 && side.diff == COOP_SESSION_REFUSE_JOIN_CODE && strstr(side.text, "join code") != NULL,
           name, "the join code refusal text was not shown");
    CoopSession_Close(c);
}

// Follow-up item 1: a live spectator joins with flags bit 1, takes no seat or wingman, may join after the start, gets
// the save and level start, and leaves without a recovery.
static void Script_Spectator(void) {
    const char* name = "spectator";
    CoopIdentity a;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    Side side;
    CoopSession* s;
    CoopSession* c;
    CoopLevelStart start;
    const ScriptSent* m;
    uint8_t bytes[LEVEL_BYTES];
    uint32_t from;

    Id_Default(&a);
    s = Script_Host(&t, sides, &a);
    Script_Connected(&t, 0);
    Script_HelloFlags(&t, 0, &a, 2);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[0].joined == 1 && sides[0].seatCount == 0 && sides[0].playerIndex == 0, name,
           "the host did not take the spectator without a seat");
    m = Last_Sent(&t, COOP_MSG_SESSION_WELCOME);
    EXPECT(m != NULL && m->peer == 0 && m->data[0] == 0 && m->data[9] == 0, name,
           "the spectator welcome is not 0, 0");
    EXPECT(CoopSession_PeerIsSpectator(s, 0) && CoopSession_PeerSeatCount(s, 0) == 0, name,
           "the host does not know the peer is a spectator");
    EXPECT(CoopSession_Roster(s)->character[1] == COOP_CHARACTER_NO_PLAYER, name,
           "a spectator took a player slot");
    // Both flag bits together are malformed.
    Script_Connected(&t, 1);
    Script_HelloFlags(&t, 1, &a, 3);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[1].refused == 1 && sides[1].diff == COOP_SESSION_REFUSE_MALFORMED, name,
           "spectator plus pair was not refused as malformed");
    // A player joins after a spectator, then the level starts: the spectator gets the save and the level start.
    Script_Connected(&t, 1);
    Script_Hello(&t, 1, &a);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[1].joined == 1 && sides[1].playerIndex == 1 && !CoopSession_PeerIsSpectator(s, 1), name,
           "the player after a spectator did not get slot 1");
    EXPECT(CoopSession_HostPickSeat(s, 1, COOP_CHARACTER_FALCO), name, "the host seat pick failed");
    memset(&start, 0, sizeof(start));
    Level_Fill(&start, TEST_LEVEL, TEST_PHASE);
    start.level = TEST_LEVEL;
    from = t.sentCount;
    EXPECT(CoopSession_StartLevel(s, &start), name, "the host could not start with a spectator");
    Drain(s, SCRIPT_T0, sides);
    Level_Bytes(bytes, TEST_LEVEL, TEST_PHASE, COOP_CHARACTER_FOX, COOP_CHARACTER_FALCO, COOP_CHARACTER_NO_PLAYER,
                COOP_CHARACTER_NO_PLAYER);
    Expect_LevelTo(name, &t, from, 0, bytes);
    // A spectator leaving in a level clears no seat and starts no recovery.
    Script_Gone(&t, 0, COOP_NET_END_CLOSED);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[0].left == 1 && sides[0].recovers == 0 && !CoopSession_Recovering(s), name,
           "a spectator leaving started a recovery");
    EXPECT(CoopSession_Roster(s)->character[1] == COOP_CHARACTER_FALCO, name,
           "a spectator leaving cleared a player seat");
    CoopSession_Close(s);

    // Client side.
    Script_Init(&t);
    memset(&side, 0, sizeof(side));
    c = CoopSession_JoinSpectator(&t.base, &a, SCRIPT_T0);
    Script_Connected(&t, 0);
    Drain(c, SCRIPT_T0, &side);
    EXPECT(CoopSession_IsSpectator(c) && CoopSession_Self(c) == -1 && CoopSession_SelfCount(c) == 0, name,
           "the client session is not a spectator");
    Expect_Sent(name, &t, 0, COOP_MSG_SESSION_HELLO, TEST_HELLO_HEAD, &a);
    EXPECT(t.sent[0].data[0] == 2, name, "the spectator hello has no spectator flag");
    Script_Welcome(&t, &a, 0);
    Drain(c, SCRIPT_T0 + 1, &side);
    EXPECT(side.joined == 1 && side.seatCount == 0 && CoopSession_SelfSeat(c, 0) == -1 &&
               !CoopSession_IsSelf(c, 0) && !CoopSession_Pick(c, COOP_CHARACTER_FALCO),
           name, "the spectator client took a seat or could pick");
    Script_RosterMsg(&t, FOX, FALCO, NO_PLAYER, NO_PLAYER);
    Drain(c, SCRIPT_T0 + 1, &side);
    EXPECT(side.rosters == 1 && CoopSession_Roster(c) != NULL && CoopSession_Roster(c)->character[1] == FALCO, name,
           "the spectator refused the roster");
    Script_SaveMsg(&t);
    Level_Bytes(bytes, TEST_LEVEL, TEST_PHASE, FOX, FALCO, NO_PLAYER, NO_PLAYER);
    Script_Message(&t, 0, COOP_MSG_SESSION_LEVEL_START, bytes, LEVEL_BYTES);
    Drain(c, SCRIPT_T0 + 1, &side);
    Expect_Level(name, &side, TEST_LEVEL, TEST_PHASE, FOX, FALCO, NO_PLAYER, NO_PLAYER);
    CoopSession_Close(c);
}

// Follow-up item 11: each seat has its own ship color scheme. A split-screen pair sends one scheme per seat, and the
// host holds each seat separately; a client pair sends both seats and shows the host's list, keeping its own.
static void Script_SeatShips(void) {
    const char* name = "seat_ships";
    CoopIdentity id;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    CoopSession* s;
    uint8_t msg[COOP_SESSION_SHIP_ONE_SIZE] = { 0 };
    uint8_t list[COOP_SESSION_SHIP_LIST_SIZE] = { 0, 2, 3, 0, 0, 0, 0, 0, 1, 2, 3, 4 };
    uint32_t from, i;
    int saw1 = 0, saw2 = 0;

    Id_Default(&id);
    s = Script_Host(&t, sides, &id);
    Script_Connected(&t, 0);
    Script_HelloFlags(&t, 0, &id, 1);
    Drain(s, SCRIPT_T0, sides);
    msg[0] = 1;
    msg[1] = 2;
    msg[2] = 0;
    msg[3] = 5;
    Script_Message(&t, 0, COOP_MSG_SESSION_SHIP, msg, COOP_SESSION_SHIP_ONE_SIZE);
    for (i = 0; i < 2; i++) {
        Drain(s, SCRIPT_T0, sides);
    }
    EXPECT(CoopSession_Ships(s)->scheme[1] == 2 && CoopSession_Ships(s)->scheme[2] == 0, name,
           "the first pair seat's scheme was not held alone");
    EXPECT(CoopSession_Ships(s)->model[1] == 5 && CoopSession_Ships(s)->model[2] == 0, name,
           "the first pair seat's ship model was not held alone");
    msg[0] = 2;
    msg[1] = 3;
    msg[2] = 0;
    msg[3] = 6;
    Script_Message(&t, 0, COOP_MSG_SESSION_SHIP, msg, COOP_SESSION_SHIP_ONE_SIZE);
    for (i = 0; i < 2; i++) {
        Drain(s, SCRIPT_T0, sides);
    }
    EXPECT(CoopSession_Ships(s)->scheme[1] == 2 && CoopSession_Ships(s)->scheme[2] == 3, name,
           "the second pair seat's scheme overwrote or missed its own");
    EXPECT(CoopSession_Ships(s)->model[1] == 5 && CoopSession_Ships(s)->model[2] == 6, name,
           "the second pair seat's ship model overwrote or missed its own");
    CoopSession_Close(s);

    {
        Side side;
        CoopSession* c = Script_ClientPair(&t, &side, &id);

        Script_WelcomePair(&t, &id, 1, 2);
        Drain(c, SCRIPT_T0, &side);
        EXPECT(side.joined == 1 && side.seatCount == 2, name, "the pair client did not join");
        from = t.sentCount;
        CoopSession_SetSeatShip(c, 0, 2);
        Drain(c, SCRIPT_T0 + 1, &side);
        CoopSession_SetSeatShip(c, 1, 3);
        Drain(c, SCRIPT_T0 + 2, &side);
        CoopSession_SetSeatShipModel(c, 0, 5);
        Drain(c, SCRIPT_T0 + 3, &side);
        CoopSession_SetSeatShipModel(c, 1, 6);
        Drain(c, SCRIPT_T0 + 4, &side);
        for (i = from; i < t.sentCount; i++) {
            if (t.sent[i].peer == 0 && t.sent[i].msgId == COOP_MSG_SESSION_SHIP && t.sent[i].size == COOP_SESSION_SHIP_ONE_SIZE) {
                if (t.sent[i].data[0] == 1 && t.sent[i].data[1] == 2 && t.sent[i].data[2] == 0 && t.sent[i].data[3] == 5) {
                    saw1++;
                }
                if (t.sent[i].data[0] == 2 && t.sent[i].data[1] == 3 && t.sent[i].data[2] == 0 && t.sent[i].data[3] == 6) {
                    saw2++;
                }
            }
        }
        EXPECT(saw1 == 1 && saw2 == 1, name, "the pair client did not send one scheme and model per seat");
        EXPECT(CoopSession_Ships(c)->scheme[1] == 2 && CoopSession_Ships(c)->scheme[2] == 3, name,
               "the pair client did not show both of its schemes");
        EXPECT(CoopSession_Ships(c)->model[1] == 5 && CoopSession_Ships(c)->model[2] == 6, name,
               "the pair client did not show both of its ship models");
        Script_Message(&t, 0, COOP_MSG_SESSION_SHIP, list, COOP_SESSION_SHIP_LIST_SIZE);
        Drain(c, SCRIPT_T0 + 5, &side);
        EXPECT(CoopSession_Ships(c)->scheme[1] == 2 && CoopSession_Ships(c)->scheme[2] == 3, name,
               "the host's list changed the pair client's own schemes");
        EXPECT(CoopSession_Ships(c)->model[0] == 1 && CoopSession_Ships(c)->model[1] == 5 &&
                   CoopSession_Ships(c)->model[2] == 6 && CoopSession_Ships(c)->model[3] == 4,
               name, "the host's list changed the pair client's own ship models or missed the other seats");
        CoopSession_Close(c);
    }
}

// Follow-up item 8: a local split-screen pair joins as one client: two explicit seats, two picks, two wingmen, removal
// and rejoin of both seats together.
static void Script_HostPair(void) {
    const char* name = "host_pair";
    CoopIdentity a;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    CoopSession* s;
    const ScriptSent* m;
    CoopLevelStart want;

    Id_Default(&a);
    s = Script_Host(&t, sides, &a);
    CoopSession_SetId(s, TEST_ID);
    Script_Connected(&t, 0);
    Script_HelloFlags(&t, 0, &a, 1);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[0].joined == 1 && sides[0].playerIndex == 1 && sides[0].seatCount == 2, name,
           "the pair did not join with two seats");
    m = Last_Sent(&t, COOP_MSG_SESSION_WELCOME);
    EXPECT(m != NULL && m->data[0] == 1 && m->data[9] == 2, name, "the welcome does not name both seats");
    Expect_Roster(name, CoopSession_Roster(s), FOX, UNPICKED, UNPICKED, NO_PLAYER);
    EXPECT(CoopSession_PeerSeatCount(s, 0) == 2 && CoopSession_PeerSeat(s, 0, 0) == 1 && CoopSession_PeerSeat(s, 0, 1) == 2,
           name, "the pair seats are wrong");
    EXPECT(CoopSession_PeerPlayer(s, 0) == 1 && CoopSession_PlayerPeer(s, 1) == 0 && CoopSession_PlayerPeer(s, 2) == 0 &&
               CoopSession_PlayerPeer(s, 3) < 0,
           name, "the seat to peer mapping is wrong");
    EXPECT(CoopSession_SelfCount(s) == 1 && CoopSession_SelfSeat(s, 0) == 0 && CoopSession_SelfSeat(s, 1) < 0 &&
               CoopSession_IsSelf(s, 0) && !CoopSession_IsSelf(s, 1),
           name, "the host self seats are wrong");
    EXPECT(!CoopSession_CanStart(s), name, "the level could start before the pair picked");

    Script_PickSeat(&t, 0, 1, FALCO);
    Drain(s, SCRIPT_T0, sides);
    Expect_Roster(name, CoopSession_Roster(s), FOX, FALCO, UNPICKED, NO_PLAYER);
    Script_PickSeat(&t, 0, 2, SLIPPY);
    Drain(s, SCRIPT_T0, sides);
    Expect_Roster(name, CoopSession_Roster(s), FOX, FALCO, SLIPPY, NO_PLAYER);
    EXPECT(CoopSession_CanStart(s), name, "the level could not start after both picked");

    // A second pair is refused while the room has no two free seats.
    Script_Connected(&t, 1);
    Script_Hello(&t, 1, &a);
    Drain(s, SCRIPT_T0, sides);
    Expect_Roster(name, CoopSession_Roster(s), FOX, FALCO, SLIPPY, UNPICKED);
    Script_Connected(&t, 2);
    Script_HelloFlags(&t, 2, &a, 1);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[2].refused == 1 && (sides[2].diff & COOP_SESSION_REFUSE_FULL) != 0, name,
           "a pair joined a full room");
    CoopSession_Close(s);

    // Removing one seat of a pair removes both seats and the peer.
    s = Script_Host(&t, sides, &a);
    Script_Connected(&t, 0);
    Script_HelloFlags(&t, 0, &a, 1);
    Drain(s, SCRIPT_T0, sides);
    Script_PickSeat(&t, 0, 1, FALCO);
    Script_PickSeat(&t, 0, 2, SLIPPY);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(CoopSession_RemovePlayer(s, 2, SCRIPT_T0), name, "a pair seat could not be removed");
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[0].left == 1 && sides[0].end == COOP_SESSION_END_REMOVED, name,
           "removing one seat did not remove the pair");
    Expect_Roster(name, CoopSession_Roster(s), FOX, NO_PLAYER, NO_PLAYER, NO_PLAYER);
    EXPECT(Last_Sent(&t, COOP_MSG_SESSION_REMOVE)->peer == 0, name, "the pair was not sent SESSION_REMOVE");
    CoopSession_Close(s);

    // A late pair takes the first two free wingmen.
    s = Script_Host(&t, sides, &a);
    CoopSession_SetId(s, TEST_ID);
    CoopSession_SetLateJoin(s, true);
    Script_Connected(&t, 0);
    Script_Hello(&t, 0, &a);
    Drain(s, SCRIPT_T0, sides);
    Script_Pick(&t, 0, FALCO);
    Drain(s, SCRIPT_T0, sides);
    Level_Fill(&want, TEST_LEVEL, TEST_PHASE);
    EXPECT(CoopSession_StartLevel(s, &want), name, "no start");
    Drain(s, SCRIPT_T0, sides);
    Script_Connected(&t, 1);
    Script_HelloFlags(&t, 1, &a, 1);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[1].joined == 1 && sides[1].seatCount == 2 && sides[1].playerIndex == 2, name,
           "the late pair joined with the wrong seats");
    Expect_Roster(name, CoopSession_Roster(s), FOX, FALCO, SLIPPY, PEPPY);
    m = Last_Sent(&t, COOP_MSG_SESSION_WELCOME);
    EXPECT(m != NULL && m->data[0] == 2 && m->data[9] == 3, name, "the late welcome does not name both seats");
    CoopSession_Close(s);

    // Both seats are kept away together and come back together with the same seats.
    s = Script_Host(&t, sides, &a);
    CoopSession_SetId(s, TEST_ID);
    Script_Connected(&t, 0);
    Script_HelloFlags(&t, 0, &a, 1);
    Drain(s, SCRIPT_T0, sides);
    Script_PickSeat(&t, 0, 1, FALCO);
    Script_PickSeat(&t, 0, 2, SLIPPY);
    Drain(s, SCRIPT_T0, sides);
    Level_Fill(&want, TEST_LEVEL, TEST_PHASE);
    EXPECT(CoopSession_StartLevel(s, &want), name, "no start");
    Drain(s, SCRIPT_T0, sides);
    Script_Gone(&t, 0, COOP_NET_END_TIMEOUT);
    Drain(s, SCRIPT_T0 + 10, sides);
    EXPECT(sides[0].left == 1 && sides[0].leftAway == 1 && CoopSession_IsAway(s, 1) && CoopSession_IsAway(s, 2), name,
           "both pair seats were not kept away");
    Script_Connected(&t, 1);
    Script_RejoinMsgPair(&t, 1, TEST_ID, FALCO, SLIPPY, &a);
    Drain(s, SCRIPT_T0 + 100, sides);
    Drain(s, SCRIPT_T0 + 100, sides);
    EXPECT(sides[1].joined == 1 && sides[1].rejoined == 1 && sides[1].playerIndex == 1 && sides[1].seatCount == 2,
           name, "the pair did not come back with its seats");
    m = Last_Sent(&t, COOP_MSG_SESSION_WELCOME);
    EXPECT(m != NULL && m->peer == 1 && m->data[0] == 1 && m->data[9] == 2, name,
           "the rejoin welcome does not name both seats");
    Expect_Roster(name, CoopSession_Roster(s), FOX, FALCO, SLIPPY, NO_PLAYER);
    EXPECT(CoopSession_PeerSeatCount(s, 1) == 2 && CoopSession_PlayerPeer(s, 1) == 1 && !CoopSession_IsAway(s, 1) &&
               !CoopSession_IsAway(s, 2),
           name, "the pair is not back in both seats");
    CoopSession_Close(s);
}

// Follow-up item 8: a client that joins as a pair receives two seats, picks for each of them and comes back with both.
static void Script_TestClientPair(void) {
    const char* name = "client_pair";
    CoopIdentity a;
    CoopIdentity got;
    Script t;
    Side side;
    CoopSession* s;
    const ScriptSent* m;
    uint8_t buf[COOP_NET_MAX_MESSAGE];

    Id_Default(&a);
    s = Script_ClientPair(&t, &side, &a);
    m = Last_Sent(&t, COOP_MSG_SESSION_HELLO);
    EXPECT(m != NULL && m->data[0] == 1 && t.sentCount == 1, name, "the pair hello has no pair flag");
    Expect_Sent(name, &t, 0, COOP_MSG_SESSION_HELLO, TEST_HELLO_HEAD, &a);
    Script_WelcomePair(&t, &a, 1, 2);
    Drain(s, SCRIPT_T0 + 1, &side);
    EXPECT(side.joined == 1 && side.playerIndex == 1 && side.seatCount == 2 && CoopSession_Self(s) == 1, name,
           "the pair client did not take both seats");
    EXPECT(CoopSession_SelfCount(s) == 2 && CoopSession_SelfSeat(s, 0) == 1 && CoopSession_SelfSeat(s, 1) == 2 &&
               CoopSession_IsSelf(s, 1) && CoopSession_IsSelf(s, 2) && !CoopSession_IsSelf(s, 3),
           name, "the pair client self seats are wrong");
    EXPECT(CoopSession_PickSeat(s, 1, FALCO), name, "the first seat could not pick");
    m = Last_Sent(&t, COOP_MSG_SESSION_PICK);
    EXPECT(m != NULL && m->size == 2 && m->data[0] == 1 && m->data[1] == FALCO, name,
           "the first seat's pick is wrong");
    EXPECT(CoopSession_PickSeat(s, 2, SLIPPY), name, "the second seat could not pick");
    m = Last_Sent(&t, COOP_MSG_SESSION_PICK);
    EXPECT(m != NULL && m->size == 2 && m->data[0] == 2 && m->data[1] == SLIPPY, name,
           "the second seat's pick is wrong");
    EXPECT(!CoopSession_PickSeat(s, 3, PEPPY), name, "a seat the pair does not own could pick");
    Script_RosterMsg(&t, FOX, FALCO, NO_PLAYER, NO_PLAYER);
    Drain(s, SCRIPT_T0 + 1, &side);
    EXPECT(side.ended == 1 && side.end == COOP_SESSION_END_BAD_MESSAGE, name,
           "a roster without the pair's second seat was taken");
    CoopSession_Close(s);

    // A single welcome is not a pair welcome, and neither is a pair welcome for a single client.
    s = Script_ClientPair(&t, &side, &a);
    Script_Welcome(&t, &a, 1);
    Drain(s, SCRIPT_T0 + 1, &side);
    EXPECT(side.ended == 1 && side.end == COOP_SESSION_END_BAD_MESSAGE, name,
           "a pair client took a single-seat welcome");
    CoopSession_Close(s);
    s = Script_Client(&t, &side, &a);
    Script_WelcomePair(&t, &a, 1, 2);
    Drain(s, SCRIPT_T0 + 1, &side);
    EXPECT(side.ended == 1 && side.end == COOP_SESSION_END_BAD_MESSAGE, name,
           "a single client took a pair welcome");
    CoopSession_Close(s);

    // Coming back as a pair sends both characters and takes both seats.
    sWireId = TEST_ID;
    Script_Init(&t);
    memset(&side, 0, sizeof(side));
    s = CoopSession_RejoinPair(&t.base, &a, SCRIPT_T0, TEST_ID, SLIPPY, PEPPY);
    Script_Connected(&t, 0);
    Drain(s, SCRIPT_T0, &side);
    m = Last_Sent(&t, COOP_MSG_SESSION_REJOIN);
    EXPECT(m != NULL && m->size > 10 && m->data[8] == SLIPPY && m->data[9] == PEPPY, name,
           "the pair rejoin does not carry both characters");
    EXPECT(CoopIdentity_Read(&got, m->data + 10, (uint16_t) (m->size - 10)) == m->size - 10 &&
               CoopIdentity_Compare(&got, &a) == 0,
           name, "the pair rejoin does not carry the identity");
    Script_WelcomePair(&t, &a, 2, 3);
    Drain(s, SCRIPT_T0 + 1, &side);
    EXPECT(side.joined == 1 && side.rejoined == 1 && side.seatCount == 2 && side.playerIndex == 2 &&
               CoopSession_SelfSeat(s, 0) == 2 && CoopSession_SelfSeat(s, 1) == 3,
           name, "the pair client did not come back into both seats");
    (void) buf;
    CoopSession_Close(s);
    sWireId = 0;
}

// ---- Follow-up items 6 and 9: room state, pair partners and per-seat identity ----

static void Room_Bytes(uint8_t* out, const uint8_t* ready, const uint8_t* partner, uint8_t flags) {
    memcpy(out, ready, COOP_SESSION_PLAYERS);
    memcpy(out + COOP_SESSION_PLAYERS, partner, COOP_SESSION_PLAYERS);
    out[COOP_SESSION_PLAYERS * 2] = flags;
}

// Since from, peer got exactly one room state, on the reliable lane, with the bytes want.
static void Expect_RoomState(const char* test, const Script* t, uint32_t from, int peer, const uint8_t* want) {
    uint32_t n = 0, i;

    for (i = from; i < t->sentCount; i++) {
        const ScriptSent* m = &t->sent[i];

        if (m->peer != peer || m->msgId != COOP_MSG_SESSION_READY) {
            continue;
        }
        EXPECT(m->lane == COOP_NET_RELIABLE, test, "room state on the unreliable lane");
        EXPECT(m->size == COOP_SESSION_PLAYERS * 2 + 1 && memcmp(m->data, want, m->size) == 0, test,
               "room state wrong");
        n++;
    }
    EXPECT(n == 1, test, "a peer did not get the room state exactly once");
}

// Since from, peer got seat's name as many times as it should.
static void Expect_OwnName(const char* test, const Script* t, uint32_t from, int peer, uint8_t seat, const char* name,
                           uint32_t times) {
    uint8_t want[64];
    uint16_t size = Wire_Names(want, seat, 1, &name);
    uint32_t n = 0, i;

    for (i = from; i < t->sentCount; i++) {
        const ScriptSent* m = &t->sent[i];

        if (m->peer != peer || m->msgId != COOP_MSG_SESSION_NAME) {
            continue;
        }
        EXPECT(m->lane == COOP_NET_RELIABLE, test, "a name on the unreliable lane");
        if (m->size == size && memcmp(m->data, want, size) == 0) {
            n++;
        }
    }
    EXPECT(n == times, test, "a seat's name was not sent as often as it should");
}

// A bad ready message from peer 1, which owns seat 2, ends that client and only that one.
static void Expect_BadReady(const char* test, const uint8_t* data, uint16_t size) {
    CoopIdentity a;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    CoopSession* s;

    Id_Default(&a);
    s = Script_HostWith(&t, sides, &a, 2);
    Script_Message(&t, 1, COOP_MSG_SESSION_READY, data, size);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[1].left == 1 && sides[1].end == COOP_SESSION_END_BAD_MESSAGE, test,
           "a ready message that cannot be read did not end the client");
    EXPECT(t.disconnects[1] == 1 && t.disconnects[0] == 0, test, "the wrong peer was dropped");
    EXPECT(CoopSession_PeerIdentity(s, 1) == NULL, test, "a dropped client counts as joined");
    EXPECT(!CoopSession_Ready(s, 2), test, "a bad ready message set the flag");
    CoopSession_Close(s);
}

// A bad ready message from a split-screen pair, which owns seats 1 and 2, ends that client.
static void Expect_BadReadyPair(const char* test, const uint8_t* data, uint16_t size) {
    CoopIdentity a;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    CoopSession* s;

    Id_Default(&a);
    s = Script_Host(&t, sides, &a);
    Script_Connected(&t, 0);
    Script_HelloFlags(&t, 0, &a, 1);
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    Script_Message(&t, 0, COOP_MSG_SESSION_READY, data, size);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[0].left == 1 && sides[0].end == COOP_SESSION_END_BAD_MESSAGE, test,
           "a broken pair ready message did not end the client");
    EXPECT(t.disconnects[0] == 1, test, "the pair client did not leave once");
    EXPECT(!CoopSession_Ready(s, 1) && !CoopSession_Ready(s, 2), test, "a bad ready message set a pair flag");
    CoopSession_Close(s);
}

// Host room state: ready check, ready flags, pair partner bytes, and malformed ready messages.
static void Script_HostRoom(void) {
    const char* name = "host_room";
    CoopIdentity a;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    CoopSession* s;
    uint8_t readyMsg[COOP_SESSION_PLAYERS];
    uint8_t want[COOP_SESSION_PLAYERS * 2 + 1];
    const uint8_t r0[COOP_SESSION_PLAYERS] = { 1, 0, 0, 0 };
    const uint8_t pNone[COOP_SESSION_PLAYERS] = { 0xFF, 0xFF, 0xFF, 0xFF };
    const uint8_t pPair[COOP_SESSION_PLAYERS] = { 0xFF, 2, 1, 0xFF };
    CoopLevelStart wantLevel;
    uint32_t sent;

    Id_Default(&a);

    // A plain room sends no room state, and the host is always ready.
    s = Script_Host(&t, sides, &a);
    EXPECT(!CoopSession_ReadyCheck(s) && CoopSession_Ready(s, 0), name, "host room state defaults are wrong");
    EXPECT(!CoopSession_SetReadyCheck(NULL, true) && !CoopSession_SetReady(NULL, false), name,
           "a null session took a room setting");
    EXPECT(CoopSession_SetReady(s, false) && CoopSession_Ready(s, 0), name, "the host ready flag was cleared");
    Script_Connected(&t, 0);
    Script_Hello(&t, 0, &a);
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(Sent_Since(&t, 0, COOP_MSG_SESSION_READY) == 0, name, "a plain room sent a room state");
    EXPECT(!CoopSession_Ready(s, 1) && !CoopSession_Ready(s, -1) &&
               !CoopSession_Ready(s, COOP_SESSION_PLAYERS),
           name, "a ready flag for a slot that is not a joined player");

    // Turning the ready check on sends the room state once to every joined client.
    sent = t.sentCount;
    EXPECT(CoopSession_SetReadyCheck(s, true) && CoopSession_ReadyCheck(s), name, "the ready check did not turn on");
    Drain(s, SCRIPT_T0, sides);
    Room_Bytes(want, r0, pNone, 1);
    Expect_RoomState(name, &t, sent, 0, want);

    // A client's ready flag is taken and shared; a repeat changes nothing.
    memset(readyMsg, 0, sizeof(readyMsg));
    readyMsg[1] = 1;
    sent = t.sentCount;
    Script_Message(&t, 0, COOP_MSG_SESSION_READY, readyMsg, sizeof(readyMsg));
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(CoopSession_Ready(s, 1) && !CoopSession_Ready(s, 2), name, "the client ready flag was not taken");
    {
        const uint8_t r1[COOP_SESSION_PLAYERS] = { 1, 1, 0, 0 };

        Room_Bytes(want, r1, pNone, 1);
        Expect_RoomState(name, &t, sent, 0, want);
    }
    sent = t.sentCount;
    Script_Message(&t, 0, COOP_MSG_SESSION_READY, readyMsg, sizeof(readyMsg));
    Drain(s, SCRIPT_T0, sides);
    EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_READY) == 0, name, "an unchanged ready flag went out again");

    // A cleared flag goes out; with nothing left to share and the ready check off, the host sends one clear.
    sent = t.sentCount;
    readyMsg[1] = 0;
    Script_Message(&t, 0, COOP_MSG_SESSION_READY, readyMsg, sizeof(readyMsg));
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(!CoopSession_Ready(s, 1), name, "the cleared ready flag was not taken");
    Room_Bytes(want, r0, pNone, 1);
    Expect_RoomState(name, &t, sent, 0, want);
    sent = t.sentCount;
    EXPECT(CoopSession_SetReadyCheck(s, false) && !CoopSession_ReadyCheck(s), name,
           "the ready check did not turn off");
    Drain(s, SCRIPT_T0, sides);
    Room_Bytes(want, r0, pNone, 0);
    Expect_RoomState(name, &t, sent, 0, want);
    sent = t.sentCount;
    Drain(s, SCRIPT_T0, sides);
    EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_READY) == 0, name, "the cleared room state repeated");
    CoopSession_Close(s);

    // A split-screen pair: its partner labels go to every client, and both seats ready together.
    s = Script_Host(&t, sides, &a);
    Script_Connected(&t, 0);
    Script_HelloFlags(&t, 0, &a, 1);
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(CoopSession_Partner(s, 1) == 2 && CoopSession_Partner(s, 2) == 1, name, "the pair partners are wrong");
    EXPECT(CoopSession_Partner(s, 0) == -1 && CoopSession_Partner(s, 3) == -1 &&
               CoopSession_Partner(s, -1) == -1 && CoopSession_Partner(s, COOP_SESSION_PLAYERS) == -1,
           name, "a partner for a slot that has none");
    Room_Bytes(want, r0, pPair, 0);
    Expect_RoomState(name, &t, 0, 0, want);
    sent = t.sentCount;
    Script_Connected(&t, 1);
    Script_Hello(&t, 1, &a);
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(CoopSession_Partner(s, 3) == -1, name, "a single client got a partner");
    Expect_RoomState(name, &t, sent, 1, want);
    sent = t.sentCount;
    {
        const uint8_t pairReady[COOP_SESSION_PLAYERS] = { 0, 1, 1, 0 };
        const uint8_t rPair[COOP_SESSION_PLAYERS] = { 1, 1, 1, 0 };

        Script_Message(&t, 0, COOP_MSG_SESSION_READY, pairReady, sizeof(pairReady));
        Drain(s, SCRIPT_T0, sides);
        Drain(s, SCRIPT_T0, sides);
        EXPECT(CoopSession_Ready(s, 1) && CoopSession_Ready(s, 2), name, "the pair ready flag was not taken");
        Room_Bytes(want, rPair, pPair, 0);
        Expect_RoomState(name, &t, sent, 0, want);
        Expect_RoomState(name, &t, sent, 1, want);
    }
    CoopSession_Close(s);

    // The pair's partner labels stay while its two seats are kept away in a level.
    s = Script_Host(&t, sides, &a);
    CoopSession_SetId(s, TEST_ID);
    Script_Connected(&t, 0);
    Script_HelloFlags(&t, 0, &a, 1);
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    Script_PickSeat(&t, 0, 1, FALCO);
    Script_PickSeat(&t, 0, 2, SLIPPY);
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    Level_Fill(&wantLevel, TEST_LEVEL, TEST_PHASE);
    EXPECT(CoopSession_StartLevel(s, &wantLevel), name, "no start for the pair");
    Drain(s, SCRIPT_T0, sides);
    Script_Gone(&t, 0, COOP_NET_END_TIMEOUT);
    Drain(s, SCRIPT_T0 + 10, sides);
    EXPECT(CoopSession_IsAway(s, 1) && CoopSession_IsAway(s, 2), name, "the pair seats were not kept away");
    EXPECT(CoopSession_Partner(s, 1) == 2 && CoopSession_Partner(s, 2) == 1, name,
           "an away pair lost its partner labels");
    CoopSession_Close(s);

    // Ready messages that cannot be read from a single-seat peer.
    {
        const uint8_t tooLong[COOP_SESSION_PLAYERS + 1] = { 0, 0, 0, 0, 0 };
        const uint8_t short3[3] = { 0, 0, 0 };
        const uint8_t value2[COOP_SESSION_PLAYERS] = { 0, 0, 2, 0 };
        const uint8_t hostFlag[COOP_SESSION_PLAYERS] = { 1, 0, 0, 0 };
        const uint8_t otherSeat[COOP_SESSION_PLAYERS] = { 0, 1, 0, 0 };
        const uint8_t freeSeat[COOP_SESSION_PLAYERS] = { 0, 0, 0, 1 };

        Expect_BadReady("ready_empty", NULL, 0);
        Expect_BadReady("ready_short", short3, sizeof(short3));
        Expect_BadReady("ready_long", tooLong, sizeof(tooLong));
        Expect_BadReady("ready_value_2", value2, sizeof(value2));
        Expect_BadReady("ready_host_flag", hostFlag, sizeof(hostFlag));
        Expect_BadReady("ready_other_seat", otherSeat, sizeof(otherSeat));
        Expect_BadReady("ready_free_seat", freeSeat, sizeof(freeSeat));
    }
    // And from a pair: its seats must agree, and unowned seats must be 0.
    {
        const uint8_t mismatchA[COOP_SESSION_PLAYERS] = { 0, 1, 0, 0 };
        const uint8_t mismatchB[COOP_SESSION_PLAYERS] = { 0, 0, 1, 0 };
        const uint8_t unowned[COOP_SESSION_PLAYERS] = { 0, 1, 1, 1 };
        const uint8_t hostSeat[COOP_SESSION_PLAYERS] = { 1, 1, 1, 0 };

        Expect_BadReadyPair("ready_pair_mismatch_a", mismatchA, sizeof(mismatchA));
        Expect_BadReadyPair("ready_pair_mismatch_b", mismatchB, sizeof(mismatchB));
        Expect_BadReadyPair("ready_pair_unowned_seat", unowned, sizeof(unowned));
        Expect_BadReadyPair("ready_pair_host_seat", hostSeat, sizeof(hostSeat));
    }
}

static void Expect_BadRoom(const char* test, const uint8_t* data, uint16_t size) {
    CoopIdentity a;
    Script t;
    Side side;
    CoopSession* s;

    Id_Default(&a);
    s = Script_Joined(&t, &side, &a, 1);
    Script_Message(&t, 0, COOP_MSG_SESSION_READY, data, size);
    Drain(s, SCRIPT_T0 + 2, &side);
    EXPECT(side.ended == 1 && side.end == COOP_SESSION_END_BAD_MESSAGE, test,
           "a room state that cannot be read did not end the client");
    EXPECT(t.disconnects[0] == 1, test, "the client did not leave once");
    EXPECT(!CoopSession_Ready(s, 0) && !CoopSession_Ready(s, 1) && CoopSession_Partner(s, 1) == -1, test,
           "a bad room state changed the room");
    CoopSession_Close(s);
}

// Client room state: own ready message, host room state, malformed room states.
static void Script_ClientRoom(void) {
    const char* name = "client_room";
    CoopIdentity a;
    Script t;
    Side side;
    CoopSession* s;
    const ScriptSent* m;
    const uint8_t none[COOP_SESSION_PLAYERS] = { 0xFF, 0xFF, 0xFF, 0xFF };
    const uint8_t rNone[COOP_SESSION_PLAYERS] = { 0, 0, 0, 0 };
    const uint8_t r0[COOP_SESSION_PLAYERS] = { 1, 0, 0, 0 };
    uint8_t state[COOP_SESSION_PLAYERS * 2 + 1];
    uint32_t sent;

    Id_Default(&a);

    // Room state before the welcome is out of place: dropped and counted, not taken.
    s = Script_Client(&t, &side, &a);
    Room_Bytes(state, rNone, none, 0);
    Script_Message(&t, 0, COOP_MSG_SESSION_READY, state, sizeof(state));
    Drain(s, SCRIPT_T0, &side);
    EXPECT(side.ended == 0 && CoopSession_Ignored(s) == 1 && t.sentCount == 1, name,
           "a room state before the welcome was taken or answered");
    CoopSession_Close(s);

    // A pair client that is ready before the welcome sends both seats' ready flag once let in.
    s = Script_ClientPair(&t, &side, &a);
    EXPECT(CoopSession_SetReady(s, true), name, "ready before the welcome was refused");
    Drain(s, SCRIPT_T0, &side);
    EXPECT(Sent_Since(&t, 0, COOP_MSG_SESSION_READY) == 0, name, "a client sent ready before the welcome");
    Script_WelcomePair(&t, &a, 1, 2);
    Drain(s, SCRIPT_T0 + 1, &side);
    EXPECT(side.joined == 1 && side.seatCount == 2 && CoopSession_SelfCount(s) == 2, name,
           "the pair client did not join");
    EXPECT(CoopSession_Partner(s, 1) == 2 && CoopSession_Partner(s, 2) == 1 && CoopSession_Partner(s, 0) == -1 &&
               CoopSession_Partner(s, 3) == -1,
           name, "the pair's own partners are wrong after the welcome");
    EXPECT(CoopSession_Ready(s, 1) && CoopSession_Ready(s, 2) && !CoopSession_Ready(s, 0) &&
               !CoopSession_Ready(s, 3),
           name, "the pair's own ready flags are wrong after the welcome");
    Drain(s, SCRIPT_T0 + 2, &side);
    m = Last_Sent(&t, COOP_MSG_SESSION_READY);
    EXPECT(m != NULL && m->peer == 0 && m->lane == COOP_NET_RELIABLE && m->size == COOP_SESSION_PLAYERS, name,
           "the pair ready message is wrong");
    {
        const uint8_t want[COOP_SESSION_PLAYERS] = { 0, 1, 1, 0 };

        EXPECT(m != NULL && memcmp(m->data, want, COOP_SESSION_PLAYERS) == 0, name,
               "the pair ready message does not name both seats");
    }
    EXPECT(Sent_Since(&t, 0, COOP_MSG_SESSION_READY) == 1, name, "the ready message did not go out once");
    Drain(s, SCRIPT_T0 + 3, &side);
    EXPECT(Sent_Since(&t, 0, COOP_MSG_SESSION_READY) == 1, name, "an unchanged ready message repeated");

    // Clearing ready clears both seats, and a full window keeps the message owed.
    sent = t.sentCount;
    EXPECT(CoopSession_SetReady(s, false), name, "the pair could not clear ready");
    EXPECT(!CoopSession_Ready(s, 1) && !CoopSession_Ready(s, 2), name, "clearing ready left a seat ready");
    t.failSends = 1;
    Drain(s, SCRIPT_T0 + 4, &side);
    EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_READY) == 0, name, "a failed ready send counted as sent");
    Drain(s, SCRIPT_T0 + 5, &side);
    m = Last_Sent(&t, COOP_MSG_SESSION_READY);
    {
        const uint8_t want[COOP_SESSION_PLAYERS] = { 0, 0, 0, 0 };

        EXPECT(m != NULL && m->peer == 0 && m->lane == COOP_NET_RELIABLE && m->size == COOP_SESSION_PLAYERS &&
                   memcmp(m->data, want, COOP_SESSION_PLAYERS) == 0,
               name, "a ready message held back by a full window was lost or wrong");
    }
    EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_READY) == 1, name, "the cleared ready message went out wrong");

    // The host's room state sets the ready flags, the pair labels and the ready check, and makes no event.
    {
        const uint8_t ready4[COOP_SESSION_PLAYERS] = { 1, 1, 1, 0 };
        const uint8_t partner4[COOP_SESSION_PLAYERS] = { 0xFF, 0xFF, 3, 2 };

        Room_Bytes(state, ready4, partner4, 1);
        Script_Message(&t, 0, COOP_MSG_SESSION_READY, state, sizeof(state));
        Drain(s, SCRIPT_T0 + 6, &side);
        EXPECT(CoopSession_Ready(s, 0) && CoopSession_Ready(s, 1) && CoopSession_Ready(s, 2) &&
                   !CoopSession_Ready(s, 3),
               name, "the host room state did not set the ready flags");
        EXPECT(CoopSession_Partner(s, 2) == 3 && CoopSession_Partner(s, 3) == 2 &&
                   CoopSession_Partner(s, 0) == -1 && CoopSession_Partner(s, 1) == -1,
               name, "the host room state did not set the partner labels");
        EXPECT(CoopSession_ReadyCheck(s), name, "the host room state did not set the ready check");
        EXPECT(side.ended == 0 && side.events == 1, name, "a room state made an event");
    }
    {
        const uint8_t clearPartner[COOP_SESSION_PLAYERS] = { 0xFF, 0xFF, 0xFF, 0xFF };

        Room_Bytes(state, r0, clearPartner, 0);
        Script_Message(&t, 0, COOP_MSG_SESSION_READY, state, sizeof(state));
        Drain(s, SCRIPT_T0 + 7, &side);
        EXPECT(!CoopSession_ReadyCheck(s) && !CoopSession_Ready(s, 1) && !CoopSession_Ready(s, 2) &&
                   CoopSession_Ready(s, 0),
               name, "a cleared room state did not clear the flags");
        EXPECT(CoopSession_Partner(s, 2) == -1 && CoopSession_Partner(s, 3) == -1, name,
               "a cleared room state kept the partner labels");
    }
    CoopSession_Close(s);

    // A client cannot get ready or set the ready check after the level start, nor set the host's check.
    s = Script_Joined(&t, &side, &a, 1);
    {
        uint8_t bytes[LEVEL_BYTES];

        Level_Bytes(bytes, TEST_LEVEL, TEST_PHASE, FOX, FALCO, NO_PLAYER, NO_PLAYER);
        Script_SaveMsg(&t);
        Script_Message(&t, 0, COOP_MSG_SESSION_LEVEL_START, bytes, sizeof(bytes));
        Drain(s, SCRIPT_T0 + 2, &side);
        EXPECT(side.levelStarts == 1, name, "no level");
    }
    EXPECT(!CoopSession_SetReady(s, true), name, "a client could get ready after the level start");
    EXPECT(!CoopSession_SetReadyCheck(s, true), name, "a client could set the ready check");
    EXPECT(!CoopSession_ReadyCheck(s), name, "a client had the ready check on without the host's state");
    CoopSession_Close(s);

    // Room states that cannot be read end the client.
    {
        const uint8_t readyBad[COOP_SESSION_PLAYERS] = { 1, 2, 0, 0 };
        const uint8_t readyHost0[COOP_SESSION_PLAYERS] = { 0, 0, 0, 0 };
        const uint8_t partnerSelf[COOP_SESSION_PLAYERS] = { 0xFF, 1, 0xFF, 0xFF };
        const uint8_t partnerHigh[COOP_SESSION_PLAYERS] = { 4, 0xFF, 0xFF, 0xFF };
        const uint8_t partnerFE[COOP_SESSION_PLAYERS] = { 0xFE, 0xFF, 0xFF, 0xFF };
        const uint8_t partnerHost[COOP_SESSION_PLAYERS] = { 2, 0xFF, 0, 0xFF };
        const uint8_t partnerAsym[COOP_SESSION_PLAYERS] = { 0xFF, 2, 3, 0xFF };
        const uint8_t hostPartner[COOP_SESSION_PLAYERS] = { 1, 0xFF, 0xFF, 0xFF };
        uint8_t shortState[COOP_SESSION_PLAYERS * 2];
        uint8_t longState[COOP_SESSION_PLAYERS * 2 + 2];

        memset(shortState, 0, sizeof(shortState));
        Room_Bytes(longState, r0, none, 0);
        longState[COOP_SESSION_PLAYERS * 2 + 1] = 0;
        Expect_BadRoom("room_empty", NULL, 0);
        Expect_BadRoom("room_short", shortState, sizeof(shortState));
        Expect_BadRoom("room_long", longState, sizeof(longState));
        Room_Bytes(state, readyBad, none, 0);
        Expect_BadRoom("room_ready_2", state, sizeof(state));
        Room_Bytes(state, readyHost0, none, 0);
        Expect_BadRoom("room_host_not_ready", state, sizeof(state));
        Room_Bytes(state, r0, partnerHost, 0);
        Expect_BadRoom("room_partner_host", state, sizeof(state));
        Room_Bytes(state, r0, partnerAsym, 0);
        Expect_BadRoom("room_partner_asymmetric", state, sizeof(state));
        Room_Bytes(state, r0, hostPartner, 0);
        Expect_BadRoom("room_host_partner", state, sizeof(state));
        Room_Bytes(state, r0, none, 2);
        Expect_BadRoom("room_flags_2", state, sizeof(state));
        Room_Bytes(state, rNone, partnerSelf, 0);
        Expect_BadRoom("room_partner_self", state, sizeof(state));
        Room_Bytes(state, rNone, partnerHigh, 0);
        Expect_BadRoom("room_partner_high", state, sizeof(state));
        Room_Bytes(state, rNone, partnerFE, 0);
        Expect_BadRoom("room_partner_fe", state, sizeof(state));
    }
}

// Host random pick: a free wingman for an unpicked client seat, and nothing else.
static void Script_HostPickSeat(void) {
    const char* name = "host_pick_seat";
    CoopIdentity a;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    Side side;
    CoopSession* s;
    CoopLevelStart want;

    Id_Default(&a);
    s = Script_HostWith(&t, sides, &a, 2);
    Expect_Roster(name, CoopSession_Roster(s), FOX, UNPICKED, UNPICKED, NO_PLAYER);
    EXPECT(!CoopSession_HostPickSeat(NULL, 1, FALCO), name, "a null session picked");
    EXPECT(!CoopSession_HostPickSeat(s, 0, FALCO), name, "a host seat was picked");
    EXPECT(!CoopSession_HostPickSeat(s, 1, FOX), name, "Fox was picked for a client");
    EXPECT(!CoopSession_HostPickSeat(s, 1, UNPICKED), name, "UNPICKED was picked");
    EXPECT(!CoopSession_HostPickSeat(s, 3, FALCO), name, "a free seat was picked");
    EXPECT(CoopSession_HostPickSeat(s, 1, FALCO), name, "a free wingman was not picked");
    Expect_Roster(name, CoopSession_Roster(s), FOX, FALCO, UNPICKED, NO_PLAYER);
    EXPECT(!CoopSession_HostPickSeat(s, 2, FALCO), name, "a character held already was picked again");
    EXPECT(!CoopSession_HostPickSeat(s, 1, SLIPPY), name, "a picked seat was picked again");
    EXPECT(CoopSession_HostPickSeat(s, 2, PEPPY), name, "a second seat was not picked");
    Expect_Roster(name, CoopSession_Roster(s), FOX, FALCO, PEPPY, NO_PLAYER);
    CoopSession_Close(s);

    // A client that holds a roster cannot pick for the host; after the level start nobody can.
    s = Script_Joined(&t, &side, &a, 1);
    Script_RosterMsg(&t, FOX, FALCO, UNPICKED, NO_PLAYER);
    Drain(s, SCRIPT_T0 + 2, &side);
    EXPECT(!CoopSession_HostPickSeat(s, 2, SLIPPY), name, "a client picked for the host");
    CoopSession_Close(s);
    s = Script_HostWith(&t, sides, &a, 1);
    EXPECT(CoopSession_HostPickSeat(s, 1, FALCO), name, "no pick before the level start");
    Level_Fill(&want, TEST_LEVEL, TEST_PHASE);
    EXPECT(CoopSession_StartLevel(s, &want), name, "no start");
    EXPECT(!CoopSession_HostPickSeat(s, 2, SLIPPY), name, "a seat was picked after the level start");
    CoopSession_Close(s);
}

// Per-seat identity: each local seat has its own name and picture, on the host and on a pair client.
static void Script_SeatIdentity(void) {
    const char* name = "seat_identity";
    static uint8_t A[COOP_AVATAR_BYTES], B[COOP_AVATAR_BYTES], C[COOP_AVATAR_BYTES];
    CoopIdentity a;
    Script t;
    Side sides[COOP_NET_MAX_PEERS];
    Side side;
    CoopSession* s;
    const ScriptSent* m;
    const CoopSessionAvatars* av;
    uint32_t sent, i;

    for (i = 0; i < COOP_AVATAR_BYTES; i++) {
        A[i] = (uint8_t) (i * 3 + 1);
        B[i] = (uint8_t) (i * 5 + 2);
        C[i] = (uint8_t) (255 - (i & 255));
    }
    Id_Default(&a);

    // The host has only local seat 0.
    s = Script_Host(&t, sides, &a);
    CoopSession_SetSeatName(s, 1, "ignored");
    CoopSession_SetSeatAvatar(s, 1, A);
    Expect_Names(name, CoopSession_Names(s), "", "", "", "");
    EXPECT(!CoopSession_Avatars(s)->present[0], name, "the host took a picture for a second local seat");
    CoopSession_SetSeatName(s, 0, "host");
    Expect_Names(name, CoopSession_Names(s), "HOST", "", "", "");
    CoopSession_Close(s);

    // A pair client's two names go into its two slots, and the host shares the full list.
    s = Script_Host(&t, sides, &a);
    Script_Connected(&t, 0);
    Script_HelloFlags(&t, 0, &a, 1);
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    Script_NameMsg(&t, 0, 1, "SAM");
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    Expect_Names(name, CoopSession_Names(s), "", "SAM", "", "");
    Script_NameMsg(&t, 0, 2, "ALEX");
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    Expect_Names(name, CoopSession_Names(s), "", "SAM", "ALEX", "");
    m = Last_Sent(&t, COOP_MSG_SESSION_NAME);
    {
        const char* list[COOP_SESSION_PLAYERS] = { "", "SAM", "ALEX", "" };
        uint8_t want[64];
        uint16_t size = Wire_Names(want, 0, COOP_SESSION_PLAYERS, list);

        EXPECT(m != NULL && m->size == size && memcmp(m->data, want, size) == 0, name,
               "the host's list is wrong for the pair's names");
    }
    CoopSession_Close(s);

    // A name for a slot the pair does not own ends that client.
    {
        static const uint8_t badSlots[2] = { 0, 3 };
        int k;

        for (k = 0; k < 2; k++) {
            s = Script_Host(&t, sides, &a);
            Script_Connected(&t, 0);
            Script_HelloFlags(&t, 0, &a, 1);
            Drain(s, SCRIPT_T0, sides);
            Drain(s, SCRIPT_T0, sides);
            Script_NameMsg(&t, 0, badSlots[k], "NO");
            Drain(s, SCRIPT_T0, sides);
            EXPECT(sides[0].left == 1 && sides[0].end == COOP_SESSION_END_BAD_MESSAGE && t.disconnects[0] == 1,
                   name, "a name for a slot the pair does not own did not end the client");
            Expect_Names(name, CoopSession_Names(s), "", "", "", "");
            CoopSession_Close(s);
        }
    }

    // The pair's two pictures are held in their own slots and shared with another client, never back to the pair.
    s = Script_Host(&t, sides, &a);
    Script_Connected(&t, 0);
    Script_HelloFlags(&t, 0, &a, 1);
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    Script_Connected(&t, 1);
    Script_Hello(&t, 1, &a);
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    sent = t.sentCount;
    for (i = 0; i < COOP_SESSION_AVATAR_CHUNKS; i++) {
        Script_AvatarMsg(&t, 0, 1, (uint8_t) i, (uint8_t) COOP_SESSION_AVATAR_CHUNKS, B);
    }
    for (i = 0; i < 6; i++) {
        Drain(s, SCRIPT_T0, sides);
    }
    av = CoopSession_Avatars(s);
    EXPECT(av->present[1] && memcmp(av->rgb[1], B, COOP_AVATAR_BYTES) == 0, name,
           "the pair's first seat picture was not held");
    Expect_AvatarTo(name, &t, sent, 1, 1, B);
    EXPECT(Avatar_SentTo(&t, sent, 0) == 0, name, "the pair got its own picture back");
    sent = t.sentCount;
    for (i = 0; i < COOP_SESSION_AVATAR_CHUNKS; i++) {
        Script_AvatarMsg(&t, 0, 2, (uint8_t) i, (uint8_t) COOP_SESSION_AVATAR_CHUNKS, C);
    }
    for (i = 0; i < 6; i++) {
        Drain(s, SCRIPT_T0, sides);
    }
    av = CoopSession_Avatars(s);
    EXPECT(av->present[2] && memcmp(av->rgb[2], C, COOP_AVATAR_BYTES) == 0, name,
           "the pair's second seat picture was not held");
    Expect_AvatarTo(name, &t, sent, 1, 2, C);
    EXPECT(Avatar_SentTo(&t, sent, 0) == 0, name, "the pair got its second seat picture back");
    sent = t.sentCount;
    Script_AvatarMsg(&t, 0, 2, 0, 0, NULL);
    for (i = 0; i < 3; i++) {
        Drain(s, SCRIPT_T0, sides);
    }
    EXPECT(!CoopSession_Avatars(s)->present[2] && CoopSession_Avatars(s)->present[1], name,
           "the pair's second seat picture was not cleared alone");
    Expect_AvatarTo(name, &t, sent, 1, 2, NULL);
    EXPECT(Avatar_SentTo(&t, sent, 0) == 0, name, "the pair got a clear back");
    CoopSession_Close(s);

    // A picture for a slot the pair does not own ends that client.
    s = Script_Host(&t, sides, &a);
    Script_Connected(&t, 0);
    Script_HelloFlags(&t, 0, &a, 1);
    Drain(s, SCRIPT_T0, sides);
    Drain(s, SCRIPT_T0, sides);
    Script_AvatarMsg(&t, 0, 3, 0, (uint8_t) COOP_SESSION_AVATAR_CHUNKS, B);
    Drain(s, SCRIPT_T0, sides);
    EXPECT(sides[0].left == 1 && sides[0].end == COOP_SESSION_END_BAD_MESSAGE && t.disconnects[0] == 1, name,
           "a picture for a slot the pair does not own did not end the client");
    EXPECT(!CoopSession_Avatars(s)->present[3], name, "a picture for an unowned slot was held");
    CoopSession_Close(s);

    // A pair client sends each seat's name and picture for its own slot, by itself.
    s = Script_ClientPair(&t, &side, &a);
    CoopSession_SetSeatName(s, 0, "sam");
    CoopSession_SetSeatName(s, 1, "alex");
    CoopSession_SetSeatName(s, 2, "ignored");
    CoopSession_SetSeatAvatar(s, 0, A);
    CoopSession_SetSeatAvatar(s, 1, B);
    CoopSession_SetSeatAvatar(s, 2, C);
    Drain(s, SCRIPT_T0, &side);
    EXPECT(Sent_Since(&t, 0, COOP_MSG_SESSION_NAME) == 0 && Sent_Since(&t, 0, COOP_MSG_SESSION_AVATAR) == 0, name,
           "a pair client sent identity before the welcome");
    Script_WelcomePair(&t, &a, 1, 2);
    Drain(s, SCRIPT_T0 + 1, &side);
    EXPECT(side.joined == 1 && side.seatCount == 2, name, "the pair client did not join");
    av = CoopSession_Avatars(s);
    EXPECT(av->present[1] && memcmp(av->rgb[1], A, COOP_AVATAR_BYTES) == 0 && av->present[2] &&
               memcmp(av->rgb[2], B, COOP_AVATAR_BYTES) == 0 && !av->present[0] && !av->present[3],
           name, "the pair client's own pictures are not on its own seats");
    for (i = 0; i < COOP_SESSION_AVATAR_CHUNKS * 2 + 6; i++) {
        Drain(s, SCRIPT_T0 + 2 + i, &side);
    }
    Expect_OwnName(name, &t, 0, 0, 1, "SAM", 1);
    Expect_OwnName(name, &t, 0, 0, 2, "ALEX", 1);
    EXPECT(Sent_Since(&t, 0, COOP_MSG_SESSION_NAME) == 2, name, "the pair client did not send both names once");
    Expect_AvatarTo(name, &t, 0, 0, 1, A);
    Expect_AvatarTo(name, &t, 0, 0, 2, B);

    // A change to one seat sends only that seat, and an unchanged name goes out never.
    sent = t.sentCount;
    CoopSession_SetSeatName(s, 1, "new");
    Drain(s, SCRIPT_T0 + 40, &side);
    Expect_OwnName(name, &t, sent, 0, 2, "NEW", 1);
    EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_NAME) == 1, name, "one seat's name changed a message too many");
    sent = t.sentCount;
    CoopSession_SetSeatName(s, 1, "NEW");
    Drain(s, SCRIPT_T0 + 41, &side);
    EXPECT(Sent_Since(&t, sent, COOP_MSG_SESSION_NAME) == 0, name, "an unchanged seat name went out again");
    sent = t.sentCount;
    CoopSession_SetSeatAvatar(s, 1, C);
    av = CoopSession_Avatars(s);
    EXPECT(av->present[2] && memcmp(av->rgb[2], C, COOP_AVATAR_BYTES) == 0 && av->present[1] &&
               memcmp(av->rgb[1], A, COOP_AVATAR_BYTES) == 0,
           name, "a changed picture for the second seat did not show at once on that seat");
    for (i = 0; i < COOP_SESSION_AVATAR_CHUNKS + 4; i++) {
        Drain(s, SCRIPT_T0 + 50 + i, &side);
    }
    Expect_AvatarTo(name, &t, sent, 0, 2, C);
    EXPECT(Avatar_SentTo(&t, sent, 0) == COOP_SESSION_AVATAR_CHUNKS, name,
           "changing the second seat's picture sent the wrong number of chunks");

    // The host's list carries the names of both seats.
    {
        const char* list[COOP_SESSION_PLAYERS] = { "HOST", "SAM", "ALEX", "" };
        uint8_t nbuf[64];

        Script_Message(&t, 0, COOP_MSG_SESSION_NAME, nbuf, Wire_Names(nbuf, 0, COOP_SESSION_PLAYERS, list));
        Drain(s, SCRIPT_T0 + 80, &side);
        Expect_Names(name, CoopSession_Names(s), "HOST", "SAM", "ALEX", "");
        EXPECT(side.ended == 0, name, "a list of names ended the pair client");
    }
    CoopSession_Close(s);
}

static int Sim_Main(void) {
    uint32_t dropped;

    Sim_Identity();
    Sim_Mismatches();
    Sim_TwoClients();
    Sim_BrokenClients();
    Sim_SilentHost();
    Sim_RawHost();
    Sim_RawClient();
    Script_Lifetime();
    Script_PeerStats();
    Script_EndTexts();
    Script_HostSilentClient();
    Script_HostRefusal();
    Script_HostBadHellos();
    Script_HostSendFails();
    Script_HostHoldBack();
    Script_HostSlots();
    Script_HostLeft();
    Script_ClientHello();
    Script_ClientTimes();
    Script_ClientBadAnswers();
    Script_ClientRefused();
    Script_ClientHoldBack();
    Script_ClientJoined();
    Script_CharacterNames();
    Script_HostRoster();
    Script_HostPicks();
    Script_HostRace();
    Script_HostBadPicks();
    Script_HostPicksOutOfPlace();
    Script_HostFullWindow();
    Script_ClientPick();
    Script_ClientRoster();
    Script_ClientBadRosters();
    Script_ClientPickRefused();
    Script_HostStartGuards();
    Script_HostStart();
    Script_HostStartOwed();
    Script_LevelOutOfPlace();
    Script_ClientStart();
    Script_NamesClean();
    Script_HostNames();
    Script_HostBadNames();
    Script_HostKickNames();
    Script_ClientNames();
    Script_ClientBadNames();
    Script_Avatars();
    Script_Ships();
    Script_ShipModels();
    Script_JoinCode();
    Script_Spectator();
    Script_SeatShips();
    Script_HostRoom();
    Script_ClientRoom();
    Script_HostPickSeat();
    Script_SeatIdentity();
    Script_HostRecoverLeft();
    Script_HostAway();
    Script_HostRejoin();
    Script_HostResume();
    Script_HostRecoverCalls();
    Script_ClientRecover();
    Script_ClientRejoin();
    Script_HostPair();
    Script_TestClientPair();
    Sim_Characters();
    Sim_LevelStart();
    dropped = Sim_Lossy(40);
    dropped += Sim_CharactersLossy(20);
    dropped += Sim_LevelStartLossy(20);
    printf("sim: PASS identity, 12 mismatch cases, two clients, broken, silent and raw peers, scripted transport, "
           "characters, level start, names, pictures, ship colors and models, room state, seats, 120 lossy runs (dropped %u "
           "datagrams)\n",
           (unsigned) dropped);
    return 0;
}

// ---- Real processes ----

typedef struct {
    const char* connect;
    const char* portFile;
    const char* out;
    uint32_t clients;
    uint32_t maxSeconds;
    uint32_t eager;
    uint32_t players;                    // stay until this many players hold a character; 0: do not wait for that
    uint8_t picks[COOP_CHARACTER_COUNT]; // what to ask for after the welcome, the next one after each refusal
    uint32_t pickCount;
    uint32_t pickDelayMs;
    int32_t startLevel; // host: the level to start, -1 for none
    uint32_t startWith; // host: try once this many clients have joined; 0 means all of them
    bool waitLevel;     // client: stay until a level has started
    CoopIdentity id;
} BotOptions;

typedef struct {
    CoopSessionEventType type;
    int peer;
    uint32_t diff;
    CoopSessionEnd end;
    uint8_t playerIndex;
    uint8_t character;
    char text[COOP_SESSION_TEXT];
} BotEvent;

static const char* Event_Name(CoopSessionEventType type) {
    switch (type) {
        case COOP_SESSION_EV_JOINED:
            return "joined";
        case COOP_SESSION_EV_REFUSED:
            return "refused";
        case COOP_SESSION_EV_LEFT:
            return "left";
        case COOP_SESSION_EV_ENDED:
            return "ended";
        case COOP_SESSION_EV_PICK_REFUSED:
            return "pick_refused";
        case COOP_SESSION_EV_LEVEL_START:
            return "level_start";
        case COOP_SESSION_EV_RECOVER:
            return "recover";
        default:
            return "message";
    }
}

static void Json_String(FILE* f, const char* s) {
    fputc('"', f);
    for (; *s; s++) {
        if (*s == '"' || *s == '\\') {
            fprintf(f, "\\%c", *s);
        } else if (*s == '\n') {
            fputs("\\n", f);
        } else if ((unsigned char) *s < 0x20) {
            fprintf(f, "\\u%04x", (unsigned char) *s);
        } else {
            fputc(*s, f);
        }
    }
    fputc('"', f);
}

static bool Roster_Complete(const CoopRoster* r, uint32_t players) {
    uint32_t i;

    for (i = 0; i < players; i++) {
        if (r->character[i] < COOP_CHARACTER_FOX) {
            return false;
        }
    }
    return true;
}

static uint8_t Character_FromName(const char* name) {
    static const struct {
        const char* name;
        uint8_t character;
    } names[] = { { "fox", FOX }, { "falco", FALCO }, { "slippy", SLIPPY }, { "peppy", PEPPY } };
    size_t i;

    for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        if (strcmp(names[i].name, name) == 0) {
            return names[i].character;
        }
    }
    return NO_PLAYER;
}

static int Bot_Main(const BotOptions* o) {
    CoopNetConfig config = { 0 };
    CoopTransport* t;
    CoopSession* s;
    bool isHost = o->connect == NULL;
    uint32_t start = SDL_GetTicks();
    uint32_t outcomes = 0;
    uint32_t joinedLive = 0;
    uint32_t received = 0;
    uint32_t finishedAt = 0;
    uint32_t eager = o->eager;
    uint32_t nextPick = 0;
    uint32_t pickAt = 0;
    bool pickDue = false;
    uint32_t rosters = 0;
    uint32_t startRefused = 0;
    uint32_t startWith = o->startWith != 0 ? o->startWith : o->clients;
    bool startTaken = false;
    CoopLevelStart level;
    bool levelSeen = false;
    CoopRoster complete = { { 0 } };
    bool isComplete = false;
    bool joined = false;
    bool finished = false;
    FILE* f;
    static BotEvent events[32];
    uint32_t eventCount = 0;
    uint32_t i;

    if (isHost) {
        config.maxPeers = (uint8_t) o->clients;
        t = CoopNetSdl_Host(0, &config);
        if (t == NULL) {
            fprintf(stderr, "host failed: %s\n", SDL_GetError());
            return 2;
        }
        f = fopen(o->portFile, "w");
        if (f == NULL) {
            return 2;
        }
        fprintf(f, "%u\n", (unsigned) CoopNetSdl_Port(t));
        fclose(f);
        s = CoopSession_Host(t, &o->id);
    } else {
        char host[256];
        const char* colon = strrchr(o->connect, ':');
        size_t n = colon ? (size_t) (colon - o->connect) : 0;

        if (colon == NULL || n >= sizeof(host)) {
            return 2;
        }
        memcpy(host, o->connect, n);
        host[n] = '\0';
        t = CoopNetSdl_Connect(host, (uint16_t) atoi(colon + 1), &config);
        if (t == NULL) {
            fprintf(stderr, "connect failed: %s\n", SDL_GetError());
            return 2;
        }
        s = CoopSession_Join(t, &o->id, SDL_GetTicks());
    }

    while (!finished && SDL_GetTicks() - start < o->maxSeconds * 1000u) {
        CoopSessionEvent ev;
        uint32_t now = SDL_GetTicks();

        // Past the session on purpose; send fails until there is a connection.
        if (eager > 0 &&
            t->ops->send(t, 0, COOP_MSG_TEST_SESSION, TEST_PAYLOAD, sizeof(TEST_PAYLOAD), COOP_NET_RELIABLE)) {
            eager--;
        }
        while (s != NULL && CoopSession_Poll(s, now, &ev)) {
            if (ev.type == COOP_SESSION_EV_MESSAGE) {
                received++;
                continue;
            }
            if (ev.type == COOP_SESSION_EV_ROSTER) {
                const CoopRoster* r = CoopSession_Roster(s);

                rosters++;
                if (!isComplete && o->players > 0 && Roster_Complete(r, o->players)) {
                    complete = *r;
                    isComplete = true;
                }
                continue;
            }
            if (eventCount < 32) {
                BotEvent* e = &events[eventCount++];

                e->type = ev.type;
                e->peer = ev.peer;
                e->diff = ev.diff;
                e->end = ev.end;
                e->playerIndex = ev.playerIndex;
                e->character = ev.character;
                snprintf(e->text, sizeof(e->text), "%s", ev.text);
            }
            printf("%s peer %d: %s\n", Event_Name(ev.type), ev.peer, ev.text[0] ? ev.text : "-");
            fflush(stdout);
            if (!isHost && (ev.type == COOP_SESSION_EV_JOINED || ev.type == COOP_SESSION_EV_PICK_REFUSED) &&
                nextPick < o->pickCount) {
                pickDue = true;
                pickAt = now + o->pickDelayMs;
            }
            // The first one: a host whose clients go after it starts the level again for those who stay.
            if (ev.type == COOP_SESSION_EV_LEVEL_START && !levelSeen) {
                level = *ev.levelStart;
                levelSeen = true;
            }
            if (ev.type == COOP_SESSION_EV_JOINED) {
                joined = true;
                CoopSession_Send(s, ev.peer, COOP_MSG_TEST_SESSION, TEST_PAYLOAD, sizeof(TEST_PAYLOAD),
                                 COOP_NET_RELIABLE);
                if (isHost) {
                    outcomes++;
                    joinedLive++;
                }
            } else if (ev.type == COOP_SESSION_EV_REFUSED) {
                outcomes += isHost;
            } else if (ev.type == COOP_SESSION_EV_LEFT) {
                joinedLive--;
            } else if (ev.type == COOP_SESSION_EV_ENDED) {
                finished = true;
            }
        }
        if (pickDue && (int32_t) (now - pickAt) >= 0) {
            pickDue = false;
            CoopSession_Pick(s, (CoopCharacter) o->picks[nextPick++]);
        }
        if (isHost && o->startLevel >= 0 && !startTaken && joinedLive >= startWith) {
            CoopLevelStart want;

            Level_Fill(&want, (uint8_t) o->startLevel, TEST_PHASE);
            startTaken = CoopSession_StartLevel(s, &want);
            startRefused += !startTaken;
        }
        if (isHost) {
            // Done when every client got its answer and the joined ones have left again; then a moment for the
            // refused ones to be dropped.
            if (outcomes >= o->clients && joinedLive == 0) {
                if (finishedAt == 0) {
                    finishedAt = now | 1;
                } else if (now - finishedAt > 500) {
                    finished = true;
                }
            }
        } else if (joined && received > 0 && (o->players == 0 || isComplete) && (!o->waitLevel || levelSeen)) {
            CoopNetStats stats;

            if (t->ops->stats(t, 0, &stats) && stats.pending == 0) {
                finished = true;
            }
        }
        SDL_Delay(2);
    }

    f = o->out ? fopen(o->out, "w") : stdout;
    if (f == NULL) {
        return 2;
    }
    fprintf(f,
            "{\"role\": \"%s\", \"port\": %u, \"finished\": %s, \"received\": %u, \"ignored\": %u, \"rosters\": "
            "%u, \"roster\": [",
            isHost ? "host" : "client", (unsigned) CoopNetSdl_Port(t), finished ? "true" : "false", (unsigned) received,
            (unsigned) CoopSession_Ignored(s), (unsigned) rosters);
    for (i = 0; isComplete && i < COOP_SESSION_PLAYERS; i++) {
        fprintf(f, "%s\"%s\"", i ? ", " : "", CoopSession_CharacterName(complete.character[i]));
    }
    fprintf(f, "], \"start_refused\": %u, \"level_start\": ", (unsigned) startRefused);
    if (levelSeen) {
        fprintf(f, "{\"level\": %u, \"phase\": %u, \"roster\": [", level.level, level.phase);
        for (i = 0; i < COOP_SESSION_PLAYERS; i++) {
            fprintf(f, "%s\"%s\"", i ? ", " : "", CoopSession_CharacterName(level.roster[i]));
        }
        fprintf(f, "], \"values\": [");
        for (i = 0; i < COOP_LEVEL_START_VALUES; i++) {
            fprintf(f, "%s%d", i ? ", " : "", (int) level.values[i]);
        }
        fprintf(f, "], \"save\": [");
        for (i = 0; i < COOP_SAVE_SIZE; i++) {
            fprintf(f, "%s%u", i ? ", " : "", (unsigned) level.save[i]);
        }
        fprintf(f, "]}");
    } else {
        fprintf(f, "null");
    }
    fprintf(f, ", \"events\": [");
    for (i = 0; i < eventCount; i++) {
        const BotEvent* e = &events[i];

        fprintf(f,
                "%s{\"type\": \"%s\", \"peer\": %d, \"diff\": %u, \"end\": %u, \"player\": %u, \"character\": "
                "\"%s\", \"text\": ",
                i ? ", " : "", Event_Name(e->type), e->peer, (unsigned) e->diff, (unsigned) e->end,
                (unsigned) e->playerIndex, CoopSession_CharacterName(e->character));
        Json_String(f, e->text);
        fputc('}', f);
    }
    fprintf(f, "]}\n");
    if (f != stdout) {
        fclose(f);
    }
    CoopSession_Close(s);
    return finished ? 0 : 1;
}

int main(int argc, char** argv) {
    BotOptions o;
    bool romsGiven = false;
    int i;

    memset(&o, 0, sizeof(o));
    o.clients = 1;
    o.maxSeconds = 60;
    o.startLevel = -1;
    Id_Default(&o.id);

    if (argc < 2) {
        fprintf(stderr, "usage: coop_session_test sim|host|client [options], see the top of coop_session_test.c\n");
        return 2;
    }
    for (i = 2; i + 1 < argc; i += 2) {
        const char* key = argv[i];
        const char* value = argv[i + 1];

        if (strcmp(key, "--connect") == 0) {
            o.connect = value;
        } else if (strcmp(key, "--port-file") == 0) {
            o.portFile = value;
        } else if (strcmp(key, "--out") == 0) {
            o.out = value;
        } else if (strcmp(key, "--clients") == 0) {
            o.clients = (uint32_t) atoi(value);
        } else if (strcmp(key, "--max-seconds") == 0) {
            o.maxSeconds = (uint32_t) atoi(value);
        } else if (strcmp(key, "--eager") == 0) {
            o.eager = (uint32_t) atoi(value);
        } else if (strcmp(key, "--players") == 0) {
            o.players = (uint32_t) atoi(value);
        } else if (strcmp(key, "--pick-delay-ms") == 0) {
            o.pickDelayMs = (uint32_t) atoi(value);
        } else if (strcmp(key, "--start-level") == 0) {
            o.startLevel = atoi(value);
        } else if (strcmp(key, "--start-with") == 0) {
            o.startWith = (uint32_t) atoi(value);
        } else if (strcmp(key, "--wait-level") == 0) {
            o.waitLevel = atoi(value) != 0;
        } else if (strcmp(key, "--pick") == 0) {
            uint8_t character = Character_FromName(value);

            if (character == NO_PLAYER || o.pickCount == sizeof(o.picks)) {
                fprintf(stderr, "bad --pick %s\n", value);
                return 2;
            }
            o.picks[o.pickCount++] = character;
        } else if (strcmp(key, "--build") == 0) {
            snprintf(o.id.build, sizeof(o.id.build), "%s", value);
        } else if (strcmp(key, "--platform") == 0) {
            snprintf(o.id.platform, sizeof(o.id.platform), "%s", value);
        } else if (strcmp(key, "--rom") == 0) {
            if (!romsGiven) {
                o.id.romCount = 0;
                romsGiven = true;
            }
            if (o.id.romCount < COOP_ID_MAX_ROMS) {
                o.id.roms[o.id.romCount++] = (uint32_t) strtoul(value, NULL, 16);
            }
            CoopIdentity_SortRoms(&o.id);
        } else if (strcmp(key, "--cvar") == 0) {
            char name[64];
            const char* eq = strchr(value, '=');
            size_t n = eq ? (size_t) (eq - value) : 0;

            if (eq == NULL || n >= sizeof(name)) {
                fprintf(stderr, "bad --cvar %s\n", value);
                return 2;
            }
            memcpy(name, value, n);
            name[n] = '\0';
            if (!Id_SetCvar(&o.id, name, atoi(eq + 1))) {
                fprintf(stderr, "%s is not a simulation CVar\n", name);
                return 2;
            }
        } else {
            fprintf(stderr, "unknown option %s\n", key);
            return 2;
        }
    }
    if (i < argc) {
        fprintf(stderr, "option %s has no value\n", argv[i]);
        return 2;
    }

    if (strcmp(argv[1], "sim") == 0) {
        return Sim_Main();
    }
    if (strcmp(argv[1], "host") == 0 && o.portFile != NULL && o.clients >= 1 && o.clients <= COOP_NET_MAX_PEERS) {
        return Bot_Main(&o);
    }
    if (strcmp(argv[1], "client") == 0 && o.connect != NULL) {
        return Bot_Main(&o);
    }
    fprintf(stderr, "bad arguments, see the top of coop_session_test.c\n");
    return 2;
}
