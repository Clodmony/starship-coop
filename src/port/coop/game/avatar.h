#ifndef COOP_GAME_AVATAR_H
#define COOP_GAME_AVATAR_H

// A player's own picture: above the player's name over the ship (view.c), in place of the Star Fox face in the hits
// window (score.c) and, as a small preview, in the co-op window. Display only: nothing here is in the game state or
// the state hash.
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
const uint16_t* CoopAvatar_Tex(int32_t index); // NULL if none, COOP_AVATAR_SIZE x COOP_AVATAR_SIZE RGBA16

#ifdef __cplusplus
}
#endif

#endif
