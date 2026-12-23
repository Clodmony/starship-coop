#include "webcam_capture.h"

#if !defined(_WIN32)

// No webcam backend on this system: the option says so and no camera is listed. Windows has webcam_capture_win.cpp.

#include <stdio.h>

bool CoopWebcamCapture_Start(const char* device, char* nameOut, size_t nameCap, int* widthOut, int* heightOut,
                             char* err, size_t errCap) {
    (void) device;
    if ((nameOut != NULL) && (nameCap > 0)) {
        nameOut[0] = '\0';
    }
    if (widthOut != NULL) {
        *widthOut = 0;
    }
    if (heightOut != NULL) {
        *heightOut = 0;
    }
    if ((err != NULL) && (errCap > 0)) {
        snprintf(err, errCap, "Webcam pictures are only built for Windows in this build.");
    }
    return false;
}

void CoopWebcamCapture_Stop(void) {
}

int32_t CoopWebcamCapture_DeviceCount(void) {
    return 0;
}

const char* CoopWebcamCapture_DeviceName(int32_t index) {
    (void) index;
    return NULL;
}

#endif
