#pragma once

// COOP: mouse aim: turns frame mouse movement into the local player's stick before input routing. Local input only;
// the resulting pad goes through CoopInput_RouteSeats like a gamepad or keyboard, so lockstep sends the same pad to
// the other games. Nothing here touches the game state, the state hash or lockstep directly.
//
// The pure part (mouse_aim.c) has no SDL, window or game dependency. mouse_aim.cpp reads the window's mouse delta
// and handles capture, and calls CoopMouseAim_ApplyFull for the chosen local seat.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define COOP_MOUSE_AIM_DEADZONE 16
#define COOP_MOUSE_AIM_PRESS_LIMIT 60
#define COOP_MOUSE_AIM_SENSITIVITY_DEFAULT 100
#define COOP_MOUSE_AIM_SENSITIVITY_MIN 10
#define COOP_MOUSE_AIM_SENSITIVITY_MAX 300
#define COOP_MOUSE_AIM_ASSIST_DEFAULT 0
#define COOP_MOUSE_AIM_ASSIST_MAX 100
#define COOP_MOUSE_AIM_TOGGLE_KEY_DEFAULT "F8"

// Clamps a sensitivity percentage to COOP_MOUSE_AIM_SENSITIVITY_MIN .. COOP_MOUSE_AIM_SENSITIVITY_MAX.
int32_t CoopMouseAim_ClampSensitivity(int32_t sensitivityPercent);

// Applies mouse delta (pixels, x right and y down) to a raw stick pair and writes the raw hold stick. `baseX` and
// `baseY` are the raw stick before mouse aim (keyboard or gamepad). The result, after the same dead zone as
// Controller_AddDeadZone (mouse_aim.c has its copy), is the base press stick plus the mouse press stick, clamped to
// +/-60. A mouse press of 0 keeps the base press stick as it was. Sensitivity clamps first; 100% turns 2 mouse
// counts into 1 press unit of stick.
void CoopMouseAim_Apply(int32_t dx, int32_t dy, int32_t sensitivityPercent, int8_t baseX, int8_t baseY, int8_t* outX,
                        int8_t* outY);

// The same with separate X and Y sensitivity percentages. Invert Y turns screen-down movement into a positive
// (up) stick, as a flight control's inverted pitch option does.
void CoopMouseAim_ApplyEx(int32_t dx, int32_t dy, int32_t sensitivityXPercent, int32_t sensitivityYPercent, bool invertY,
                          int8_t baseX, int8_t baseY, int8_t* outX, int8_t* outY);

// Clamps the optional aim assist percentage to 0..COOP_MOUSE_AIM_ASSIST_MAX.
int32_t CoopMouseAim_ClampAssist(int32_t assistPercent);

// The full stick conversion: separate X/Y sensitivity, invert Y and optional aim assist. Aim assist boosts small
// stick presses near the center (up to twice the movement at 100%) and tapers to none at full stick, for finer aim
// without changing full deflection. 0 keeps the plain conversion.
void CoopMouseAim_ApplyFull(int32_t dx, int32_t dy, int32_t sensitivityXPercent, int32_t sensitivityYPercent, bool invertY,
                            int32_t assistPercent, int8_t baseX, int8_t baseY, int8_t* outX, int8_t* outY);

// Turns a raw hold stick from CoopMouseAim_Apply/ApplyEx into the -60..60 press value Controller_AddDeadZone gives.
// For the Settings test area.
int32_t CoopMouseAim_HoldToPress(int32_t hold);

// mouse_aim.cpp: true when mouse aim changed `hold`: the option is on, a co-op level is running, no menu or text
// field is taking input, and the window exists. Handles mouse capture, the toggle hotkey and reads the frame delta.
// The caller then recomputes the dead zone for the chosen local seat's port (Controller_AddDeadZone(seat)).
bool CoopMouseAim_Update(void* hold);

// The local seat (0 or 1) that the mouse aims for, clamped to the local seats of this game (0 when there is one).
int32_t CoopMouseAim_Seat(void);

// Writes the game-screen line for mouse aim ("MOUSE AIM: LOCAL 1  [F8: OFF]") and returns true while mouse aim is
// enabled and a co-op level is running. False and an empty line when it is off.
bool CoopMouseAim_StatusLine(char* out, size_t cap);

#ifdef __cplusplus
}
#endif
