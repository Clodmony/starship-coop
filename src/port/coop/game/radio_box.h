#ifndef COOP_GAME_RADIO_BOX_H
#define COOP_GAME_RADIO_BOX_H

// Display-only notes of what the radio box and team status drew for human players this frame, for the view trace
// (src/port/coop/test/view_trace.c). Like CoopShipColor_BeginFrame and CoopShipColor_MarkDrawn. Nothing here is in the
// game state or the state hash.

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void CoopRadio_BeginFrame(void);
void CoopRadio_NotePortrait(int32_t player);
void CoopRadio_NoteLabel(const char* label);
void CoopRadio_NoteText(bool changed);

// The player whose own picture drew in the radio box this frame, or -1 if it drew a character portrait (or nothing).
int32_t CoopRadio_DrawnPortrait(void);
// The player label drawn in the radio box this frame, or "" if it drew the character name (or nothing).
const char* CoopRadio_DrawnLabel(void);
// True when the radio message now shown had a player name replaced in its text.
bool CoopRadio_TextChanged(void);

#ifdef __cplusplus
}
#endif

#endif
