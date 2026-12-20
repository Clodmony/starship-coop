#pragma once

// The radio voice filter for proximity chat: a band-pass (about 350 Hz to 3 kHz) and a soft overdrive, like a radio
// link in the game. It runs on 16 kHz mono S16 frames, on the machine that hears the voice, and changes nothing that
// goes over the network. Pure C with float state, no SDL and no game headers, so tools/coop/voice_test.py can test it
// alone.

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float highPassZ1;
    float highPassZ2;
    float lowPassZ1;
    float lowPassZ2;
} CoopVoiceRadio;

// Clears the filter state (the start of a voice stream or after a long silence).
void CoopVoice_RadioInit(CoopVoiceRadio* radio);
// Filters `count` samples in place (16 kHz mono S16). NULL or count <= 0 does nothing.
void CoopVoice_RadioFrame(CoopVoiceRadio* radio, int16_t* samples, int32_t count);

#ifdef __cplusplus
}
#endif
