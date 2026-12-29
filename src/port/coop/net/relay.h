#pragma once

// Relay connection helpers and the small control packet format used between the game and a relay server. Game
// messages themselves are unchanged: the relay only forwards whole UDP datagrams. See docs/coop/PROTOCOL.md.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define COOP_RELAY_CODE_LEN 8
#define COOP_RELAY_CODE_TEXT_SIZE 10 // XXXX-XXXX and the terminator
#define COOP_RELAY_DEFAULT_PORT 46464
#define COOP_RELAY_SERVER_MAX 128
// How many client sockets one room may hold on the relay. The game itself takes at most COOP_NET_MAX_PEERS clients.
#define COOP_RELAY_MAX_CLIENTS 16

// Control datagrams between a game and the relay server. A game datagram starts with a CRC and its own magic, so it
// never starts like this.
#define COOP_RELAY_MAGIC "SRCOOPR1"
#define COOP_RELAY_MAGIC_LEN 8
#define COOP_RELAY_HEADER_SIZE 17 // magic (8), type (1), room code (8)
#define COOP_RELAY_TYPE_HOST_REGISTER 1
#define COOP_RELAY_TYPE_CLIENT_JOIN 2
#define COOP_RELAY_TYPE_HOST_STATE 3 // payload: count (1), then count little-endian UDP ports (2 each)
#define COOP_RELAY_TYPE_PUNCH 4
// Answers from the relay server. JOIN_RESULT, HOST_RESULT and CHECK_REPLY have one result byte first; CHECK_REPLY has the
// room's player count (host plus joined clients) as a second byte.
#define COOP_RELAY_TYPE_JOIN_RESULT 5 // 0 accepted, 1 no such room, 2 room full, 3 host closed the room
#define COOP_RELAY_TYPE_HOST_RESULT 6 // 0 registered, 1 room in use, 2 relay full, 3 room blocked by an admin
#define COOP_RELAY_TYPE_CHECK 7       // room field: a room code to check, or COOP_RELAY_CHECK_NO_ROOM
#define COOP_RELAY_TYPE_CHECK_REPLY 8 // 0 server up, 1 room open, 2 room not found, 3 room full; byte 1: players
#define COOP_RELAY_TYPE_HOST_RELEASE 9 // the host left the room; the relay closes it for every client

// The room field of a CHECK for the relay server alone, with no room.
#define COOP_RELAY_CHECK_NO_ROOM "--------"

// How a relay join went, as the menu shows it. A fresh transport starts at PENDING.
typedef enum {
    COOP_RELAY_JOIN_PENDING = 0,
    COOP_RELAY_JOIN_ACCEPTED,
    COOP_RELAY_JOIN_NO_ROOM,
    COOP_RELAY_JOIN_FULL,
    COOP_RELAY_JOIN_CLOSED,
} CoopRelayJoinResult;

// How a relay host registration went. A fresh host transport starts at PENDING.
typedef enum {
    COOP_RELAY_HOST_PENDING = 0,
    COOP_RELAY_HOST_REGISTERED,
    COOP_RELAY_HOST_ROOM_IN_USE,
    COOP_RELAY_HOST_FULL,
    COOP_RELAY_HOST_BLOCKED,
} CoopRelayHostResult;

// What a relay check found. NO_ANSWER means the relay server did not answer in time.
typedef enum {
    COOP_RELAY_CHECK_RUNNING = 0,
    COOP_RELAY_CHECK_SERVER_UP = 1,
    COOP_RELAY_CHECK_ROOM_OPEN = 2,
    COOP_RELAY_CHECK_ROOM_NOT_FOUND = 3,
    COOP_RELAY_CHECK_ROOM_FULL = 4,
    COOP_RELAY_CHECK_NO_ANSWER = 5,
} CoopRelayCheckResult;

// True when code is exactly COOP_RELAY_CODE_LEN upper-case letters or digits, with a terminator.
bool CoopRelay_CodeValid(const char* code);
// Normalizes a player's room code: ignores dashes and spaces and makes letters upper case. Needs exactly
// COOP_RELAY_CODE_LEN letters or digits; out gets the normalized code.
bool CoopRelay_NormalizeCode(const char* text, char out[COOP_RELAY_CODE_LEN + 1]);
// Writes a valid code as XXXX-XXXX. An invalid code gives an empty string.
void CoopRelay_FormatCode(const char* code, char out[COOP_RELAY_CODE_TEXT_SIZE]);
// Parses a relay server field: host or host:port. Uses COOP_RELAY_DEFAULT_PORT when no port is given.
bool CoopRelay_ParseServer(const char* text, char* host, size_t hostSize, uint16_t* port);
// Maps a JOIN_RESULT reason byte to a result; COOP_RELAY_JOIN_CLOSED for reason value 3 (host closed the room).
int CoopRelay_JoinResultFromWire(uint8_t reason);
// Maps a HOST_RESULT reason byte to a result.
int CoopRelay_HostResultFromWire(uint8_t reason);
// Maps a CHECK_REPLY result byte to a result.
int CoopRelay_CheckResultFromWire(uint8_t status);

#ifdef __cplusplus
}
#endif
