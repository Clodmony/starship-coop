#pragma once

// Proximity voice chat, the pure part: the packet layout of VOICE and VOICE_PRIVATE, IMA ADPCM compression, the
// silence gate, the private radio target and relay rules, the radio key state and beep helper, and the jitter buffer
// that turns received packets back into frames in order. No SDL and no game state here, so it can be tested on its
// own; the audio devices are in voice.c.
//
// Each packet carries one 20 ms frame of 16 kHz mono voice, compressed with IMA ADPCM 4 bits per sample (164 bytes:
// 4-byte state, then 160 bytes of nibbles, low nibble first). The state is predictor S16 little-endian, step index
// (0 to 88), reserved (0). Each packet decodes on its own, so a lost packet does not break the next one.
// A team packet is 167 bytes (the payload of one VOICE message):
//   [0] sender player (0 to 3), [1] sequence number, [2] reserved (0), [3..166] ADPCM.
// A private packet is 168 bytes (the payload of one VOICE_PRIVATE message):
//   [0] target player (0 to 3), [1] sender player (0 to 3), [2] sequence number, [3] reserved (0), [4..167] ADPCM.
// Voice is not part of the game state, the state hash or the lockstep: packets go on the unreliable lane and may be
// lost, reordered or repeated.

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define COOP_VOICE_RATE 16000
#define COOP_VOICE_FRAME_SAMPLES 320 // 20 ms
#define COOP_VOICE_FRAME_BYTES (COOP_VOICE_FRAME_SAMPLES * 2)
#define COOP_VOICE_HEADER 3
#define COOP_VOICE_PRIVATE_HEADER 4
#define COOP_VOICE_ADPCM_STATE_BYTES 4
#define COOP_VOICE_ADPCM_BYTES (COOP_VOICE_ADPCM_STATE_BYTES + COOP_VOICE_FRAME_SAMPLES / 2)
#define COOP_VOICE_PACKET_BYTES (COOP_VOICE_HEADER + COOP_VOICE_ADPCM_BYTES)
#define COOP_VOICE_PRIVATE_PACKET_BYTES (COOP_VOICE_PRIVATE_HEADER + COOP_VOICE_ADPCM_BYTES)
#define COOP_VOICE_PLAYERS 4
// CoopVoice_PrivateRelayPeer result: the packet is dropped, or the target is the host's own slot.
#define COOP_VOICE_ROUTE_DROP (-2)
#define COOP_VOICE_ROUTE_LOCAL (-1)
// How long the private radio line shows a target change (OFF or selected) on the game screen.
#define COOP_VOICE_RADIO_NOTICE_MS 2000u
// Jitter buffer depth per sender: 8 frames, 160 ms.
#define COOP_VOICE_SLOTS 8

// Distance in world units at which the voice is at full volume, and the one at which it is gone (CVar defaults).
#define COOP_VOICE_NEAR_DEFAULT 200
#define COOP_VOICE_FAR_DEFAULT 800

// Silence gate (CVar gCoopVoiceGate): threshold in dBFS, from -80 (off) to 0. Frames below the gate are not sent.
// After a frame at or above the gate, this many extra frames are sent so word tails do not cut off.
#define COOP_VOICE_GATE_OFF_DB (-80)
#define COOP_VOICE_GATE_DEFAULT_DB (-50)
#define COOP_VOICE_GATE_HOLD_FRAMES 5

// Writes one packet into out (COOP_VOICE_PACKET_BYTES). Returns the size written, 0 for a bad sender or NULL.
uint16_t CoopVoice_PacketWrite(uint8_t* out, uint8_t sender, uint8_t seq, const int16_t* samples);
// Reads one packet. False for a wrong size, a sender above 3, a nonzero reserved byte or a bad ADPCM state.
bool CoopVoice_PacketRead(const uint8_t* data, uint16_t size, uint8_t* sender, uint8_t* seq, int16_t* samples);

// Writes one private packet into out (COOP_VOICE_PRIVATE_PACKET_BYTES). Returns the size written, 0 for a bad sender or
// target, sender == target, or NULL.
uint16_t CoopVoice_PrivatePacketWrite(uint8_t* out, uint8_t sender, uint8_t target, uint8_t seq,
                                      const int16_t* samples);
// Reads one private packet. False for a wrong size, a sender or target above 3, sender == target, a nonzero
// reserved byte or a bad ADPCM state.
bool CoopVoice_PrivatePacketRead(const uint8_t* data, uint16_t size, uint8_t* sender, uint8_t* target, uint8_t* seq,
                                 int16_t* samples);

// IMA ADPCM one 20 ms frame: CompressFrame writes COOP_VOICE_ADPCM_BYTES, DecompressFrame reads them. The compressed
// frame is independent: it holds the initial predictor and step index. NULL does nothing; DecompressFrame returns
// false for a reserved byte other than 0 or a step index above 88.
void CoopVoice_CompressFrame(const int16_t* samples, uint8_t* codec);
bool CoopVoice_DecompressFrame(const uint8_t* codec, int16_t* samples);

// Silence gate: true when samples is not NULL and either gateDb <= -80 (off) or the frame peak is at or above the
// threshold in dBFS. gateDb is clamped to 0 at the top.
bool CoopVoice_GateOpen(const int16_t* samples, int32_t count, int32_t gateDb);

// Writes a short radio beep (count samples at 16 kHz) with a linear fade at both ends. freqHz is clamped to
// 100..5000 and volumePercent to 0..100; out NULL or count <= 0 does nothing.
void CoopVoice_BeepWrite(int16_t* out, int32_t count, int32_t freqHz, int32_t volumePercent);

// The next/previous private radio target for a player with active player slots in activeMask and own seats in
// ownMask (bit 0 is player 0). Next cycles through the other active slots; after the last it returns -1 (off).
// Previous cycles the other way: after the first it returns -1 (off). From -1 or an invalid target, next returns
// the first other active slot and previous the last, or -1 when there is none.
int CoopVoice_NextRadioTarget(int current, uint32_t activeMask, uint32_t ownMask);
int CoopVoice_PreviousRadioTarget(int current, uint32_t activeMask, uint32_t ownMask);

// Host routing for one VOICE_PRIVATE packet. fromHost: the host sent it. senderPeer is the transport peer that sent
// the packet (0 to peerCount - 1; on a host peer 0 is the first client). senderOwnsSlot: the sending client owns the
// sender slot. targetPeer is the host's owner peer for target (0 to peerCount - 1, or -1 for the host's slot or a
// free slot). Returns the target peer index, COOP_VOICE_ROUTE_LOCAL when the target is the host's own slot, or
// COOP_VOICE_ROUTE_DROP. A target on the sender's own peer (split-screen partner) is dropped.
int CoopVoice_PrivateRelayPeer(bool fromHost, int senderPeer, bool senderOwnsSlot, int target, int targetPeer,
                               int peerCount);

// Gamepad voice helpers (L3 is L_TRIG, the voice modifier): team push-to-talk is L3 without a D-pad button, and
// private talk is L3 + D-pad up. L3 with any D-pad button is a radio control and must not send team voice.
bool CoopVoice_PadTeamPtt(bool modifierDown, bool dpadAny);
bool CoopVoice_PadPrivateTalk(bool modifierDown, bool padUp);
bool CoopVoice_PadRadioControl(bool modifierDown, bool dpadAny);

// Local private radio key state: selected target (-1 OFF, 0 to 3), short notice, and hold-to-talk state. It is pure
// state so tests can cover keys held across a block, a level change and a target change.
typedef struct {
    int target;      // -1 OFF, 0 to 3 selected
    int noticeTarget; // -2 none, -1 OFF, 0 to 3 target
    uint32_t noticeUntil;
    bool prevTargetDown;
    bool prevTalkDown;
    bool talkHeld;
    int prevDirectTarget; // -1 none, 0 to 3 direct slot key 1 to 4 held
    bool prevPadLeft;
    bool prevPadRight;
    bool prevPadDown;
} CoopVoiceRadioKeys;
#define COOP_VOICE_RADIO_KEYS_INIT { -1, -2, 0, false, false, false, -1, false, false, false }

// One tick of the radio inputs. Keyboard: targetDown cycles, talkDown holds private talk, directTarget is -1 or the
// slot (0 to 3) of key 1 to 4 held while targetDown is down. Gamepad: modifierDown is L3; with it, padLeft/padRight
// cycle the target, padDown turns the target off, padUp holds private talk.
typedef struct {
    bool targetDown;
    bool talkDown;
    int directTarget;
    bool modifierDown;
    bool padLeft;
    bool padRight;
    bool padDown;
    bool padUp;
} CoopVoiceRadioInput;
#define COOP_VOICE_RADIO_INPUT_INIT { false, false, -1, false, false, false, false, false }

void CoopVoice_RadioKeysInit(CoopVoiceRadioKeys* keys);
// One tick with all inputs. inLevel: radio is allowed in the current screen (a level, or the lobby when private
// radio is on). blocked: the Co-op window is open or an ImGui text field is typing. While blocked or not inLevel
// inputs have no effect, and a key held across the block (or the start of a level) does not count as a fresh press:
// the talk key must be released and pressed again to start talking. activeMask and ownMask are the active player
// slots and own seats (bit 0 = player 0). A target that is no longer an active other player resets to OFF.
void CoopVoice_RadioKeysUpdateInput(CoopVoiceRadioKeys* keys, bool inLevel, bool blocked,
                                    const CoopVoiceRadioInput* input, uint32_t activeMask, uint32_t ownMask,
                                    uint32_t nowMs);
// The keyboard-only form of CoopVoice_RadioKeysUpdateInput (kept for existing callers and tests).
void CoopVoice_RadioKeysUpdate(CoopVoiceRadioKeys* keys, bool inLevel, bool blocked, bool targetDown, bool talkDown,
                               uint32_t activeMask, uint32_t ownMask, uint32_t nowMs);
// -2 no notice, -1 OFF, 0 to 3 the changed target; -2 once its notice time has passed.
int CoopVoice_RadioKeysNotice(const CoopVoiceRadioKeys* keys, uint32_t nowMs);

// Volume for a distance: 1 at or below nearDist, 0 at or above farDist, a smooth fade between. Far <= near means only
// the near rule applies.
float CoopVoice_GainForDistance(float distance, float nearDist, float farDist);

// A frame peak at or above this counts as speech for the speaking marker (about -40 dBFS).
#define COOP_VOICE_SPEAK_PEAK 300
// Highest absolute sample value in a frame (0 to 32768).
uint16_t CoopVoice_Peak(const int16_t* samples, int32_t count);
// True when the frame peak is at or above COOP_VOICE_SPEAK_PEAK.
bool CoopVoice_Loud(const int16_t* samples, int32_t count);
// Per-player output gain: volumePercent clamped to 0..100, 0 when muted.
float CoopVoice_PlayerGain(int32_t volumePercent, bool muted);

typedef struct {
    int16_t frames[COOP_VOICE_SLOTS][COOP_VOICE_FRAME_SAMPLES];
    uint8_t got[COOP_VOICE_SLOTS];
    int32_t seqAt[COOP_VOICE_SLOTS];
    int32_t nextSeq;   // the frame to play next, -1 before the first
    int32_t newestSeq; // the newest frame received, -1 before the first
} CoopVoiceJitter;

void CoopVoice_JitterInit(CoopVoiceJitter* j);
// Stores a frame. False for a duplicate, a frame already played or skipped, and a buffer that is full as a restart.
bool CoopVoice_JitterPut(CoopVoiceJitter* j, uint8_t seq, const int16_t* samples);
// Pops the next frame in order into out (COOP_VOICE_FRAME_SAMPLES samples) and returns 1. A frame that never came is
// skipped; 0 when there is nothing to play now. A long gap in the sequence numbers starts the buffer over.
int CoopVoice_JitterGet(CoopVoiceJitter* j, int16_t* out);

#ifdef __cplusplus
}
#endif
