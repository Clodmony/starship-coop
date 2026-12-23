#ifndef COOP_GAME_AVATAR_H
#define COOP_GAME_AVATAR_H

// A player's own picture: above the player's name over the ship (view.c), in place of the Star Fox face in the hits
// window (score.c), in the radio box and team status (fox_radio.c, fox_hud.c) and, as a small preview, in the co-op
// window. When the player talks (a radio line of theirs is on screen or voice chat hears them), the picture flips
// with a slightly squashed, moved copy, as Fox's radio portrait does (picture_talk.h). Display only: nothing here is
// in the game state or the state hash.
//
// The picture is a square RGB image, COOP_AVATAR_SIZE x COOP_AVATAR_SIZE, row by row from the top, 3 bytes (R, G, B)
// per pixel, as it crosses the network (SESSION_AVATAR). The session carries it (session.h, CoopSessionAvatars); this
// module loads a file into that form and converts it to the game's RGBA16 texture.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Matches COOP_SESSION_PLAYERS: the host and up to three clients.
#define COOP_AVATAR_PLAYERS 4
#define COOP_AVATAR_SIZE 48
#define COOP_AVATAR_BYTES (COOP_AVATAR_SIZE * COOP_AVATAR_SIZE * 3)

// Loads a picture file (PNG, JPG, BMP or GIF; any size) into rgbOut as COOP_AVATAR_BYTES. A non-square picture is
// cropped to its centre square, and the result is scaled to COOP_AVATAR_SIZE x COOP_AVATAR_SIZE. On failure returns
// false and writes a line the player can read into err (if err and errCap are not 0).
bool CoopAvatar_LoadFile(const char* path, uint8_t* rgbOut, char* err, size_t errCap);

// The picture of player `index` for drawing: RGB for the window's preview, RGBA16 texels for the game's display
// lists. present false clears the slot. Display only; a picture is copied only when it changed.
void CoopAvatar_Set(int32_t index, const uint8_t* rgb, bool present);
void CoopAvatar_ClearAll(void);
bool CoopAvatar_Has(int32_t index);
const uint8_t* CoopAvatar_Rgb(int32_t index);  // NULL if none
// NULL if none: COOP_AVATAR_SIZE x COOP_AVATAR_SIZE RGBA16 texels, each in big-endian byte order as the renderer reads them.
const uint16_t* CoopAvatar_Tex(int32_t index);
// Talking pictures (picture_talk.h): call once a frame before anything draws (CoopView_BeginDraw), with the game frame
// counter, the players voice chat hears now (bit mask, voice.h) and the player whose radio line is on screen (-1 for
// none). Reads gCoopPictureTalk (default 1); 0 keeps every picture still.
void CoopAvatar_UpdateTalk(uint32_t frame, uint32_t voiceMask, int32_t radioPlayer);
// The texture to draw this frame for player `index`: the talking copy of the picture while the player is talking and
// this is one of the talking copy's frames (CoopAvatar_UpdateTalk), the picture itself on the other frames; NULL if
// none. Notes that the talking copy was drawn this frame (CoopAvatar_TalkDrawn).
const uint16_t* CoopAvatar_TexNow(int32_t index);
// Test only, for src/port/coop/test/view_trace.c: true when CoopAvatar_TexNow(index) is the squashed talking copy
// this frame, and the players whose talking copy CoopAvatar_TexNow gave out since the last CoopAvatar_UpdateTalk.
bool CoopAvatar_TalkShown(int32_t index);
uint32_t CoopAvatar_TalkDrawn(void);

#ifdef __cplusplus
}
#endif

#endif
