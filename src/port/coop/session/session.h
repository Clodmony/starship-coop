#pragma once

// A co-op session on top of a transport: host or join, then the handshake of PROTOCOL.md rule 2. A client sends
// SESSION_HELLO with its identity; the host compares it with its own and answers SESSION_WELCOME or SESSION_REFUSE.
// Both sides get the same readable text for every difference. Only after the welcome do other messages pass.
// After the welcome a client picks a character and the host keeps the roster of who flies what (decision 0005): see
// CoopSession_Pick and CoopSession_Roster. The host then starts a level for everyone: see CoopSession_StartLevel.
// Nothing here blocks or reads a clock: call Poll once per frame with the time in ms, until it returns false.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "port/coop/game/avatar.h"
#include "port/coop/game/level_start.h"
#include "port/coop/game/names.h"
#include "port/coop/game/ship_color.h"
#include "port/coop/game/ship_model.h"
#include "port/coop/net/transport.h"
#include "identity.h"

#ifdef __cplusplus
extern "C" {
#endif

// The host waits this long for a connected client's hello, the client this long for the host's answer.
#define COOP_SESSION_HANDSHAKE_MS 10000
// After a refusal the host keeps the client this long at most, so the refusal can arrive.
#define COOP_SESSION_REFUSE_LINGER_MS 3000
// The session survives a lost player or a desync by starting the level again (see "Recovery" below). The host waits
// this long for a player whose connection was lost to come back with the session id, then starts the level with whoever
// is there.
#define COOP_SESSION_REJOIN_MS 15000
// The same in a session that resumes (CoopSession_SetResume, decision 0016 part A): a player whose connection was lost
// and whose game is alive comes back into the level where it was, so the wait is longer, and nothing starts again until
// it is over.
#define COOP_SESSION_RESUME_MS 30000
// A client that has been told, or has seen, that the level cannot go on waits this long for the host's new level
// start, then ends its session as before. More than the transport's time-out plus the host's wait for another player.
#define COOP_SESSION_RECOVER_MS 40000
// Size of the text in an event.
#define COOP_SESSION_TEXT 1024
// The host and its clients. Player 0 is the host, player n is the client at transport peer n - 1.
#define COOP_SESSION_PLAYERS (COOP_NET_MAX_PEERS + 1)

// What a player slot holds. These are the wire values, see PROTOCOL.md. FOX to PEPPY run in the order of TeamId
// (include/sf64player.h), so that WP-17 can get from one to the other, but this header does not depend on it.
typedef enum {
    COOP_CHARACTER_NO_PLAYER, // nobody is in this slot
    COOP_CHARACTER_UNPICKED,  // a client that joined and holds no character yet
    COOP_CHARACTER_FOX,       // player 0, always
    COOP_CHARACTER_FALCO,
    COOP_CHARACTER_SLIPPY,
    COOP_CHARACTER_PEPPY,
    COOP_CHARACTER_COUNT,
} CoopCharacter;

// Who flies what, by player index; each entry a CoopCharacter. No two players hold the same character.
typedef struct {
    uint8_t character[COOP_SESSION_PLAYERS];
} CoopRoster;

// Every player's name, by player index; "" for none (#258). Display only: nothing in the game state reads them.
typedef struct {
    char name[COOP_SESSION_PLAYERS][COOP_NAME_MAX + 1];
} CoopSessionNames;

// Every player's picture, by player index: present false for none, else rgb holds COOP_AVATAR_BYTES of 48x48 RGB.
// Display only: nothing in the game state reads them.
typedef struct {
    bool present[COOP_SESSION_PLAYERS];
    uint8_t rgb[COOP_SESSION_PLAYERS][COOP_AVATAR_BYTES];
} CoopSessionAvatars;

// Every player's ship color scheme, accent and ship model, by player index (a CoopShipScheme; 0 is Standard, 8 is
// Custom; accents: 0 follows the primary, 1 to 8 are the same presets, 9 is Custom). Custom RGB per player, 0 when
// unset (the draw code uses its default). The ship model is a ship_model.h id: 0 is the Arwing, which is also what a
// slot nobody is in has. Display only: nothing in the game state reads them.
typedef struct {
    uint8_t scheme[COOP_SESSION_PLAYERS];
    uint8_t accent[COOP_SESSION_PLAYERS];
    uint8_t model[COOP_SESSION_PLAYERS];
    uint8_t custom[COOP_SESSION_PLAYERS][3];
    uint8_t accentCustom[COOP_SESSION_PLAYERS][3];
} CoopSessionShips;

// SESSION_AVATAR: one chunk of a player's picture. A header of 3 bytes (player, chunk, count): count 0 clears the
// picture; otherwise count is COOP_SESSION_AVATAR_CHUNKS chunks of at most COOP_SESSION_AVATAR_CHUNK bytes each.
#define COOP_SESSION_AVATAR_CHUNK 1024
#define COOP_SESSION_AVATAR_CHUNKS ((COOP_AVATAR_BYTES + COOP_SESSION_AVATAR_CHUNK - 1) / COOP_SESSION_AVATAR_CHUNK)

// SESSION_ROOM (protocol 25): the host's room info for the in-game lobby, fixed COOP_SESSION_ROOM_SIZE bytes:
// [0] balance, [1] shared lives, [2] lives, [3] friendly fire, [4] max players, [5] late join, [6] ready check,
// [7] mode, [8] start level, [9] countdown (0 none, else seconds left, 1 to 3), [10..33] mode name, [34..57] start
// level name (NUL-padded ASCII). Display only: nothing here is in the game state or the hash, and the rules that start
// a level still travel in the level start values.
#define COOP_ROOM_MODE_NAME 24
#define COOP_ROOM_LEVEL_NAME 24
#define COOP_SESSION_ROOM_SIZE (10 + COOP_ROOM_MODE_NAME + COOP_ROOM_LEVEL_NAME)
typedef struct {
    bool valid;           // false before the host set it or a client received it
    uint8_t balance;      // 0 original balance, 1 co-op balance
    uint8_t sharedLives;  // 0 separate lives, 1 shared pool
    uint8_t lives;        // 0 default, 1 to 9
    uint8_t friendlyFire; // 0 off, 1 half, 2 full
    uint8_t maxPlayers;   // 2 to 4
    uint8_t lateJoin;     // 0 or 1
    uint8_t readyCheck;   // 0 off, 1 on
    uint8_t mode;         // game mode index
    uint8_t level;        // start level index
    uint8_t countdown;    // 0 none, else seconds left of a start countdown (1 to 3)
    char modeName[COOP_ROOM_MODE_NAME];
    char levelName[COOP_ROOM_LEVEL_NAME];
} CoopRoomInfo;

// SESSION_SHIP sizes: a client's own seat is seat (1), scheme (1), accent (1), ship model (1), then custom primary RGB
// (3) and custom accent RGB (3): 10 bytes. The host's list is 4 schemes + 4 accents + 4 ship models + 4 * 6 custom RGB
// bytes: 36 bytes.
#define COOP_SESSION_SHIP_ONE_SIZE 10
#define COOP_SESSION_SHIP_LIST_SIZE (COOP_SESSION_PLAYERS * 9)

typedef enum {
    COOP_SESSION_EV_JOINED,  // host: client `peer` passed the handshake. Client: the host let us in.
    COOP_SESSION_EV_REFUSED, // host: client `peer` was refused. Client: the host refused us; ENDED follows.
    COOP_SESSION_EV_LEFT,    // host: a client that had joined is gone
    COOP_SESSION_EV_ENDED,   // client: the session is over, see end. Nothing follows.
    COOP_SESSION_EV_MESSAGE, // a message above the session range from a peer that has joined
    COOP_SESSION_EV_ROSTER,  // the roster changed, see CoopSession_Roster
    // Host: client `peer` asked for a taken character. Client: we did. Nothing changes.
    COOP_SESSION_EV_PICK_REFUSED,
    // Host and client alike: enter the level in levelStart. It comes again, with the next `run`, each time the session
    // starts a level again after a RECOVER event.
    COOP_SESSION_EV_LEVEL_START,
    // Host and client alike, in a level: the level cannot go on as it is (reason, playerIndex), and the host is going
    // to start it again for everyone: stop lockstep and wait for LEVEL_START. The session stays up.
    COOP_SESSION_EV_RECOVER,
} CoopSessionEventType;

// Why a level is started again, as SESSION_RECOVER carries it.
typedef enum {
    COOP_RECOVER_LOST = 1, // a player's connection was lost; the host waits COOP_SESSION_REJOIN_MS for it
    COOP_RECOVER_LEFT,     // a player left, or was dropped because it sent no input
    COOP_RECOVER_DESYNC,   // the games parted (WP-23)
    COOP_RECOVER_GONE,     // a player did not come back within COOP_SESSION_RESUME_MS (a session that resumes)
    COOP_RECOVER_LATE_JOIN, // a new player joined after the level started (CoopSession_SetLateJoin)
    COOP_RECOVER_REASONS,
} CoopRecoverReason;

typedef enum {
    COOP_SESSION_END_NONE,
    COOP_SESSION_END_REFUSED,       // the host refused our identity
    COOP_SESSION_END_CLOSED,        // the other side closed
    COOP_SESSION_END_TIMEOUT,       // the connection went quiet
    COOP_SESSION_END_HOST_FULL,     // no free slot on the host
    COOP_SESSION_END_PROTOCOL,      // the other side runs another COOP_PROTOCOL_VERSION
    COOP_SESSION_END_NO_HANDSHAKE,  // connected, but the handshake did not finish in time
    COOP_SESSION_END_BAD_MESSAGE,   // the other side sent a session message we could not read
    COOP_SESSION_END_NO_RECOVERY,   // client: the host did not start the level again within COOP_SESSION_RECOVER_MS
    COOP_SESSION_END_OTHER_SESSION, // client, coming back: the host runs another session now (its id differs)
    COOP_SESSION_END_REMOVED,       // client: the host removed this player from the room (SESSION_REMOVE)
} CoopSessionEnd;

// Reason bit in a refusal next to the CoopIdentityDiff bits: the hello could not be read.
#define COOP_SESSION_REFUSE_MALFORMED (1u << 8)
// The same: a level has started, and nobody joins after that.
#define COOP_SESSION_REFUSE_STARTED (1u << 9)
// The same, to a SESSION_REJOIN: the session id is not this session's, so the host has started another one.
#define COOP_SESSION_REFUSE_UNKNOWN (1u << 10)
// The same: the host closed its room to new players (CoopSession_SetClosed).
#define COOP_SESSION_REFUSE_CLOSED (1u << 11)
// The same: the room is full (CoopSession_SetMaxPlayers), or no wingman is free.
#define COOP_SESSION_REFUSE_FULL (1u << 12)
// Follow-up item 5: the hello's join code does not match the host's private room code.
#define COOP_SESSION_REFUSE_JOIN_CODE (1u << 13)
// Follow-up item 5: length of a private room join code in bytes (1 to 8 letters or digits, normalized upper case).
#define COOP_SESSION_JOIN_CODE_LEN 8

typedef struct {
    CoopSessionEventType type;
    int peer;            // transport peer index; a client has the host at 0
    uint8_t playerIndex; // JOINED: the player slot, 0 for the host and 1 to 3 for clients in join order of slots
    uint8_t character;   // PICK_REFUSED: the CoopCharacter that was asked for
    uint32_t diff;       // JOINED: what differs but only warns (COOP_ID_DIFF_PLATFORM). REFUSED: the reasons.
    CoopSessionEnd end;  // REFUSED on a client, ENDED, LEFT
    const char* text;    // for the player, "" if there is nothing to say; valid until the next Poll
    uint16_t msgId;      // MESSAGE
    uint16_t size;       // MESSAGE
    const uint8_t* data; // MESSAGE, valid until the next Poll
    const CoopLevelStart* levelStart; // LEVEL_START, valid until the next LEVEL_START or the session is closed
    uint8_t reason; // RECOVER: a CoopRecoverReason; playerIndex is the player it is about, 0xFF for nobody
    bool away;      // LEFT, host, in a level: the connection was lost, and the slot is kept for COOP_SESSION_REJOIN_MS
    bool spectator; // LEFT, host: the peer was a spectator (no seat, no recovery)
    bool rejoined;  // JOINED: a player of this session came back (host), or we did (client)
    bool resume;    // JOINED, host, rejoined: the player is in the slot it had, and the level can go on where it was
    uint8_t seatCount; // JOINED: how many player slots this client occupies (1, or 2 for a split-screen pair)
} CoopSessionEvent;

typedef struct CoopSession CoopSession;

// The session takes over the transport and closes it in CoopSession_Close. identity is copied.
CoopSession* CoopSession_Host(CoopTransport* transport, const CoopIdentity* identity);
CoopSession* CoopSession_Join(CoopTransport* transport, const CoopIdentity* identity, uint32_t nowMs);
// Follow-up item 8: join as a local split-screen pair in one transport peer. The host gives it two free player
// slots and two wingmen (before the level: both unpicked, so each local player picks; late join: the first two free
// wingmen), or refuses as FULL when there are not two free seats and wingmen. The two seats are not tied to the
// peer's index: use CoopSession_SelfSeat to map local player 0 and 1 to their session player slots.
CoopSession* CoopSession_JoinPair(CoopTransport* transport, const CoopIdentity* identity, uint32_t nowMs);
// Follow-up item 1: join as a live spectator. A spectator holds no player slot or wingman, can join after the level
// started, receives the host's save, level starts and every input, and sends no input of its own.
CoopSession* CoopSession_JoinSpectator(CoopTransport* transport, const CoopIdentity* identity, uint32_t nowMs);
// True on a client that joined as a spectator, or on a host for a joined peer that is one.
bool CoopSession_IsSpectator(const CoopSession* s);
bool CoopSession_PeerIsSpectator(const CoopSession* s, int peer);
// Client: come back to the session `id` this game was welcomed into (CoopSession_Id) as the player who flew `character`
// there, on a new connection, after the old one was lost in a level. It sends SESSION_REJOIN in place of the hello; the
// host answers with a welcome (the slot may be another one) or a refusal, and its new level start follows.
CoopSession* CoopSession_Rejoin(CoopTransport* transport, const CoopIdentity* identity, uint32_t nowMs, uint64_t id,
                                uint8_t character);
// Follow-up item 8: come back as a split-screen pair, naming both characters it flew.
CoopSession* CoopSession_RejoinPair(CoopTransport* transport, const CoopIdentity* identity, uint32_t nowMs, uint64_t id,
                                    uint8_t character, uint8_t character2);
// The session id: a random 64-bit number the host's owner makes outside the simulation (CoopSessionId_New) and sets
// before anyone joins. It goes to every client in the welcome, and a client that comes back echoes it, so the host
// tells a returning player from a stranger and a client refuses a host that started another session. 0 means none:
// then nobody can come back. It is no authentication; the protocol has none.
void CoopSession_SetId(CoopSession* s, uint64_t id);
uint64_t CoopSession_Id(const CoopSession* s);
bool CoopSession_Poll(CoopSession* s, uint32_t nowMs, CoopSessionEvent* ev);

// ---- Recovery: the session survives a lost player or a desync ----
//
// One message cannot repair games that have parted, so the recovery point is a level start: the level ends for
// everyone, and the host sends its save and a level start again (the restart point below), so every game enters the
// level from the host's state. In a level, on the host:
//  - a client whose connection times out keeps its slot and character for COOP_SESSION_REJOIN_MS (LEFT with `away`),
//    and SESSION_REJOIN with the session id and that character gives them back, on whatever connection it comes;
//  - a client that says goodbye is gone at once; one that sends no input is dropped as lost (CoopSession_Kick);
//  - then, or after CoopSession_Recover, every client is sent SESSION_RECOVER and the owner gets a RECOVER event; once
//    nobody is waited for, a LEVEL_START with the next run follows for everyone who is there;
//  - with no client left there is nothing to recover: CoopSession_Recovering is false after the LEFT event, and the
//    owner ends the session as it always did.
// A client accepts a second save and level start only after SESSION_RECOVER.

// ---- Private rooms with a join code (follow-up item 5) ----
// Clean a join code: dashes and spaces are ignored, lower case becomes upper case, at most
// COOP_SESSION_JOIN_CODE_LEN characters are kept. Empty (or NULL) is an open room. False if a character is not a letter
// or digit. out holds COOP_SESSION_JOIN_CODE_LEN + 1.
bool CoopSession_CleanJoinCode(const char* in, char out[COOP_SESSION_JOIN_CODE_LEN + 1]);
// Host: the code a hello must carry to join this room; "" (the default) lets anyone in. Client: the code sent in its
// hello; set it before the welcome, or before joining. False, and nothing changes, if the code is not valid.
bool CoopSession_SetJoinCode(CoopSession* s, const char* code);
const char* CoopSession_JoinCode(const CoopSession* s);

// Host: the level start a recovery sends, which is the level the team last entered as the host entered it. The owner
// sets it whenever its game enters a level by itself; CoopSession_StartLevel sets it to the level it starts.
void CoopSession_SetRestart(CoopSession* s, const CoopLevelStart* start);
// The level cannot go on as it is (a CoopRecoverReason; a desync). Host: start the recovery. Client: wait for the
// host's, COOP_SESSION_RECOVER_MS at most; then ENDED with NO_RECOVERY. A RECOVER event follows. False, and nothing
// changes, outside a level, and on a host with no client: then the session ends as before.
bool CoopSession_Recover(CoopSession* s, uint8_t reason, uint32_t nowMs);
// Host, decision 0016 part A: a player whose connection is lost keeps its slot for COOP_SESSION_RESUME_MS and nobody is
// told to start again meanwhile; if it comes back in the slot it had, JOINED has `resume` and the owner lets the games
// go on where they stood (CoopSyncGame_ResumeClient); in another slot, or when the wait is over, the level starts again
// as before (RECOVER). Off by default; the owner sets it before the first client joins.
void CoopSession_SetResume(CoopSession* s, bool on);
// Host: the player's connection was lost and its slot is kept (LEFT with `away` was the event).
bool CoopSession_IsAway(const CoopSession* s, int32_t player);
// Host, in a level: the client at `peer` stopped sending input, so it is dropped as a connection that timed out is:
// its slot is kept for COOP_SESSION_REJOIN_MS if the session has an id (LEFT with `away` and RECOVER follow), and
// without an id it is gone and the others start again. False, and nothing changes, if that would leave a host without
// an id alone: then the session ends as before.
bool CoopSession_Kick(CoopSession* s, int peer, uint32_t nowMs);
// True from a RECOVER event to the LEVEL_START that follows it (or, on a host, to the LEFT event that leaves it alone).
bool CoopSession_Recovering(const CoopSession* s);
// Only to a peer that has joined, and only ids from COOP_MSG_SESSION_END up.
bool CoopSession_Send(CoopSession* s, int peer, uint16_t msgId, const void* data, uint16_t size, CoopNetLane lane);
// The identity a joined peer sent (host) or the host's (client); NULL before the handshake.
const CoopIdentity* CoopSession_PeerIdentity(const CoopSession* s, int peer);
// Client: ask the host for Falco, Slippy or Peppy, in place of what we hold. The answer is a ROSTER event with the
// character in our slot, or PICK_REFUSED, which leaves us connected and free to pick again. Picking what we already
// hold has no answer. False if it could not be sent, on a host, before the welcome, for any other character, or once a
// level has started. A pick still on its way when the host starts the level is dropped: LEVEL_START says what we hold.
bool CoopSession_Pick(CoopSession* s, CoopCharacter character);
// Follow-up item 8: pick a character for player slot `player`; a single client may only pick its own slot, and a
// split-screen pair client either of its two seats. False, and nothing sent, when the slot is not the client's.
bool CoopSession_PickSeat(CoopSession* s, int player, CoopCharacter character);
// Follow-up item 9: host random pick assigns a wingman to a client seat that still holds no character. False on a
// client, after start, for slot 0, a picked or absent seat, a character held already, or a non-wingman.
bool CoopSession_HostPickSeat(CoopSession* s, int player, CoopCharacter character);
// Host: start a level for everyone, from start's level, phase and values. The roster goes along as it is now. Polls
// then give a LEVEL_START event on the host and on every client. From here on nobody picks and nobody joins unless
// the host turns late join on (CoopSession_SetLateJoin). False, and nothing changes, while a client that joined holds
// no character or a client is in the handshake, for a level that cannot be started, on a client, and once a level has
// started.
bool CoopSession_StartLevel(CoopSession* s, const CoopLevelStart* start);
// True if CoopSession_StartLevel would take a level that can be started, right now: what a start button shows.
bool CoopSession_CanStart(const CoopSession* s);

// ---- Host room controls (follow-up item 4) and late join (follow-up item 2) ----
// Host: how many players may be in the room, host included: 2 to COOP_SESSION_PLAYERS (4), default 4. A new join is
// refused as FULL when that many players are in or on their way in; players already in stay. False, and nothing
// changes, outside that range or on a client.
#define COOP_SESSION_MIN_PLAYERS 2
bool CoopSession_SetMaxPlayers(CoopSession* s, uint8_t players);
uint8_t CoopSession_MaxPlayers(const CoopSession* s);
// Host: accept a new player after a level has started, when the room is open and a slot and wingman are free. The
// player gets the first free wingman, the host starts the level again for everyone (RECOVER reason LATE_JOIN, and the
// host's owner gets LEVEL_START with the next run), and the new player enters it from the save just sent. Off by
// default. False, and nothing changes, on a client.
bool CoopSession_SetLateJoin(CoopSession* s, bool on);
bool CoopSession_LateJoin(const CoopSession* s);
// Host: close the room to new players: a SESSION_HELLO is refused as CLOSED. Players in stay, and a player who was in
// the session can still come back with SESSION_REJOIN. False, and nothing changes, on a client.
bool CoopSession_SetClosed(CoopSession* s, bool closed);
bool CoopSession_IsClosed(const CoopSession* s);
// Host: remove player slot `player` (1 to 3, never 0) from the room. A joined client is sent SESSION_REMOVE and
// dropped; a slot kept for an away player is given up; its character is free again. In a level the others start it
// again (RECOVER reason LEFT). The owner gets a LEFT event with end REMOVED. False, and nothing changes, for a slot
// that is not a joined or away client, or on a client.
bool CoopSession_RemovePlayer(CoopSession* s, int player, uint32_t nowMs);
// The current roster, valid until the next Poll. NULL on a client before the first ROSTER event and after the end.
const CoopRoster* CoopSession_Roster(const CoopSession* s);
// The transport's counters for a peer that has joined, rttMs among them. False for anyone else.
bool CoopSession_Stats(const CoopSession* s, int peer, CoopNetStats* out);
// Messages dropped because their sender had not joined, or because they were out of place in the handshake.
uint32_t CoopSession_Ignored(const CoopSession* s);
// Our own player index: 0 on the host, the welcome's on a client, -1 on a client before it. For a split-screen pair
// this is the first of its two seats.
int CoopSession_Self(const CoopSession* s);
// Follow-up item 8: how many local players this game is in the session as: 1, or 2 for a split-screen pair client.
int CoopSession_SelfCount(const CoopSession* s);
// The session player slot of local player `index` (0 or 1), -1 when there is no such local player.
int CoopSession_SelfSeat(const CoopSession* s, int index);
// True when `player` is one of this game's own seats.
bool CoopSession_IsSelf(const CoopSession* s, int player);
// The player index of a peer that has joined (host: its first seat, client: 0, the host); -1 for anyone else.
int CoopSession_PeerPlayer(const CoopSession* s, int peer);
// Follow-up item 8: how many player slots the peer at `peer` owns (host: 1 or 2; client: 1 for the host), and the
// session player slot of its `index`-th seat; -1 when there is no such seat.
int CoopSession_PeerSeatCount(const CoopSession* s, int peer);
int CoopSession_PeerSeat(const CoopSession* s, int peer, int index);
// Host: the transport peer that owns player slot `player`, -1 for the host's own slot 0 or a free slot. Client: 0 for
// the host's slot 0, -1 for other remote players.
int CoopSession_PlayerPeer(const CoopSession* s, int player);
// True once a level has started: from then on every player is needed, and one who goes ends the session for all.
bool CoopSession_LevelStarted(const CoopSession* s);
// The session's last line in the co-op log, `session closed`, written now so that it can still reach the other
// players before the connection goes (the handover, #189). Once per session: Close writes it if nobody did.
void CoopSession_SayClosed(CoopSession* s);
void CoopSession_Close(CoopSession* s);

// Our own name (#258), cleaned by CoopSession_CleanName. The host shares it with every client; a client sends it to the
// host once the host let it in, and again whenever it is set anew. Call it right after Host or Join.
void CoopSession_SetName(CoopSession* s, const char* name);
// Every player's name as the host last shared it, the host's own as it holds them; a slot nobody is in has "". Valid
// until the next Poll. The names change with no event: read them when they are needed.
const CoopSessionNames* CoopSession_Names(const CoopSession* s);

// Our own picture, COOP_AVATAR_BYTES of 48x48 RGB, or NULL for none. Display only. The host shares it with every
// client; a client sends it to the host once the host let it in, and again whenever it is set anew. Call it right
// after Host, Join or Rejoin (and when the player changes the picture in a session).
void CoopSession_SetAvatar(CoopSession* s, const uint8_t* rgb);
// Every player's picture as the host last shared it, the host's own as it holds them; a slot with none has present
// false. Valid until the next Poll. The pictures change with no event: read them when they are needed.
const CoopSessionAvatars* CoopSession_Avatars(const CoopSession* s);

// Follow-up item 6: identity per local seat. `local` is 0 (the primary local player) or 1 (the second seat of a
// split-screen pair); the host has only local seat 0. Cleaned and shared like the single-player calls above; a client
// sends each seat's name and picture separately once the host let it in. Display only.
void CoopSession_SetSeatName(CoopSession* s, int local, const char* name);
void CoopSession_SetSeatAvatar(CoopSession* s, int local, const uint8_t* rgb);
// Follow-up item 9: ready check and pair labels. A client sets both of its seats ready together; the host is always
// ready. False on a client once a level has started. Ready(player) is the host's last shared state for a slot.
bool CoopSession_SetReady(CoopSession* s, bool ready);
bool CoopSession_Ready(const CoopSession* s, int player);
// Host: whether a start waits for every player to be ready (sent to clients in the room state). False on a client.
bool CoopSession_SetReadyCheck(CoopSession* s, bool on);
bool CoopSession_ReadyCheck(const CoopSession* s);
// Host: the room info shared with every client (rules, mode, start level, start countdown). Sent when it changes and
// to each client that joins. False on a client or with no session. The info is display only for the lobby.
bool CoopSession_SetRoomInfo(CoopSession* s, const CoopRoomInfo* info);
// The room info last set (host) or received from the host (client). False when there is none yet.
bool CoopSession_RoomInfo(const CoopSession* s, CoopRoomInfo* out);
// The other seat of the same split-screen pair on a game, or -1. Host: from its joined peers and away slots. Client:
// from the host's room state (the two seats of its own pair are known from the welcome at once).
int CoopSession_Partner(const CoopSession* s, int player);

// Our own ship color scheme, COOP_SHIP_SCHEME_DEFAULT to COOP_SHIP_SCHEME_COUNT - 1. Display only. The host shares it
// with every client; a client sends it to the host once the host let it in, and again whenever it is set anew. Call it
// right after Host, Join or Rejoin (and when the player changes the scheme in a session).
// Follow-up item 11: one scheme per local seat. `local` is 0 (primary) or 1 (second seat of a split-screen pair), as
// with SetSeatName; the host has only local seat 0. SetShip sets local seat 0.
void CoopSession_SetShip(CoopSession* s, uint8_t scheme);
void CoopSession_SetSeatShip(CoopSession* s, int local, uint8_t scheme);
// Two-color vehicles: the accent choice of a local seat (COOP_SHIP_ACCENT_*); 0 follows the primary scheme.
void CoopSession_SetShipAccent(CoopSession* s, uint8_t accent);
void CoopSession_SetSeatShipAccent(CoopSession* s, int local, uint8_t accent);
// Full color picker: the Custom RGB of a local seat's primary and accent colors. Display only, same sharing as above.
void CoopSession_SetShipCustom(CoopSession* s, const uint8_t rgb[3]);
void CoopSession_SetSeatShipCustom(CoopSession* s, int local, const uint8_t rgb[3]);
void CoopSession_SetShipAccentCustom(CoopSession* s, const uint8_t rgb[3]);
void CoopSession_SetSeatShipAccentCustom(CoopSession* s, int local, const uint8_t rgb[3]);
// Our own ship model, COOP_SHIP_MODEL_ARWING (0, the Arwing) to COOP_SHIP_MODEL_COUNT - 1: one of the game's own ships
// (ship_model.h). Display only, shared like the ship colors: a client sends it to the host once the host let it in, and
// again whenever it is set anew. One per local seat, as with SetSeatShip; SetShipModel sets local seat 0.
void CoopSession_SetShipModel(CoopSession* s, uint8_t model);
void CoopSession_SetSeatShipModel(CoopSession* s, int local, uint8_t model);
// Every player's ship color scheme, accent and ship model as the host last shared them, the host's own as it holds
// them; a slot nobody is in has Standard, the accent following it and the Arwing. Valid until the next Poll. The
// choices change with no event: read them when they are needed.
const CoopSessionShips* CoopSession_Ships(const CoopSession* s);

// The one rule for a name, for the menu and for the wire: lower case becomes upper case, a character outside
// COOP_NAME_CHARS is left out, and so is a space at either end; at most COOP_NAME_MAX characters are kept. out holds
// COOP_NAME_MAX + 1.
void CoopSession_CleanName(const char* in, char* out);

const char* CoopSession_EndText(CoopSessionEnd end);
// The line a RECOVER event shows, the same on every game: "The games parted. Starting the level again together."
void CoopSession_RecoverText(uint8_t reason, uint8_t player, char* out, size_t cap);
// "Falco"; "" for a value that is no character.
const char* CoopSession_CharacterName(uint8_t character);

#ifdef __cplusplus
}
#endif
