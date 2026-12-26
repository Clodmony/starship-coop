#pragma once

// Extra glyphs for text chat (chat.h): lower-case letters, the rest of printable ASCII and Latin letters with accents,
// which the game's small font cannot draw (sSmallChars in src/engine/fox_std_lib.c). The glyphs are 8x8 IA8 bit maps
// made here, drawn by Graphics_DisplaySmallText next to the ROM glyphs with Lib_TextureRect_IA8. Display only: nothing
// here is in the game state, the state hash or lockstep. Outside chat the game's text never uses these characters, so
// the game draws exactly as before.

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Decodes one UTF-8 code point from *text and moves *text past it. Returns 0 at the end of the string, and U+FFFD for
// a bad byte (moving one byte on).
uint32_t CoopText_Next(const char** text);
// True if this code point is one of the extra glyphs (not one of the game's small-font characters).
bool CoopExtraFont_Has(uint32_t codepoint);
// Advance of an extra glyph in pixels (8), or 0 when the code point has no extra glyph.
int32_t CoopExtraFont_Width(uint32_t codepoint);
// Advance of a code point in pixels in the game's small font: the ROM glyphs' widths (space and A to Z 8, ! : I 4,
// - 6, . and digits 9), the extra glyphs' 8, or 0 for a character neither draws.
int32_t CoopText_Advance(uint32_t codepoint);
// Extra glyphs draw only while enabled: chat_game.c turns them on around the chat box and off after it, so game text
// without chat draws exactly as before.
void CoopExtraFont_SetEnabled(bool enabled);
bool CoopExtraFont_Enabled(void);
// The 8x8 IA8 texture of an extra glyph (64 bytes, kept until the game stops), or NULL when there is none.
uint8_t* CoopExtraFont_Texture(uint32_t codepoint);
// What chat takes: space, printable ASCII (0x21 to 0x7E) and the extra letters (Latin-1 letters, inverted ? and !).
bool CoopChatChar_Allowed(uint32_t codepoint);

#ifdef __cplusplus
}
#endif
