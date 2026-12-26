#pragma once

// A gamepad that presses what a script says, for unattended tests of live input (#12). See docs/coop/QA.md.
//
// Off unless SF64_COOP_TEST_PAD=<file> is set when the game starts. Each line of the file is one step:
//
//   <frame> <port> <buttons> <stick x> <stick y>
//
// sorted by frame. A step holds until the next step of its port. Frames count like replay frames: 0 is the first frame
// in GSTATE_START. Buttons are OSContPad.button in hex, sticks are N64 stick units.
//
// Port 0 is an SDL virtual gamepad, so a step takes the road a real pad takes: SDL, the default mappings
// (src/port/Engine.cpp), libultraship's port 0, sNextController, Controller_UpdateInput. It reaches gControllerHold[0]
// two frames later (docs/coop/NOTES.md, 2026-11-06, #68). No real device can reach ports 1 to 3 on a fresh config, so a
// step on one of those is written to sNextController and shows up one frame later.
//
// With SF64_COOP_TEST_VPAD=1 and no SF64_COOP_TEST_PAD, a virtual gamepad at rest is attached on the first frame and no
// port is written: the game sees one connected SDL gamepad, for the split-screen pad hand-out (split_pads.cpp). A
// menu_driver "gamepad" command still presses its buttons.

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

void CoopTestPad_Init(void);
// Test only: presses or releases one button of port 0's SDL virtual gamepad at any time, attaching it if needed:
// a, b, x, y (SDL A, B, X, Y), up, down, left, right, start, back. False for a bad name or when SDL cannot attach a
// virtual gamepad. Used by menu_driver.cpp's gamepad command (which needs SF64_COOP_TEST_PAD set for the game, an
// empty file is enough) to test game input while the Co-op window takes pad navigation.
bool CoopTestPad_LivePress(const char* button, bool pressed);

// The frame the script is on, -1 before the first one. Listeners that run after this one get this frame's number.
int CoopTestPad_Frame(void);

#ifdef __cplusplus
}
#endif
