#pragma once

// Follow-up item 10: a record of a co-op session, for offline replay and watching (spectating) a run.
//
// A record is a small, versioned little-endian file written by one game of a session. It holds each level start of
// the session (level, phase, run, roster, level-start values and the host's save copy) and, for every lockstep frame,
// what every player did on that frame. Inputs do not depend on the network, so any reader can replay the session on a
// CoopLockstep without sockets or a game: that is the offline spectator/replay path. Recording does not touch
// simulation state, the state hash or network traffic.
//
// Co-op off or recording off: no file is opened and none of this runs.

#include <stdbool.h>
#include <stdint.h>

#include "port/coop/game/input.h"
#include "port/coop/game/level_start.h"

#ifdef __cplusplus
extern "C" {
#endif

#define COOP_RECORD_VERSION 1
// File header: 8-byte magic, version, self seat, local seat mask, reserved.
#define COOP_RECORD_HEADER_SIZE 16
// Record header: type, u16 little-endian payload size.
#define COOP_RECORD_RECORD_HEADER 3
// Values per input frame: u32 run, u32 frame, u8 present mask, then 8 bytes per player (hold and press pad).
#define COOP_RECORD_INPUT_SIZE 41
// Level start payload: level, phase, run, present mask, roster[4], reserved, 184 i32 values, 256-byte save.
#define COOP_RECORD_START_SIZE (9 + 4 * COOP_LEVEL_START_VALUES + COOP_SAVE_SIZE)

typedef enum {
    COOP_RECORD_KIND_END = 0,   // clean end of the file
    COOP_RECORD_KIND_START = 1, // a level start (event.start, event.present)
    COOP_RECORD_KIND_INPUT = 2, // one frame of every listed player's input (event.frame, event.inputs)
    COOP_RECORD_KIND_ERROR = -1 // bad header, size, or data
} CoopRecordKind;

typedef struct {
    void* file;
    uint8_t self;
    uint8_t localMask;
    uint32_t starts;
    uint32_t frames;
    bool open;
} CoopSessionRecordWriter;

typedef struct {
    void* file;
    uint8_t self;
    uint8_t localMask;
    uint32_t starts;
    uint32_t frames;
    bool open;
} CoopSessionRecordReader;

// One record entry. For COOP_RECORD_KIND_START, start and present are valid. For COOP_RECORD_KIND_INPUT, run, frame,
// present and inputs (indexed by player 0 to 3) are valid. Inputs are for the frame they run on (the lockstep ring
// after its input delay), so an offline replay runs CoopLockstep with delay 0 and feeds these frames in order.
typedef struct {
    uint32_t run;
    uint32_t frame;
    uint8_t present;
    CoopLevelStart start;
    CoopInputFrame inputs[COOP_PLAYERS_MAX];
} CoopRecordEvent;

// Opens `path` for writing and writes the file header. False if the file cannot be opened.
bool CoopSessionRecord_Open(CoopSessionRecordWriter* w, const char* path, uint8_t self, uint8_t localMask);
// Writes a level start. `present` is the player mask of the level (roster bytes are nonzero).
bool CoopSessionRecord_Start(CoopSessionRecordWriter* w, const CoopLevelStart* start, uint8_t present);
// Writes all players' inputs for one frame. `inputs` is indexed by player 0 to 3; players outside `present` are
// ignored. Returns false when the record is not open or the write fails.
bool CoopSessionRecord_Inputs(CoopSessionRecordWriter* w, uint32_t run, uint32_t frame, uint8_t present,
                              const CoopInputFrame* inputs);
// Flushes and closes the file. Safe on an already closed writer.
bool CoopSessionRecord_Close(CoopSessionRecordWriter* w);

// Opens `path` for reading and checks its magic and version. False if it cannot be read or is not a v1 record.
bool CoopSessionRecord_OpenRead(CoopSessionRecordReader* r, const char* path);
// Reads the next entry into *out. Returns COOP_RECORD_KIND_END at a clean end, COOP_RECORD_KIND_ERROR on a malformed
// file (or a read error), otherwise the entry kind.
CoopRecordKind CoopSessionRecord_Next(CoopSessionRecordReader* r, CoopRecordEvent* out);
// Closes the reader. Safe on an already closed reader.
void CoopSessionRecord_CloseRead(CoopSessionRecordReader* r);

#ifdef __cplusplus
}
#endif
