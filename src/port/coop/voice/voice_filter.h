#pragma once

// The in-game comms voice filter for proximity chat: the thin, compressed, low-bitrate sound of the Star Fox 64
// radio calls (Fox and the team talking over the comms link), not a clean broadcast EQ. It runs on 16 kHz mono S16
// frames, on the machine that hears the voice, and changes nothing that goes over the network.
//
// The chain is a band-pass (about 450 Hz to 2.8 kHz), a mild mid boost around 1.4 kHz, soft overdrive for the
// compressed loudness, a little gated static, then sample-and-hold to 8 kHz and 5-bit-style quantisation (the N64
// voice codec's gritty, nasal character). Pure C with float state, no SDL and no game headers, so
// tools/coop/voice_test.py can test it alone.

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float highPassZ1;
    float highPassZ2;
    float lowPassZ1;
    float lowPassZ2;
    float presenceZ1;
    float presenceZ2;
    float envelope;
    float held;
    uint32_t holdCount;
    uint32_t noiseState;
} CoopVoiceRadio;

// Clears the filter state (the start of a voice stream or after a long silence).
void CoopVoice_RadioInit(CoopVoiceRadio* radio);
// Filters `count` samples in place (16 kHz mono S16). NULL or count <= 0 does nothing.
void CoopVoice_RadioFrame(CoopVoiceRadio* radio, int16_t* samples, int32_t count);

#ifdef __cplusplus
}
#endif
