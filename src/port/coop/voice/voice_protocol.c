#include "voice_protocol.h"

#include <math.h>
#include <string.h>

// IMA ADPCM step table (89 entries) and index adjustment table.
static const int16_t sStepTable[89] = {
    7,     8,     9,     10,    11,    12,    13,    14,    16,    17,    19,    21,    23,    25,    28,    31,
    34,    37,    41,    45,    50,    55,    60,    66,    73,    80,    88,    97,    107,   118,   130,   143,
    157,   173,   190,   209,   230,   253,   279,   307,   337,   371,   408,   449,   494,   544,   598,   658,
    724,   796,   876,   963,   1060,  1166,  1282,  1411,  1552,  1707,  1878,  2066,  2272,  2499,  2749,  3024,
    3327,  3660,  4026,  4428,  4871,  5358,  5894,  6484,  7132,  7845,  8630,  9493,  10442, 11487, 12635, 13899,
    15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767,
};
static const int8_t sIndexTable[16] = { -1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8 };

static int16_t AdpcmClamp(int32_t v) {
    if (v > 32767) {
        return 32767;
    }
    if (v < -32768) {
        return -32768;
    }
    return (int16_t) v;
}

static int AdpcmNextIndex(int index, int code) {
    index += sIndexTable[code];
    if (index < 0) {
        return 0;
    }
    if (index > 88) {
        return 88;
    }
    return index;
}

// Encodes one sample and returns the next predictor; index is updated in place.
static int16_t AdpcmEncodeSample(int16_t sample, int16_t pred, int* index, uint8_t* code) {
    int32_t delta = (int32_t) sample - (int32_t) pred;
    int sign = (delta < 0);
    int step = sStepTable[*index];
    int32_t vpdiff = step >> 3;
    uint8_t c = 0;

    if (sign) {
        delta = -delta;
    }
    if (delta >= step) {
        c |= 4;
        delta -= step;
        vpdiff += step;
    }
    if (delta >= (step >> 1)) {
        c |= 2;
        delta -= step >> 1;
        vpdiff += step >> 1;
    }
    if (delta >= (step >> 2)) {
        c |= 1;
        vpdiff += step >> 2;
    }
    if (sign) {
        c |= 8;
        pred = AdpcmClamp((int32_t) pred - vpdiff);
    } else {
        pred = AdpcmClamp((int32_t) pred + vpdiff);
    }
    *index = AdpcmNextIndex(*index, c);
    *code = c;
    return pred;
}

static int16_t AdpcmDecodeSample(uint8_t code, int16_t pred, int* index) {
    int step = sStepTable[*index];
    int32_t diff = step >> 3;

    if (code & 4) {
        diff += step;
    }
    if (code & 2) {
        diff += step >> 1;
    }
    if (code & 1) {
        diff += step >> 2;
    }
    if (code & 8) {
        pred = AdpcmClamp((int32_t) pred - diff);
    } else {
        pred = AdpcmClamp((int32_t) pred + diff);
    }
    *index = AdpcmNextIndex(*index, code);
    return pred;
}

// Chooses an initial step index that keeps the squared error of the whole frame low. Each frame carries its own
// predictor and index, so a packet loss never corrupts the next frame.
static int AdpcmBestIndex(const int16_t* samples) {
    int64_t bestError = 0;
    int bestIndex = 0;
    int index;
    int i;

    for (index = 0; index <= 88; index++) {
        int16_t pred = samples[0];
        int idx = index;
        int64_t error = 0;

        for (i = 1; i < COOP_VOICE_FRAME_SAMPLES; i++) {
            uint8_t code;
            int64_t d;

            pred = AdpcmEncodeSample(samples[i], pred, &idx, &code);
            d = (int64_t) pred - (int64_t) samples[i];
            error += d * d;
        }
        if ((index == 0) || (error < bestError)) {
            bestError = error;
            bestIndex = index;
        }
    }
    return bestIndex;
}

void CoopVoice_CompressFrame(const int16_t* samples, uint8_t* codec) {
    int16_t pred;
    uint16_t p;
    int index;
    int i;

    if ((samples == NULL) || (codec == NULL)) {
        return;
    }
    memset(codec, 0, COOP_VOICE_ADPCM_BYTES);
    pred = samples[0];
    index = AdpcmBestIndex(samples);
    p = (uint16_t) pred;
    codec[0] = (uint8_t) (p & 0xFFu);
    codec[1] = (uint8_t) (p >> 8);
    codec[2] = (uint8_t) index;
    codec[3] = 0;
    // Sample 0 is the predictor itself, so its code is 0.
    for (i = 1; i < COOP_VOICE_FRAME_SAMPLES; i++) {
        uint8_t code;

        pred = AdpcmEncodeSample(samples[i], pred, &index, &code);
        codec[COOP_VOICE_ADPCM_STATE_BYTES + i / 2] |= (uint8_t) (code << ((i & 1) ? 4 : 0));
    }
}

bool CoopVoice_DecompressFrame(const uint8_t* codec, int16_t* samples) {
    uint16_t p;
    int16_t pred;
    int index;
    int i;

    if ((codec == NULL) || (samples == NULL) || (codec[3] != 0)) {
        return false;
    }
    index = codec[2];
    if (index > 88) {
        return false;
    }
    p = (uint16_t) codec[0] | ((uint16_t) codec[1] << 8);
    pred = (int16_t) p;
    samples[0] = pred;
    for (i = 1; i < COOP_VOICE_FRAME_SAMPLES; i++) {
        uint8_t code = (uint8_t) ((codec[COOP_VOICE_ADPCM_STATE_BYTES + i / 2] >> ((i & 1) ? 4 : 0)) & 0x0Fu);

        pred = AdpcmDecodeSample(code, pred, &index);
        samples[i] = pred;
    }
    return true;
}

static void CodecWrite(uint8_t* out, const int16_t* samples) {
    uint8_t codec[COOP_VOICE_ADPCM_BYTES];

    CoopVoice_CompressFrame(samples, codec);
    memcpy(out, codec, sizeof(codec));
}

static bool CodecRead(const uint8_t* in, int16_t* samples) {
    return CoopVoice_DecompressFrame(in, samples);
}

uint16_t CoopVoice_PacketWrite(uint8_t* out, uint8_t sender, uint8_t seq, const int16_t* samples) {
    if ((out == NULL) || (samples == NULL) || (sender >= COOP_VOICE_PLAYERS)) {
        return 0;
    }
    out[0] = sender;
    out[1] = seq;
    out[2] = 0;
    CodecWrite(out + COOP_VOICE_HEADER, samples);
    return COOP_VOICE_PACKET_BYTES;
}

bool CoopVoice_PacketRead(const uint8_t* data, uint16_t size, uint8_t* sender, uint8_t* seq, int16_t* samples) {
    if ((data == NULL) || (samples == NULL) || (size != COOP_VOICE_PACKET_BYTES) || (data[0] >= COOP_VOICE_PLAYERS) ||
        (data[2] != 0)) {
        return false;
    }
    if (!CodecRead(data + COOP_VOICE_HEADER, samples)) {
        return false;
    }
    if (sender != NULL) {
        *sender = data[0];
    }
    if (seq != NULL) {
        *seq = data[1];
    }
    return true;
}

uint16_t CoopVoice_PrivatePacketWrite(uint8_t* out, uint8_t sender, uint8_t target, uint8_t seq,
                                      const int16_t* samples) {
    if ((out == NULL) || (samples == NULL) || (sender >= COOP_VOICE_PLAYERS) || (target >= COOP_VOICE_PLAYERS) ||
        (sender == target)) {
        return 0;
    }
    out[0] = target;
    out[1] = sender;
    out[2] = seq;
    out[3] = 0;
    CodecWrite(out + COOP_VOICE_PRIVATE_HEADER, samples);
    return COOP_VOICE_PRIVATE_PACKET_BYTES;
}

bool CoopVoice_PrivatePacketRead(const uint8_t* data, uint16_t size, uint8_t* sender, uint8_t* target, uint8_t* seq,
                                 int16_t* samples) {
    if ((data == NULL) || (samples == NULL) || (size != COOP_VOICE_PRIVATE_PACKET_BYTES) ||
        (data[0] >= COOP_VOICE_PLAYERS) || (data[1] >= COOP_VOICE_PLAYERS) || (data[0] == data[1]) ||
        (data[3] != 0)) {
        return false;
    }
    if (!CodecRead(data + COOP_VOICE_PRIVATE_HEADER, samples)) {
        return false;
    }
    if (sender != NULL) {
        *sender = data[1];
    }
    if (target != NULL) {
        *target = data[0];
    }
    if (seq != NULL) {
        *seq = data[2];
    }
    return true;
}

bool CoopVoice_GateOpen(const int16_t* samples, int32_t count, int32_t gateDb) {
    float threshold;

    if ((samples == NULL) || (count <= 0)) {
        return false;
    }
    if (gateDb <= COOP_VOICE_GATE_OFF_DB) {
        return true;
    }
    if (gateDb > 0) {
        gateDb = 0;
    }
    threshold = 32768.0f * powf(10.0f, (float) gateDb / 20.0f);
    return (float) CoopVoice_Peak(samples, count) >= threshold;
}

void CoopVoice_BeepWrite(int16_t* out, int32_t count, int32_t freqHz, int32_t volumePercent) {
    const float pi = 3.14159265358979323846f;
    float volume;
    int32_t fade;
    int32_t i;

    if ((out == NULL) || (count <= 0)) {
        return;
    }
    if (freqHz < 100) {
        freqHz = 100;
    } else if (freqHz > 5000) {
        freqHz = 5000;
    }
    if (volumePercent < 0) {
        volumePercent = 0;
    } else if (volumePercent > 100) {
        volumePercent = 100;
    }
    volume = (float) volumePercent / 100.0f;
    fade = count / 10;
    if (fade < 1) {
        fade = 1;
    }
    for (i = 0; i < count; i++) {
        float env = 1.0f;
        float phase = 2.0f * pi * (float) freqHz * (float) i / (float) COOP_VOICE_RATE;
        float v;

        if (i < fade) {
            env = (float) i / (float) fade;
        } else if (i >= (count - fade)) {
            env = (float) (count - 1 - i) / (float) fade;
        }
        v = sinf(phase) * env * volume * 32767.0f;
        if (v > 32767.0f) {
            v = 32767.0f;
        } else if (v < -32768.0f) {
            v = -32768.0f;
        }
        out[i] = (int16_t) lrintf(v);
    }
}

int CoopVoice_NextRadioTarget(int current, uint32_t activeMask, uint32_t ownMask) {
    uint32_t candidates = (activeMask & ~ownMask) & ((1u << COOP_VOICE_PLAYERS) - 1u);
    int slot;

    if (candidates == 0) {
        return -1;
    }
    if ((current < 0) || (current >= COOP_VOICE_PLAYERS) || ((candidates & (1u << current)) == 0)) {
        for (slot = 0; slot < COOP_VOICE_PLAYERS; slot++) {
            if ((candidates & (1u << slot)) != 0) {
                return slot;
            }
        }
        return -1;
    }
    for (slot = current + 1; slot < COOP_VOICE_PLAYERS; slot++) {
        if ((candidates & (1u << slot)) != 0) {
            return slot;
        }
    }
    return -1;
}

int CoopVoice_PreviousRadioTarget(int current, uint32_t activeMask, uint32_t ownMask) {
    uint32_t candidates = (activeMask & ~ownMask) & ((1u << COOP_VOICE_PLAYERS) - 1u);
    int slot;

    if (candidates == 0) {
        return -1;
    }
    if ((current < 0) || (current >= COOP_VOICE_PLAYERS) || ((candidates & (1u << current)) == 0)) {
        for (slot = COOP_VOICE_PLAYERS - 1; slot >= 0; slot--) {
            if ((candidates & (1u << slot)) != 0) {
                return slot;
            }
        }
        return -1;
    }
    for (slot = current - 1; slot >= 0; slot--) {
        if ((candidates & (1u << slot)) != 0) {
            return slot;
        }
    }
    return -1;
}

int CoopVoice_PrivateRelayPeer(bool fromHost, int senderPeer, bool senderOwnsSlot, int target, int targetPeer,
                               int peerCount) {
    // Transport peers are 0 to peerCount - 1 on both sides: on a host peer 0 is the first client; on a client
    // peer 0 is the host.
    if ((target < 0) || (target >= COOP_VOICE_PLAYERS) || (peerCount < 1)) {
        return COOP_VOICE_ROUTE_DROP;
    }
    if (fromHost) {
        if ((senderPeer != 0) || (target == 0)) {
            return COOP_VOICE_ROUTE_DROP;
        }
        return ((targetPeer >= 0) && (targetPeer < peerCount)) ? targetPeer : COOP_VOICE_ROUTE_DROP;
    }
    if ((senderPeer < 0) || (senderPeer >= peerCount) || !senderOwnsSlot) {
        return COOP_VOICE_ROUTE_DROP;
    }
    if (target == 0) {
        return COOP_VOICE_ROUTE_LOCAL;
    }
    if ((targetPeer < 0) || (targetPeer >= peerCount) || (targetPeer == senderPeer)) {
        return COOP_VOICE_ROUTE_DROP;
    }
    return targetPeer;
}

bool CoopVoice_PadTeamPtt(bool modifierDown, bool dpadAny) {
    return modifierDown && !dpadAny;
}

bool CoopVoice_PadPrivateTalk(bool modifierDown, bool padUp) {
    return modifierDown && padUp;
}

bool CoopVoice_PadRadioControl(bool modifierDown, bool dpadAny) {
    return modifierDown && dpadAny;
}

void CoopVoice_RadioKeysInit(CoopVoiceRadioKeys* keys) {
    if (keys == NULL) {
        return;
    }
    keys->target = -1;
    keys->noticeTarget = -2;
    keys->noticeUntil = 0;
    keys->prevTargetDown = false;
    keys->prevTalkDown = false;
    keys->talkHeld = false;
    keys->prevDirectTarget = -1;
    keys->prevPadLeft = false;
    keys->prevPadRight = false;
    keys->prevPadDown = false;
}

static void RadioSelectTarget(CoopVoiceRadioKeys* keys, int target, uint32_t nowMs) {
    keys->target = target;
    keys->noticeTarget = target;
    keys->noticeUntil = nowMs + COOP_VOICE_RADIO_NOTICE_MS;
}

void CoopVoice_RadioKeysUpdateInput(CoopVoiceRadioKeys* keys, bool inLevel, bool blocked,
                                    const CoopVoiceRadioInput* input, uint32_t activeMask, uint32_t ownMask,
                                    uint32_t nowMs) {
    uint32_t candidates;
    bool cycleDown;
    bool directDown;
    bool padActive;
    bool padLeftDown;
    bool padRightDown;
    bool padOffDown;
    bool talkRaw;
    CoopVoiceRadioInput empty = COOP_VOICE_RADIO_INPUT_INIT;

    if (keys == NULL) {
        return;
    }
    if (input == NULL) {
        input = &empty;
    }
    candidates = (activeMask & ~ownMask) & ((1u << COOP_VOICE_PLAYERS) - 1u);
    if ((keys->target >= 0) && ((keys->target >= COOP_VOICE_PLAYERS) ||
                                ((candidates & (1u << keys->target)) == 0))) {
        keys->target = -1;
        keys->noticeTarget = -1;
        keys->noticeUntil = nowMs + COOP_VOICE_RADIO_NOTICE_MS;
    }
    cycleDown = input->targetDown;
    directDown = (input->directTarget >= 0) && (input->directTarget < COOP_VOICE_PLAYERS);
    padActive = input->modifierDown;
    padLeftDown = padActive && input->padLeft;
    padRightDown = padActive && input->padRight;
    padOffDown = padActive && input->padDown;
    talkRaw = input->talkDown || CoopVoice_PadPrivateTalk(padActive, input->padUp);
    if (!inLevel || blocked) {
        // Track all inputs while blocked so one held across the block does not count as a fresh press.
        keys->prevTargetDown = cycleDown;
        keys->prevDirectTarget = directDown ? input->directTarget : -1;
        keys->prevPadLeft = padLeftDown;
        keys->prevPadRight = padRightDown;
        keys->prevPadDown = padOffDown;
        keys->prevTalkDown = talkRaw;
        keys->talkHeld = false;
        return;
    }
    if (cycleDown && !keys->prevTargetDown) {
        RadioSelectTarget(keys, CoopVoice_NextRadioTarget(keys->target, activeMask, ownMask), nowMs);
    }
    if (cycleDown && directDown && (input->directTarget != keys->prevDirectTarget) &&
        ((candidates & (1u << input->directTarget)) != 0)) {
        RadioSelectTarget(keys, input->directTarget, nowMs);
    }
    if (padLeftDown && !keys->prevPadLeft) {
        RadioSelectTarget(keys, CoopVoice_PreviousRadioTarget(keys->target, activeMask, ownMask), nowMs);
    }
    if (padRightDown && !keys->prevPadRight) {
        RadioSelectTarget(keys, CoopVoice_NextRadioTarget(keys->target, activeMask, ownMask), nowMs);
    }
    if (padOffDown && !keys->prevPadDown) {
        RadioSelectTarget(keys, -1, nowMs);
    }
    keys->prevTargetDown = cycleDown;
    keys->prevDirectTarget = directDown ? input->directTarget : -1;
    keys->prevPadLeft = padLeftDown;
    keys->prevPadRight = padRightDown;
    keys->prevPadDown = padOffDown;
    if (!talkRaw) {
        keys->talkHeld = false;
    } else if (!keys->prevTalkDown) {
        keys->talkHeld = (keys->target >= 0);
    } else if (keys->target < 0) {
        keys->talkHeld = false;
    }
    keys->prevTalkDown = talkRaw;
}

void CoopVoice_RadioKeysUpdate(CoopVoiceRadioKeys* keys, bool inLevel, bool blocked, bool targetDown, bool talkDown,
                               uint32_t activeMask, uint32_t ownMask, uint32_t nowMs) {
    CoopVoiceRadioInput input = COOP_VOICE_RADIO_INPUT_INIT;

    input.targetDown = targetDown;
    input.talkDown = talkDown;
    CoopVoice_RadioKeysUpdateInput(keys, inLevel, blocked, &input, activeMask, ownMask, nowMs);
}

int CoopVoice_RadioKeysNotice(const CoopVoiceRadioKeys* keys, uint32_t nowMs) {
    if ((keys == NULL) || (keys->noticeTarget < -1) || (keys->noticeTarget >= COOP_VOICE_PLAYERS)) {
        return -2;
    }
    if ((int32_t) (keys->noticeUntil - nowMs) <= 0) {
        return -2;
    }
    return keys->noticeTarget;
}

uint16_t CoopVoice_Peak(const int16_t* samples, int32_t count) {
    int32_t peak = 0;
    int32_t i;

    if (samples == NULL) {
        return 0;
    }
    for (i = 0; i < count; i++) {
        int32_t v = samples[i];

        if (v < 0) {
            v = -v;
        }
        if (v > peak) {
            peak = v;
        }
    }
    return (peak > 32768) ? 32768u : (uint16_t) peak;
}

bool CoopVoice_Loud(const int16_t* samples, int32_t count) {
    return CoopVoice_Peak(samples, count) >= COOP_VOICE_SPEAK_PEAK;
}

float CoopVoice_PlayerGain(int32_t volumePercent, bool muted) {
    if (muted || volumePercent <= 0) {
        return 0.0f;
    }
    if (volumePercent > 100) {
        volumePercent = 100;
    }
    return (float) volumePercent / 100.0f;
}

float CoopVoice_GainForDistance(float distance, float nearDist, float farDist) {
    float t;

    if (distance <= nearDist) {
        return 1.0f;
    }
    if (distance >= farDist) {
        return 0.0f;
    }
    if (farDist <= nearDist) {
        return 0.0f;
    }
    t = (farDist - distance) / (farDist - nearDist);
    return t * t * (3.0f - 2.0f * t); // smooth fade: flat near both ends
}

void CoopVoice_JitterInit(CoopVoiceJitter* j) {
    if (j == NULL) {
        return;
    }
    memset(j, 0, sizeof(*j));
    j->nextSeq = -1;
    j->newestSeq = -1;
}

// The sequence numbers reach here wrapped to 0..255; extend them from the newest one so that order still works across
// the wrap and a long pause is told from a duplicate.
bool CoopVoice_JitterPut(CoopVoiceJitter* j, uint8_t seq, const int16_t* samples) {
    int32_t ext;
    int32_t diff;
    int slot;

    if ((j == NULL) || (samples == NULL)) {
        return false;
    }
    if (j->newestSeq < 0) {
        ext = (int32_t) seq;
        j->nextSeq = ext;
        j->newestSeq = ext;
    } else {
        diff = (int32_t) (int8_t) (uint8_t) (seq - (uint8_t) (j->newestSeq & 0xFFu));
        if (diff <= 0) {
            return false; // a duplicate or a frame older than the newest
        }
        ext = j->newestSeq + diff;
        if (diff > 64) {
            // A long silence or a fresh sender: start over at this frame.
            memset(j->got, 0, sizeof(j->got));
            j->nextSeq = ext;
        }
        if (ext < j->nextSeq) {
            return false; // a frame that was already skipped
        }
        j->newestSeq = ext;
    }
    slot = (int) (ext % COOP_VOICE_SLOTS);
    memcpy(j->frames[slot], samples, COOP_VOICE_FRAME_BYTES);
    j->seqAt[slot] = ext;
    j->got[slot] = 1;
    return true;
}

int CoopVoice_JitterGet(CoopVoiceJitter* j, int16_t* out) {
    int guard;

    if ((j == NULL) || (out == NULL) || (j->nextSeq < 0) || (j->nextSeq > j->newestSeq)) {
        return 0;
    }
    for (guard = 0; guard < COOP_VOICE_SLOTS; guard++) {
        int slot = (int) (j->nextSeq % COOP_VOICE_SLOTS);
        int32_t pick = -1;
        int k;

        if (j->got[slot] && (j->seqAt[slot] == j->nextSeq)) {
            memcpy(out, j->frames[slot], COOP_VOICE_FRAME_BYTES);
            j->got[slot] = 0;
            j->nextSeq++;
            return 1;
        }
        // The frame expected next is missing: play the oldest frame we do have after it, or wait for the next packet
        // once nothing newer is held.
        for (k = 0; k < COOP_VOICE_SLOTS; k++) {
            if (j->got[k] && (j->seqAt[k] > j->nextSeq) && (j->seqAt[k] <= j->newestSeq) &&
                ((pick < 0) || (j->seqAt[k] < pick))) {
                pick = j->seqAt[k];
            }
        }
        if (pick < 0) {
            j->nextSeq = j->newestSeq + 1;
            return 0;
        }
        j->nextSeq = pick;
    }
    return 0;
}
