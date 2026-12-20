#pragma once

// COOP: mouse aim: turns frame mouse movement into the local player's stick before input routing. Local input only;
// the resulting pad goes through CoopInput_RouteSeats like a gamepad or keyboard, so lockstep sends the same pad to
// the other games. Nothing here touches the game state, the state hash or lockstep directly.
//
// The pure part (mouse_aim.c) has no SDL, window or game dependency. mouse_aim.cpp reads the window's mouse delta
// and handles capture, and calls CoopMouseAim_Apply for port 0.

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define COOP_MOUSE_AIM_DEADZONE 16
#define COOP_MOUSE_AIM_PRESS_LIMIT 60
#define COOP_MOUSE_AIM_SENSITIVITY_DEFAULT 100
#define COOP_MOUSE_AIM_SENSITIVITY_MIN 10
#define COOP_MOUSE_AIM_SENSITIVITY_MAX 300

// Clamps a sensitivity percentage to COOP_MOUSE_AIM_SENSITIVITY_MIN .. COOP_MOUSE_AIM_SENSITIVITY_MAX.
int32_t CoopMouseAim_ClampSensitivity(int32_t sensitivityPercent);

// Applies mouse delta (pixels, x right and y down) to a raw stick pair and writes the raw hold stick. `baseX` and
// `baseY` are the raw stick before mouse aim (keyboard or gamepad). The result, after the same dead zone as
// Controller_AddDeadZone (mouse_aim.c has its copy), is the base press stick plus the mouse press stick, clamped to
// +/-60. A mouse press of 0 keeps the base press stick as it was. Sensitivity clamps first; 100% turns 2 mouse
// counts into 1 press unit of stick.
void CoopMouseAim_Apply(int32_t dx, int32_t dy, int32_t sensitivityPercent, int8_t baseX, int8_t baseY, int8_t* outX,
                        int8_t* outY);

// mouse_aim.cpp: true when mouse aim changed `hold`: the option is on, a co-op level is running, no menu or text
// field is taking input, and the window exists. Handles mouse capture and reads the frame delta. The caller then
// recomputes the dead zone for port 0 (Controller_AddDeadZone(0)).
bool CoopMouseAim_Update(void* hold);

#ifdef __cplusplus
}
#endif
