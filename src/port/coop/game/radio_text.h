#ifndef COOP_GAME_RADIO_TEXT_H
#define COOP_GAME_RADIO_TEXT_H

// Display-only radio text for human players (follow-up item 2): in a co-op radio line, the names of Fox, Falco, Slippy
// and Peppy are replaced by the typed name of the human who flies that character. Story text, CPU wingmen and every
// other speaker stay as they are. The caller keeps the original message for its id and voice (Message_IdFromPtr).
// Nothing here is in the game state or the state hash.

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The largest message this module writes, in 16-bit character codes, including the end code.
#define COOP_RADIO_TEXT_MAX 160

// The radio box text area holds this many character columns on a line at normal scale (32 px texture at 4.53, text
// at 79 px; an 8-character name adds at most 5 columns to a word).
#define COOP_RADIO_TEXT_BOX_COLS 19

// Replaces whole words FOX, FALCO, SLIPPY and PEPPY (any case) in msg with names[0..3], the typed names of the human
// players in those characters. A NULL or empty name keeps the original word. msg holds the game's message character
// codes (sf64mesg.h MsgCharCode) ending in MSGCHAR_END. The result is written to out, which holds outCap codes, and
// ends in MSGCHAR_END. Returns true if at least one word changed; if the result would not fit, the original word stays.
bool CoopRadioText_ReplaceNames(const uint16_t* msg, const char* const names[4], uint16_t* out, int32_t outCap);

// As CoopRadioText_ReplaceNames, and fills prefix[k] with the number of codes of out to show after the first k codes
// of msg have been typed (k from 0). prefix holds prefixCap entries; entries past the message are not written. This
// lets the radio box keep the original message for its timing and state, and draw the longer player name instead.
bool CoopRadioText_ReplaceNamesMapped(const uint16_t* msg, const char* const names[4], uint16_t* out, int32_t outCap,
                                      int32_t* prefix, int32_t prefixCap);

// The widest line of msg in character columns, as Message_DisplayText draws it: a normal character or space is one
// column, C-left/up/right/down are two, and a new-line code starts a new line. Used to fit longer player names in the
// radio box without changing the game's message text.
int32_t CoopRadioText_MaxLine(const uint16_t* msg);

// Horizontal draw scale (0 < scale <= 1) so every line of msg fits within `columns` columns; 1.0 when it already
// fits. The radio box draws the named text at this scale so a long name stays inside the box.
float CoopRadioText_FitScale(const uint16_t* msg, int32_t columns);

#ifdef __cplusplus
}
#endif

#endif
