#pragma once

// What the wait line of a held frame draws, for unattended tests (tools/coop/wait_bar_test.py).
//
// Off unless SF64_COOP_WAIT_TRACE names a file. Then every held frame (the last frame pushed again while the game waits
// for a player or for the host to come back: CoopStatusGame_PushHeldFrame) is read from the master display list it
// pushes, and when the small-font text that list draws changes, or a quarter of a second has gone by since the last
// line, one line is appended:
//
//   held ms=<SDL ticks since boot> sys=<gSysFrameCount> lock=<lockstep frame, -1 without> text=<the text the list draws>
//
// text is the glyphs of the small font (sSmallCharTex, src/engine/fox_std_lib.c) in the order they are drawn, row by
// row (glyphs with the same top), with a space written as _ and rows separated by |; text=- when the list draws no
// small-font text. A glyph is a gSPWideTextureRectangle of a small-font texture, as Graphics_DisplaySmallText draws it
// (Lib_TextureRect_IA8). The lists read are the master display list and the pool lists it calls, unkDL1 and unkDL2,
// stopping where the renderer stops: at an end display list. A held frame's master display list is the last frame
// drawn, which can hold that frame's own small text (the HUD's) as well. The trace only reads; it changes nothing in
// the game.

#ifdef __cplusplus
extern "C" {
#endif

union Gfx;

void CoopWaitTrace_Init(void);
// Called by CoopStatusGame_PushHeldFrame with the master display list it is about to push. Does nothing unless the
// trace is on.
void CoopWaitTrace_Held(union Gfx* masterDL);

#ifdef __cplusplus
}
#endif
