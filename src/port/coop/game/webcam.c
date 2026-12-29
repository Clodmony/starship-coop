#include "webcam.h"
#include "webcam_capture.h"

#include <stdio.h>
#include <string.h>

#include "public/bridge/consolevariablebridge.h"

// CVars (kept between sessions in the game's config, like the voice chat options):
//   gCoopWebcam        1: the player's picture comes from the camera (default 0, off)
//   gCoopWebcamDevice  camera name, "" for the system default camera (default "")
//   gCoopWebcamFps     pictures per second shared with the session, 1 to 10 (default 4)

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
static SRWLOCK sLock = SRWLOCK_INIT;
static void Lock(void) {
    AcquireSRWLockExclusive(&sLock);
}
static void Unlock(void) {
    ReleaseSRWLockExclusive(&sLock);
}
#else
#include <pthread.h>
static pthread_mutex_t sLock = PTHREAD_MUTEX_INITIALIZER;
static void Lock(void) {
    pthread_mutex_lock(&sLock);
}
static void Unlock(void) {
    pthread_mutex_unlock(&sLock);
}
#endif

static bool sRunning;   // a camera is open
static bool sWant;      // the option was on at the last update
static bool sTried;     // a start was tried for sOpenDevice and failed or stopped: wait for off->on or another device
static char sOpenDevice[COOP_WEBCAM_DEVICE_NAME]; // the gCoopWebcamDevice value sRunning or sTried belongs to
static char sStatus[224];

// Written by the capture thread, read by the menu thread, all under the lock.
static uint8_t sPending[COOP_AVATAR_BYTES];
static uint32_t sPendingSeq;
static bool sCaptureEnded;
static char sEndedReason[160];

// Menu thread only.
static uint8_t sDelivered[COOP_AVATAR_BYTES];
static bool sHasDelivered;
static uint32_t sLastSeq;
static bool sHaveSeq;
static uint32_t sLastDeliverMs;
static uint8_t sPreview[COOP_AVATAR_BYTES];
static bool sHasPreview;

void CoopWebcam_PushFrame(const uint8_t* rgb) {
    if (rgb == NULL) {
        return;
    }
    Lock();
    memcpy(sPending, rgb, COOP_AVATAR_BYTES);
    sPendingSeq++;
    if (sPendingSeq == 0) {
        sPendingSeq = 1; // 0 means "nothing pushed yet"
    }
    Unlock();
}

void CoopWebcam_CaptureStopped(const char* reason) {
    Lock();
    sCaptureEnded = true;
    snprintf(sEndedReason, sizeof(sEndedReason), "%s",
             ((reason != NULL) && (reason[0] != '\0')) ? reason : "The webcam stopped.");
    Unlock();
}

// Centre square of the source, averaged down to the picture size (each destination pixel is the average of the
// source pixels under it; a source smaller than the picture falls back to its nearest pixel). The same rule as the
// picture file loader (avatar.c), with an optional left to right mirror.
void CoopWebcam_FitFrame(const uint8_t* pixels, int width, int height, bool mirror, uint8_t* rgbOut) {
    int side;
    int ox;
    int oy;
    int x, y;

    if (rgbOut == NULL) {
        return;
    }
    if ((pixels == NULL) || (width <= 0) || (height <= 0)) {
        memset(rgbOut, 0, COOP_AVATAR_BYTES);
        return;
    }
    side = (width < height) ? width : height;
    ox = (width - side) / 2;
    oy = (height - side) / 2;

    for (y = 0; y < COOP_AVATAR_SIZE; y++) {
        int y0 = oy + (y * side) / COOP_AVATAR_SIZE;
        int y1 = oy + ((y + 1) * side) / COOP_AVATAR_SIZE;
        int yy;

        if (y1 <= y0) {
            y1 = y0 + 1;
        }
        if (y1 > height) {
            y1 = height;
        }
        for (x = 0; x < COOP_AVATAR_SIZE; x++) {
            int x0 = ox + (x * side) / COOP_AVATAR_SIZE;
            int x1 = ox + ((x + 1) * side) / COOP_AVATAR_SIZE;
            unsigned int r = 0, g = 0, b = 0, count = 0;
            int xx;
            const int outX = mirror ? (COOP_AVATAR_SIZE - 1 - x) : x;
            uint8_t* dst = rgbOut + ((size_t) y * COOP_AVATAR_SIZE + outX) * 3;

            if (x1 <= x0) {
                x1 = x0 + 1;
            }
            if (x1 > width) {
                x1 = width;
            }
            for (yy = y0; yy < y1; yy++) {
                for (xx = x0; xx < x1; xx++) {
                    const uint8_t* src = pixels + ((size_t) yy * (size_t) width + (size_t) xx) * 3;

                    r += src[0];
                    g += src[1];
                    b += src[2];
                    count++;
                }
            }
            if (count != 0) {
                dst[0] = (uint8_t) (r / count);
                dst[1] = (uint8_t) (g / count);
                dst[2] = (uint8_t) (b / count);
            } else {
                dst[0] = dst[1] = dst[2] = 0;
            }
        }
    }
}

static uint8_t Webcam_ClampByte(int v) {
    return (uint8_t) ((v < 0) ? 0 : ((v > 255) ? 255 : v));
}

// NV12 (Y plane, then interleaved U, V) to RGB24 with the BT.601 limited-range rule, as media foundation gives it.
void CoopWebcam_Nv12ToRgb(const uint8_t* frame, int width, int height, int pitch, uint8_t* rgbOut) {
    const uint8_t* uvBase;
    int x, y;

    if ((rgbOut == NULL) || (width <= 0) || (height <= 0)) {
        return;
    }
    if ((frame == NULL) || (width < 2) || (height < 2) || ((width & 1) != 0) || ((height & 1) != 0) ||
        (pitch < width)) {
        memset(rgbOut, 0, (size_t) width * (size_t) height * 3);
        return;
    }
    uvBase = frame + (size_t) pitch * (size_t) height;
    for (y = 0; y < height; y++) {
        const uint8_t* yRow = frame + (size_t) y * (size_t) pitch;
        const uint8_t* uvRow = uvBase + (size_t) (y / 2) * (size_t) pitch;
        uint8_t* dst = rgbOut + (size_t) y * (size_t) width * 3;

        for (x = 0; x < width; x++) {
            const int yy = yRow[x];
            const int u = (int) uvRow[(x / 2) * 2] - 128;
            const int v = (int) uvRow[(x / 2) * 2 + 1] - 128;
            const int c = 298 * (yy - 16) + 128;

            dst[x * 3 + 0] = Webcam_ClampByte((c + 409 * v) >> 8);
            dst[x * 3 + 1] = Webcam_ClampByte((c - 100 * u - 208 * v) >> 8);
            dst[x * 3 + 2] = Webcam_ClampByte((c + 516 * u) >> 8);
        }
    }
}

// RGB32 (B, G, R, pad) to RGB24: positive pitch is bottom-up, negative top-down.
void CoopWebcam_Rgb32ToRgb(const uint8_t* frame, int width, int height, int pitch, uint8_t* rgbOut) {
    int x, y;
    int step;

    if ((rgbOut == NULL) || (width <= 0) || (height <= 0)) {
        return;
    }
    if (pitch == 0) {
        pitch = width * 4; // bottom-up, no padding
    }
    step = (pitch < 0) ? -pitch : pitch;
    if ((frame == NULL) || (step < width * 4)) {
        memset(rgbOut, 0, (size_t) width * (size_t) height * 3);
        return;
    }
    for (y = 0; y < height; y++) {
        const uint8_t* row = (pitch > 0) ? (frame + (size_t) (height - 1 - y) * (size_t) pitch)
                                         : (frame + (size_t) y * (size_t) (-pitch));
        uint8_t* dst = rgbOut + (size_t) y * (size_t) width * 3;

        for (x = 0; x < width; x++) {
            dst[x * 3 + 0] = row[x * 4 + 2];
            dst[x * 3 + 1] = row[x * 4 + 1];
            dst[x * 3 + 2] = row[x * 4 + 0];
        }
    }
}

// Forgets the capture thread's picture and the menu thread's copies; the camera stays as it is.
static void Webcam_ResetPicture(void) {
    Lock();
    sPendingSeq = 0;
    sCaptureEnded = false;
    sEndedReason[0] = '\0';
    memset(sPending, 0, sizeof(sPending));
    Unlock();
    sLastSeq = 0;
    sHaveSeq = false;
    sHasDelivered = false;
    sLastDeliverMs = 0;
    sHasPreview = false;
    memset(sDelivered, 0, sizeof(sDelivered));
    memset(sPreview, 0, sizeof(sPreview));
}

static void Webcam_StopCamera(void) {
    if (sRunning) {
        CoopWebcamCapture_Stop();
        sRunning = false;
    }
    Webcam_ResetPicture();
}

void CoopWebcam_Shutdown(void) {
    Webcam_StopCamera();
    sWant = false;
    sTried = false;
    sOpenDevice[0] = '\0';
    sStatus[0] = '\0';
}

// True when the camera open, or the failed try, belongs to `device`.
static bool Webcam_DeviceMatches(const char* device) {
    return strncmp(device, sOpenDevice, sizeof(sOpenDevice) - 1) == 0;
}

bool CoopWebcam_Update(uint32_t nowMs, uint8_t* rgbOut) {
    const bool want = CVarGetInteger("gCoopWebcam", 0) != 0;
    const char* device = CVarGetString("gCoopWebcamDevice", "");
    bool haveFresh = false;
    bool ended = false;
    char endedReason[160];
    int fps;
    int32_t rawFps;
    uint32_t interval;

    if (rgbOut == NULL) {
        return false;
    }
    if (device == NULL) {
        device = "";
    }
    if (!want) {
        if (sRunning || sWant || sTried || sHasPreview || sHaveSeq || sCaptureEnded) {
            Webcam_StopCamera();
        }
        sWant = false;
        sTried = false;
        sOpenDevice[0] = '\0';
        sStatus[0] = '\0';
        return false;
    }
    sWant = true;
    // A different camera choice starts that camera at once, also after a failed try or a lost camera.
    if ((sRunning || sTried) && !Webcam_DeviceMatches(device)) {
        Webcam_StopCamera();
        sTried = false;
    }
    if (!sRunning && !sTried) {
        char name[128] = "";
        int width = 0;
        int height = 0;
        char err[160] = "";

        if (CoopWebcamCapture_Start(device, name, sizeof(name), &width, &height, err, sizeof(err))) {
            sRunning = true;
            snprintf(sOpenDevice, sizeof(sOpenDevice), "%s", device);
            snprintf(sStatus, sizeof(sStatus), "Webcam: %s (%d x %d)", name, width, height);
            sHasDelivered = false;
            sLastDeliverMs = 0;
        } else {
            sTried = true;
            snprintf(sOpenDevice, sizeof(sOpenDevice), "%s", device);
            snprintf(sStatus, sizeof(sStatus), "%s", (err[0] != '\0') ? err : "Could not open the webcam.");
            return false;
        }
    }
    Lock();
    if ((sPendingSeq != 0) && (!sHaveSeq || (sPendingSeq != sLastSeq))) {
        memcpy(sPreview, sPending, COOP_AVATAR_BYTES);
        sLastSeq = sPendingSeq;
        sHaveSeq = true;
        haveFresh = true;
    }
    if (sCaptureEnded) {
        ended = true;
        snprintf(endedReason, sizeof(endedReason), "%s", sEndedReason);
        sCaptureEnded = false;
    }
    Unlock();
    if (ended) {
        Webcam_StopCamera();
        sTried = true;
        snprintf(sStatus, sizeof(sStatus), "Webcam stopped: %s", endedReason);
        return false;
    }
    if (haveFresh) {
        sHasPreview = true;
    }
    if (!sRunning || !sHasPreview) {
        return false;
    }
    rawFps = CVarGetInteger("gCoopWebcamFps", COOP_WEBCAM_FPS_DEFAULT);
    fps = (int) rawFps;
    if (fps < COOP_WEBCAM_FPS_MIN) {
        fps = COOP_WEBCAM_FPS_MIN;
    }
    if (fps > COOP_WEBCAM_FPS_MAX) {
        fps = COOP_WEBCAM_FPS_MAX;
    }
    interval = (uint32_t) (1000 / fps);
    // The newest captured picture is the candidate every tick: a picture held back by the rate limit goes out as
    // soon as the interval has passed, even when the camera sent nothing new in that tick.
    if ((!sHasDelivered || (memcmp(sDelivered, sPreview, COOP_AVATAR_BYTES) != 0)) &&
        (!sHasDelivered || ((uint32_t) (nowMs - sLastDeliverMs) >= interval))) {
        memcpy(sDelivered, sPreview, COOP_AVATAR_BYTES);
        sHasDelivered = true;
        sLastDeliverMs = nowMs;
        memcpy(rgbOut, sPreview, COOP_AVATAR_BYTES);
        return true;
    }
    return false;
}

const char* CoopWebcam_Status(void) {
    return sStatus;
}

const uint8_t* CoopWebcam_Preview(void) {
    return sHasPreview ? sPreview : NULL;
}

int32_t CoopWebcam_DeviceCount(void) {
    return CoopWebcamCapture_DeviceCount();
}

const char* CoopWebcam_DeviceName(int32_t index) {
    return CoopWebcamCapture_DeviceName(index);
}
