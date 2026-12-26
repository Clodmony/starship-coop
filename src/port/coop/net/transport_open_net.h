#pragma once

// Open Net transport: optional room-code sessions through an undecuple/open-net server and its room kit. The room kit
// carries the same CoopNetCore datagrams as the direct and relay transports, so the session handshake, lockstep and
// identity checks stay ours. The current relay remains the default relay method. See docs/coop/NOTES.md, 2026-12-19.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "transport.h"

#ifdef __cplusplus
extern "C" {
#endif

#define COOP_OPENNET_DEFAULT_PORT 36100
#define COOP_OPENNET_CODE_LEN 8
#define COOP_OPENNET_CODE_TEXT_SIZE 10 // XXXX-XXXX and the terminator
#define COOP_OPENNET_SERVER_MAX 128
#define COOP_OPENNET_NAME_MAX 16
#define COOP_OPENNET_ROOM_TEXT_MAX 20 // decimal room ID (up to 16 digits) and the terminator
#define COOP_OPENNET_ROOMS_MAX 16

// One public room in a search result: its ID as text for CoopNetOpenNet_ConnectRoom, the owner's name, the members now
// and the capacity (2 to 8), and the server's opaque flags.
typedef struct {
    char id[COOP_OPENNET_ROOM_TEXT_MAX];
    char owner[COOP_OPENNET_NAME_MAX + 1];
    uint8_t cur;
    uint8_t max;
    uint32_t flags;
} CoopOpenNetRoom;

typedef struct {
    bool ok; // the search reached the server and the reply was valid
    char error[64]; // why not when ok is false
    int32_t count; // rooms in this page that are not full (CoopOpenNetRoom)
    uint16_t start; // first room of this page in the server's list
    uint16_t total; // public rooms the server reported
    uint16_t fetched; // rooms in this page's reply before full rooms were left out
    bool more; // another page may follow
    CoopOpenNetRoom rooms[COOP_OPENNET_ROOMS_MAX];
} CoopOpenNetRoomList;

// How an Open Net room is going, for the menu. A fresh transport starts at PENDING; READY means the room kit is in the
// room (for a host, the invite code is then available through CoopNetOpenNet_Room).
typedef enum {
    COOP_OPENNET_PENDING = 0,
    COOP_OPENNET_READY,
    COOP_OPENNET_NOT_FOUND,
    COOP_OPENNET_FULL,
    COOP_OPENNET_INCOMPATIBLE,
    COOP_OPENNET_NAME_TAKEN,
    COOP_OPENNET_SERVER,
    COOP_OPENNET_TIMEOUT,
    COOP_OPENNET_NO_RELAY,
    COOP_OPENNET_KICKED,
    COOP_OPENNET_CLOSED, // the host left the room or was replaced as owner
    COOP_OPENNET_REFUSED,
    COOP_OPENNET_ARG,
    COOP_OPENNET_SYSTEM,
    COOP_OPENNET_NO_CODE, // host: the server did not create an invite-only room with a code
} CoopOpenNetState;

// Normalizes an invite code: ignores dashes, spaces and tabs, makes letters upper case, reads O as 0 and I or L as 1,
// and accepts the room kit's 8 symbols (0123456789ABCDEFGHJKMNPQRSTVWXYZ). out gets 8 characters and a terminator.
bool CoopOpenNet_NormalizeCode(const char* text, char out[COOP_OPENNET_CODE_LEN + 1]);
// Writes a normalized code as XXXX-XXXX. An invalid code gives an empty string.
void CoopOpenNet_FormatCode(const char* code, char out[COOP_OPENNET_CODE_TEXT_SIZE]);
// Parses an Open Net server field: host or host:port. Uses COOP_OPENNET_DEFAULT_PORT when no port is given.
bool CoopOpenNet_ParseServer(const char* text, char* host, size_t hostSize, uint16_t* port);

// Host: creates an invite-only room on server (host name or IPv4 address, port or 0 for COOP_OPENNET_DEFAULT_PORT).
// Connect: joins the invite-only room code on server. name is the player's name (empty gets a fallback). Both return at
// once; poll gives the outcome, and CoopNetOpenNet_State reports the room state. The name is resolved once here, which
// can block on a DNS lookup. NULL when the server cannot be resolved or the room kit cannot start.
CoopTransport* CoopNetOpenNet_Host(const char* server, uint16_t port, const char* name, const CoopNetConfig* config);
// Host: creates a public room (no invite code and no room password): the server lists it in searches, and players join
// it by its room ID (CoopNetOpenNet_Room once ready).
CoopTransport* CoopNetOpenNet_HostPublic(const char* server, uint16_t port, const char* name, const CoopNetConfig* config);
CoopTransport* CoopNetOpenNet_Connect(const char* server, uint16_t port, const char* name, const char* room,
                                      const CoopNetConfig* config);
// Connect to a public room by the decimal room ID from a search result (CoopOpenNetRoom.id).
CoopTransport* CoopNetOpenNet_ConnectRoom(const char* server, uint16_t port, const char* name, const char* roomId,
                                          const CoopNetConfig* config);
// Lists the public, non-full rooms on the server (blocking, up to a few seconds). Called by the Refresh button in the
// Open Net tab. SearchPage lists one page of up to COOP_OPENNET_ROOMS_MAX rooms from index start; total and more say
// whether another page follows, and fetched counts the rooms of this page before full ones were left out.
bool CoopNetOpenNet_Search(const char* server, uint16_t port, const char* name, CoopOpenNetRoomList* out);
bool CoopNetOpenNet_SearchPage(const char* server, uint16_t port, const char* name, uint16_t start, CoopOpenNetRoomList* out);
// The room state as CoopOpenNetState; PENDING for a transport that is not Open Net or has no state.
int CoopNetOpenNet_State(const CoopTransport* t);
// The host's invite code (8 upper-case characters), or the code a joiner joined with; "" until the room is ready.
const char* CoopNetOpenNet_Room(const CoopTransport* t);

#ifdef __cplusplus
}
#endif
