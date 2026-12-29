// Co-op session: handshake (WP-21), characters (WP-34), level start (WP-24) and the session's save (decision 0009 item
// 8), the players' names (#258), the players' pictures and the recovery of a session. Messages and their layout:
// docs/coop/PROTOCOL.md, ids 0x0010-0x001C (0x001B: players' pictures, 0x001C: ship colors and ship models).
//
// Host, per peer: WAIT_HELLO from the transport's CONNECTED, then JOINED or REFUSED. A refused peer stays until the
// refusal is acknowledged, the client goes, or COOP_SESSION_REFUSE_LINGER_MS pass; the transport's disconnect drops
// unacknowledged messages, so leaving at once would lose the refusal. Client: CONNECTING, WAIT_ANSWER, ACTIVE, ENDED.
//
// The host holds the roster. Whatever a joined peer is owed goes out at the start of a poll, and stays owed while the
// transport's window is full: a client may miss a roster that way, but not the last one.
//
// A level start is taken with the host's values, its save and the roster of that moment, so that a client leaving
// afterwards cannot make two games come to different player counts. Picks and joins stop there. The save goes to each
// client just ahead of the level start, on the same reliable lane, so a client holds it when the level start comes.
//
// The session survives a lost player or a desync (session.h, "Recovery"): in a level the host keeps the slot of a
// client whose connection timed out (`away`, by player slot), tells every client that the level starts again
// (SESSION_RECOVER), and once nobody is waited for sends its save and the restart point as a level start with the next
// run number. What the host's owner hears of this comes through a small queue, so one poll can owe several events.

#ifdef USE_NETWORKING

#include "session.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/coop/log/coop_log.h"
#include "port/coop/net/protocol.h"

// SESSION_ROOM: the fixed wire layout of CoopRoomInfo (session.h, COOP_SESSION_ROOM_SIZE). Names are written NUL-padded
// and must hold a NUL inside their field.
static uint16_t RoomInfo_Write(const CoopRoomInfo* info, uint8_t* out) {
    memset(out, 0, COOP_SESSION_ROOM_SIZE);
    out[0] = info->balance ? 1u : 0u;
    out[1] = info->sharedLives ? 1u : 0u;
    out[2] = info->lives;
    out[3] = info->friendlyFire;
    out[4] = info->maxPlayers;
    out[5] = info->lateJoin ? 1u : 0u;
    out[6] = info->readyCheck ? 1u : 0u;
    out[7] = info->mode;
    out[8] = info->level;
    out[9] = info->countdown;
    snprintf((char*) out + 10, COOP_ROOM_MODE_NAME, "%s", info->modeName);
    snprintf((char*) out + 10 + COOP_ROOM_MODE_NAME, COOP_ROOM_LEVEL_NAME, "%s", info->levelName);
    return COOP_SESSION_ROOM_SIZE;
}

// True if data is a room info this build can read: the size, every value in range, and both names closed and plain
// printable ASCII.
static bool RoomInfo_Valid(const uint8_t* data, uint16_t size) {
    int i;

    if (size != COOP_SESSION_ROOM_SIZE) {
        return false;
    }
    if ((data[0] > 1) || (data[1] > 1) || (data[2] > 9) || (data[3] > 2) || (data[4] < COOP_SESSION_MIN_PLAYERS) ||
        (data[4] > COOP_SESSION_PLAYERS) || (data[5] > 1) || (data[6] > 1) || (data[9] > 3)) {
        return false;
    }
    if ((data[10 + COOP_ROOM_MODE_NAME - 1] != '\0') ||
        (data[10 + COOP_ROOM_MODE_NAME + COOP_ROOM_LEVEL_NAME - 1] != '\0')) {
        return false;
    }
    for (i = 10; i < COOP_SESSION_ROOM_SIZE; i++) {
        if ((data[i] != '\0') && ((data[i] < 0x20) || (data[i] > 0x7E))) {
            return false;
        }
    }
    return true;
}

static void RoomInfo_Read(const uint8_t* data, CoopRoomInfo* out) {
    memset(out, 0, sizeof(*out));
    out->valid = true;
    out->balance = data[0];
    out->sharedLives = data[1];
    out->lives = data[2];
    out->friendlyFire = data[3];
    out->maxPlayers = data[4];
    out->lateJoin = data[5];
    out->readyCheck = data[6];
    out->mode = data[7];
    out->level = data[8];
    out->countdown = data[9];
    snprintf(out->modeName, sizeof(out->modeName), "%s", (const char*) data + 10);
    snprintf(out->levelName, sizeof(out->levelName), "%s", (const char*) data + 10 + COOP_ROOM_MODE_NAME);
}

typedef enum {
    PEER_FREE,
    PEER_WAIT_HELLO,
    PEER_JOINED,
    PEER_REFUSED,
    PEER_REMOVING, // sent SESSION_REMOVE; waiting for it to be acknowledged before the drop
} PeerState;

typedef enum {
    CLIENT_CONNECTING,
    CLIENT_WAIT_ANSWER,
    CLIENT_ACTIVE,
    CLIENT_ENDED,
} ClientState;

typedef struct {
    PeerState state;
    uint32_t since;
    CoopIdentity identity;
    bool rosterDue;      // owed the current roster
    uint8_t refusedPick; // owed a refusal for this character, 0 if none
    bool saveDue;        // owed the session's save, which goes ahead of the level start
    bool levelDue;       // owed the level start
    bool namesDue;       // owed the names: they changed since it last got them (#258)
    bool shipsDue;       // owed the ship colors and ship models: one changed since it last got them
    bool recoverDue;     // owed SESSION_RECOVER, which goes ahead of the save
    bool avatarDue[COOP_SESSION_PLAYERS]; // owed this slot's picture, or its clear
    uint8_t avatarSend;                   // 0 none, else slot + 1 whose picture is being sent to this peer
    uint8_t avatarChunk;                  // the next chunk of avatarSend
    uint8_t avatarRecv[COOP_AVATAR_BYTES]; // host: a client's own picture, put together from its chunks
    uint8_t avatarRecvChunk;               // host: chunks of avatarRecv received so far
    uint8_t avatarRecvPlayer;              // host: the slot the current incoming picture is for
    bool readyDue;                         // owed the room state (ready flags and split-screen pairs)
    bool roomInfoDue;                      // owed the room info (rules, mode, start level, countdown)
    bool roomShared;                       // host: the last room state sent was not a clear (so a clear is owed)
    uint8_t seats[2];                      // host: the player slots this client owns (first, then second)
    uint8_t seatCount;                     // host: 1, or 2 for a split-screen pair client
    bool spectator;                        // follow-up item 1: joined as a live spectator, no seat
} Peer;

// Host: the slot of a player whose connection was lost in a level. Its character stays in the roster meanwhile.
typedef struct {
    bool on;
    uint32_t since;
    uint8_t seats[2]; // the player slots kept for this player (both, for a split-screen pair)
    uint8_t seatCount;
    int8_t peer; // the transport peer the player had
} Away;

// Host: an event owed to the owner.
typedef struct {
    uint8_t type; // CoopSessionEventType
    int8_t peer;
    uint8_t end;
    uint8_t reason;
    uint8_t player;
    bool away;
    uint32_t diff;
    bool resume; // JOINED: the player is back in its own slot
    uint8_t seatCount; // JOINED: 1, or 2 for a split-screen pair
} Queued;

#define QUEUE_SIZE 16

struct CoopSession {
    CoopTransport* t;
    bool isHost;
    CoopIdentity local;
    Peer peers[COOP_NET_MAX_PEERS];
    CoopRoster roster; // client: what the host last sent, all NO_PLAYER before that
    bool rosterEvent;  // host: a ROSTER event is owed after the JOINED or LEFT one
    CoopLevelStart level;
    bool started;    // a level started: level holds it, and picks are closed
    uint8_t maxPlayers; // host: player limit, host included (2 to COOP_SESSION_PLAYERS)
    bool lateJoin;   // host: a new player may join after the level started (follow-up item 2)
    bool closed;     // host: the room is closed to new players (follow-up item 4)
    bool levelEvent; // host: a LEVEL_START event is owed
    bool saveHeld;   // client: the host's save came, into level.save
    ClientState client;
    uint32_t clientSince;
    uint8_t player;  // client: our first slot, from the welcome
    uint8_t selfSeats[2]; // client: our slots from the welcome (host: {0, 0})
    uint8_t selfCount;    // client: 1, or 2 for a split-screen pair, from the welcome
    bool joinPair;        // client: asked to join (or come back) as a split-screen pair
    bool spectator;       // follow-up item 1: client joined as a live spectator, no seat
    bool endPending; // client: an ENDED event is owed after the REFUSED one
    CoopSessionEnd pendingEnd;
    uint32_t ignored;
    bool closedSaid; // `session closed` is in the log (CoopSession_SayClosed)
    CoopSessionNames names; // client: what the host last sent, all "" before that (#258)
    char ownName[2][COOP_NAME_MAX + 1]; // follow-up item 6: one name per local seat
    char sentName[2][COOP_NAME_MAX + 1]; // client: the name the host holds for that local seat
    CoopSessionAvatars avatars;       // host: every slot's picture; client: what the host last sent, own slot at once
    uint8_t ownAvatar[2][COOP_AVATAR_BYTES]; // follow-up item 6: one picture per local seat
    bool hasOwnAvatar[2];
    bool avatarSendPending[2]; // client: that local seat's picture is owed from sendAvatarChunk[local] on
    uint8_t sendAvatarChunk[2];
    uint8_t avatarRecvChunk[COOP_SESSION_PLAYERS]; // client: chunks of the host's current transfer per player
    // Follow-up item 9: room state (ready check and split-screen pair labels).
    uint8_t ready[COOP_SESSION_PLAYERS]; // 1 when the seat is ready (host seat 0 is always ready)
    int8_t partner[COOP_SESSION_PLAYERS]; // client: the other seat of its split-screen pair, or -1
    uint8_t ownReady; // client: what this game wants its seats to be
    uint8_t sentReady; // client: what the host last got
    bool readyCheck; // host: a start waits for every player's ready flag; clients learn it from the room state
    CoopRoomInfo roomInfo; // host: the room info shared with clients; client: what the host last sent
    CoopSessionShips ships; // host: every slot's scheme and accent; client: what the host last sent, own slots at once
    uint8_t ownShip[2];     // follow-up item 11: one scheme per local seat
    uint8_t sentShip[2];    // client: the scheme the host holds for us, per local seat, as far as we know
    uint8_t ownAccent[2];   // two-color vehicles: one accent choice per local seat
    uint8_t sentAccent[2];  // client: the accent the host holds for us, per local seat, as far as we know
    uint8_t ownCustom[2][3];        // full color picker: custom primary RGB per local seat
    uint8_t ownAccentCustom[2][3];  // full color picker: custom accent RGB per local seat
    uint8_t sentCustom[2][3];       // client: custom primary RGB the host holds for us
    uint8_t sentAccentCustom[2][3]; // client: custom accent RGB the host holds for us
    uint8_t ownModel[2];            // ship models: one model id per local seat (COOP_SHIP_MODEL_ARWING is 0)
    uint8_t sentModel[2];           // client: the model id the host holds for us, per local seat, as far as we know
    char joinCode[COOP_SESSION_JOIN_CODE_LEN + 1]; // follow-up item 5: private room join code
    // The session survives (session.h, "Recovery").
    uint64_t id;            // host: set by the owner; client: from the welcome
    CoopLevelStart restart; // host: what a recovery starts
    bool recovering;        // host: clients have been told, and the new level start has not gone out yet
    bool resume;            // host: a lost player's slot is kept for COOP_SESSION_RESUME_MS, and nothing starts again
    uint8_t recoverReason;
    uint8_t recoverPlayer;
    Away away[COOP_SESSION_PLAYERS];
    Queued queue[QUEUE_SIZE];
    uint8_t queueHead;
    uint8_t queueCount;
    bool rejoin;             // client: this session comes back to one, with id and rejoinCharacter
    uint8_t rejoinCharacter; //
    uint8_t rejoinCharacter2; // nonzero: coming back as a split-screen pair
    bool recoverHeard;       // client: SESSION_RECOVER came, so a save and a level start may come again
    bool awaiting;           // client: waiting for the host's new level start since awaitSince
    uint32_t awaitSince;
    bool recoverEvent; // client: a RECOVER event is owed for CoopSession_Recover
    // The co-op log (#172): when the transport's counters were last written, and what they were then.
    uint32_t nowMs;
    // nowMs holds a time: see Session_Clock
    bool clockSet;
    uint32_t statsMs;
    CoopNetStats lastStats[COOP_NET_MAX_PEERS];
    uint8_t buffer[COOP_NET_MAX_MESSAGE];
    char text[COOP_SESSION_TEXT];
};

static CoopSession* Session_New(CoopTransport* transport, const CoopIdentity* identity, bool isHost) {
    CoopSession* s;

    if (transport == NULL) {
        return NULL;
    }
    s = calloc(1, sizeof(*s));
    if (s == NULL) {
        transport->ops->close(transport);
        return NULL;
    }
    {
        int i;

        for (i = 0; i < COOP_SESSION_PLAYERS; i++) {
            s->partner[i] = -1;
        }
    }
    s->t = transport;
    s->isHost = isHost;
    s->local = *identity;
    return s;
}

// The co-op log: one line on a game's identity. Nothing personal in it (identity.h).
static void Log_Identity(const char* what, const CoopIdentity* id) {
    char line[256];

    CoopIdentity_Line(id, line, sizeof(line));
    CoopLog_Write(COOP_LOG_SESSION, false, "%s: %s", what, line);
}

// The session's clock never runs backwards. Its owner reads the time once per tick and polls with it until no event
// is left, and a call from inside that tick (CoopSession_Kick, CoopSession_Recover, from a message the tick handed
// out) comes with a time read later. A wait that began at the later time and was then measured from the tick's own
// would be over at once, as the difference of two unsigned times is huge when it should be negative (#293: a client
// whose desync was complete on a message ended its session with NO_RECOVERY in that same millisecond). So every time
// that comes in is held to the latest one seen, and that is what the session counts from. The comparison is by
// difference, so it holds across the wrap of a 32-bit millisecond clock.
static uint32_t Session_Clock(CoopSession* s, uint32_t nowMs) {
    if (!s->clockSet || (int32_t) (nowMs - s->nowMs) > 0) {
        s->nowMs = nowMs;
        s->clockSet = true;
    }
    return s->nowMs;
}

CoopSession* CoopSession_Host(CoopTransport* transport, const CoopIdentity* identity) {
    CoopSession* s = Session_New(transport, identity, true);

    if (s != NULL) {
        s->roster.character[0] = COOP_CHARACTER_FOX;
        s->selfSeats[0] = 0;
        s->selfCount = 1;
        s->ready[0] = 1;
        s->ownReady = 1;
        s->maxPlayers = COOP_SESSION_PLAYERS;
        CoopLog_Begin(true, 0);
        Log_Identity("hosting a session; this game", identity);
    }
    return s;
}

static CoopSession* Session_JoinNew(CoopTransport* transport, const CoopIdentity* identity, uint32_t nowMs) {
    CoopSession* s = Session_New(transport, identity, false);

    if (s != NULL) {
        s->client = CLIENT_CONNECTING;
        s->clientSince = nowMs;
        s->nowMs = nowMs;
        s->clockSet = true;
        CoopLog_Begin(false, nowMs);
    }
    return s;
}

CoopSession* CoopSession_Join(CoopTransport* transport, const CoopIdentity* identity, uint32_t nowMs) {
    CoopSession* s = Session_JoinNew(transport, identity, nowMs);

    if (s != NULL) {
        Log_Identity("joining a host; this game", identity);
    }
    return s;
}

CoopSession* CoopSession_JoinPair(CoopTransport* transport, const CoopIdentity* identity, uint32_t nowMs) {
    CoopSession* s = Session_JoinNew(transport, identity, nowMs);

    if (s != NULL) {
        s->joinPair = true;
        Log_Identity("joining a host as a split-screen pair; this game", identity);
    }
    return s;
}

// Follow-up item 1: live spectator, no player seat.
CoopSession* CoopSession_JoinSpectator(CoopTransport* transport, const CoopIdentity* identity, uint32_t nowMs) {
    CoopSession* s = Session_JoinNew(transport, identity, nowMs);

    if (s != NULL) {
        s->spectator = true;
        Log_Identity("joining a host as a spectator; this game", identity);
    }
    return s;
}

bool CoopSession_IsSpectator(const CoopSession* s) {
    return (s != NULL) && !s->isHost && s->spectator;
}

bool CoopSession_PeerIsSpectator(const CoopSession* s, int peer) {
    return (s != NULL) && s->isHost && (peer >= 0) && (peer < COOP_NET_MAX_PEERS) &&
           (s->peers[peer].state == PEER_JOINED) && s->peers[peer].spectator;
}

CoopSession* CoopSession_Rejoin(CoopTransport* transport, const CoopIdentity* identity, uint32_t nowMs, uint64_t id,
                                uint8_t character) {
    CoopSession* s = Session_JoinNew(transport, identity, nowMs);

    if (s != NULL) {
        s->rejoin = true;
        s->id = id;
        s->rejoinCharacter = character;
        s->rejoinCharacter2 = 0;
        Log_Identity("coming back to a session; this game", identity);
    }
    return s;
}

CoopSession* CoopSession_RejoinPair(CoopTransport* transport, const CoopIdentity* identity, uint32_t nowMs, uint64_t id,
                                    uint8_t character, uint8_t character2) {
    CoopSession* s = Session_JoinNew(transport, identity, nowMs);

    if (s != NULL) {
        s->rejoin = true;
        s->id = id;
        s->rejoinCharacter = character;
        s->rejoinCharacter2 = character2;
        s->joinPair = true;
        Log_Identity("coming back to a session as a split-screen pair; this game", identity);
    }
    return s;
}

void CoopSession_SetId(CoopSession* s, uint64_t id) {
    if (s->isHost) {
        s->id = id;
    }
}

uint64_t CoopSession_Id(const CoopSession* s) {
    return s->id;
}

// Follow-up item 5: private room join code, normalized upper case letters and digits, 1 to 8 characters.
bool CoopSession_CleanJoinCode(const char* in, char out[COOP_SESSION_JOIN_CODE_LEN + 1]) {
    int n = 0;
    const char* p;

    if (out == NULL) {
        return false;
    }
    out[0] = '\0';
    if (in == NULL) {
        return true;
    }
    for (p = in; *p != '\0'; p++) {
        unsigned char c = (unsigned char) *p;

        if ((c == '-') || (c == ' ') || (c == '\t')) {
            continue;
        }
        if ((c >= 'a') && (c <= 'z')) {
            c = (unsigned char) (c - 'a' + 'A');
        }
        if (!(((c >= 'A') && (c <= 'Z')) || ((c >= '0') && (c <= '9'))) || (n >= COOP_SESSION_JOIN_CODE_LEN)) {
            return false;
        }
        out[n++] = (char) c;
    }
    out[n] = '\0';
    return true;
}

bool CoopSession_SetJoinCode(CoopSession* s, const char* code) {
    char clean[COOP_SESSION_JOIN_CODE_LEN + 1];

    if ((s == NULL) || !CoopSession_CleanJoinCode(code, clean)) {
        return false;
    }
    memcpy(s->joinCode, clean, sizeof(s->joinCode));
    return true;
}

const char* CoopSession_JoinCode(const CoopSession* s) {
    return (s != NULL) ? s->joinCode : "";
}

static bool Log_Send(void* user, int peer, const uint8_t* data, uint16_t size);

void CoopSession_SayClosed(CoopSession* s) {
    if (!s->closedSaid) {
        s->closedSaid = true;
        CoopLog_Write(COOP_LOG_SESSION, false, "session closed");
    }
}

void CoopSession_Close(CoopSession* s) {
    if (s == NULL) {
        return;
    }
    CoopSession_SayClosed(s);
    CoopLog_End(s->nowMs, Log_Send, s);
    s->t->ops->close(s->t);
    free(s);
}

uint32_t CoopSession_Ignored(const CoopSession* s) {
    return s->ignored;
}

int CoopSession_Self(const CoopSession* s) {
    if (s->isHost) {
        return 0;
    }
    return (s->player != 0) ? s->player : -1;
}

int CoopSession_SelfCount(const CoopSession* s) {
    if (s->isHost) {
        return 1;
    }
    return s->selfCount;
}

int CoopSession_SelfSeat(const CoopSession* s, int index) {
    if (s->isHost) {
        return (index == 0) ? 0 : -1;
    }
    return ((index >= 0) && (index < (int) s->selfCount)) ? (int) s->selfSeats[index] : -1;
}

bool CoopSession_IsSelf(const CoopSession* s, int player) {
    int i;

    if (s->isHost) {
        return player == 0;
    }
    for (i = 0; i < (int) s->selfCount; i++) {
        if (s->selfSeats[i] == player) {
            return true;
        }
    }
    return false;
}

int CoopSession_PeerPlayer(const CoopSession* s, int peer) {
    if (CoopSession_PeerIdentity(s, peer) == NULL) {
        return -1;
    }
    return s->isHost ? (int) s->peers[peer].seats[0] : 0;
}

int CoopSession_PeerSeatCount(const CoopSession* s, int peer) {
    if (CoopSession_PeerIdentity(s, peer) == NULL) {
        return 0;
    }
    return s->isHost ? (int) s->peers[peer].seatCount : 1;
}

int CoopSession_PeerSeat(const CoopSession* s, int peer, int index) {
    if ((CoopSession_PeerIdentity(s, peer) == NULL) || (index < 0)) {
        return -1;
    }
    if (!s->isHost) {
        return (index == 0) ? 0 : -1;
    }
    return (index < (int) s->peers[peer].seatCount) ? (int) s->peers[peer].seats[index] : -1;
}

int CoopSession_PlayerPeer(const CoopSession* s, int player) {
    int i, j;

    if (!s->isHost) {
        return (player == 0) ? 0 : -1;
    }
    if ((player < 1) || (player >= COOP_SESSION_PLAYERS)) {
        return -1;
    }
    for (i = 0; i < COOP_NET_MAX_PEERS; i++) {
        const Peer* p = &s->peers[i];

        if (p->state != PEER_JOINED) {
            continue;
        }
        for (j = 0; j < (int) p->seatCount; j++) {
            if (p->seats[j] == player) {
                return i;
            }
        }
    }
    return -1;
}

bool CoopSession_LevelStarted(const CoopSession* s) {
    return s->started;
}

const CoopIdentity* CoopSession_PeerIdentity(const CoopSession* s, int peer) {
    if (peer < 0 || peer >= COOP_NET_MAX_PEERS) {
        return NULL;
    }
    if (s->isHost) {
        return s->peers[peer].state == PEER_JOINED ? &s->peers[peer].identity : NULL;
    }
    return (peer == 0 && s->client == CLIENT_ACTIVE) ? &s->peers[0].identity : NULL;
}

bool CoopSession_Stats(const CoopSession* s, int peer, CoopNetStats* out) {
    if (CoopSession_PeerIdentity(s, peer) == NULL) {
        return false;
    }
    return s->t->ops->stats(s->t, peer, out);
}

bool CoopSession_Send(CoopSession* s, int peer, uint16_t msgId, const void* data, uint16_t size, CoopNetLane lane) {
    if (msgId < COOP_MSG_SESSION_END || CoopSession_PeerIdentity(s, peer) == NULL) {
        return false;
    }
    return s->t->ops->send(s->t, peer, msgId, data, size, lane);
}

static void Host_RosterChanged(CoopSession* s);

// A host's client state never leaves CLIENT_CONNECTING, so a host cannot pick.
bool CoopSession_PickSeat(CoopSession* s, int player, CoopCharacter character) {
    uint8_t wire[2];

    if (s->client != CLIENT_ACTIVE || s->started || character <= COOP_CHARACTER_FOX ||
        character >= COOP_CHARACTER_COUNT || !CoopSession_IsSelf(s, player)) {
        return false;
    }
    wire[0] = (uint8_t) player;
    wire[1] = (uint8_t) character;
    CoopLog_Write(COOP_LOG_SESSION, false, "asking the host for %s for player %d", CoopSession_CharacterName(wire[1]),
                  player + 1);
    return s->t->ops->send(s->t, 0, COOP_MSG_SESSION_PICK, wire, 2, COOP_NET_RELIABLE);
}

bool CoopSession_Pick(CoopSession* s, CoopCharacter character) {
    return CoopSession_PickSeat(s, CoopSession_Self(s), character);
}

// Follow-up item 9: host random pick fills a seat that still holds no character. False if not a host, already
// started, not an unpicked client seat, or the character is held or not a wingman.
bool CoopSession_HostPickSeat(CoopSession* s, int player, CoopCharacter character) {
    int i;

    if ((s == NULL) || !s->isHost || s->started || (player < 1) || (player >= COOP_SESSION_PLAYERS) ||
        character <= COOP_CHARACTER_FOX || character >= COOP_CHARACTER_COUNT ||
        s->roster.character[player] != COOP_CHARACTER_UNPICKED) {
        return false;
    }
    for (i = 0; i < COOP_SESSION_PLAYERS; i++) {
        if (s->roster.character[i] == character) {
            return false;
        }
    }
    s->roster.character[player] = character;
    Host_RosterChanged(s);
    return true;
}

// ---- Names (#258) ----

void CoopSession_CleanName(const char* in, char* out) {
    size_t n = 0;

    for (; (in != NULL) && (*in != '\0') && (n < COOP_NAME_MAX); in++) {
        char c = (*in >= 'a' && *in <= 'z') ? (char) (*in - 'a' + 'A') : *in;

        if ((strchr(COOP_NAME_CHARS, c) != NULL) && !((c == ' ') && (n == 0))) {
            out[n++] = c;
        }
    }
    while ((n > 0) && (out[n - 1] == ' ')) {
        n--;
    }
    out[n] = '\0';
}

static void Host_PlayerNamesChanged(CoopSession* s);
static void Host_RoomChanged(CoopSession* s);
static void Host_RosterChanged(CoopSession* s);

// Follow-up item 6: one name per local seat. The host has only local seat 0.
void CoopSession_SetSeatName(CoopSession* s, int local, const char* name) {
    char clean[COOP_NAME_MAX + 1];

    if ((s == NULL) || (local < 0) || (local >= 2) || (s->isHost && (local != 0))) {
        return;
    }
    CoopSession_CleanName(name, clean);
    if (strcmp(s->ownName[local], clean) == 0) {
        return;
    }
    snprintf(s->ownName[local], sizeof(s->ownName[local]), "%s", clean);
    if (s->isHost) {
        snprintf(s->names.name[0], sizeof(s->names.name[0]), "%s", clean);
        Host_PlayerNamesChanged(s);
    }
}

void CoopSession_SetName(CoopSession* s, const char* name) {
    CoopSession_SetSeatName(s, 0, name);
}

const CoopSessionNames* CoopSession_Names(const CoopSession* s) {
    return &s->names;
}

// SESSION_NAME on the wire: a count of entries, then each entry as its player, its length and its characters. A client
// sends one, its own; the host sends one per player slot, in slot order. Returns the size written.
static uint16_t PlayerNames_Write(const CoopSessionNames* names, int first, int count, uint8_t* out) {
    uint16_t size = 0;
    int i;

    out[size++] = (uint8_t) count;
    for (i = first; i < first + count; i++) {
        size_t n = strlen(names->name[i]);

        out[size++] = (uint8_t) i;
        out[size++] = (uint8_t) n;
        memcpy(out + size, names->name[i], n);
        size += (uint16_t) n;
    }
    return size;
}

// True if data holds count entries for the players from first on, in order, each a name CoopSession_CleanName keeps as
// it is, and nothing else. The names go into out.
static bool PlayerNames_Read(const uint8_t* data, uint16_t size, int first, int count, CoopSessionNames* out) {
    uint16_t at = 1;
    int i;

    if (size < 1 || data[0] != count) {
        return false;
    }
    for (i = first; i < first + count; i++) {
        char name[COOP_NAME_MAX + 1];
        char clean[COOP_NAME_MAX + 1];
        uint8_t n;

        if (size - at < 2 || data[at] != i || data[at + 1] > COOP_NAME_MAX || size - at - 2 < data[at + 1]) {
            return false;
        }
        n = data[at + 1];
        memcpy(name, data + at + 2, n);
        name[n] = '\0';
        CoopSession_CleanName(name, clean);
        if (strlen(name) != n || strcmp(name, clean) != 0) {
            return false;
        }
        memcpy(out->name[i], name, n + 1);
        at = (uint16_t) (at + 2 + n);
    }
    return at == size;
}

bool CoopSession_CanStart(const CoopSession* s) {
    int i;

    if (!s->isHost || s->started) {
        return false;
    }
    for (i = 0; i < COOP_NET_MAX_PEERS; i++) {
        if (s->peers[i].state == PEER_WAIT_HELLO) {
            return false;
        }
    }
    for (i = 1; i < COOP_SESSION_PLAYERS; i++) {
        if (s->roster.character[i] == COOP_CHARACTER_UNPICKED) {
            return false;
        }
    }
    return true;
}

bool CoopSession_StartLevel(CoopSession* s, const CoopLevelStart* start) {
    int i;

    if (!CoopSession_CanStart(s) || start->level >= COOP_LEVEL_START_LEVELS) {
        return false;
    }
    s->level = *start;
    s->level.run = 1;
    memcpy(s->level.roster, s->roster.character, sizeof(s->level.roster));
    s->restart = s->level;
    s->started = true;
    s->levelEvent = true;
    for (i = 0; i < COOP_NET_MAX_PEERS; i++) {
        s->peers[i].saveDue = true;
        s->peers[i].levelDue = true;
    }
    return true;
}

void CoopSession_SetRestart(CoopSession* s, const CoopLevelStart* start) {
    if (s->isHost && s->started) {
        s->restart = *start;
    }
}

bool CoopSession_Recovering(const CoopSession* s) {
    return s->isHost ? s->recovering : s->awaiting;
}

const CoopRoster* CoopSession_Roster(const CoopSession* s) {
    if (s->isHost) {
        return &s->roster;
    }
    return (s->client == CLIENT_ACTIVE && s->roster.character[0] == COOP_CHARACTER_FOX) ? &s->roster : NULL;
}

const char* CoopSession_CharacterName(uint8_t character) {
    switch (character) {
        case COOP_CHARACTER_FOX:
            return "Fox";
        case COOP_CHARACTER_FALCO:
            return "Falco";
        case COOP_CHARACTER_SLIPPY:
            return "Slippy";
        case COOP_CHARACTER_PEPPY:
            return "Peppy";
        default:
            return "";
    }
}

const char* CoopSession_EndText(CoopSessionEnd end) {
    switch (end) {
        case COOP_SESSION_END_REFUSED:
            return "The host refused this game.";
        case COOP_SESSION_END_CLOSED:
            return "The other player closed the connection.";
        case COOP_SESSION_END_TIMEOUT:
            return "The connection timed out: nothing was heard from the other side.";
        case COOP_SESSION_END_HOST_FULL:
            return "The host is full.";
        case COOP_SESSION_END_PROTOCOL:
            return "The host runs another version of the co-op protocol. Both players need the same Starship Co-op "
                   "build.";
        case COOP_SESSION_END_NO_HANDSHAKE:
            return "Connected, but the handshake did not finish in time. The other side may run an older build.";
        case COOP_SESSION_END_BAD_MESSAGE:
            return "The other side sent a session message this game cannot read. Both players need the same "
                   "Starship Co-op build.";
        case COOP_SESSION_END_NO_RECOVERY:
            return "The host did not start the level again in time, so the session is over.";
        case COOP_SESSION_END_OTHER_SESSION:
            return "The host runs another session now, so this game cannot come back to its own.";
        case COOP_SESSION_END_REMOVED:
            return "The host removed this player from the room.";
        default:
            return "";
    }
}

void CoopSession_RecoverText(uint8_t reason, uint8_t player, char* out, size_t cap) {
    switch (reason) {
        case COOP_RECOVER_LOST:
            if (player == 0xFF) { // nobody to wait for: a player came back and its game could not go on where it was
                snprintf(out, cap, "A player came back, but its game could not go on where it was. Starting the level again together.");
                break;
            }
            snprintf(out, cap,
                     "Player %d lost the connection. Waiting for it to come back (%d s), then the level starts again.",
                     (int) player + 1, COOP_SESSION_REJOIN_MS / 1000);
            break;
        case COOP_RECOVER_LEFT:
            snprintf(out, cap, "Player %d left. Starting the level again together.", (int) player + 1);
            break;
        case COOP_RECOVER_GONE:
            snprintf(out, cap, "Player %d did not come back. Starting the level again together.", (int) player + 1);
            break;
        case COOP_RECOVER_LATE_JOIN:
            snprintf(out, cap, "Player %d joined. Starting the level again together.", (int) player + 1);
            break;
        default:
            snprintf(out, cap, "The games parted. Starting the level again together.");
            break;
    }
}

static CoopSessionEnd End_FromNet(CoopNetEnd end) {
    switch (end) {
        case COOP_NET_END_TIMEOUT:
            return COOP_SESSION_END_TIMEOUT;
        case COOP_NET_END_REFUSED_FULL:
            return COOP_SESSION_END_HOST_FULL;
        case COOP_NET_END_REFUSED_VERSION:
            return COOP_SESSION_END_PROTOCOL;
        default:
            return COOP_SESSION_END_CLOSED;
    }
}

// True if data is one identity and nothing else. CoopIdentity_Read returns 0 on failure, so an empty payload would
// pass a plain comparison with its size.
static bool Identity_ReadAll(CoopIdentity* id, const uint8_t* data, uint16_t size) {
    uint16_t read = CoopIdentity_Read(id, data, size);

    return read != 0 && read == size;
}

// Level start on the wire: level, phase, run, roster, the values little-endian. The save goes in a message of its own.
#define LEVEL_START_HEAD 3
#define LEVEL_START_SIZE (LEVEL_START_HEAD + COOP_SESSION_PLAYERS + 4 * COOP_LEVEL_START_VALUES)

static void LevelStart_Write(const CoopLevelStart* start, uint8_t* out) {
    int i;

    *out++ = start->level;
    *out++ = start->phase;
    *out++ = start->run;
    memcpy(out, start->roster, COOP_SESSION_PLAYERS);
    out += COOP_SESSION_PLAYERS;
    for (i = 0; i < COOP_LEVEL_START_VALUES; i++) {
        uint32_t value = (uint32_t) start->values[i];

        *out++ = (uint8_t) value;
        *out++ = (uint8_t) (value >> 8);
        *out++ = (uint8_t) (value >> 16);
        *out++ = (uint8_t) (value >> 24);
    }
}

static void LevelStart_Read(CoopLevelStart* start, const uint8_t* data) {
    int i;

    start->level = *data++;
    start->phase = *data++;
    start->run = *data++;
    memcpy(start->roster, data, COOP_SESSION_PLAYERS);
    data += COOP_SESSION_PLAYERS;
    for (i = 0; i < COOP_LEVEL_START_VALUES; i++) {
        uint32_t value =
            (uint32_t) data[0] | ((uint32_t) data[1] << 8) | ((uint32_t) data[2] << 16) | ((uint32_t) data[3] << 24);

        start->values[i] = (int32_t) value;
        data += 4;
    }
}

static void Event_Init(CoopSessionEvent* ev, CoopSessionEventType type, int peer) {
    memset(ev, 0, sizeof(*ev));
    ev->type = type;
    ev->peer = peer;
    ev->text = "";
}

// The same event and text on the host and on the client that asked.
static void Event_LevelStart(CoopSession* s, CoopSessionEvent* ev) {
    Event_Init(ev, COOP_SESSION_EV_LEVEL_START, 0);
    ev->levelStart = &s->level;
}

static void Event_Recover(CoopSession* s, uint8_t reason, uint8_t player, CoopSessionEvent* ev) {
    Event_Init(ev, COOP_SESSION_EV_RECOVER, 0);
    ev->reason = reason;
    ev->playerIndex = player;
    CoopSession_RecoverText(reason, player, s->text, sizeof(s->text));
    ev->text = s->text;
}

static void Event_PickRefused(CoopSession* s, int peer, uint8_t character, CoopSessionEvent* ev) {
    Event_Init(ev, COOP_SESSION_EV_PICK_REFUSED, peer);
    ev->character = character;
    snprintf(s->text, sizeof(s->text), "%s is already taken.", CoopSession_CharacterName(character));
    ev->text = s->text;
}

// True if a SESSION_PICK or SESSION_PICK_REFUSE holds one character and nothing else.
static bool Character_Read(const CoopNetEvent* net) {
    return net->size == 1 && net->data[0] >= COOP_CHARACTER_FOX && net->data[0] < COOP_CHARACTER_COUNT;
}

// Follow-up item 8: a host peer may own one player slot, or two for a split-screen pair client.
static bool Host_PeerOwnsSeat(const CoopSession* s, int peer, int player) {
    const Peer* p;
    int i;

    if ((peer < 0) || (peer >= COOP_NET_MAX_PEERS)) {
        return false;
    }
    p = &s->peers[peer];
    for (i = 0; i < (int) p->seatCount; i++) {
        if (p->seats[i] == player) {
            return true;
        }
    }
    return false;
}

// Follow-up item 9: the other seat of the same split-screen pair on a game, or -1. On the host it comes from the
// peers and the away slots; on a client it comes from the host's room state.
int CoopSession_Partner(const CoopSession* s, int player) {
    int i, k;

    if ((s == NULL) || (player < 0) || (player >= COOP_SESSION_PLAYERS)) {
        return -1;
    }
    if (!s->isHost) {
        int partner = s->partner[player];

        return (partner >= 0 && partner < COOP_SESSION_PLAYERS && partner != player) ? partner : -1;
    }
    for (i = 0; i < COOP_NET_MAX_PEERS; i++) {
        const Peer* p = &s->peers[i];

        if ((p->state == PEER_JOINED) && (p->seatCount == 2)) {
            if (p->seats[0] == player) {
                return p->seats[1];
            }
            if (p->seats[1] == player) {
                return p->seats[0];
            }
        }
    }
    for (k = 0; k < COOP_SESSION_PLAYERS; k++) {
        if (s->away[k].on && (s->away[k].seatCount == 2)) {
            if (s->away[k].seats[0] == player) {
                return s->away[k].seats[1];
            }
            if (s->away[k].seats[1] == player) {
                return s->away[k].seats[0];
            }
        }
    }
    return -1;
}

static uint32_t Client_SelfMask(const CoopSession* s) {
    uint32_t mask = 0;
    int i;

    for (i = 0; i < (int) s->selfCount; i++) {
        mask |= 1u << s->selfSeats[i];
    }
    return mask;
}

// ---- Host ----

static void Host_RosterChanged(CoopSession* s) {
    int i;

    for (i = 0; i < COOP_NET_MAX_PEERS; i++) {
        s->peers[i].rosterDue = true;
    }
    s->rosterEvent = true;
}

static bool PlayerNames_Any(const CoopSessionNames* names) {
    int i;

    for (i = 0; i < COOP_SESSION_PLAYERS; i++) {
        if (names->name[i][0] != '\0') {
            return true;
        }
    }
    return false;
}

// Every joined client is owed the names as they are now (#258).
static void Host_PlayerNamesChanged(CoopSession* s) {
    int i;

    for (i = 0; i < COOP_NET_MAX_PEERS; i++) {
        s->peers[i].namesDue = true;
    }
}

// Follow-up item 9: every joined client is owed the room state (ready flags and split-screen pairs).
static void Host_RoomChanged(CoopSession* s) {
    int i;

    for (i = 0; i < COOP_NET_MAX_PEERS; i++) {
        if (s->peers[i].state == PEER_JOINED) {
            s->peers[i].readyDue = true;
        }
    }
}


// ---- Players' pictures ----

static void Session_ClearAvatar(CoopSession* s, int player) {
    s->avatars.present[player] = false;
    memset(s->avatars.rgb[player], 0, COOP_AVATAR_BYTES);
}

// A slot's picture changed on the host: every joined client is owed it now (or its clear). A transfer of that slot
// under way starts again from chunk 0.
static void Host_AvatarChanged(CoopSession* s, int player) {
    int i;

    for (i = 0; i < COOP_NET_MAX_PEERS; i++) {
        Peer* p = &s->peers[i];

        // A client is not sent its own picture back: it has it, on each of its seats.
        if ((p->state == PEER_JOINED) && !Host_PeerOwnsSeat(s, i, player)) {
            p->avatarDue[player] = true;
        }
        if (p->avatarSend == (uint8_t) (player + 1)) {
            p->avatarSend = 0;
            p->avatarChunk = 0;
        }
    }
}

// ---- Players' ship colors ----

// A slot's ship color changed on the host: every joined client is owed the current list.
static void Host_ShipsChanged(CoopSession* s) {
    int i;

    for (i = 0; i < COOP_NET_MAX_PEERS; i++) {
        s->peers[i].shipsDue = true;
    }
}

static bool AnyRgb(const uint8_t rgb[3]) {
    return (rgb[0] | rgb[1] | rgb[2]) != 0;
}

static bool CoopSessionShips_Any(const CoopSessionShips* ships) {
    int i;

    for (i = 0; i < COOP_SESSION_PLAYERS; i++) {
        if ((ships->scheme[i] != COOP_SHIP_SCHEME_DEFAULT) || (ships->accent[i] != COOP_SHIP_ACCENT_MATCH) ||
            (ships->model[i] != COOP_SHIP_MODEL_ARWING) || AnyRgb(ships->custom[i]) || AnyRgb(ships->accentCustom[i])) {
            return true;
        }
    }
    return false;
}

// A player has left its slot for good: its ship colors go back to Standard with the accent following it, and its ship
// model goes back to the Arwing.
static void Host_ShipClear(CoopSession* s, int player) {
    if ((s->ships.scheme[player] != COOP_SHIP_SCHEME_DEFAULT) ||
        (s->ships.accent[player] != COOP_SHIP_ACCENT_MATCH) || (s->ships.model[player] != COOP_SHIP_MODEL_ARWING) ||
        AnyRgb(s->ships.custom[player]) || AnyRgb(s->ships.accentCustom[player])) {
        s->ships.scheme[player] = COOP_SHIP_SCHEME_DEFAULT;
        s->ships.accent[player] = COOP_SHIP_ACCENT_MATCH;
        s->ships.model[player] = COOP_SHIP_MODEL_ARWING;
        memset(s->ships.custom[player], 0, 3);
        memset(s->ships.accentCustom[player], 0, 3);
        Host_ShipsChanged(s);
    }
}

// A player has left its slot for good: its picture goes with it.
static void Host_AvatarClear(CoopSession* s, int player) {
    if (s->avatars.present[player]) {
        Session_ClearAvatar(s, player);
        Host_AvatarChanged(s, player);
    }
}

// A new connection starts from no pictures: it is owed every picture the roster has now.
static void Host_AvatarsTo(CoopSession* s, int peer) {
    int i;

    if ((peer < 0) || (peer >= COOP_NET_MAX_PEERS)) {
        return;
    }
    for (i = 0; i < COOP_SESSION_PLAYERS; i++) {
        if (s->avatars.present[i] && !Host_PeerOwnsSeat(s, peer, i)) {
            s->peers[peer].avatarDue[i] = true;
        }
    }
}

// One SESSION_AVATAR chunk from data for `player`: header u8 player, u8 chunk, u8 count. count 0 clears the picture
// (size 3); otherwise count is COOP_SESSION_AVATAR_CHUNKS and the payload is that chunk of the picture. False if
// malformed.
static bool Avatar_ChunkRead(const uint8_t* data, uint16_t size, uint8_t player, uint8_t* chunk, uint8_t* count,
                             const uint8_t** payload, uint16_t* payloadSize) {
    uint16_t offset;
    uint16_t left;
    uint16_t expected;

    if ((size < 3) || (data[0] != player)) {
        return false;
    }
    *chunk = data[1];
    *count = data[2];
    if (*count == 0) {
        if ((*chunk != 0) || (size != 3)) {
            return false;
        }
        *payload = NULL;
        *payloadSize = 0;
        return true;
    }
    if ((*count != COOP_SESSION_AVATAR_CHUNKS) || (*chunk >= *count)) {
        return false;
    }
    offset = (uint16_t) (*chunk * COOP_SESSION_AVATAR_CHUNK);
    left = (uint16_t) (COOP_AVATAR_BYTES - offset);
    expected = (left > COOP_SESSION_AVATAR_CHUNK) ? (uint16_t) COOP_SESSION_AVATAR_CHUNK : left;
    if (size != (uint16_t) (3 + expected)) {
        return false;
    }
    *payload = data + 3;
    *payloadSize = expected;
    return true;
}

// Host: sends this peer at most two chunks of the pictures it is owed, so a full window does not hold other messages
// back. A slot with no picture sends its clear instead.
static void Host_SendAvatar(CoopSession* s, int peer, Peer* p) {
    int step;

    if (p->avatarSend == 0) {
        int j;

        for (j = 0; j < COOP_SESSION_PLAYERS; j++) {
            if (p->avatarDue[j]) {
                p->avatarSend = (uint8_t) (j + 1);
                p->avatarChunk = 0;
                break;
            }
        }
        if (p->avatarSend == 0) {
            return;
        }
    }
    for (step = 0; step < 2; step++) {
        int player = (int) p->avatarSend - 1;

        if (!s->avatars.present[player]) {
            s->buffer[0] = (uint8_t) player;
            s->buffer[1] = 0;
            s->buffer[2] = 0;
            if (!s->t->ops->send(s->t, peer, COOP_MSG_SESSION_AVATAR, s->buffer, 3, COOP_NET_RELIABLE)) {
                return;
            }
            p->avatarDue[player] = false;
            p->avatarSend = 0;
            p->avatarChunk = 0;
            return;
        }
        {
            uint16_t offset = (uint16_t) (p->avatarChunk * COOP_SESSION_AVATAR_CHUNK);
            uint16_t left = (uint16_t) (COOP_AVATAR_BYTES - offset);
            uint16_t length = (left > COOP_SESSION_AVATAR_CHUNK) ? (uint16_t) COOP_SESSION_AVATAR_CHUNK : left;

            s->buffer[0] = (uint8_t) player;
            s->buffer[1] = p->avatarChunk;
            s->buffer[2] = (uint8_t) COOP_SESSION_AVATAR_CHUNKS;
            memcpy(s->buffer + 3, s->avatars.rgb[player] + offset, length);
            if (!s->t->ops->send(s->t, peer, COOP_MSG_SESSION_AVATAR, s->buffer, (uint16_t) (3 + length),
                                 COOP_NET_RELIABLE)) {
                return;
            }
            if ((uint8_t) (p->avatarChunk + 1) >= COOP_SESSION_AVATAR_CHUNKS) {
                p->avatarDue[player] = false;
                p->avatarSend = 0;
                p->avatarChunk = 0;
                return;
            }
            p->avatarChunk++;
        }
    }
}

// Follow-up item 6: one picture per local seat. The host has only local seat 0.
void CoopSession_SetSeatAvatar(CoopSession* s, int local, const uint8_t* rgb) {
    if ((s == NULL) || (local < 0) || (local >= 2) || (s->isHost && (local != 0))) {
        return;
    }
    if (rgb == NULL) {
        if (!s->hasOwnAvatar[local]) {
            return;
        }
        memset(s->ownAvatar[local], 0, sizeof(s->ownAvatar[local]));
        s->hasOwnAvatar[local] = false;
    } else {
        if (s->hasOwnAvatar[local] && (memcmp(s->ownAvatar[local], rgb, COOP_AVATAR_BYTES) == 0)) {
            return;
        }
        memcpy(s->ownAvatar[local], rgb, COOP_AVATAR_BYTES);
        s->hasOwnAvatar[local] = true;
    }
    if (s->isHost) {
        bool changed = (s->avatars.present[0] != s->hasOwnAvatar[0]) ||
                       (s->hasOwnAvatar[0] && (memcmp(s->avatars.rgb[0], s->ownAvatar[0], COOP_AVATAR_BYTES) != 0));

        if (changed) {
            if (s->hasOwnAvatar[0]) {
                memcpy(s->avatars.rgb[0], s->ownAvatar[0], COOP_AVATAR_BYTES);
                s->avatars.present[0] = true;
            } else {
                Session_ClearAvatar(s, 0);
            }
            Host_AvatarChanged(s, 0);
        }
        return;
    }
    // A client sends its picture after the welcome; in a session that is running it shows at once, the host's copy
    // follows. Before the welcome the slot is not known yet: the welcome sets it, then the send goes out.
    s->avatarSendPending[local] = true;
    s->sendAvatarChunk[local] = 0;
    if (s->client == CLIENT_ACTIVE) {
        int seat = CoopSession_SelfSeat(s, local);

        if (seat < 0) {
            return;
        }
        s->avatarRecvChunk[seat] = 0;
        if (s->hasOwnAvatar[local]) {
            memcpy(s->avatars.rgb[seat], s->ownAvatar[local], COOP_AVATAR_BYTES);
            s->avatars.present[seat] = true;
        } else {
            Session_ClearAvatar(s, seat);
        }
    }
}

void CoopSession_SetAvatar(CoopSession* s, const uint8_t* rgb) {
    CoopSession_SetSeatAvatar(s, 0, rgb);
}

const CoopSessionAvatars* CoopSession_Avatars(const CoopSession* s) {
    return &s->avatars;
}

// Follow-up item 11: set one local seat's scheme; the host has only local seat 0.
void CoopSession_SetSeatShip(CoopSession* s, int local, uint8_t scheme) {
    if ((s == NULL) || (local < 0) || (local >= 2) || (s->isHost && (local != 0))) {
        return;
    }
    if (scheme >= COOP_SHIP_SCHEME_COUNT) {
        scheme = COOP_SHIP_SCHEME_DEFAULT;
    }
    if (scheme == s->ownShip[local]) {
        return;
    }
    s->ownShip[local] = scheme;
    if (s->isHost) {
        if (s->ships.scheme[0] != scheme) {
            s->ships.scheme[0] = scheme;
            Host_ShipsChanged(s);
        }
        return;
    }
    // A client sends its scheme after the welcome; in a session that is running it shows at once, the host's copy
    // follows. Before the welcome the slot is not known yet: the welcome sets it, then the send goes out.
    if (s->client == CLIENT_ACTIVE) {
        int seat = CoopSession_SelfSeat(s, local);

        if (seat >= 0) {
            s->ships.scheme[seat] = scheme;
        }
    }
}

void CoopSession_SetShip(CoopSession* s, uint8_t scheme) {
    CoopSession_SetSeatShip(s, 0, scheme);
}

// Two-color vehicles: set one local seat's accent choice. Same flow as CoopSession_SetSeatShip: the host updates slot
// 0 and owes every client the list; a client shows its own at once and sends it after the welcome.
void CoopSession_SetSeatShipAccent(CoopSession* s, int local, uint8_t accent) {
    if ((s == NULL) || (local < 0) || (local >= 2) || (s->isHost && (local != 0))) {
        return;
    }
    if (accent >= COOP_SHIP_ACCENT_COUNT) {
        accent = COOP_SHIP_ACCENT_MATCH;
    }
    if (accent == s->ownAccent[local]) {
        return;
    }
    s->ownAccent[local] = accent;
    if (s->isHost) {
        if (s->ships.accent[0] != accent) {
            s->ships.accent[0] = accent;
            Host_ShipsChanged(s);
        }
        return;
    }
    if (s->client == CLIENT_ACTIVE) {
        int seat = CoopSession_SelfSeat(s, local);

        if (seat >= 0) {
            s->ships.accent[seat] = accent;
        }
    }
}

void CoopSession_SetShipAccent(CoopSession* s, uint8_t accent) {
    CoopSession_SetSeatShipAccent(s, 0, accent);
}

// Full color picker: one local seat's custom primary RGB. Same flow as CoopSession_SetSeatShip.
void CoopSession_SetSeatShipCustom(CoopSession* s, int local, const uint8_t rgb[3]) {
    if ((s == NULL) || (rgb == NULL) || (local < 0) || (local >= 2) || (s->isHost && (local != 0))) {
        return;
    }
    if (memcmp(s->ownCustom[local], rgb, 3) == 0) {
        return;
    }
    memcpy(s->ownCustom[local], rgb, 3);
    if (s->isHost) {
        if (memcmp(s->ships.custom[0], rgb, 3) != 0) {
            memcpy(s->ships.custom[0], rgb, 3);
            Host_ShipsChanged(s);
        }
        return;
    }
    if (s->client == CLIENT_ACTIVE) {
        int seat = CoopSession_SelfSeat(s, local);

        if (seat >= 0) {
            memcpy(s->ships.custom[seat], rgb, 3);
        }
    }
}

void CoopSession_SetShipCustom(CoopSession* s, const uint8_t rgb[3]) {
    CoopSession_SetSeatShipCustom(s, 0, rgb);
}

void CoopSession_SetSeatShipAccentCustom(CoopSession* s, int local, const uint8_t rgb[3]) {
    if ((s == NULL) || (rgb == NULL) || (local < 0) || (local >= 2) || (s->isHost && (local != 0))) {
        return;
    }
    if (memcmp(s->ownAccentCustom[local], rgb, 3) == 0) {
        return;
    }
    memcpy(s->ownAccentCustom[local], rgb, 3);
    if (s->isHost) {
        if (memcmp(s->ships.accentCustom[0], rgb, 3) != 0) {
            memcpy(s->ships.accentCustom[0], rgb, 3);
            Host_ShipsChanged(s);
        }
        return;
    }
    if (s->client == CLIENT_ACTIVE) {
        int seat = CoopSession_SelfSeat(s, local);

        if (seat >= 0) {
            memcpy(s->ships.accentCustom[seat], rgb, 3);
        }
    }
}

void CoopSession_SetShipAccentCustom(CoopSession* s, const uint8_t rgb[3]) {
    CoopSession_SetSeatShipAccentCustom(s, 0, rgb);
}

// Ship models: set one local seat's ship model id. Same flow as CoopSession_SetSeatShip: the host updates slot 0 and
// owes every client the list; a client shows its own at once and sends it after the welcome. A value that is no model
// becomes the Arwing (0).
void CoopSession_SetSeatShipModel(CoopSession* s, int local, uint8_t model) {
    if ((s == NULL) || (local < 0) || (local >= 2) || (s->isHost && (local != 0))) {
        return;
    }
    if (model >= COOP_SHIP_MODEL_COUNT) {
        model = COOP_SHIP_MODEL_ARWING;
    }
    if (model == s->ownModel[local]) {
        return;
    }
    s->ownModel[local] = model;
    if (s->isHost) {
        if (s->ships.model[0] != model) {
            s->ships.model[0] = model;
            Host_ShipsChanged(s);
        }
        return;
    }
    if (s->client == CLIENT_ACTIVE) {
        int seat = CoopSession_SelfSeat(s, local);

        if (seat >= 0) {
            s->ships.model[seat] = model;
        }
    }
}

void CoopSession_SetShipModel(CoopSession* s, uint8_t model) {
    CoopSession_SetSeatShipModel(s, 0, model);
}

const CoopSessionShips* CoopSession_Ships(const CoopSession* s) {
    return &s->ships;
}

// Follow-up item 9: ready check. The host is always ready; a client sets its own state (both seats of a split-screen
// pair together). False on a client once a level has started.
bool CoopSession_SetReady(CoopSession* s, bool ready) {
    int local;

    if (s == NULL) {
        return false;
    }
    if (s->isHost) {
        s->ready[0] = 1;
        return true;
    }
    if (s->started) {
        return false;
    }
    s->ownReady = ready ? 1u : 0u;
    if (s->client == CLIENT_ACTIVE) {
        for (local = 0; local < (int) s->selfCount; local++) {
            int seat = CoopSession_SelfSeat(s, local);

            if (seat >= 0) {
                s->ready[seat] = s->ownReady;
            }
        }
    }
    return true;
}

bool CoopSession_Ready(const CoopSession* s, int player) {
    if ((s == NULL) || (player < 0) || (player >= COOP_SESSION_PLAYERS)) {
        return false;
    }
    return s->ready[player] != 0;
}

bool CoopSession_SetReadyCheck(CoopSession* s, bool on) {
    if ((s == NULL) || !s->isHost) {
        return false;
    }
    if (s->readyCheck != on) {
        s->readyCheck = on;
        Host_RoomChanged(s);
    }
    return true;
}

bool CoopSession_ReadyCheck(const CoopSession* s) {
    return (s != NULL) && s->readyCheck;
}

bool CoopSession_SetRoomInfo(CoopSession* s, const CoopRoomInfo* info) {
    CoopRoomInfo clean;
    int i;

    if ((s == NULL) || !s->isHost || (info == NULL)) {
        return false;
    }
    memset(&clean, 0, sizeof(clean));
    clean.valid = true;
    clean.balance = info->balance ? 1u : 0u;
    clean.sharedLives = info->sharedLives ? 1u : 0u;
    clean.lives = (info->lives <= 9) ? info->lives : 0u;
    clean.friendlyFire = (info->friendlyFire <= 2) ? info->friendlyFire : 0u;
    clean.maxPlayers = ((info->maxPlayers >= COOP_SESSION_MIN_PLAYERS) && (info->maxPlayers <= COOP_SESSION_PLAYERS))
                           ? info->maxPlayers
                           : (uint8_t) COOP_SESSION_PLAYERS;
    clean.lateJoin = info->lateJoin ? 1u : 0u;
    clean.readyCheck = info->readyCheck ? 1u : 0u;
    clean.mode = info->mode;
    clean.level = info->level;
    clean.countdown = (info->countdown <= 3) ? info->countdown : 0u;
    snprintf(clean.modeName, sizeof(clean.modeName), "%s", info->modeName);
    snprintf(clean.levelName, sizeof(clean.levelName), "%s", info->levelName);
    // Every field is one byte or a char array, so the zeroed struct and the stored copy compare as bytes.
    if (s->roomInfo.valid && (memcmp(&s->roomInfo, &clean, sizeof(clean)) == 0)) {
        return true;
    }
    s->roomInfo = clean;
    for (i = 0; i < COOP_NET_MAX_PEERS; i++) {
        if (s->peers[i].state == PEER_JOINED) {
            s->peers[i].roomInfoDue = true;
        }
    }
    return true;
}

bool CoopSession_RoomInfo(const CoopSession* s, CoopRoomInfo* out) {
    if ((s == NULL) || (out == NULL) || !s->roomInfo.valid) {
        return false;
    }
    *out = s->roomInfo;
    return true;
}

static bool Host_RosterEvent(CoopSession* s, CoopSessionEvent* ev) {
    if (!s->rosterEvent) {
        return false;
    }
    s->rosterEvent = false;
    Event_Init(ev, COOP_SESSION_EV_ROSTER, 0);
    return true;
}

static bool Host_LevelEvent(CoopSession* s, CoopSessionEvent* ev) {
    if (!s->levelEvent) {
        return false;
    }
    s->levelEvent = false;
    Event_LevelStart(s, ev);
    return true;
}

// What a full window held back stays owed. A later change needs no queue: the roster that goes out is the current one.
static void Host_SendOwed(CoopSession* s) {
    int i;

    for (i = 0; i < COOP_NET_MAX_PEERS; i++) {
        Peer* p = &s->peers[i];

        if (p->state != PEER_JOINED) {
            continue;
        }
        if (p->refusedPick != 0 &&
            s->t->ops->send(s->t, i, COOP_MSG_SESSION_PICK_REFUSE, &p->refusedPick, 1, COOP_NET_RELIABLE)) {
            p->refusedPick = 0;
        }
        if (p->rosterDue && s->t->ops->send(s->t, i, COOP_MSG_SESSION_ROSTER, s->roster.character,
                                            sizeof(s->roster.character), COOP_NET_RELIABLE)) {
            p->rosterDue = false;
        }
        if (p->namesDue) {
            uint16_t size = PlayerNames_Write(&s->names, 0, COOP_SESSION_PLAYERS, s->buffer);

            if (s->t->ops->send(s->t, i, COOP_MSG_SESSION_NAME, s->buffer, size, COOP_NET_RELIABLE)) {
                p->namesDue = false;
            }
        }
        if (p->shipsDue) {
            uint8_t* at = s->buffer;
            int k;

            memcpy(at, s->ships.scheme, COOP_SESSION_PLAYERS);
            at += COOP_SESSION_PLAYERS;
            memcpy(at, s->ships.accent, COOP_SESSION_PLAYERS);
            at += COOP_SESSION_PLAYERS;
            memcpy(at, s->ships.model, COOP_SESSION_PLAYERS);
            at += COOP_SESSION_PLAYERS;
            for (k = 0; k < COOP_SESSION_PLAYERS; k++) {
                memcpy(at, s->ships.custom[k], 3);
                at += 3;
                memcpy(at, s->ships.accentCustom[k], 3);
                at += 3;
            }
            if (s->t->ops->send(s->t, i, COOP_MSG_SESSION_SHIP, s->buffer, COOP_SESSION_SHIP_LIST_SIZE,
                                COOP_NET_RELIABLE)) {
                p->shipsDue = false;
            }
        }
        if (p->readyDue) {
            int k;
            bool wanted = s->readyCheck;
            bool needed;

            for (k = 1; k < COOP_SESSION_PLAYERS; k++) {
                if (s->ready[k] || (CoopSession_Partner(s, k) >= 0)) {
                    wanted = true;
                }
            }
            needed = wanted || p->roomShared;
            if (!needed) {
                p->readyDue = false;
            } else {
                for (k = 0; k < COOP_SESSION_PLAYERS; k++) {
                    int partner = CoopSession_Partner(s, k);

                    s->buffer[k] = s->ready[k] ? 1u : 0u;
                    s->buffer[COOP_SESSION_PLAYERS + k] = (partner >= 0) ? (uint8_t) partner : 0xFFu;
                }
                s->buffer[COOP_SESSION_PLAYERS * 2] = s->readyCheck ? 1u : 0u;
                if (s->t->ops->send(s->t, i, COOP_MSG_SESSION_READY, s->buffer, COOP_SESSION_PLAYERS * 2 + 1,
                                    COOP_NET_RELIABLE)) {
                    p->readyDue = false;
                    p->roomShared = wanted;
                }
            }
        }
        if (p->roomInfoDue && s->roomInfo.valid) {
            uint16_t size = RoomInfo_Write(&s->roomInfo, s->buffer);

            if (s->t->ops->send(s->t, i, COOP_MSG_SESSION_ROOM, s->buffer, size, COOP_NET_RELIABLE)) {
                p->roomInfoDue = false;
            }
        }
        if (p->recoverDue) {
            uint8_t recover[2] = { s->recoverReason, s->recoverPlayer };

            if (s->t->ops->send(s->t, i, COOP_MSG_SESSION_RECOVER, recover, sizeof(recover), COOP_NET_RELIABLE)) {
                p->recoverDue = false;
            }
        }
        if (p->saveDue && !p->recoverDue &&
            s->t->ops->send(s->t, i, COOP_MSG_SESSION_SAVE, s->level.save, COOP_SAVE_SIZE, COOP_NET_RELIABLE)) {
            p->saveDue = false;
        }
        if (p->levelDue && !p->saveDue) {
            LevelStart_Write(&s->level, s->buffer);
            if (s->t->ops->send(s->t, i, COOP_MSG_SESSION_LEVEL_START, s->buffer, LEVEL_START_SIZE,
                                COOP_NET_RELIABLE)) {
                p->levelDue = false;
            }
        }
        Host_SendAvatar(s, i, p);
    }
}

static int Host_JoinedCount(const CoopSession* s) {
    int count = 0;
    int i;

    for (i = 0; i < COOP_NET_MAX_PEERS; i++) {
        if ((s->peers[i].state == PEER_JOINED) && !s->peers[i].spectator) {
            count++;
        }
    }
    return count;
}

static uint32_t Session_RejoinMs(const CoopSession* s) {
    return s->resume ? COOP_SESSION_RESUME_MS : COOP_SESSION_REJOIN_MS;
}

static bool Host_AnyAway(const CoopSession* s) {
    int i;

    for (i = 1; i < COOP_SESSION_PLAYERS; i++) {
        if (s->away[i].on) {
            return true;
        }
    }
    return false;
}

static void Host_OweEvent(CoopSession* s, const Queued* q) {
    if (s->queueCount < QUEUE_SIZE) {
        s->queue[(s->queueHead + s->queueCount++) % QUEUE_SIZE] = *q;
    }
}

// The level cannot go on as it is: every client that is there is told, and so is the owner. The new level start goes
// out from Host_Recovery, once nobody is waited for.
static void Host_RecoverBegin(CoopSession* s, uint8_t reason, uint8_t player) {
    Queued q = { COOP_SESSION_EV_RECOVER, 0, 0, reason, player, false, 0 };
    int i;

    s->recovering = true;
    s->recoverReason = reason;
    s->recoverPlayer = player;
    for (i = 0; i < COOP_NET_MAX_PEERS; i++) {
        s->peers[i].recoverDue = s->peers[i].state == PEER_JOINED;
    }
    Host_OweEvent(s, &q);
}

// A player slot is free for good: its character, name, picture, ship color and ready flag go with it.
static void Host_ClearSeat(CoopSession* s, int seat) {
    s->roster.character[seat] = COOP_CHARACTER_NO_PLAYER;
    if (s->names.name[seat][0] != '\0') { // its name goes with it (#258)
        s->names.name[seat][0] = '\0';
        Host_PlayerNamesChanged(s);
    }
    s->ready[seat] = 0;
    Host_AvatarClear(s, seat);
    Host_ShipClear(s, seat);
    Host_RoomChanged(s);
    Host_RosterChanged(s);
}

// A client that joined is gone. Before the level its slot and its character are free at once, and nothing is kept for
// its return. In a level a client whose connection timed out keeps both for COOP_SESSION_REJOIN_MS, if the session has
// an id to come back with; and whoever goes, the others start the level again. With nobody else there is nothing to
// recover, and the owner ends the session. A split-screen pair owns two seats, and both go or stay together.
static void Host_Left(CoopSession* s, int peer, CoopSessionEnd end, CoopSessionEvent* ev) {
    bool away = s->started && end == COOP_SESSION_END_TIMEOUT && s->id != 0;
    Peer* p = &s->peers[peer];
    uint8_t seats[2];
    int seatCount = (p->seatCount > 0) ? (int) p->seatCount : 1;
    int i;

    if (p->spectator) {
        // Follow-up item 1: a spectator holds no seat: nothing to clear or keep, and no recovery.
        p->spectator = false;
        Event_Init(ev, COOP_SESSION_EV_LEFT, peer);
        ev->end = end;
        ev->spectator = true;
        ev->text = CoopSession_EndText(ev->end);
        return;
    }
    if (p->seatCount == 0) {
        seats[0] = (uint8_t) (peer + 1);
    } else {
        seats[0] = p->seats[0];
        if (seatCount > 1) {
            seats[1] = p->seats[1];
        }
    }
    if (away) {
        for (i = 0; i < seatCount; i++) {
            int seat = seats[i];

            s->away[seat].on = true;
            s->away[seat].since = s->nowMs;
            s->away[seat].seats[0] = seats[0];
            s->away[seat].seats[1] = (uint8_t) ((seatCount > 1) ? seats[1] : 0);
            s->away[seat].seatCount = (uint8_t) seatCount;
            s->away[seat].peer = (int8_t) peer;
        }
    } else {
        for (i = 0; i < seatCount; i++) {
            Host_ClearSeat(s, seats[i]);
        }
    }
    if (s->started) {
        if (away && s->resume) {
            // Nothing starts again while the slot is kept: the games stand where they are, and the player comes back
            // into the level (Host_Rejoin), or the wait ends (Host_AwayExpiry).
        } else if (Host_JoinedCount(s) > 0 || Host_AnyAway(s)) {
            Host_RecoverBegin(s, away ? COOP_RECOVER_LOST : COOP_RECOVER_LEFT, seats[0]);
        } else {
            s->recovering = false;
        }
    }
    Host_RoomChanged(s);
    Event_Init(ev, COOP_SESSION_EV_LEFT, peer);
    ev->end = end;
    ev->away = away;
    ev->text = CoopSession_EndText(ev->end);
}

// The level again, from the restart point, for everyone who is there now.
static void Host_Restart(CoopSession* s) {
    uint8_t run = (uint8_t) (s->level.run + 1);
    int i;

    s->level = s->restart;
    s->level.run = (run != 0) ? run : 1;
    memcpy(s->level.roster, s->roster.character, COOP_SESSION_PLAYERS);
    s->levelEvent = true;
    s->recovering = false;
    for (i = 0; i < COOP_NET_MAX_PEERS; i++) {
        Peer* p = &s->peers[i];

        p->saveDue = true;
        p->levelDue = true;
    }
}

// While a recovery runs: a player who did not come back in time is gone for good, and once nobody is waited for the
// level starts again. A connection in its handshake is waited for, as it may be the player coming back; that ends
// within COOP_SESSION_HANDSHAKE_MS. True if ev was filled in.
static bool Host_Recovery(CoopSession* s, uint32_t nowMs, CoopSessionEvent* ev) {
    int i;

    if (!s->recovering) {
        return false;
    }
    for (i = 0; i < COOP_NET_MAX_PEERS; i++) {
        if (s->peers[i].state == PEER_WAIT_HELLO) {
            return false;
        }
    }
    for (i = 1; i < COOP_SESSION_PLAYERS; i++) {
        if (s->away[i].on && nowMs - s->away[i].since >= Session_RejoinMs(s)) {
            uint8_t seats[2];
            int count = (s->away[i].seatCount > 0) ? (int) s->away[i].seatCount : 1;
            int k;

            seats[0] = (s->away[i].seatCount > 0) ? s->away[i].seats[0] : (uint8_t) i;
            seats[1] = (count > 1) ? s->away[i].seats[1] : 0;
            for (k = 0; k < count; k++) {
                s->away[seats[k]].on = false;
                Host_ClearSeat(s, seats[k]);
            }
            s->recovering = Host_JoinedCount(s) > 0 || Host_AnyAway(s);
            Event_Init(ev, COOP_SESSION_EV_LEFT, (s->away[i].peer >= 0) ? s->away[i].peer : (i - 1));
            ev->end = COOP_SESSION_END_TIMEOUT;
            ev->text = CoopSession_EndText(COOP_SESSION_END_TIMEOUT);
            return true;
        }
    }
    if (Host_AnyAway(s)) {
        return false;
    }
    if (Host_JoinedCount(s) == 0) {
        s->recovering = false;
        return false;
    }
    Host_Restart(s);
    return false;
}

// A session that resumes: the wait for a player who was lost is over, and it is gone for good. The others start the level
// again, if there are any (RECOVER says so); with nobody left the owner ends the session on the LEFT event. True if ev
// was filled in.
static bool Host_AwayExpiry(CoopSession* s, uint32_t nowMs, CoopSessionEvent* ev) {
    int i;

    if (!s->resume || s->recovering) {
        return false;
    }
    for (i = 1; i < COOP_SESSION_PLAYERS; i++) {
        if (!s->away[i].on || (nowMs - s->away[i].since) < Session_RejoinMs(s)) {
            continue;
        }
        {
            uint8_t seats[2];
            int count = (s->away[i].seatCount > 0) ? (int) s->away[i].seatCount : 1;
            int k;

            seats[0] = (s->away[i].seatCount > 0) ? s->away[i].seats[0] : (uint8_t) i;
            seats[1] = (count > 1) ? s->away[i].seats[1] : 0;
            for (k = 0; k < count; k++) {
                s->away[seats[k]].on = false;
                Host_ClearSeat(s, seats[k]);
            }
        }
        if (Host_JoinedCount(s) > 0 || Host_AnyAway(s)) {
            Host_RecoverBegin(s, COOP_RECOVER_GONE, (uint8_t) i);
        }
        Event_Init(ev, COOP_SESSION_EV_LEFT, (s->away[i].peer >= 0) ? s->away[i].peer : (i - 1));
        ev->end = COOP_SESSION_END_TIMEOUT;
        ev->text = CoopSession_EndText(COOP_SESSION_END_TIMEOUT);
        return true;
    }
    return false;
}

// An event the owner is owed. True if ev was filled in.
static bool Host_OwedEvent(CoopSession* s, CoopSessionEvent* ev) {
    const Queued* q;

    if (s->queueCount == 0) {
        return false;
    }
    q = &s->queue[s->queueHead];
    s->queueHead = (uint8_t) ((s->queueHead + 1) % QUEUE_SIZE);
    s->queueCount--;
    switch (q->type) {
        case COOP_SESSION_EV_RECOVER:
            Event_Recover(s, q->reason, q->player, ev);
            break;
        case COOP_SESSION_EV_JOINED:
            Event_Init(ev, COOP_SESSION_EV_JOINED, q->peer);
            ev->playerIndex = q->player;
            ev->seatCount = (q->seatCount != 0) ? q->seatCount : 1;
            ev->diff = q->diff;
            ev->rejoined = true;
            ev->resume = q->resume;
            CoopIdentity_Describe(q->diff, &s->local, &s->peers[q->peer].identity, s->text, sizeof(s->text));
            ev->text = s->text;
            break;
        default:
            Event_Init(ev, COOP_SESSION_EV_LEFT, q->peer);
            ev->end = (CoopSessionEnd) q->end;
            ev->away = q->away;
            ev->text = CoopSession_EndText((CoopSessionEnd) q->end);
            break;
    }
    return true;
}

#define STARTED_TEXT "The level has already started, so nobody can join this game now."
#define UNKNOWN_TEXT "The host is not running the session this game was in, so it cannot come back to it."
#define CLOSED_TEXT "The host closed the room to new players."
#define FULL_TEXT "The room is full, or no wingman is free."
#define JOIN_CODE_TEXT "This room needs a join code."

static void Host_Refuse(CoopSession* s, int peer, uint32_t reasons, uint32_t nowMs, CoopSessionEvent* ev) {
    Peer* p = &s->peers[peer];
    uint16_t size;

    s->buffer[0] = (uint8_t) reasons;
    s->buffer[1] = (uint8_t) (reasons >> 8);
    s->buffer[2] = (uint8_t) (reasons >> 16);
    s->buffer[3] = (uint8_t) (reasons >> 24);
    size = CoopIdentity_Write(&s->local, s->buffer + 4, sizeof(s->buffer) - 4);
    if (size == 0 ||
        !s->t->ops->send(s->t, peer, COOP_MSG_SESSION_REFUSE, s->buffer, (uint16_t) (size + 4), COOP_NET_RELIABLE)) {
        // Nothing would reach the client; it ends with a timeout of its own.
        s->t->ops->disconnect(s->t, peer);
        p->state = PEER_FREE;
    } else {
        p->state = PEER_REFUSED;
        p->since = nowMs;
    }

    Event_Init(ev, COOP_SESSION_EV_REFUSED, peer);
    ev->diff = reasons;
    ev->end = COOP_SESSION_END_REFUSED;
    if (reasons & COOP_SESSION_REFUSE_MALFORMED) {
        snprintf(s->text, sizeof(s->text), "%s", CoopSession_EndText(COOP_SESSION_END_BAD_MESSAGE));
    } else if (reasons & COOP_SESSION_REFUSE_UNKNOWN) {
        snprintf(s->text, sizeof(s->text), "%s", UNKNOWN_TEXT);
    } else if (reasons & COOP_SESSION_REFUSE_STARTED) {
        snprintf(s->text, sizeof(s->text), "%s", STARTED_TEXT);
    } else if (reasons & COOP_SESSION_REFUSE_CLOSED) {
        snprintf(s->text, sizeof(s->text), "%s", CLOSED_TEXT);
    } else if (reasons & COOP_SESSION_REFUSE_FULL) {
        snprintf(s->text, sizeof(s->text), "%s", FULL_TEXT);
    } else if (reasons & COOP_SESSION_REFUSE_JOIN_CODE) {
        snprintf(s->text, sizeof(s->text), "%s", JOIN_CODE_TEXT);
    } else if (reasons == 0) {
        snprintf(s->text, sizeof(s->text), "%s", CoopSession_EndText(COOP_SESSION_END_NO_HANDSHAKE));
    } else {
        CoopIdentity_Describe(reasons, &s->local, &p->identity, s->text, sizeof(s->text));
    }
    ev->text = s->text;
}

// True if the identity the peer at `peer` sent goes with ours, with what only warns in *out. Otherwise the peer is
// refused, and ev says so.
static bool Host_IdentityFits(CoopSession* s, int peer, uint32_t nowMs, CoopSessionEvent* ev, uint32_t* out) {
    uint32_t diff = CoopIdentity_Compare(&s->local, &s->peers[peer].identity);

    *out = diff;
    if (diff & COOP_ID_DIFF_REFUSE) {
        // Every bit goes along, the platform too, so both players see everything that differs.
        Host_Refuse(s, peer, diff, nowMs, ev);
        return false;
    }
    return true;
}

// Follow-up item 5: HELLO is one flags byte, then the 8-byte join code (zero padded, empty for an open room), then the
// identity. Both ends read the code with the same strict check: upper-case letters or digits, then zero to the end.
#define HELLO_HEAD (1 + COOP_SESSION_JOIN_CODE_LEN)

static bool JoinCode_FromWire(const uint8_t* data, char out[COOP_SESSION_JOIN_CODE_LEN + 1]) {
    int i;
    bool ended = false;

    memset(out, 0, COOP_SESSION_JOIN_CODE_LEN + 1);
    for (i = 0; i < COOP_SESSION_JOIN_CODE_LEN; i++) {
        uint8_t c = data[i];

        if (c == 0) {
            ended = true;
            continue;
        }
        if (ended || !(((c >= 'A') && (c <= 'Z')) || ((c >= '0') && (c <= '9')))) {
            return false;
        }
        out[i] = (char) c;
    }
    out[COOP_SESSION_JOIN_CODE_LEN] = '\0';
    return true;
}

// The welcome: the first player slot, the session id, the second slot of a split-screen pair (0 for one player),
// then this game's identity. False if it could not go.
#define WELCOME_HEAD 10

static bool Host_SendWelcome(CoopSession* s, int peer, uint8_t seat0, uint8_t seat1) {
    uint16_t size;
    int i;

    s->buffer[0] = seat0;
    for (i = 0; i < 8; i++) {
        s->buffer[1 + i] = (uint8_t) (s->id >> (8 * i));
    }
    s->buffer[9] = seat1;
    size = CoopIdentity_Write(&s->local, s->buffer + WELCOME_HEAD, sizeof(s->buffer) - WELCOME_HEAD);
    return size != 0 && s->t->ops->send(s->t, peer, COOP_MSG_SESSION_WELCOME, s->buffer,
                                        (uint16_t) (size + WELCOME_HEAD), COOP_NET_RELIABLE);
}

static uint64_t SessionId_Read(const uint8_t* data) {
    uint64_t id = 0;
    int i;

    for (i = 0; i < 8; i++) {
        id |= (uint64_t) data[i] << (8 * i);
    }
    return id;
}

// SESSION_REJOIN: the session id, the characters the player flew (one, then a second for a split-screen pair, 0 for
// one player), its identity. A player of this session whose seats are kept gets them back; if its old connection still
// stands, that one is dropped, as the player says it is dead. Seats are explicit, not the peer's index. Anyone else
// is refused: another id as UNKNOWN, characters nothing is kept for as STARTED.
#define REJOIN_HEAD 10

static int Host_JoinedPeerAt(const CoopSession* s, int seat) {
    int i, j;

    for (i = 0; i < COOP_NET_MAX_PEERS; i++) {
        if (s->peers[i].state != PEER_JOINED) {
            continue;
        }
        for (j = 0; j < (int) s->peers[i].seatCount; j++) {
            if (s->peers[i].seats[j] == seat) {
                return i;
            }
        }
    }
    return -1;
}

static int Host_AwaySeatOf(const CoopSession* s, uint8_t character) {
    int i;

    for (i = 1; i < COOP_SESSION_PLAYERS; i++) {
        if ((s->roster.character[i] == character) && (s->away[i].on || Host_JoinedPeerAt(s, i) >= 0)) {
            return i;
        }
    }
    return 0;
}

static void Host_Rejoin(CoopSession* s, int peer, const CoopNetEvent* net, uint32_t nowMs, CoopSessionEvent* ev) {
    Queued q = { COOP_SESSION_EV_JOINED, (int8_t) peer, 0, 0, 0, false, 0, 0 };
    uint32_t refuse = 0;
    uint8_t character2 = 0;
    uint8_t seats[2] = { 0, 0 };
    int seatCount = 1;
    int i;

    if (net->size < REJOIN_HEAD ||
        !Identity_ReadAll(&s->peers[peer].identity, net->data + REJOIN_HEAD, (uint16_t) (net->size - REJOIN_HEAD))) {
        refuse = COOP_SESSION_REFUSE_MALFORMED;
    } else if (!Host_IdentityFits(s, peer, nowMs, ev, &q.diff)) {
        return;
    } else if (!s->started || s->id == 0 || SessionId_Read(net->data) != s->id) {
        refuse = COOP_SESSION_REFUSE_UNKNOWN;
    } else {
        character2 = net->data[9];
        seatCount = (character2 != 0) ? 2 : 1;
        seats[0] = (uint8_t) Host_AwaySeatOf(s, net->data[8]);
        if (seatCount == 2) {
            seats[1] = (uint8_t) Host_AwaySeatOf(s, character2);
        }
        if ((seats[0] == 0) || (seatCount == 2 && ((seats[1] == 0) || (seats[1] == seats[0])))) {
            refuse = COOP_SESSION_REFUSE_STARTED;
        }
    }
    if (refuse != 0) {
        Host_Refuse(s, peer, refuse, nowMs, ev);
        return;
    }
    // An old connection that still stands for these seats is dropped, as the player says it is dead.
    for (i = 0; i < seatCount; i++) {
        int oldPeer = Host_JoinedPeerAt(s, seats[i]);

        if (oldPeer >= 0) {
            Queued left = { COOP_SESSION_EV_LEFT, (int8_t) oldPeer, COOP_SESSION_END_TIMEOUT, 0, 0, true, 0, 0 };
            uint8_t oldSeats[2];
            int oldCount = (int) s->peers[oldPeer].seatCount;
            int k;

            oldSeats[0] = s->peers[oldPeer].seats[0];
            oldSeats[1] = (oldCount > 1) ? s->peers[oldPeer].seats[1] : 0;
            s->t->ops->disconnect(s->t, oldPeer);
            s->peers[oldPeer].state = PEER_FREE;
            for (k = 0; k < oldCount; k++) {
                int seat = oldSeats[(k < 2) ? k : 0];

                s->away[seat].on = true;
                s->away[seat].since = nowMs;
                s->away[seat].seats[0] = oldSeats[0];
                s->away[seat].seats[1] = (uint8_t) ((oldCount > 1) ? oldSeats[1] : 0);
                s->away[seat].seatCount = (uint8_t) oldCount;
                s->away[seat].peer = (int8_t) oldPeer;
            }
            Host_OweEvent(s, &left);
            if (!s->resume) {
                Host_RecoverBegin(s, COOP_RECOVER_LOST, oldSeats[0]);
            }
            break;
        }
    }
    if (!Host_SendWelcome(s, peer, seats[0], (seatCount == 2) ? seats[1] : 0)) {
        Host_Refuse(s, peer, 0, nowMs, ev);
        return;
    }
    // The seats kept for the player are the same ones; with resume on, the game can go on where it was.
    q.resume = s->resume && !s->recovering;
    q.peer = (int8_t) peer;
    q.player = seats[0];
    q.seatCount = (uint8_t) seatCount;
    for (i = 0; i < seatCount; i++) {
        s->away[seats[i]].on = false;
    }
    s->peers[peer].state = PEER_JOINED;
    s->peers[peer].seatCount = (uint8_t) seatCount;
    s->peers[peer].seats[0] = seats[0];
    s->peers[peer].seats[1] = (uint8_t) ((seatCount == 2) ? seats[1] : 0);
    Host_PlayerNamesChanged(s); // the new connection starts from no names at all (#258)
    if (CoopSessionShips_Any(&s->ships)) {
        Host_ShipsChanged(s);
    }
    Host_AvatarsTo(s, peer); // and from no pictures: it is owed every picture there is
    Host_RoomChanged(s);
    Host_RosterChanged(s);
    Host_OweEvent(s, &q);
    Host_OwedEvent(s, ev);
}

// Player seats of clients joined or on their way in, other than exceptPeer: what the room's player limit counts.
static int Host_BusySeats(const CoopSession* s, int exceptPeer) {
    int count = 0;
    int i;

    for (i = 0; i < COOP_NET_MAX_PEERS; i++) {
        if (i == exceptPeer) {
            continue;
        }
        if (s->peers[i].state == PEER_JOINED) {
            count += (s->peers[i].seatCount > 0) ? (int) s->peers[i].seatCount : 1;
        } else if (s->peers[i].state == PEER_WAIT_HELLO) {
            count += 1;
        }
    }
    return count;
}

// The first `want` player slots (1 to 3) that nobody owns: not joined, not kept for an away player.
static int Host_FreeSeats(const CoopSession* s, int want, uint8_t* out) {
    int count = 0;
    int i;

    for (i = 1; i < COOP_SESSION_PLAYERS && count < want; i++) {
        if ((s->roster.character[i] == COOP_CHARACTER_NO_PLAYER) && !s->away[i].on) {
            out[count++] = (uint8_t) i;
        }
    }
    return count;
}

// The first `want` wingmen no player holds; returns how many it found.
static int Host_FreeWingmen(const CoopSession* s, int want, uint8_t* out) {
    static const uint8_t order[3] = { COOP_CHARACTER_FALCO, COOP_CHARACTER_SLIPPY, COOP_CHARACTER_PEPPY };
    int count = 0;
    int c;
    int i;

    for (c = 0; c < 3 && count < want; c++) {
        bool used = false;

        for (i = 0; i < COOP_SESSION_PLAYERS; i++) {
            if (s->roster.character[i] == order[c]) {
                used = true;
            }
        }
        if (!used) {
            out[count++] = order[c];
        }
    }
    return count;
}

static void Host_Hello(CoopSession* s, int peer, const CoopNetEvent* net, uint32_t nowMs, CoopSessionEvent* ev) {
    Peer* p = &s->peers[peer];
    uint32_t diff;
    uint8_t flags;
    char code[COOP_SESSION_JOIN_CODE_LEN + 1];
    bool pair;
    bool late;
    int want;
    uint8_t freeSeats[2] = { 0, 0 };
    uint8_t freeChars[2] = { COOP_CHARACTER_UNPICKED, COOP_CHARACTER_UNPICKED };
    int k;

    if (net->size < HELLO_HEAD) {
        Host_Refuse(s, peer, COOP_SESSION_REFUSE_MALFORMED, nowMs, ev);
        return;
    }
    flags = net->data[0];
    if ((flags & ~3u) != 0 || ((flags & 3u) == 3u) || !JoinCode_FromWire(net->data + 1, code) ||
        !Identity_ReadAll(&p->identity, net->data + HELLO_HEAD, (uint16_t) (net->size - HELLO_HEAD))) {
        Host_Refuse(s, peer, COOP_SESSION_REFUSE_MALFORMED, nowMs, ev);
        return;
    }
    if ((s->joinCode[0] != '\0') && (strcmp(code, s->joinCode) != 0)) {
        Host_Refuse(s, peer, COOP_SESSION_REFUSE_JOIN_CODE, nowMs, ev);
        return;
    }
    pair = (flags & 1u) != 0;
    want = pair ? 2 : 1;
    if (s->closed) {
        Host_Refuse(s, peer, COOP_SESSION_REFUSE_CLOSED, nowMs, ev);
        return;
    }
    if (flags & 2u) {
        // Follow-up item 1: a live spectator takes no seat, so it may join after the start and needs no wingman.
        if (!Host_IdentityFits(s, peer, nowMs, ev, &diff)) {
            return;
        }
        if (!Host_SendWelcome(s, peer, 0, 0)) {
            Host_Refuse(s, peer, 0, nowMs, ev);
            return;
        }
        p->state = PEER_JOINED;
        p->spectator = true;
        p->seatCount = 0;
        p->namesDue = PlayerNames_Any(&s->names);
        p->shipsDue = CoopSessionShips_Any(&s->ships);
        p->roomInfoDue = s->roomInfo.valid;
        Host_AvatarsTo(s, peer);
        Host_RoomChanged(s);
        Host_RosterChanged(s);
        Event_Init(ev, COOP_SESSION_EV_JOINED, peer);
        ev->playerIndex = 0;
        ev->seatCount = 0;
        ev->diff = diff;
        CoopIdentity_Describe(diff, &s->local, &p->identity, s->text, sizeof(s->text));
        ev->text = s->text;
        return;
    }
    if (s->started && !s->lateJoin) {
        Host_Refuse(s, peer, COOP_SESSION_REFUSE_STARTED, nowMs, ev);
        return;
    }
    if ((Host_BusySeats(s, peer) + want) >= (int) CoopSession_MaxPlayers(s)) {
        Host_Refuse(s, peer, COOP_SESSION_REFUSE_FULL, nowMs, ev);
        return;
    }
    if (Host_FreeSeats(s, want, freeSeats) < want) {
        Host_Refuse(s, peer, COOP_SESSION_REFUSE_FULL, nowMs, ev);
        return;
    }
    late = s->started;
    if (late) {
        // A late player needs its own free seats and free wingmen; seats kept for a player who is away stay theirs.
        if (Host_FreeWingmen(s, want, freeChars) < want) {
            Host_Refuse(s, peer, COOP_SESSION_REFUSE_FULL, nowMs, ev);
            return;
        }
    }
    if (!Host_IdentityFits(s, peer, nowMs, ev, &diff)) {
        return;
    }

    if (!Host_SendWelcome(s, peer, freeSeats[0], (want == 2) ? freeSeats[1] : 0)) {
        Host_Refuse(s, peer, 0, nowMs, ev);
        return;
    }
    p->state = PEER_JOINED;
    p->seatCount = (uint8_t) want;
    p->seats[0] = freeSeats[0];
    p->seats[1] = (uint8_t) ((want == 2) ? freeSeats[1] : 0);
    for (k = 0; k < want; k++) {
        s->roster.character[freeSeats[k]] = late ? freeChars[k] : COOP_CHARACTER_UNPICKED;
    }
    p->namesDue = PlayerNames_Any(&s->names); // a new client starts from no names at all (#258)
    if (CoopSessionShips_Any(&s->ships)) {
        p->shipsDue = true; // and from Standard ship colors
    }
    Host_AvatarsTo(s, peer);                 // nor any pictures: it is owed every picture there is
    Host_RoomChanged(s);
    p->roomInfoDue = s->roomInfo.valid;
    Host_RosterChanged(s);
    if (late) {
        // The level starts again for everyone; the new player takes the new save and level start without a RECOVER.
        if (!s->recovering) {
            Host_RecoverBegin(s, COOP_RECOVER_LATE_JOIN, freeSeats[0]);
        }
        s->peers[peer].recoverDue = false;
    }
    Event_Init(ev, COOP_SESSION_EV_JOINED, peer);
    ev->playerIndex = freeSeats[0];
    ev->seatCount = (uint8_t) want;
    ev->diff = diff;
    CoopIdentity_Describe(diff, &s->local, &p->identity, s->text, sizeof(s->text));
    ev->text = s->text;
}

// Time-outs and refused peers whose refusal has arrived. True if ev was filled in.
static bool Host_Tick(CoopSession* s, uint32_t nowMs, CoopSessionEvent* ev) {
    int i;

    for (i = 0; i < COOP_NET_MAX_PEERS; i++) {
        Peer* p = &s->peers[i];

        if ((p->state == PEER_REFUSED) || (p->state == PEER_REMOVING)) {
            CoopNetStats stats;
            bool delivered = s->t->ops->stats(s->t, i, &stats) && stats.pending == 0;

            if (delivered || nowMs - p->since >= COOP_SESSION_REFUSE_LINGER_MS) {
                s->t->ops->disconnect(s->t, i);
                p->state = PEER_FREE;
            }
        } else if (p->state == PEER_WAIT_HELLO && nowMs - p->since >= COOP_SESSION_HANDSHAKE_MS) {
            memset(&p->identity, 0, sizeof(p->identity));
            Host_Refuse(s, i, 0, nowMs, ev);
            return true;
        }
    }
    return false;
}

// A character someone else holds, Fox included, is refused and the client stays; one it cannot have sent means a broken
// peer, as with a hello that cannot be read. One byte pair: player slot, character. The slot has to be one the peer
// owns. True if ev was filled in.
static bool Host_Pick(CoopSession* s, int peer, const CoopNetEvent* net, CoopSessionEvent* ev) {
    Peer* p = &s->peers[peer];
    int slot;
    uint8_t character;
    int i;

    if (net->size != 2 || net->data[1] < COOP_CHARACTER_FOX || net->data[1] >= COOP_CHARACTER_COUNT ||
        !Host_PeerOwnsSeat(s, peer, net->data[0])) {
        s->t->ops->disconnect(s->t, peer);
        p->state = PEER_FREE;
        Host_Left(s, peer, COOP_SESSION_END_BAD_MESSAGE, ev);
        return true;
    }
    slot = net->data[0];
    character = net->data[1];
    if (s->roster.character[slot] == character) {
        return false;
    }
    for (i = 0; i < COOP_SESSION_PLAYERS; i++) {
        if (s->roster.character[i] == character) {
            p->refusedPick = character;
            Event_PickRefused(s, peer, character, ev);
            return true;
        }
    }
    s->roster.character[slot] = character;
    Host_RosterChanged(s);
    return Host_RosterEvent(s, ev);
}

// Follow-up item 9: a client's ready state. Every byte is 0 or 1; its own seats are all the same, and slots it does
// not own must be 0. True if ev was filled in.
static bool Host_PlayerReady(CoopSession* s, int peer, const CoopNetEvent* net, CoopSessionEvent* ev) {
    Peer* p = &s->peers[peer];
    int i;
    int value = -1;
    bool changed = false;

    if (net->size != COOP_SESSION_PLAYERS) {
        goto bad;
    }
    for (i = 0; i < COOP_SESSION_PLAYERS; i++) {
        if (net->data[i] > 1) {
            goto bad;
        }
        if (Host_PeerOwnsSeat(s, peer, i)) {
            if ((value >= 0) && (value != net->data[i])) {
                goto bad;
            }
            value = net->data[i];
        } else if (net->data[i] != 0) {
            goto bad;
        }
    }
    if (value < 0) {
        goto bad;
    }
    for (i = 0; i < (int) p->seatCount; i++) {
        int seat = p->seats[i];

        if (s->ready[seat] != (uint8_t) value) {
            s->ready[seat] = (uint8_t) value;
            changed = true;
        }
    }
    if (changed) {
        Host_RoomChanged(s);
    }
    return false;
bad:
    s->t->ops->disconnect(s->t, peer);
    s->peers[peer].state = PEER_FREE;
    Host_Left(s, peer, COOP_SESSION_END_BAD_MESSAGE, ev);
    return true;
}

// A client's own ship color and ship model, for one slot it owns (follow-up item 11: each seat has its own scheme).
// One for a slot it does not own, a scheme or accent there is not, or a ship model there is not means a broken peer, as
// a pick it cannot have sent does. True if ev was filled in.
static bool Host_PlayerShip(CoopSession* s, int peer, const CoopNetEvent* net, CoopSessionEvent* ev) {
    int seat;

    if (net->size != COOP_SESSION_SHIP_ONE_SIZE || !Host_PeerOwnsSeat(s, peer, net->data[0]) ||
        net->data[1] >= COOP_SHIP_SCHEME_COUNT || net->data[2] >= COOP_SHIP_ACCENT_COUNT ||
        net->data[3] >= COOP_SHIP_MODEL_COUNT) {
        s->t->ops->disconnect(s->t, peer);
        s->peers[peer].state = PEER_FREE;
        Host_Left(s, peer, COOP_SESSION_END_BAD_MESSAGE, ev);
        return true;
    }
    seat = net->data[0];
    if ((s->ships.scheme[seat] != net->data[1]) || (s->ships.accent[seat] != net->data[2]) ||
        (s->ships.model[seat] != net->data[3]) || (memcmp(s->ships.custom[seat], net->data + 4, 3) != 0) ||
        (memcmp(s->ships.accentCustom[seat], net->data + 7, 3) != 0)) {
        s->ships.scheme[seat] = net->data[1];
        s->ships.accent[seat] = net->data[2];
        s->ships.model[seat] = net->data[3];
        memcpy(s->ships.custom[seat], net->data + 4, 3);
        memcpy(s->ships.accentCustom[seat], net->data + 7, 3);
        Host_ShipsChanged(s);
    }
    return false;
}

// A client's own name (#258), for any one slot it owns (follow-up item 6: each seat has its own name). One for a slot
// it does not own or one that does not hold to the rule means a broken peer, as a pick it cannot have sent does. True
// if ev was filled in.
static bool Host_PlayerName(CoopSession* s, int peer, const CoopNetEvent* net, CoopSessionEvent* ev) {
    CoopSessionNames got;
    int seat;

    if ((net->size < 3) || (net->data[0] != 1) || (net->data[1] >= COOP_SESSION_PLAYERS) ||
        !Host_PeerOwnsSeat(s, peer, net->data[1]) ||
        !PlayerNames_Read(net->data, net->size, net->data[1], 1, &got)) {
        s->t->ops->disconnect(s->t, peer);
        s->peers[peer].state = PEER_FREE;
        Host_Left(s, peer, COOP_SESSION_END_BAD_MESSAGE, ev);
        return true;
    }
    seat = net->data[1];
    if (strcmp(s->names.name[seat], got.name[seat]) != 0) {
        memcpy(s->names.name[seat], got.name[seat], sizeof(s->names.name[seat]));
        Host_PlayerNamesChanged(s);
    }
    return false;
}

// A client's own picture, for any one slot it owns (follow-up item 6: each seat has its own picture). One chunk at a
// time on the reliable lane; an unreadable chunk, a chunk for a slot the peer does not own, or one out of place
// means a broken peer, as a pick it cannot have sent does. True if ev was filled in.
static bool Host_PlayerAvatar(CoopSession* s, int peer, const CoopNetEvent* net, CoopSessionEvent* ev) {
    Peer* p = &s->peers[peer];
    uint8_t player;
    uint8_t chunk;
    uint8_t count;
    const uint8_t* payload;
    uint16_t payloadSize;

    if ((net->size < 3) || (net->data[0] >= COOP_SESSION_PLAYERS) || !Host_PeerOwnsSeat(s, peer, net->data[0]) ||
        !Avatar_ChunkRead(net->data, net->size, net->data[0], &chunk, &count, &payload, &payloadSize) ||
        ((count != 0) && (chunk != 0) && ((chunk != p->avatarRecvChunk) || (net->data[0] != p->avatarRecvPlayer)))) {
        s->t->ops->disconnect(s->t, peer);
        s->peers[peer].state = PEER_FREE;
        Host_Left(s, peer, COOP_SESSION_END_BAD_MESSAGE, ev);
        return true;
    }
    player = net->data[0];
    if (count == 0) {
        p->avatarRecvChunk = 0;
        p->avatarRecvPlayer = 0;
        Host_AvatarClear(s, player);
        return false;
    }
    if (chunk == 0) {
        memcpy(p->avatarRecv, payload, payloadSize);
        p->avatarRecvPlayer = player;
        p->avatarRecvChunk = 1;
    } else {
        memcpy(p->avatarRecv + chunk * COOP_SESSION_AVATAR_CHUNK, payload, payloadSize);
        p->avatarRecvChunk++;
    }
    if (p->avatarRecvChunk == COOP_SESSION_AVATAR_CHUNKS) {
        bool changed = !s->avatars.present[player] ||
                       (memcmp(s->avatars.rgb[player], p->avatarRecv, COOP_AVATAR_BYTES) != 0);

        p->avatarRecvChunk = 0;
        p->avatarRecvPlayer = 0;
        if (changed) {
            memcpy(s->avatars.rgb[player], p->avatarRecv, COOP_AVATAR_BYTES);
            s->avatars.present[player] = true;
            Host_AvatarChanged(s, player);
        }
    }
    return false;
}

// As a connection that timed out: the slot is kept if the session has an id, because a client whose connection broke
// one way stops sending input before either side's time-out says so, and it comes back the same way.
bool CoopSession_Kick(CoopSession* s, int peer, uint32_t nowMs) {
    Queued left = { COOP_SESSION_EV_LEFT, (int8_t) peer, COOP_SESSION_END_TIMEOUT, 0, 0, false, 0 };
    bool away;
    Peer* p;
    uint8_t seats[2];
    int seatCount;
    int i;

    if (!s->isHost || !s->started || peer < 0 || peer >= COOP_NET_MAX_PEERS || s->peers[peer].state != PEER_JOINED ||
        (s->id == 0 && Host_JoinedCount(s) < 2 && !Host_AnyAway(s))) {
        return false;
    }
    nowMs = Session_Clock(s, nowMs);
    away = s->id != 0;
    p = &s->peers[peer];
    seatCount = (p->seatCount > 0) ? (int) p->seatCount : 1;
    seats[0] = (p->seatCount > 0) ? p->seats[0] : (uint8_t) (peer + 1);
    seats[1] = (seatCount > 1) ? p->seats[1] : 0;
    s->t->ops->disconnect(s->t, peer);
    p->state = PEER_FREE;
    if (away) {
        for (i = 0; i < seatCount; i++) {
            int seat = seats[i];

            s->away[seat].on = true;
            s->away[seat].since = nowMs;
            s->away[seat].seats[0] = seats[0];
            s->away[seat].seats[1] = seats[1];
            s->away[seat].seatCount = (uint8_t) seatCount;
            s->away[seat].peer = (int8_t) peer;
        }
    } else {
        for (i = 0; i < seatCount; i++) {
            Host_ClearSeat(s, seats[i]);
        }
    }
    left.away = away;
    Host_OweEvent(s, &left);
    if (!(away && s->resume)) { // a session that resumes waits for the player instead (Host_Left)
        Host_RecoverBegin(s, away ? COOP_RECOVER_LOST : COOP_RECOVER_LEFT, seats[0]);
    }
    return true;
}

bool CoopSession_RemovePlayer(CoopSession* s, int player, uint32_t nowMs) {
    Queued left = { COOP_SESSION_EV_LEFT, 0, COOP_SESSION_END_REMOVED, 0, 0, false, 0 };
    uint8_t seats[2] = { 0, 0 };
    int seatCount = 1;
    int peer = -1;
    int i;

    if (!s->isHost || (player < 1) || (player >= COOP_SESSION_PLAYERS)) {
        return false;
    }
    peer = CoopSession_PlayerPeer(s, player);
    if (peer >= 0) {
        Peer* p = &s->peers[peer];

        seatCount = (p->seatCount > 0) ? (int) p->seatCount : 1;
        seats[0] = (p->seatCount > 0) ? p->seats[0] : (uint8_t) player;
        seats[1] = (seatCount > 1) ? p->seats[1] : 0;
    } else if (s->away[player].on) {
        seatCount = (s->away[player].seatCount > 0) ? (int) s->away[player].seatCount : 1;
        seats[0] = (s->away[player].seatCount > 0) ? s->away[player].seats[0] : (uint8_t) player;
        seats[1] = (seatCount > 1) ? s->away[player].seats[1] : 0;
        left.peer = (int8_t) (player - 1);
    } else {
        return false;
    }
    nowMs = Session_Clock(s, nowMs);
    if (peer >= 0) {
        uint8_t message = 0; // 0: removed by the host

        left.peer = (int8_t) peer;
        if (s->peers[peer].state == PEER_JOINED) {
            if (s->t->ops->send(s->t, peer, COOP_MSG_SESSION_REMOVE, &message, 1, COOP_NET_RELIABLE)) {
                s->peers[peer].state = PEER_REMOVING;
                s->peers[peer].since = nowMs;
            } else {
                s->t->ops->disconnect(s->t, peer);
                s->peers[peer].state = PEER_FREE;
            }
        }
    }
    for (i = 0; i < seatCount; i++) {
        s->away[seats[i]].on = false;
        Host_ClearSeat(s, seats[i]);
    }
    Host_OweEvent(s, &left);
    if (s->started) {
        if (Host_JoinedCount(s) > 0 || Host_AnyAway(s)) {
            if (!s->recovering) {
                Host_RecoverBegin(s, COOP_RECOVER_LEFT, seats[0]);
            }
        } else {
            s->recovering = false;
        }
    }
    return true;
}

void CoopSession_SetResume(CoopSession* s, bool on) {
    s->resume = s->isHost && on;
}

bool CoopSession_SetMaxPlayers(CoopSession* s, uint8_t players) {
    if (!s->isHost || players < COOP_SESSION_MIN_PLAYERS || players > COOP_SESSION_PLAYERS) {
        return false;
    }
    s->maxPlayers = players;
    return true;
}

uint8_t CoopSession_MaxPlayers(const CoopSession* s) {
    return (s->maxPlayers >= COOP_SESSION_MIN_PLAYERS) ? s->maxPlayers : (uint8_t) COOP_SESSION_PLAYERS;
}

bool CoopSession_SetLateJoin(CoopSession* s, bool on) {
    if (!s->isHost) {
        return false;
    }
    s->lateJoin = on;
    return true;
}

bool CoopSession_LateJoin(const CoopSession* s) {
    return s->isHost && s->lateJoin;
}

bool CoopSession_SetClosed(CoopSession* s, bool closed) {
    if (!s->isHost) {
        return false;
    }
    s->closed = closed;
    return true;
}

bool CoopSession_IsClosed(const CoopSession* s) {
    return s->isHost && s->closed;
}

bool CoopSession_IsAway(const CoopSession* s, int32_t player) {
    return s->isHost && (player >= 1) && (player < COOP_SESSION_PLAYERS) && s->away[player].on;
}

// A client on its way back into its session: SESSION_REJOIN is out or about to go, the host's answer is not in yet. Its
// game stands in the level it lost the connection in, so it can find that the level cannot go on (a repair that gave
// up, a desync) before the host has it back. That is no end of the session: the host starts the level again once the
// player is back, or asks it to go on and hears no (decisions 0014 and 0016). Refusing the wait here ended the session
// of a player the host was still waiting for, whenever the game's own check ran after the reconnect had begun (#262,
// `lockstep_test.py --only resume_repair`). Only a session made by CoopSession_Rejoin gets here before its welcome:
// CoopSession_Recover has turned away one that is neither started nor a rejoin.
static bool Client_ComingBack(const CoopSession* s) {
    return s->client == CLIENT_CONNECTING || s->client == CLIENT_WAIT_ANSWER;
}

bool CoopSession_Recover(CoopSession* s, uint8_t reason, uint32_t nowMs) {
    if (!(s->started || s->rejoin) || reason < COOP_RECOVER_LOST || reason >= COOP_RECOVER_REASONS) {
        return false;
    }
    nowMs = Session_Clock(s, nowMs);
    if (s->isHost) {
        if (Host_JoinedCount(s) == 0 && !Host_AnyAway(s)) {
            return false;
        }
        Host_RecoverBegin(s, reason, 0xFF);
        return true;
    }
    if (s->client != CLIENT_ACTIVE && !Client_ComingBack(s)) {
        return false;
    }
    if (!s->awaiting) {
        s->awaiting = true;
        s->awaitSince = nowMs;
    }
    s->recoverReason = reason;
    s->recoverEvent = true;
    return true;
}

static bool Host_Poll(CoopSession* s, uint32_t nowMs, CoopSessionEvent* ev) {
    CoopNetEvent net;

    Host_SendOwed(s);
    if (Host_OwedEvent(s, ev) || Host_RosterEvent(s, ev) || Host_LevelEvent(s, ev) || Host_Tick(s, nowMs, ev) ||
        Host_Recovery(s, nowMs, ev) || Host_AwayExpiry(s, nowMs, ev)) {
        return true;
    }
    while (s->t->ops->poll(s->t, &net)) {
        Peer* p;

        if (net.peer < 0 || net.peer >= COOP_NET_MAX_PEERS) {
            continue;
        }
        p = &s->peers[net.peer];
        switch (net.type) {
            case COOP_NET_EVENT_CONNECTED:
                memset(p, 0, sizeof(*p));
                p->state = PEER_WAIT_HELLO;
                p->since = nowMs;
                break;
            case COOP_NET_EVENT_DISCONNECTED: {
                bool joined = p->state == PEER_JOINED;

                p->state = PEER_FREE;
                if (joined) {
                    Host_Left(s, net.peer, End_FromNet(net.end), ev);
                    return true;
                }
                break;
            }
            case COOP_NET_EVENT_MESSAGE:
                if (p->state == PEER_WAIT_HELLO && net.msgId == COOP_MSG_SESSION_HELLO) {
                    Host_Hello(s, net.peer, &net, nowMs, ev);
                    return true;
                }
                if (p->state == PEER_WAIT_HELLO && net.msgId == COOP_MSG_SESSION_REJOIN) {
                    Host_Rejoin(s, net.peer, &net, nowMs, ev);
                    return true;
                }
                if (p->state == PEER_JOINED && !s->started && net.msgId == COOP_MSG_SESSION_PICK) {
                    if (Host_Pick(s, net.peer, &net, ev)) {
                        return true;
                    }
                    break;
                }
                if (p->state == PEER_JOINED && net.msgId == COOP_MSG_SESSION_NAME) {
                    if (Host_PlayerName(s, net.peer, &net, ev)) {
                        return true;
                    }
                    break;
                }
                if (p->state == PEER_JOINED && net.msgId == COOP_MSG_SESSION_AVATAR) {
                    if (Host_PlayerAvatar(s, net.peer, &net, ev)) {
                        return true;
                    }
                    break;
                }
                if (p->state == PEER_JOINED && net.msgId == COOP_MSG_SESSION_SHIP) {
                    if (Host_PlayerShip(s, net.peer, &net, ev)) {
                        return true;
                    }
                    break;
                }
                if (p->state == PEER_JOINED && net.msgId == COOP_MSG_SESSION_READY) {
                    if (Host_PlayerReady(s, net.peer, &net, ev)) {
                        return true;
                    }
                    break;
                }
                if (p->state == PEER_JOINED && net.msgId >= COOP_MSG_SESSION_END) {
                    Event_Init(ev, COOP_SESSION_EV_MESSAGE, net.peer);
                    ev->msgId = net.msgId;
                    ev->size = net.size;
                    ev->data = net.data;
                    return true;
                }
                s->ignored++;
                break;
            default:
                break;
        }
    }
    return false;
}

// ---- Client ----

static void Client_End(CoopSession* s, CoopSessionEnd end, CoopSessionEvent* ev) {
    s->client = CLIENT_ENDED;
    Event_Init(ev, COOP_SESSION_EV_ENDED, 0);
    ev->end = end;
    ev->text = CoopSession_EndText(end);
}

// After the welcome, a message from the host that cannot be read ends the session as a broken welcome does.
static void Client_Broken(CoopSession* s, CoopSessionEvent* ev) {
    s->t->ops->disconnect(s->t, 0);
    Client_End(s, COOP_SESSION_END_BAD_MESSAGE, ev);
}

// True if data is a roster this client can be part of: Fox at player 0, everyone else free, without a character or a
// wingman, no wingman twice, and our own slot taken.
static bool Roster_Valid(const uint8_t* data, uint16_t size, uint32_t selfMask, bool spectator) {
    int i, j;

    if (size != COOP_SESSION_PLAYERS || data[0] != COOP_CHARACTER_FOX || (!spectator && selfMask == 0) ||
        (spectator && selfMask != 0)) {
        return false;
    }
    for (i = 0; i < COOP_SESSION_PLAYERS; i++) {
        if ((selfMask & (1u << i)) && (data[i] == COOP_CHARACTER_NO_PLAYER)) {
            return false;
        }
    }
    for (i = 1; i < COOP_SESSION_PLAYERS; i++) {
        if (data[i] == COOP_CHARACTER_FOX || data[i] >= COOP_CHARACTER_COUNT) {
            return false;
        }
        for (j = 1; j < i; j++) {
            if (data[i] > COOP_CHARACTER_FOX && data[i] == data[j]) {
                return false;
            }
        }
    }
    return true;
}

// True if data is a level start this client can enter: a level there is, and a roster as above in which everyone
// holds a character, as the host starts no other way.
static bool LevelStart_Valid(const uint8_t* data, uint16_t size, uint32_t selfMask, bool spectator) {
    const uint8_t* roster = data + LEVEL_START_HEAD;
    int i;

    if (size != LEVEL_START_SIZE || data[0] >= COOP_LEVEL_START_LEVELS || data[2] == 0 ||
        !Roster_Valid(roster, COOP_SESSION_PLAYERS, selfMask, spectator)) {
        return false;
    }
    for (i = 1; i < COOP_SESSION_PLAYERS; i++) {
        if (roster[i] == COOP_CHARACTER_UNPICKED) {
            return false;
        }
    }
    return true;
}

// The host's save, ahead of the level start. To the session it is bytes; the game takes it at the level start
// (src/port/coop/game/save.h). True if ev was filled in: a save of another size ends the session.
static bool Client_Save(CoopSession* s, const CoopNetEvent* net, CoopSessionEvent* ev) {
    if (net->size != COOP_SAVE_SIZE) {
        Client_Broken(s, ev);
        return true;
    }
    memcpy(s->level.save, net->data, COOP_SAVE_SIZE);
    s->saveHeld = true;
    return false;
}

// A level start the host sent without its save first is from a broken host: the level would start on this game's own.
// The run number counts the level starts of a session: the first one this session object takes may be any but 0 (a
// client that came back has missed some), every later one is the next.
static void Client_LevelStart(CoopSession* s, const CoopNetEvent* net, CoopSessionEvent* ev) {
    if (!s->saveHeld || !LevelStart_Valid(net->data, net->size, Client_SelfMask(s), s->spectator) ||
        (s->started && net->data[2] != (uint8_t) (s->level.run + 1) && !(s->level.run == 255 && net->data[2] == 1))) {
        Client_Broken(s, ev);
        return;
    }
    LevelStart_Read(&s->level, net->data);
    s->started = true;
    s->saveHeld = false;
    s->recoverHeard = false;
    s->awaiting = false;
    Event_LevelStart(s, ev);
}

// SESSION_RECOVER: the host is going to start the level again. From here on a save and a level start may come again.
static void Client_Recover(CoopSession* s, const CoopNetEvent* net, uint32_t nowMs, CoopSessionEvent* ev) {
    if (net->size != 2 || net->data[0] < COOP_RECOVER_LOST || net->data[0] >= COOP_RECOVER_REASONS ||
        (net->data[1] >= COOP_SESSION_PLAYERS && net->data[1] != 0xFF)) {
        Client_Broken(s, ev);
        return;
    }
    s->recoverHeard = true;
    s->awaiting = true;
    s->awaitSince = nowMs;
    Event_Recover(s, net->data[0], net->data[1], ev);
}

// SESSION_REMOVE: the host removed this player from the room. A bad message ends the session as a broken host does.
static void Client_Removed(CoopSession* s, const CoopNetEvent* net, CoopSessionEvent* ev) {
    if (net->size != 1) {
        Client_Broken(s, ev);
        return;
    }
    s->t->ops->disconnect(s->t, 0);
    Client_End(s, COOP_SESSION_END_REMOVED, ev);
}

// True while a save and a level start are due: before the first level, and after SESSION_RECOVER.
static bool Client_LevelOpen(const CoopSession* s) {
    return !s->started || s->recoverHeard;
}

static void Client_Roster(CoopSession* s, const CoopNetEvent* net, CoopSessionEvent* ev) {
    if (!Roster_Valid(net->data, net->size, Client_SelfMask(s), s->spectator)) {
        Client_Broken(s, ev);
        return;
    }
    memcpy(s->roster.character, net->data, sizeof(s->roster.character));
    Event_Init(ev, COOP_SESSION_EV_ROSTER, 0);
}

// The host's list of names (#258). True if ev was filled in: a list that cannot be read ends the session.
static bool Client_PlayerNames(CoopSession* s, const CoopNetEvent* net, CoopSessionEvent* ev) {
    CoopSessionNames got;

    if (!PlayerNames_Read(net->data, net->size, 0, COOP_SESSION_PLAYERS, &got)) {
        Client_Broken(s, ev);
        return true;
    }
    s->names = got;
    return false;
}

// The host's list of ship colors and ship models: one byte per player slot of scheme, then of accent, then of ship
// model, then six RGB bytes per player (custom primary and custom accent). A bad size, scheme, accent or ship model
// ends the session. True if ev was filled in.
static bool Client_SessionShips(CoopSession* s, const CoopNetEvent* net, CoopSessionEvent* ev) {
    int i;
    const uint8_t* at;

    if (net->size != COOP_SESSION_SHIP_LIST_SIZE) {
        Client_Broken(s, ev);
        return true;
    }
    for (i = 0; i < COOP_SESSION_PLAYERS; i++) {
        if ((net->data[i] >= COOP_SHIP_SCHEME_COUNT) || (net->data[COOP_SESSION_PLAYERS + i] >= COOP_SHIP_ACCENT_COUNT) ||
            (net->data[COOP_SESSION_PLAYERS * 2 + i] >= COOP_SHIP_MODEL_COUNT)) {
            Client_Broken(s, ev);
            return true;
        }
    }
    memcpy(s->ships.scheme, net->data, COOP_SESSION_PLAYERS);
    memcpy(s->ships.accent, net->data + COOP_SESSION_PLAYERS, COOP_SESSION_PLAYERS);
    memcpy(s->ships.model, net->data + COOP_SESSION_PLAYERS * 2, COOP_SESSION_PLAYERS);
    at = net->data + (COOP_SESSION_PLAYERS * 3);
    for (i = 0; i < COOP_SESSION_PLAYERS; i++) {
        memcpy(s->ships.custom[i], at, 3);
        memcpy(s->ships.accentCustom[i], at + 3, 3);
        at += 6;
    }
    if (s->client == CLIENT_ACTIVE) {
        int k;

        for (k = 0; k < (int) s->selfCount; k++) {
            s->ships.scheme[s->selfSeats[k]] = s->ownShip[k]; // our own pick stays shown while the host catches up
            s->ships.accent[s->selfSeats[k]] = s->ownAccent[k];
            s->ships.model[s->selfSeats[k]] = s->ownModel[k];
            memcpy(s->ships.custom[s->selfSeats[k]], s->ownCustom[k], 3);
            memcpy(s->ships.accentCustom[s->selfSeats[k]], s->ownAccentCustom[k], 3);
        }
    }
    return false;
}

// Our own ship colors and ship model, per local seat, owed to the host from the welcome on while one differs from what
// the host holds for us, which starts as Standard and the Arwing; a full window keeps it owed. One seat per poll.
static void Client_SendShip(CoopSession* s) {
    uint8_t data[COOP_SESSION_SHIP_ONE_SIZE];
    int local;

    for (local = 0; local < (int) s->selfCount && local < 2; local++) {
        if ((s->ownShip[local] == s->sentShip[local]) && (s->ownAccent[local] == s->sentAccent[local]) &&
            (s->ownModel[local] == s->sentModel[local]) && (memcmp(s->ownCustom[local], s->sentCustom[local], 3) == 0) &&
            (memcmp(s->ownAccentCustom[local], s->sentAccentCustom[local], 3) == 0)) {
            continue;
        }
        data[0] = s->selfSeats[local];
        data[1] = s->ownShip[local];
        data[2] = s->ownAccent[local];
        data[3] = s->ownModel[local];
        memcpy(data + 4, s->ownCustom[local], 3);
        memcpy(data + 7, s->ownAccentCustom[local], 3);
        if (s->t->ops->send(s->t, 0, COOP_MSG_SESSION_SHIP, data, sizeof(data), COOP_NET_RELIABLE)) {
            s->sentShip[local] = s->ownShip[local];
            s->sentAccent[local] = s->ownAccent[local];
            s->sentModel[local] = s->ownModel[local];
            memcpy(s->sentCustom[local], s->ownCustom[local], 3);
            memcpy(s->sentAccentCustom[local], s->ownAccentCustom[local], 3);
        }
        return;
    }
}

// The host's picture transfer: chunks in order on the reliable lane, a clear is count 0. A chunk out of place or a
// malformed message ends the session as a name list that cannot be read does. True if ev was filled in.
static bool Client_SessionAvatar(CoopSession* s, const CoopNetEvent* net, CoopSessionEvent* ev) {
    uint8_t player;
    uint8_t chunk;
    uint8_t count;
    const uint8_t* payload;
    uint16_t payloadSize;

    if ((net->size < 3) || (net->data[0] >= COOP_SESSION_PLAYERS)) {
        Client_Broken(s, ev);
        return true;
    }
    player = net->data[0];
    if (!Avatar_ChunkRead(net->data, net->size, player, &chunk, &count, &payload, &payloadSize)) {
        Client_Broken(s, ev);
        return true;
    }
    if (count == 0) {
        s->avatarRecvChunk[player] = 0;
        Session_ClearAvatar(s, player);
        return false;
    }
    if (chunk == 0) {
        memcpy(s->avatars.rgb[player], payload, payloadSize);
        s->avatarRecvChunk[player] = 1;
    } else {
        if (chunk != s->avatarRecvChunk[player]) {
            Client_Broken(s, ev);
            return true;
        }
        memcpy(s->avatars.rgb[player] + chunk * COOP_SESSION_AVATAR_CHUNK, payload, payloadSize);
        s->avatarRecvChunk[player] = (uint8_t) (chunk + 1);
    }
    if (s->avatarRecvChunk[player] == COOP_SESSION_AVATAR_CHUNKS) {
        s->avatars.present[player] = true;
        s->avatarRecvChunk[player] = 0;
    } else {
        s->avatars.present[player] = false; // a picture shows only when all of it has arrived
    }
    return false;
}

// Follow-up item 9: the host's room state: COOP_SESSION_PLAYERS ready bytes (the host is always ready), then
// COOP_SESSION_PLAYERS partner bytes (0xFF for none, the other seat of a pair, in a matching pair), then one flags
// byte (bit 0: ready check is on). A bad state ends the session as a broken host does.
static bool Client_SessionRoom(CoopSession* s, const CoopNetEvent* net, CoopSessionEvent* ev) {
    int i;

    if ((net->size != COOP_SESSION_PLAYERS * 2 + 1) || (net->data[COOP_SESSION_PLAYERS * 2] > 1) ||
        (net->data[0] != 1)) {
        Client_Broken(s, ev);
        return true;
    }
    for (i = 0; i < COOP_SESSION_PLAYERS; i++) {
        int partner = net->data[COOP_SESSION_PLAYERS + i];

        if ((net->data[i] > 1) ||
            ((partner != 0xFF) &&
             ((partner == 0) || (partner >= COOP_SESSION_PLAYERS) || (partner == i) ||
              (net->data[COOP_SESSION_PLAYERS + partner] != i)))) {
            Client_Broken(s, ev);
            return true;
        }
    }
    for (i = 0; i < COOP_SESSION_PLAYERS; i++) {
        s->ready[i] = net->data[i];
        s->partner[i] = (net->data[COOP_SESSION_PLAYERS + i] == 0xFF) ? -1
                                                                       : (int8_t) net->data[COOP_SESSION_PLAYERS + i];
    }
    s->readyCheck = net->data[COOP_SESSION_PLAYERS * 2] != 0;
    return false;
}

// Room info from the host (SESSION_ROOM): the host's lobby rules, mode, start level and countdown. A bad room info ends
// the session as a broken host does.
static bool Client_SessionRoomInfo(CoopSession* s, const CoopNetEvent* net, CoopSessionEvent* ev) {
    if (!RoomInfo_Valid(net->data, net->size)) {
        Client_Broken(s, ev);
        return true;
    }
    RoomInfo_Read(net->data, &s->roomInfo);
    return false;
}

// Follow-up item 9: our ready state, owed to the host while it differs from what the host last got, one message per
// poll; a full window keeps it owed. Its own seats carry our value, every other byte 0.
static void Client_SendReady(CoopSession* s) {
    int local;

    if ((s->selfCount == 0) || (s->ownReady == s->sentReady)) {
        return;
    }
    memset(s->buffer, 0, COOP_SESSION_PLAYERS);
    for (local = 0; local < (int) s->selfCount; local++) {
        int seat = CoopSession_SelfSeat(s, local);

        if (seat >= 0) {
            s->buffer[seat] = s->ownReady ? 1u : 0u;
        }
    }
    if (s->t->ops->send(s->t, 0, COOP_MSG_SESSION_READY, s->buffer, COOP_SESSION_PLAYERS, COOP_NET_RELIABLE)) {
        s->sentReady = s->ownReady;
    }
}

// Our own pictures, owed to the host from the welcome on while one is set or cleared, one chunk per poll; a full
// window keeps it owed. Each local seat finishes its transfer before the next one starts.
static void Client_SendAvatar(CoopSession* s) {
    int local;

    for (local = 0; local < (int) s->selfCount; local++) {
        int seat = CoopSession_SelfSeat(s, local);
        uint8_t chunk;
        uint16_t offset;
        uint16_t left;
        uint16_t length;

        if ((seat < 0) || !s->avatarSendPending[local]) {
            continue;
        }
        if (!s->hasOwnAvatar[local]) {
            s->buffer[0] = (uint8_t) seat;
            s->buffer[1] = 0;
            s->buffer[2] = 0;
            if (s->t->ops->send(s->t, 0, COOP_MSG_SESSION_AVATAR, s->buffer, 3, COOP_NET_RELIABLE)) {
                s->avatarSendPending[local] = false;
                s->sendAvatarChunk[local] = 0;
            }
            return;
        }
        chunk = s->sendAvatarChunk[local];
        offset = (uint16_t) (chunk * COOP_SESSION_AVATAR_CHUNK);
        left = (uint16_t) (COOP_AVATAR_BYTES - offset);
        length = (left > COOP_SESSION_AVATAR_CHUNK) ? (uint16_t) COOP_SESSION_AVATAR_CHUNK : left;
        s->buffer[0] = (uint8_t) seat;
        s->buffer[1] = chunk;
        s->buffer[2] = (uint8_t) COOP_SESSION_AVATAR_CHUNKS;
        memcpy(s->buffer + 3, s->ownAvatar[local] + offset, length);
        if (!s->t->ops->send(s->t, 0, COOP_MSG_SESSION_AVATAR, s->buffer, (uint16_t) (3 + length),
                             COOP_NET_RELIABLE)) {
            return;
        }
        if ((uint8_t) (chunk + 1) >= COOP_SESSION_AVATAR_CHUNKS) {
            s->avatarSendPending[local] = false;
            s->sendAvatarChunk[local] = 0;
        } else {
            s->sendAvatarChunk[local] = (uint8_t) (chunk + 1);
        }
        return; // one chunk per poll, so a full window holds nothing else back
    }
}

// Our own name, owed to the host from the welcome on while it differs from what the host holds for us, which starts as
// none; a full window keeps it owed.
static void Client_SendPlayerName(CoopSession* s) {
    CoopSessionNames own;
    uint16_t size;
    int local;

    for (local = 0; local < (int) s->selfCount; local++) {
        int seat = CoopSession_SelfSeat(s, local);

        if ((seat < 0) || (strcmp(s->ownName[local], s->sentName[local]) == 0)) {
            continue;
        }
        memset(&own, 0, sizeof(own));
        snprintf(own.name[seat], sizeof(own.name[seat]), "%s", s->ownName[local]);
        size = PlayerNames_Write(&own, seat, 1, s->buffer);
        if (s->t->ops->send(s->t, 0, COOP_MSG_SESSION_NAME, s->buffer, size, COOP_NET_RELIABLE)) {
            snprintf(s->sentName[local], sizeof(s->sentName[local]), "%s", s->ownName[local]);
        }
        return;
    }
}

static void Client_PickRefused(CoopSession* s, const CoopNetEvent* net, CoopSessionEvent* ev) {
    if (!Character_Read(net)) {
        Client_Broken(s, ev);
        return;
    }
    Event_PickRefused(s, 0, net->data[0], ev);
}

// What goes ahead of the identity: in a hello one flags byte (bit 0: a split-screen pair asks for two seats), then the
// 8-byte join code (zero padded); in a SESSION_REJOIN the session id, the first character and the second character (0
// for one player). Returns its size, written to the session's buffer.
static uint16_t Client_HelloHead(CoopSession* s) {
    int i;

    if (!s->rejoin) {
        s->buffer[0] = (uint8_t) ((s->joinPair ? 1u : 0u) | (s->spectator ? 2u : 0u));
        memset(s->buffer + 1, 0, COOP_SESSION_JOIN_CODE_LEN);
        memcpy(s->buffer + 1, s->joinCode, strlen(s->joinCode));
        return HELLO_HEAD;
    }
    for (i = 0; i < 8; i++) {
        s->buffer[i] = (uint8_t) (s->id >> (8 * i));
    }
    s->buffer[8] = s->rejoinCharacter;
    s->buffer[9] = s->rejoinCharacter2;
    return REJOIN_HEAD;
}

static void Client_Answer(CoopSession* s, const CoopNetEvent* net, CoopSessionEvent* ev) {
    CoopIdentity* host = &s->peers[0].identity;

    if (net->msgId == COOP_MSG_SESSION_WELCOME) {
        uint8_t seat0;
        uint8_t seat1;
        bool gotPair;
        int i;

        if (net->size < WELCOME_HEAD || (s->spectator ? (net->data[0] != 0 || net->data[9] != 0)
                                                       : (net->data[0] < 1 || net->data[0] > COOP_NET_MAX_PEERS)) ||
            !Identity_ReadAll(host, net->data + WELCOME_HEAD, (uint16_t) (net->size - WELCOME_HEAD))) {
            s->t->ops->disconnect(s->t, 0);
            Client_End(s, COOP_SESSION_END_BAD_MESSAGE, ev);
            return;
        }
        seat0 = net->data[0];
        seat1 = net->data[9];
        gotPair = seat1 != 0;
        if ((gotPair && ((seat1 > COOP_NET_MAX_PEERS) || (seat1 == seat0))) || (gotPair != s->joinPair)) {
            s->t->ops->disconnect(s->t, 0);
            Client_End(s, COOP_SESSION_END_BAD_MESSAGE, ev);
            return;
        }
        // A client that comes back takes no other session than its own: a host that restarted has a new id.
        if (s->rejoin && SessionId_Read(net->data + 1) != s->id) {
            s->t->ops->disconnect(s->t, 0);
            Client_End(s, COOP_SESSION_END_OTHER_SESSION, ev);
            return;
        }
        s->id = SessionId_Read(net->data + 1);
        s->client = CLIENT_ACTIVE;
        s->player = seat0;
        s->selfSeats[0] = seat0;
        s->selfSeats[1] = gotPair ? seat1 : 0;
        s->selfCount = s->spectator ? 0 : (gotPair ? 2 : 1);
        for (i = 0; i < COOP_SESSION_PLAYERS; i++) {
            s->partner[i] = -1;
            s->ready[i] = 0;
        }
        if (gotPair) {
            s->partner[seat0] = (int8_t) seat1;
            s->partner[seat1] = (int8_t) seat0;
        }
        for (i = 0; i < (int) s->selfCount; i++) {
            int seat = s->selfSeats[i];

            if (s->hasOwnAvatar[i]) {
                memcpy(s->avatars.rgb[seat], s->ownAvatar[i], COOP_AVATAR_BYTES);
                s->avatars.present[seat] = true;
            } else {
                Session_ClearAvatar(s, seat);
            }
            s->ready[seat] = s->ownReady;
            s->ships.scheme[seat] = s->ownShip[i];
            s->ships.accent[seat] = s->ownAccent[i];
            s->ships.model[seat] = s->ownModel[i];
            memcpy(s->ships.custom[seat], s->ownCustom[i], 3);
            memcpy(s->ships.accentCustom[seat], s->ownAccentCustom[i], 3);
        }
        s->sentReady = 0;
        // Send every local seat's colors and ship model again after each welcome, defaults included (the sentinel
        // differs from all).
        s->sentShip[0] = 0xFF;
        s->sentShip[1] = 0xFF;
        s->sentAccent[0] = 0xFF;
        s->sentAccent[1] = 0xFF;
        s->sentModel[0] = 0xFF;
        s->sentModel[1] = 0xFF;
        Event_Init(ev, COOP_SESSION_EV_JOINED, 0);
        ev->playerIndex = seat0;
        ev->seatCount = s->selfCount;
        ev->rejoined = s->rejoin;
        ev->diff = CoopIdentity_Compare(host, &s->local);
        CoopIdentity_Describe(ev->diff, host, &s->local, s->text, sizeof(s->text));
        ev->text = s->text;
        return;
    }

    // SESSION_REFUSE. We leave at once: the host waits for our goodbye or for the ack.
    s->t->ops->disconnect(s->t, 0);
    if (net->size < 4 || !Identity_ReadAll(host, net->data + 4, (uint16_t) (net->size - 4))) {
        Client_End(s, COOP_SESSION_END_BAD_MESSAGE, ev);
        return;
    }
    s->client = CLIENT_ENDED;
    s->endPending = true;
    s->pendingEnd = COOP_SESSION_END_REFUSED;
    Event_Init(ev, COOP_SESSION_EV_REFUSED, 0);
    ev->end = COOP_SESSION_END_REFUSED;
    ev->diff = (uint32_t) net->data[0] | ((uint32_t) net->data[1] << 8) | ((uint32_t) net->data[2] << 16) |
               ((uint32_t) net->data[3] << 24);
    if (ev->diff & COOP_SESSION_REFUSE_MALFORMED) {
        snprintf(s->text, sizeof(s->text),
                 "The host could not read this game's handshake. Both players need the "
                 "same Starship Co-op build.");
    } else if (ev->diff & COOP_SESSION_REFUSE_UNKNOWN) {
        snprintf(s->text, sizeof(s->text), "%s", UNKNOWN_TEXT);
    } else if (ev->diff & COOP_SESSION_REFUSE_STARTED) {
        snprintf(s->text, sizeof(s->text), "%s", STARTED_TEXT);
    } else if (ev->diff & COOP_SESSION_REFUSE_CLOSED) {
        snprintf(s->text, sizeof(s->text), "%s", CLOSED_TEXT);
    } else if (ev->diff & COOP_SESSION_REFUSE_FULL) {
        snprintf(s->text, sizeof(s->text), "%s", FULL_TEXT);
    } else if (ev->diff & COOP_SESSION_REFUSE_JOIN_CODE) {
        snprintf(s->text, sizeof(s->text), "%s", JOIN_CODE_TEXT);
    } else if ((ev->diff & COOP_ID_DIFF_ALL) == 0) {
        snprintf(s->text, sizeof(s->text), "%s", CoopSession_EndText(COOP_SESSION_END_NO_HANDSHAKE));
    } else {
        CoopIdentity_Describe(ev->diff, host, &s->local, s->text, sizeof(s->text));
    }
    ev->text = s->text;
}

static bool Client_Poll(CoopSession* s, uint32_t nowMs, CoopSessionEvent* ev) {
    CoopNetEvent net;

    if (s->endPending) {
        s->endPending = false;
        Client_End(s, s->pendingEnd, ev);
        return true;
    }
    if (s->client == CLIENT_ENDED) {
        return false;
    }
    // Before the welcome selfCount is 0, so none of these sends before the host has let this game in.
    Client_SendPlayerName(s);
    Client_SendAvatar(s);
    Client_SendShip(s);
    Client_SendReady(s);
    if (s->recoverEvent) {
        s->recoverEvent = false;
        Event_Recover(s, s->recoverReason, 0xFF, ev);
        return true;
    }
    // The host said, or this game saw, that the level cannot go on, and no new level start came.
    if (s->awaiting && nowMs - s->awaitSince >= COOP_SESSION_RECOVER_MS) {
        s->t->ops->disconnect(s->t, 0);
        Client_End(s, COOP_SESSION_END_NO_RECOVERY, ev);
        return true;
    }
    // While connecting, the transport's own timeout applies.
    if (s->client == CLIENT_WAIT_ANSWER && nowMs - s->clientSince >= COOP_SESSION_HANDSHAKE_MS) {
        s->t->ops->disconnect(s->t, 0);
        Client_End(s, COOP_SESSION_END_NO_HANDSHAKE, ev);
        return true;
    }
    while (s->t->ops->poll(s->t, &net)) {
        switch (net.type) {
            case COOP_NET_EVENT_CONNECTED: {
                uint16_t head = Client_HelloHead(s);
                uint16_t size = CoopIdentity_Write(&s->local, s->buffer + head, (uint16_t) (sizeof(s->buffer) - head));

                if (size == 0 || !s->t->ops->send(s->t, 0, s->rejoin ? COOP_MSG_SESSION_REJOIN : COOP_MSG_SESSION_HELLO,
                                                  s->buffer, (uint16_t) (size + head), COOP_NET_RELIABLE)) {
                    s->t->ops->disconnect(s->t, 0);
                    Client_End(s, COOP_SESSION_END_BAD_MESSAGE, ev);
                    return true;
                }
                s->client = CLIENT_WAIT_ANSWER;
                s->clientSince = nowMs;
                break;
            }
            case COOP_NET_EVENT_DISCONNECTED:
                Client_End(s, End_FromNet(net.end), ev);
                return true;
            case COOP_NET_EVENT_MESSAGE:
                if (s->client == CLIENT_WAIT_ANSWER &&
                    (net.msgId == COOP_MSG_SESSION_WELCOME || net.msgId == COOP_MSG_SESSION_REFUSE)) {
                    Client_Answer(s, &net, ev);
                    return true;
                }
                if (s->client == CLIENT_ACTIVE && net.msgId == COOP_MSG_SESSION_ROSTER) {
                    Client_Roster(s, &net, ev);
                    return true;
                }
                if (s->client == CLIENT_ACTIVE && (s->started || s->rejoin) && net.msgId == COOP_MSG_SESSION_RECOVER) {
                    Client_Recover(s, &net, nowMs, ev);
                    return true;
                }
                if (s->client == CLIENT_ACTIVE && Client_LevelOpen(s) && !s->saveHeld &&
                    net.msgId == COOP_MSG_SESSION_SAVE) {
                    if (Client_Save(s, &net, ev)) {
                        return true;
                    }
                    break;
                }
                if (s->client == CLIENT_ACTIVE && Client_LevelOpen(s) && net.msgId == COOP_MSG_SESSION_LEVEL_START) {
                    Client_LevelStart(s, &net, ev);
                    return true;
                }
                if (s->client == CLIENT_ACTIVE && net.msgId == COOP_MSG_SESSION_NAME) {
                    if (Client_PlayerNames(s, &net, ev)) {
                        return true;
                    }
                    break;
                }
                if (s->client == CLIENT_ACTIVE && net.msgId == COOP_MSG_SESSION_AVATAR) {
                    if (Client_SessionAvatar(s, &net, ev)) {
                        return true;
                    }
                    break;
                }
                if (s->client == CLIENT_ACTIVE && net.msgId == COOP_MSG_SESSION_SHIP) {
                    if (Client_SessionShips(s, &net, ev)) {
                        return true;
                    }
                    break;
                }
                if (s->client == CLIENT_ACTIVE && net.msgId == COOP_MSG_SESSION_READY) {
                    if (Client_SessionRoom(s, &net, ev)) {
                        return true;
                    }
                    break;
                }
                if (s->client == CLIENT_ACTIVE && net.msgId == COOP_MSG_SESSION_ROOM) {
                    if (Client_SessionRoomInfo(s, &net, ev)) {
                        return true;
                    }
                    break;
                }
                if (s->client == CLIENT_ACTIVE && net.msgId == COOP_MSG_SESSION_PICK_REFUSE) {
                    Client_PickRefused(s, &net, ev);
                    return true;
                }
                if (s->client == CLIENT_ACTIVE && net.msgId == COOP_MSG_SESSION_REMOVE) {
                    Client_Removed(s, &net, ev);
                    return true;
                }
                if (s->client == CLIENT_ACTIVE && net.msgId >= COOP_MSG_SESSION_END) {
                    Event_Init(ev, COOP_SESSION_EV_MESSAGE, 0);
                    ev->msgId = net.msgId;
                    ev->size = net.size;
                    ev->data = net.data;
                    return true;
                }
                s->ignored++;
                break;
            default:
                break;
        }
    }
    return false;
}

// ---- The co-op log (#172) ----

// How often the transport's counters go into the log, per joined peer.
#define LOG_NET_MS 5000

static bool Log_Send(void* user, int peer, const uint8_t* data, uint16_t size) {
    CoopSession* s = user;

    return CoopSession_Send(s, peer, COOP_MSG_DIAG_LOG, data, size, COOP_NET_RELIABLE);
}

static bool Log_Pending(void* user, int peer, uint32_t* pending) {
    CoopNetStats stats;

    if (!CoopSession_Stats((CoopSession*) user, peer, &stats)) {
        return false;
    }
    *pending = stats.pending;
    return true;
}

static int Log_Player(const CoopSession* s, int peer) {
    if (!s->isHost) {
        return 0;
    }
    if ((peer >= 0) && (peer < COOP_NET_MAX_PEERS) && (s->peers[peer].seatCount > 0)) {
        return s->peers[peer].seats[0];
    }
    return peer + 1;
}

// The transport's counters since the last line: ping, resends, duplicates, what was dropped unread.
static void Log_Net(CoopSession* s, uint32_t nowMs) {
    int i;

    if (nowMs - s->statsMs < LOG_NET_MS) {
        return;
    }
    s->statsMs = nowMs;
    for (i = 0; i < COOP_NET_MAX_PEERS; i++) {
        CoopNetStats now;
        CoopNetStats* last = &s->lastStats[i];

        if (!CoopSession_Stats(s, i, &now)) {
            memset(last, 0, sizeof(*last));
            continue;
        }
        CoopLog_Write(COOP_LOG_NET, false,
                      "player %d: ping %u ms (%u to %u), in %us: sent %u, received %u, resent %u, duplicates %u, "
                      "dropped unread %u, pending %u, bad datagrams %u, stray %u",
                      Log_Player(s, i) + 1, (unsigned) now.rttMs, (unsigned) now.rttMinMs, (unsigned) now.rttMaxMs,
                      (unsigned) (LOG_NET_MS / 1000), (unsigned) (now.sent - last->sent),
                      (unsigned) (now.received - last->received), (unsigned) (now.resent - last->resent),
                      (unsigned) (now.duplicates - last->duplicates), (unsigned) (now.overflow - last->overflow),
                      (unsigned) now.pending, (unsigned) (now.badDatagrams - last->badDatagrams),
                      (unsigned) (now.strayDatagrams - last->strayDatagrams));
        *last = now;
    }
}

static const char* Log_Character(uint8_t character) {
    const char* name = CoopSession_CharacterName(character);

    return (name[0] != '\0') ? name : (character == COOP_CHARACTER_UNPICKED) ? "unpicked" : "-";
}

// What the owner of the session is about to hear, in the log too.
static void Log_Event(CoopSession* s, const CoopSessionEvent* ev) {
    const CoopRoster* roster;

    switch (ev->type) {
        case COOP_SESSION_EV_JOINED:
            if (s->isHost) {
                CoopLog_PeerOpen(ev->peer);
                CoopLog_Write(COOP_LOG_SESSION, false, "player %d %s%s%s", ev->playerIndex + 1,
                              ev->rejoined ? "came back" : "joined", (ev->text[0] != '\0') ? "; " : "", ev->text);
                Log_Identity("its game", &s->peers[ev->peer].identity);
            } else {
                CoopLog_SetPlayer(ev->playerIndex);
                CoopLog_PeerOpen(0);
                CoopLog_Write(COOP_LOG_SESSION, false, "%s as player %d%s%s", ev->rejoined ? "came back" : "joined",
                              ev->playerIndex + 1, (ev->text[0] != '\0') ? "; " : "", ev->text);
                Log_Identity("the host's game", &s->peers[0].identity);
            }
            break;
        case COOP_SESSION_EV_REFUSED:
            if (s->isHost) {
                CoopLog_Write(COOP_LOG_SESSION, false, "refused a joining game (reasons 0x%x): %s", (unsigned) ev->diff,
                              ev->text);
                if ((ev->diff & ~(uint32_t) COOP_SESSION_REFUSE_MALFORMED) != 0) {
                    Log_Identity("its game", &s->peers[ev->peer].identity);
                }
            } else {
                CoopLog_Write(COOP_LOG_SESSION, false, "the host refused this game (reasons 0x%x): %s",
                              (unsigned) ev->diff, ev->text);
            }
            break;
        case COOP_SESSION_EV_LEFT:
            CoopLog_Write(COOP_LOG_SESSION, false, "player %d left: %s%s", ev->peer + 2, ev->text,
                          ev->away ? " Its slot is kept for a while." : "");
            CoopLog_PeerClose(ev->peer);
            break;
        case COOP_SESSION_EV_RECOVER:
            CoopLog_Write(COOP_LOG_SESSION, false, "recover (reason %d): %s", (int) ev->reason, ev->text);
            break;
        case COOP_SESSION_EV_ENDED:
            CoopLog_Write(COOP_LOG_SESSION, false, "session ended: %s", ev->text);
            CoopLog_PeerClose(0);
            break;
        case COOP_SESSION_EV_ROSTER:
            roster = CoopSession_Roster(s);
            if (roster != NULL) {
                CoopLog_Write(COOP_LOG_SESSION, false, "roster: %s, %s, %s, %s", Log_Character(roster->character[0]),
                              Log_Character(roster->character[1]), Log_Character(roster->character[2]),
                              Log_Character(roster->character[3]));
            }
            break;
        case COOP_SESSION_EV_PICK_REFUSED:
            if (s->isHost) {
                CoopLog_Write(COOP_LOG_SESSION, false, "player %d asked for %s, which is taken", ev->peer + 2,
                              Log_Character(ev->character));
            } else {
                CoopLog_Write(COOP_LOG_SESSION, false, "the host refused %s: %s", Log_Character(ev->character),
                              ev->text);
            }
            break;
        case COOP_SESSION_EV_LEVEL_START:
            CoopLog_Write(COOP_LOG_SESSION, false, "level start: level %d, phase %d, roster %s, %s, %s, %s, run %d",
                          (int) ev->levelStart->level, (int) ev->levelStart->phase,
                          Log_Character(ev->levelStart->roster[0]), Log_Character(ev->levelStart->roster[1]),
                          Log_Character(ev->levelStart->roster[2]), Log_Character(ev->levelStart->roster[3]),
                          (int) ev->levelStart->run);
            break;
        case COOP_SESSION_EV_MESSAGE:
            break;
    }
}

bool CoopSession_Poll(CoopSession* s, uint32_t nowMs, CoopSessionEvent* ev) {
    nowMs = Session_Clock(s, nowMs);
    CoopLog_Pump(nowMs, Log_Send, Log_Pending, s);
    Log_Net(s, nowMs);
    while (s->isHost ? Host_Poll(s, nowMs, ev) : Client_Poll(s, nowMs, ev)) {
        // A log batch is the log's and nobody else's: it never reaches the owner, and one that cannot be read is
        // dropped and counted, never the end of a session.
        if (ev->type == COOP_SESSION_EV_MESSAGE && ev->msgId == COOP_MSG_DIAG_LOG) {
            CoopLog_Receive(ev->peer, s->isHost, ev->data, ev->size);
            continue;
        }
        Log_Event(s, ev);
        return true;
    }
    return false;
}

#endif
