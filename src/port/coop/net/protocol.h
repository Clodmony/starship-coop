#pragma once

// Message ids and the protocol version. The registry and the wire layout are in docs/coop/PROTOCOL.md.

// Bump whenever a message layout changes (PROTOCOL.md rule 2).
#define COOP_PROTOCOL_VERSION 26

typedef enum {
    // Transport. These never reach the layers above it.
    COOP_MSG_CONNECT_REQUEST = 0x0000,
    COOP_MSG_CONNECT_ACCEPT = 0x0001,
    COOP_MSG_CONNECT_REFUSE = 0x0002,
    COOP_MSG_DISCONNECT = 0x0003,
    COOP_MSG_ACK = 0x0004,
    COOP_MSG_PING = 0x0005,
    COOP_MSG_PONG = 0x0006,
    COOP_MSG_TRANSPORT_END = 0x0010,

    // Session handshake (WP-21, follow-up item 5). HELLO is one flags byte, then the 8-byte private room join code
    // (zero-padded, empty for an open room), then the identity. Nothing else reaches a peer before SESSION_WELCOME.
    COOP_MSG_SESSION_HELLO = 0x0010,
    COOP_MSG_SESSION_WELCOME = 0x0011,
    COOP_MSG_SESSION_REFUSE = 0x0012,

    // Characters (WP-34): who flies what, after the welcome.
    COOP_MSG_SESSION_PICK = 0x0013,
    COOP_MSG_SESSION_PICK_REFUSE = 0x0014,
    COOP_MSG_SESSION_ROSTER = 0x0015,

    // Level start (WP-24): everyone into the same level from the same state.
    COOP_MSG_SESSION_LEVEL_START = 0x0016,
    // The session's save (decision 0009 item 8): the host's, once, just ahead of the level start.
    COOP_MSG_SESSION_SAVE = 0x0017,
    // Players' names (#258): a client's own after its welcome, the host's list of all of them. Display only.
    COOP_MSG_SESSION_NAME = 0x0018,
    // The session survives (#189's sibling): a player whose connection was lost comes back with the session id of its
    // welcome, in place of a hello; and the host says that the level is going to start again, ahead of the new save
    // and level start. 0x0018 is the name at join (names and letters).
    COOP_MSG_SESSION_REJOIN = 0x0019,
    COOP_MSG_SESSION_RECOVER = 0x001A,
    // Players' pictures: a client's own after its welcome, the host's list of all of them, in chunks of 48x48 RGB.
    // Display only (avatar.h, session.h). 0x0018 is the name at join (names and letters).
    COOP_MSG_SESSION_AVATAR = 0x001B,
    // Players' ship colors and ship models: a client's own after its welcome, the host's list of all of them. Display
    // only. Protocol 26 adds the ship model id to both layouts (10 bytes for a client, 36 for the host's list).
    COOP_MSG_SESSION_SHIP = 0x001C,
    // Host room controls (follow-up item 4): the host removed this player. One byte, 0 = removed by the host.
    COOP_MSG_SESSION_REMOVE = 0x001D,
    // Room flow (follow-up item 9): a client's ready state (COOP_SESSION_PLAYERS bytes, its own seats set) to the host,
    // and the host's room state to clients (COOP_SESSION_PLAYERS ready bytes, then COOP_SESSION_PLAYERS partner bytes,
    // 0xFF for no split-screen partner, then one flags byte: bit 0 is the ready check setting).
    COOP_MSG_SESSION_READY = 0x001E,
    // Host room info (protocol 25): what the host chose for the room and the next level, so the in-game lobby shows the
    // same rules, mode, start level and start countdown on every PC. Display only: the rules that start a level still
    // travel in the level start values. Fixed size, see CoopRoomInfo in session.h.
    COOP_MSG_SESSION_ROOM = 0x001F,
    COOP_MSG_SESSION_END = 0x0040,

    // Lockstep (WP-22): frame-stamped inputs between all clients.
    COOP_MSG_SYNC_INPUT = 0x0040,
    // Desync check (WP-23): state hash totals per frame, and the hash of the first frame that differed.
    COOP_MSG_SYNC_HASH = 0x0041,
    COOP_MSG_SYNC_DESYNC = 0x0042,
    // #189: a game's dump of the desync frame, in numbered parts, so the other game of the pair can name the first
    // field that differs. See src/port/coop/sync/desync_dump.h.
    COOP_MSG_SYNC_DUMP = 0x0043,
    // Decision 0016: the repair of a desync in place. SYNC_REPAIR (host to clients: the frame every game holds at),
    // SYNC_STATE (host to a client: the state at that frame, in numbered parts, the stream of SYNC_DUMP), SYNC_REPAIRED
    // (client to host: it wrote the state, and its hash of the result). See src/port/coop/sync/repair_game.h.
    COOP_MSG_SYNC_REPAIR = 0x0044,
    COOP_MSG_SYNC_STATE = 0x0045,
    COOP_MSG_SYNC_REPAIRED = 0x0046,
    // Decision 0016 part A: a player whose connection was lost comes back into the level where it was. SYNC_RESUME (host
    // to the returned client: the run and frame the host stands at), SYNC_RESUMED (client to host: it can go on, or not).
    // See src/port/coop/sync/lockstep_game.h.
    COOP_MSG_SYNC_RESUME = 0x0047,
    COOP_MSG_SYNC_RESUMED = 0x0048,

    // The handover (#189): before a session closes, every game hands its desync report and the rest of its co-op log
    // to every player still connected. A kind byte first, see src/port/coop/sync/handover.h.
    COOP_MSG_HANDOVER = 0x0080,
    // Proximity voice chat: 20 ms of 16 kHz mono IMA ADPCM from the sender's player slot, relayed by the host to the
    // other clients. See src/port/coop/voice/voice_protocol.h; unreliable lane, display only.
    COOP_MSG_VOICE = 0x0081,
    // Text chat: a message typed in the co-op window, relayed by the host to the other clients. Reliable lane,
    // display only. See src/port/coop/chat/chat.h.
    COOP_MSG_CHAT = 0x0082,
    // Shared target callout: the actor a player has locked on, relayed by the host to the other clients. Reliable
    // lane, display only. See src/port/coop/chat/chat.h.
    COOP_MSG_CALLOUT = 0x0083,
    // Private radio voice: 20 ms of 16 kHz mono IMA ADPCM from one player to one target player, relayed by the host
    // to that target's client only. Unreliable lane, display only. See src/port/coop/voice/voice_protocol.h.
    COOP_MSG_VOICE_PRIVATE = 0x0084,

    // Debug and test harness.
    COOP_MSG_TEST_RELIABLE = 0x00C0,
    COOP_MSG_TEST_UNRELIABLE = 0x00C1,
    COOP_MSG_TEST_DONE = 0x00C2,
    COOP_MSG_TEST_SESSION = 0x00C3,
    // The co-op log (#172): a batch of log lines of one player, streamed so every player holds every log.
    COOP_MSG_DIAG_LOG = 0x00C4,
} CoopMessageId;
