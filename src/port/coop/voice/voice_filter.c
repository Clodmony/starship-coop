#include "voice_filter.h"

#include <math.h>
#include <string.h>

// Biquads for 16 kHz (cookbook formulas, Q = 0.7071 except the presence band-pass):
//   high-pass 450 Hz:  b0 0.88251119, b1 -1.76502239, b2 0.88251119, a1 -1.7511708, a2 0.77887397
//   low-pass 2800 Hz:  b0 0.1674838,  b1 0.3349676,   b2 0.1674838,  a1 -0.557031,  a2 0.2269662
//   band-pass 1400 Hz (Q 1.2, 0 dB peak): b0 0.17878488, b1 0, b2 -0.17878488, a1 -1.40040198, a2 0.64243023
// Then tanh overdrive (drive 2.4, scaled to 0.86 of full scale), a small gated static hiss, sample-and-hold at
// 8 kHz and quantisation to 49 levels (1/24 steps): the narrow, pushed, crunchy sound of the N64 comms radio.
static float Biquad(float x, float b0, float b1, float b2, float a1, float a2, float* z1, float* z2) {
    float y = b0 * x + *z1;

    *z1 = b1 * x - a1 * y + *z2;
    *z2 = b2 * x - a2 * y;
    return y;
}

void CoopVoice_RadioInit(CoopVoiceRadio* radio) {
    if (radio != NULL) {
        memset(radio, 0, sizeof(*radio));
        radio->noiseState = 0x9E3779B9u; // fixed seed: the same input always gives the same output
    }
}

void CoopVoice_RadioFrame(CoopVoiceRadio* radio, int16_t* samples, int32_t count) {
    const float drive = 2.4f;
    const float scale = 0.86f / tanhf(drive);
    int32_t i;

    if ((radio == NULL) || (samples == NULL) || (count <= 0)) {
        return;
    }
    if (radio->noiseState == 0) {
        radio->noiseState = 0x9E3779B9u; // a zeroed struct still gets deterministic static
    }
    for (i = 0; i < count; i++) {
        float x = (float) samples[i] / 32768.0f;
        float y;
        float mid;
        long v;

        y = Biquad(x, 0.88251119f, -1.76502239f, 0.88251119f, -1.7511708f, 0.77887397f, &radio->highPassZ1,
                   &radio->highPassZ2);
        y = Biquad(y, 0.1674838f, 0.3349676f, 0.1674838f, -0.557031f, 0.2269662f, &radio->lowPassZ1,
                   &radio->lowPassZ2);
        mid = Biquad(y, 0.17878488f, 0.0f, -0.17878488f, -1.40040198f, 0.64243023f, &radio->presenceZ1,
                     &radio->presenceZ2);
        y = tanhf(drive * (y + 0.30f * mid)) * scale;

        // A little static only while there is voice, so silence stays silent.
        if (fabsf(y) > radio->envelope) {
            radio->envelope += (fabsf(y) - radio->envelope) * 0.05f;
        } else {
            radio->envelope *= 0.995f;
        }
        if (radio->envelope > 0.01f) {
            uint32_t s = radio->noiseState;
            float n;
            float level = 0.012f * ((radio->envelope > 0.25f) ? 1.0f : radio->envelope * 4.0f);

            s ^= s << 13;
            s ^= s >> 17;
            s ^= s << 5;
            radio->noiseState = s;
            n = (float) (s & 0xFFFFu) / 32768.0f - 1.0f;
            y += n * level;
        }
        if (y > 0.86f) {
            y = 0.86f;
        } else if (y < -0.86f) {
            y = -0.86f;
        }

        // 8 kHz sample-and-hold (every second sample) and 5-bit-style quantisation.
        if ((radio->holdCount & 1u) == 0u) {
            radio->held = roundf(y * 24.0f) / 24.0f;
        }
        radio->holdCount++;
        y = radio->held;

        v = lrintf(y * 32768.0f);
        if (v > 32767) {
            v = 32767;
        } else if (v < -32768) {
            v = -32768;
        }
        samples[i] = (int16_t) v;
    }
}
