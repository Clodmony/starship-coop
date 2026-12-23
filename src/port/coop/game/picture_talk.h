#ifndef COOP_GAME_PICTURE_TALK_H
#define COOP_GAME_PICTURE_TALK_H

// Talking pictures: the flip of a player's own picture while Fox's radio line is on screen or voice chat hears that
// player, as Fox's radio portrait moves with his voice. Display only: nothing here is in the game state or the state
// hash.
//
// The talking copy is the player's picture, COOP_AVATAR_SIZE x COOP_AVATAR_SIZE RGB as in avatar.h, squashed to its
// top COOP_TALK_ROWS rows: row y of the copy samples row y * (COOP_AVATAR_SIZE - 1) / (COOP_TALK_ROWS - 1) of the
// picture, all COOP_AVATAR_SIZE columns as they are. The picture's bottom row is drawn COOP_TALK_REPEAT rows (6)
// higher, so the picture looks a little shorter and its centre 3 pixels up. The bottom COOP_TALK_REPEAT rows of the
// copy repeat the picture's last row. The copy does not overlap the source, so rgbOut must not be rgbIn.

#include <stddef.h>
#include <stdint.h>

#include "avatar.h"

#define COOP_TALK_ROWS 42                                // rows of the talking copy that sample the picture
#define COOP_TALK_REPEAT (COOP_AVATAR_SIZE - COOP_TALK_ROWS) // bottom rows of the copy that repeat the last row (6)
// Frames each picture stays before the flip: the normal picture for COOP_TALK_HOLD frames, then the talking copy for
// COOP_TALK_HOLD frames, and so on. At 60 frames a second the copy shows 15 times a second, as Fox's mouth does.
#define COOP_TALK_HOLD 2
#define COOP_TALK_PLAYERS 4 // player slots (avatar.h, voice.h)

// The talking copy of a picture: COOP_AVATAR_SIZE x COOP_AVATAR_SIZE RGB bytes, row by row from the top, as avatar.h.
void CoopPictureTalk_Variant(const uint8_t* rgbIn, uint8_t* rgbOut);

// The players talking now: the bits of voiceMask (the player slots voice chat hears, voice.h), with the bit of
// radioPlayer added when a radio line of that player is on screen (-1 for none). Only the low COOP_TALK_PLAYERS bits.
uint32_t CoopPictureTalk_Mask(uint32_t voiceMask, int32_t radioPlayer);

// The players whose talking copy shows on this game frame: talkingMask on every other run of COOP_TALK_HOLD frames
// (frame / COOP_TALK_HOLD odd), 0 on the others. Only the low COOP_TALK_PLAYERS bits.
uint32_t CoopPictureTalk_Shown(uint32_t talkingMask, uint32_t frame);

#endif
