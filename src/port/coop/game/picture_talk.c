#include "picture_talk.h"

#define TALK_PLAYER_BITS ((1u << COOP_TALK_PLAYERS) - 1u)

void CoopPictureTalk_Variant(const uint8_t* rgbIn, uint8_t* rgbOut) {
    int32_t y, x;

    for (y = 0; y < COOP_AVATAR_SIZE; y++) {
        int32_t sy = (y < COOP_TALK_ROWS) ? ((y * (COOP_AVATAR_SIZE - 1)) / (COOP_TALK_ROWS - 1)) : (COOP_AVATAR_SIZE - 1);

        for (x = 0; x < COOP_AVATAR_SIZE; x++) {
            const uint8_t* src = rgbIn + ((size_t) sy * COOP_AVATAR_SIZE + x) * 3;
            uint8_t* dst = rgbOut + ((size_t) y * COOP_AVATAR_SIZE + x) * 3;

            dst[0] = src[0];
            dst[1] = src[1];
            dst[2] = src[2];
        }
    }
}

uint32_t CoopPictureTalk_Mask(uint32_t voiceMask, int32_t radioPlayer) {
    uint32_t mask = voiceMask & TALK_PLAYER_BITS;

    if ((radioPlayer >= 0) && (radioPlayer < COOP_TALK_PLAYERS)) {
        mask |= 1u << radioPlayer;
    }
    return mask;
}

uint32_t CoopPictureTalk_Shown(uint32_t talkingMask, uint32_t frame) {
    return ((frame / COOP_TALK_HOLD) & 1u) ? (talkingMask & TALK_PLAYER_BITS) : 0u;
}
