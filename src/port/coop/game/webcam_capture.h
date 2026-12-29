#ifndef COOP_GAME_WEBCAM_CAPTURE_H
#define COOP_GAME_WEBCAM_CAPTURE_H

// The capture backend behind webcam.h: webcam_capture_win.cpp on Windows (Media Foundation; opens the camera and a
// thread that reads frames, converts them to RGB24 and hands each picture fitted to 48 x 48 to
// CoopWebcam_PushFrame) and webcam_capture_stub.c elsewhere. The pure test harness provides its own fake backend.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Opens the camera `device` ("" for the system default camera, else a device name from the list; a name that is not
// found falls back to the system default camera) and starts the capture. On success writes the opened camera's name
// and the frame size the camera gives into the out pointers (if they are not 0) and returns true. On failure returns
// false and writes a line the player can read into err (if err and errCap are not 0). A second call while a camera
// is open closes the first.
bool CoopWebcamCapture_Start(const char* device, char* nameOut, size_t nameCap, int* widthOut, int* heightOut,
                             char* err, size_t errCap);
// Stops the capture, joins the thread and closes the camera. Safe when no camera is open.
void CoopWebcamCapture_Stop(void);
// The cameras the backend reports, cached for at most a second; 0 without a backend or a camera. The name is valid
// until the next refresh.
int32_t CoopWebcamCapture_DeviceCount(void);
const char* CoopWebcamCapture_DeviceName(int32_t index);

#ifdef __cplusplus
}
#endif

#endif
