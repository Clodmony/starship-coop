// Follow-up item 10: co-op session record read/write, see session_record.h.

#include "session_record.h"

#include <stdio.h>
#include <string.h>

static const uint8_t sMagic[8] = { 'S', 'F', '6', '4', 'R', 'E', 'C', '1' };

static void Put16(uint8_t* out, uint16_t value) {
    out[0] = (uint8_t) value;
    out[1] = (uint8_t) (value >> 8);
}

static void Put32(uint8_t* out, uint32_t value) {
    out[0] = (uint8_t) value;
    out[1] = (uint8_t) (value >> 8);
    out[2] = (uint8_t) (value >> 16);
    out[3] = (uint8_t) (value >> 24);
}

static uint16_t Get16(const uint8_t* in) {
    return (uint16_t) (in[0] | ((uint16_t) in[1] << 8));
}

static uint32_t Get32(const uint8_t* in) {
    return (uint32_t) in[0] | ((uint32_t) in[1] << 8) | ((uint32_t) in[2] << 16) | ((uint32_t) in[3] << 24);
}

static bool Write_All(FILE* f, const void* data, size_t size) {
    return fwrite(data, 1, size, f) == size;
}

static bool Read_All(FILE* f, void* data, size_t size) {
    return fread(data, 1, size, f) == size;
}

bool CoopSessionRecord_Open(CoopSessionRecordWriter* w, const char* path, uint8_t self, uint8_t localMask) {
    uint8_t header[COOP_RECORD_HEADER_SIZE];
    FILE* f;

    if (w == NULL) {
        return false;
    }
    memset(w, 0, sizeof(*w));
    if ((path == NULL) || (path[0] == '\0')) {
        return false;
    }
    f = fopen(path, "wb");
    if (f == NULL) {
        return false;
    }
    memset(header, 0, sizeof(header));
    memcpy(header, sMagic, sizeof(sMagic));
    header[8] = COOP_RECORD_VERSION;
    header[9] = self;
    header[10] = localMask;
    header[11] = 0;
    Put16(header + 12, COOP_RECORD_HEADER_SIZE);
    Put16(header + 14, 0);
    if (!Write_All(f, header, sizeof(header))) {
        fclose(f);
        return false;
    }
    w->file = f;
    w->self = self;
    w->localMask = localMask;
    w->open = true;
    return true;
}

static bool Write_Record(FILE* f, uint8_t type, const uint8_t* payload, uint16_t size) {
    uint8_t head[COOP_RECORD_RECORD_HEADER];

    head[0] = type;
    Put16(head + 1, size);
    return Write_All(f, head, sizeof(head)) && Write_All(f, payload, size);
}

bool CoopSessionRecord_Start(CoopSessionRecordWriter* w, const CoopLevelStart* start, uint8_t present) {
    uint8_t payload[COOP_RECORD_START_SIZE];
    int32_t i;

    if ((w == NULL) || !w->open || (start == NULL)) {
        return false;
    }
    memset(payload, 0, sizeof(payload));
    payload[0] = start->level;
    payload[1] = start->phase;
    payload[2] = start->run;
    payload[3] = present;
    memcpy(payload + 4, start->roster, COOP_PLAYERS_MAX);
    payload[8] = 0; // reserved
    for (i = 0; i < COOP_LEVEL_START_VALUES; i++) {
        Put32(payload + 9 + i * 4, (uint32_t) start->values[i]);
    }
    memcpy(payload + 9 + COOP_LEVEL_START_VALUES * 4, start->save, COOP_SAVE_SIZE);
    if (!Write_Record((FILE*) w->file, COOP_RECORD_KIND_START, payload, COOP_RECORD_START_SIZE)) {
        return false;
    }
    w->starts++;
    return true;
}

static void Put_Frame(uint8_t* out, const CoopInputFrame* frame) {
    Put16(out, frame->hold.button);
    out[2] = (uint8_t) frame->hold.stick_x;
    out[3] = (uint8_t) frame->hold.stick_y;
    Put16(out + 4, frame->press.button);
    out[6] = (uint8_t) frame->press.stick_x;
    out[7] = (uint8_t) frame->press.stick_y;
}

static void Get_Frame(const uint8_t* in, CoopInputFrame* frame) {
    memset(frame, 0, sizeof(*frame));
    frame->hold.button = Get16(in);
    frame->hold.stick_x = (int8_t) in[2];
    frame->hold.stick_y = (int8_t) in[3];
    frame->press.button = Get16(in + 4);
    frame->press.stick_x = (int8_t) in[6];
    frame->press.stick_y = (int8_t) in[7];
}

bool CoopSessionRecord_Inputs(CoopSessionRecordWriter* w, uint32_t run, uint32_t frame, uint8_t present,
                              const CoopInputFrame* inputs) {
    uint8_t payload[COOP_RECORD_INPUT_SIZE];
    int32_t p;

    if ((w == NULL) || !w->open || (inputs == NULL)) {
        return false;
    }
    memset(payload, 0, sizeof(payload));
    Put32(payload, run);
    Put32(payload + 4, frame);
    payload[8] = present;
    for (p = 0; p < COOP_PLAYERS_MAX; p++) {
        if ((present & (1u << p)) != 0) {
            Put_Frame(payload + 9 + p * 8, &inputs[p]);
        }
    }
    if (!Write_Record((FILE*) w->file, COOP_RECORD_KIND_INPUT, payload, COOP_RECORD_INPUT_SIZE)) {
        return false;
    }
    w->frames++;
    return true;
}

bool CoopSessionRecord_Close(CoopSessionRecordWriter* w) {
    bool ok = true;

    if ((w == NULL) || !w->open) {
        return true;
    }
    if (fflush((FILE*) w->file) != 0) {
        ok = false;
    }
    if (fclose((FILE*) w->file) != 0) {
        ok = false;
    }
    w->file = NULL;
    w->open = false;
    return ok;
}

bool CoopSessionRecord_OpenRead(CoopSessionRecordReader* r, const char* path) {
    uint8_t header[COOP_RECORD_HEADER_SIZE];
    FILE* f;

    if (r == NULL) {
        return false;
    }
    memset(r, 0, sizeof(*r));
    if ((path == NULL) || (path[0] == '\0')) {
        return false;
    }
    f = fopen(path, "rb");
    if (f == NULL) {
        return false;
    }
    if (!Read_All(f, header, sizeof(header)) || (memcmp(header, sMagic, sizeof(sMagic)) != 0) ||
        (header[8] != COOP_RECORD_VERSION) || (Get16(header + 12) != COOP_RECORD_HEADER_SIZE)) {
        fclose(f);
        return false;
    }
    r->file = f;
    r->self = header[9];
    r->localMask = header[10];
    r->open = true;
    return true;
}

CoopRecordKind CoopSessionRecord_Next(CoopSessionRecordReader* r, CoopRecordEvent* out) {
    uint8_t head[COOP_RECORD_RECORD_HEADER];
    uint8_t payload[COOP_RECORD_START_SIZE];
    uint16_t size;
    uint8_t type;
    size_t got;
    int32_t i;

    if ((r == NULL) || !r->open || (out == NULL)) {
        return COOP_RECORD_KIND_ERROR;
    }
    memset(out, 0, sizeof(*out));
    got = fread(head, 1, sizeof(head), (FILE*) r->file);
    if (got == 0) {
        return COOP_RECORD_KIND_END;
    }
    if (got != sizeof(head)) {
        return COOP_RECORD_KIND_ERROR;
    }
    type = head[0];
    size = Get16(head + 1);
    if ((size > sizeof(payload)) || !Read_All((FILE*) r->file, payload, size)) {
        return COOP_RECORD_KIND_ERROR;
    }
    if (type == COOP_RECORD_KIND_START) {
        if (size != COOP_RECORD_START_SIZE) {
            return COOP_RECORD_KIND_ERROR;
        }
        out->start.level = payload[0];
        out->start.phase = payload[1];
        out->start.run = payload[2];
        out->run = payload[2];
        out->present = payload[3];
        memcpy(out->start.roster, payload + 4, COOP_PLAYERS_MAX);
        for (i = 0; i < COOP_LEVEL_START_VALUES; i++) {
            out->start.values[i] = (int32_t) Get32(payload + 9 + i * 4);
        }
        memcpy(out->start.save, payload + 9 + COOP_LEVEL_START_VALUES * 4, COOP_SAVE_SIZE);
        r->starts++;
        return COOP_RECORD_KIND_START;
    }
    if (type == COOP_RECORD_KIND_INPUT) {
        if (size != COOP_RECORD_INPUT_SIZE) {
            return COOP_RECORD_KIND_ERROR;
        }
        out->run = Get32(payload);
        out->frame = Get32(payload + 4);
        out->present = payload[8];
        if ((out->present & ~((1u << COOP_PLAYERS_MAX) - 1u)) != 0) {
            return COOP_RECORD_KIND_ERROR;
        }
        for (i = 0; i < COOP_PLAYERS_MAX; i++) {
            if ((out->present & (1u << i)) != 0) {
                Get_Frame(payload + 9 + i * 8, &out->inputs[i]);
            }
        }
        r->frames++;
        return COOP_RECORD_KIND_INPUT;
    }
    return COOP_RECORD_KIND_ERROR;
}

void CoopSessionRecord_CloseRead(CoopSessionRecordReader* r) {
    if ((r == NULL) || !r->open) {
        return;
    }
    fclose((FILE*) r->file);
    r->file = NULL;
    r->open = false;
}
