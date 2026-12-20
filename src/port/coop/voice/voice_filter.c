#include "voice_filter.h"

#include <math.h>
#include <string.h>

// Two biquads for 16 kHz (calculated with the cookbook formulas, Q = 0.7071):
//   high-pass 350 Hz: b0 0.90737595, b1 -1.8147519, b2 0.90737595, a1 -1.80615421, a2 0.8233496
//   low-pass 3000 Hz: b0 0.18669433, b1 0.37338867, b2 0.18669433, a1 -0.46293803, a2 0.20971536
// then a tanh soft clipper with drive 2.0, scaled to 0.9 of full scale so the result does not clip. This gives the
// thin, slightly rough sound of a radio voice.
static float Biquad(float x, float b0, float b1, float b2, float a1, float a2, float* z1, float* z2) {
    float y = b0 * x + *z1;

    *z1 = b1 * x - a1 * y + *z2;
    *z2 = b2 * x - a2 * y;
    return y;
}

void CoopVoice_RadioInit(CoopVoiceRadio* radio) {
    if (radio != NULL) {
        memset(radio, 0, sizeof(*radio));
    }
}

void CoopVoice_RadioFrame(CoopVoiceRadio* radio, int16_t* samples, int32_t count) {
    const float drive = 2.0f;
    const float scale = 0.9f / tanhf(drive);
    int32_t i;

    if ((radio == NULL) || (samples == NULL) || (count <= 0)) {
        return;
    }
    for (i = 0; i < count; i++) {
        float x = (float) samples[i] / 32768.0f;
        float y;
        long v;

        y = Biquad(x, 0.90737595f, -1.8147519f, 0.90737595f, -1.80615421f, 0.8233496f, &radio->highPassZ1,
                   &radio->highPassZ2);
        y = Biquad(y, 0.18669433f, 0.37338867f, 0.18669433f, -0.46293803f, 0.20971536f, &radio->lowPassZ1,
                   &radio->lowPassZ2);
        y = tanhf(drive * y) * scale;
        v = lrintf(y * 32768.0f);
        if (v > 32767) {
            v = 32767;
        } else if (v < -32768) {
            v = -32768;
        }
        samples[i] = (int16_t) v;
    }
}
