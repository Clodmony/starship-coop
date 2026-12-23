#ifndef COOP_GAME_WEBCAM_H
#define COOP_GAME_WEBCAM_H

// The webcam picture: the player's own camera as a live player picture (avatar.h). While CVar gCoopWebcam is 1 the
// module keeps the camera named by gCoopWebcamDevice ("", the system default camera, or a device name) open; the
// capture backend fits each new frame to COOP_AVATAR_SIZE x COOP_AVATAR_SIZE RGB, mirrored as in a mirror, and hands
// it here. CoopWebcam_Update gives the menu at most gCoopWebcamFps (1 to 10, default 4) pictures per second, and only
// when the picture changed; the menu shares it through CoopMenu_SetAvatar like a picture file, so the others see it
// above the ship, in the radio box, the team status and the lobby. Display only: nothing here is in the game state
// or the state hash.
//
// Windows has the capture backend (Media Foundation, webcam_capture_win.cpp). Other systems build a stub
// (webcam_capture_stub.c) that says webcam pictures are only built for Windows.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "port/coop/game/avatar.h"

#ifdef __cplusplus
extern "C" {
#endif

#define COOP_WEBCAM_FPS_MIN 1
#define COOP_WEBCAM_FPS_MAX 10
#define COOP_WEBCAM_FPS_DEFAULT 4
#define COOP_WEBCAM_DEVICE_NAME 160

// Call every game tick, whether the Co-op window is open or not, with SDL_GetTicks(). Keeps the camera in step with
// the CVars gCoopWebcam, gCoopWebcamDevice and gCoopWebcamFps: off closes the camera and clears the status; on opens
// the chosen camera once (a camera that failed to open, or stopped, is tried again after the option is ticked off
// and on, or after the device choice changes). Returns true when a new picture is ready in rgbOut
// (COOP_AVATAR_BYTES of 48 x 48 RGB): it differs from the last picture given and at least 1000 / fps milliseconds
// passed since that one. The caller gives it to the menu (CoopMenu_SetAvatar). False when there is no new picture.
bool CoopWebcam_Update(uint32_t nowMs, uint8_t* rgbOut);
// Closes the camera and forgets the picture (game teardown).
void CoopWebcam_Shutdown(void);
// One line for the Co-op window: the camera in use and its frame size ("Webcam: <name> (<w> x <h>)"), why the
// camera is not on, or the reason it stopped; "" while the option is off.
const char* CoopWebcam_Status(void);
// The newest captured picture (COOP_AVATAR_BYTES of 48 x 48 RGB) for the window's preview, also between the
// rate-limited pictures given to the session; NULL until the first frame arrives or while the option is off.
const uint8_t* CoopWebcam_Preview(void);
// Cameras the system reports, for the picker in the Co-op window: the count and a device name (0 to count - 1);
// 0 when there is no capture backend or no camera. The backend refreshes the list at most once a second.
int32_t CoopWebcam_DeviceCount(void);
const char* CoopWebcam_DeviceName(int32_t index);
// Fits an RGB24 source picture (width x height, row by row from the top, 3 bytes per pixel) into COOP_AVATAR_BYTES:
// its centre square, averaged down to COOP_AVATAR_SIZE x COOP_AVATAR_SIZE, left to right mirrored when mirror is
// true (so a webcam picture reads like a mirror). Pure: the capture backends and tests use it.
void CoopWebcam_FitFrame(const uint8_t* pixels, int width, int height, bool mirror, uint8_t* rgbOut);
// Converts one camera frame to RGB24 (row by row from the top, 3 bytes per pixel, width x height). NV12: Y plane
// (height rows of `pitch` bytes) then interleaved U, V; width and height must be even and pitch >= width, as the
// capture backend trims them. RGB32: B, G, R, pad; a positive `pitch` is bottom-up (Media Foundation's default), a
// negative one top-down. A missing, short or zero-size frame gives black. Pure: the capture backend and tests use them.
void CoopWebcam_Nv12ToRgb(const uint8_t* frame, int width, int height, int pitch, uint8_t* rgbOut);
void CoopWebcam_Rgb32ToRgb(const uint8_t* frame, int width, int height, int pitch, uint8_t* rgbOut);

// Capture backend -> module (called on the capture thread): a new 48 x 48 RGB picture arrived, or the camera
// stopped by itself with a reason the player can read (unplugged, read error).
void CoopWebcam_PushFrame(const uint8_t* rgb);
void CoopWebcam_CaptureStopped(const char* reason);

#ifdef __cplusplus
}
#endif

#endif
