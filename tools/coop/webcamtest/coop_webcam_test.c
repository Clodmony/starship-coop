// Tests the real webcam module (src/port/coop/game/webcam.c: CoopWebcam_FitFrame, CoopWebcam_Update,
// CoopWebcam_PushFrame, CoopWebcam_CaptureStopped, CoopWebcam_Status, CoopWebcam_Preview, CoopWebcam_Shutdown and the
// camera list) with a fake capture backend and fake CVars: no camera, no SDL, no game. The fake backend records what
// the module asks for and pushes made-up 48 x 48 pictures; nothing is saved or shown.

#include <stdio.h>
#include <string.h>

#include "port/coop/game/webcam.h"
#include "port/coop/game/webcam_capture.h"

static int sChecks;
static int sFails;

static void Check(int ok, const char* what) {
    sChecks++;
    if (!ok) {
        sFails++;
        printf("FAIL %s\n", what);
    }
}

// ---- Fake CVars ----

static int sCvarOn;
static int sCvarFps = COOP_WEBCAM_FPS_DEFAULT;
static char sCvarDevice[COOP_WEBCAM_DEVICE_NAME] = "";

int CVarGetInteger(const char* name, int defaultValue) {
    if (strcmp(name, "gCoopWebcam") == 0) {
        return sCvarOn;
    }
    if (strcmp(name, "gCoopWebcamFps") == 0) {
        return sCvarFps;
    }
    return defaultValue;
}

const char* CVarGetString(const char* name, const char* defaultValue) {
    if (strcmp(name, "gCoopWebcamDevice") == 0) {
        return sCvarDevice;
    }
    return defaultValue;
}

// ---- Fake capture backend ----

static int sStartCalls;
static int sStopCalls;
static char sStartDevice[COOP_WEBCAM_DEVICE_NAME];
static int sStartOk;
static char sStartName[64];
static char sStartErr[160];
static const char* const sFakeDevices[] = { "Camera A", "Camera B" };

bool CoopWebcamCapture_Start(const char* device, char* nameOut, size_t nameCap, int* widthOut, int* heightOut,
                             char* err, size_t errCap) {
    sStartCalls++;
    snprintf(sStartDevice, sizeof(sStartDevice), "%s", ((device != NULL) ? device : ""));
    if (!sStartOk) {
        if ((err != NULL) && (errCap > 0)) {
            snprintf(err, errCap, "%s", sStartErr);
        }
        return false;
    }
    if ((nameOut != NULL) && (nameCap > 0)) {
        snprintf(nameOut, nameCap, "%s", sStartName);
    }
    if (widthOut != NULL) {
        *widthOut = 640;
    }
    if (heightOut != NULL) {
        *heightOut = 480;
    }
    return true;
}

void CoopWebcamCapture_Stop(void) {
    sStopCalls++;
}

int32_t CoopWebcamCapture_DeviceCount(void) {
    return (int32_t) (sizeof(sFakeDevices) / sizeof(sFakeDevices[0]));
}

const char* CoopWebcamCapture_DeviceName(int32_t index) {
    if ((index < 0) || (index >= (int32_t) (sizeof(sFakeDevices) / sizeof(sFakeDevices[0])))) {
        return NULL;
    }
    return sFakeDevices[index];
}

// ---- Helpers ----

static void Fill(uint8_t* rgb, int r, int g, int b) {
    for (int i = 0; i < COOP_AVATAR_SIZE * COOP_AVATAR_SIZE; i++) {
        rgb[i * 3 + 0] = (uint8_t) r;
        rgb[i * 3 + 1] = (uint8_t) g;
        rgb[i * 3 + 2] = (uint8_t) b;
    }
}

static void ResetAll(void) {
    CoopWebcam_Shutdown();
    sCvarOn = 0;
    sCvarFps = COOP_WEBCAM_FPS_DEFAULT;
    sCvarDevice[0] = '\0';
    sStartCalls = 0;
    sStopCalls = 0;
    sStartDevice[0] = '\0';
    sStartOk = 1;
    snprintf(sStartName, sizeof(sStartName), "Camera A");
    sStartErr[0] = '\0';
}

static int Same(const uint8_t* a, const uint8_t* b) {
    return memcmp(a, b, COOP_AVATAR_BYTES) == 0;
}

// ---- Camera frame conversion ----

static void TestConvert(void) {
    uint8_t frame[64];
    uint8_t out[32];
    int i;
    int ok;

    // NV12, 4 x 2, pitch 6 (two bytes of row padding): top row white, bottom row black, neutral chroma.
    memset(frame, 0, sizeof(frame));
    memset(frame + 0, 235, 6);
    memset(frame + 6, 16, 6);
    memset(frame + 12, 128, 4);
    memset(out, 0xAA, sizeof(out));
    CoopWebcam_Nv12ToRgb(frame, 4, 2, 6, out);
    ok = 1;
    for (i = 0; i < 12; i++) {
        if (out[i] != 255) {
            ok = 0;
        }
    }
    for (i = 12; i < 24; i++) {
        if (out[i] != 0) {
            ok = 0;
        }
    }
    Check(ok && (out[24] == 0xAA), "nv12: white top row, black bottom row, padding ignored, no overrun");

    // NV12, 2 x 2: Y 81, U 90, V 240 is red (BT.601 limited range).
    {
        static const uint8_t red[8] = { 81, 81, 81, 81, 90, 240, 90, 240 };

        CoopWebcam_Nv12ToRgb(red, 2, 2, 2, out);
        ok = 1;
        for (i = 0; i < 4; i++) {
            if ((out[i * 3 + 0] != 255) || (out[i * 3 + 1] != 0) || (out[i * 3 + 2] != 0)) {
                ok = 0;
            }
        }
        Check(ok, "nv12: Y 81, U 90, V 240 is red");
    }

    // NV12 with an odd width or a short pitch: black, exactly width x height x 3 bytes.
    memset(frame, 200, sizeof(frame));
    memset(out, 0xAA, sizeof(out));
    CoopWebcam_Nv12ToRgb(frame, 3, 2, 4, out);
    ok = 1;
    for (i = 0; i < 18; i++) {
        if (out[i] != 0) {
            ok = 0;
        }
    }
    Check(ok && (out[18] == 0xAA), "nv12: odd width gives a black picture of the right size");
    memset(out, 0xAA, sizeof(out));
    CoopWebcam_Nv12ToRgb(frame, 4, 2, 3, out);
    Check((out[0] == 0) && (out[23] == 0) && (out[24] == 0xAA), "nv12: pitch under the width gives a black picture");

    // RGB32, 2 x 2, bottom-up (positive pitch 8): memory row 0 is the bottom row (blue, white), row 1 the top
    // (red, green). RGB24 comes out top-down with R, G, B.
    {
        static const uint8_t bottomUp[16] = { 255, 0, 0, 0, 255, 255, 255, 0, 0, 0, 255, 0, 0, 255, 0, 0 };
        static const uint8_t topDown[16] = { 0, 0, 255, 0, 0, 255, 0, 0, 255, 0, 0, 0, 255, 255, 255, 0 };

        CoopWebcam_Rgb32ToRgb(bottomUp, 2, 2, 8, out);
        Check((out[0] == 255) && (out[1] == 0) && (out[2] == 0) && (out[3] == 0) && (out[4] == 255) &&
                  (out[5] == 0) && (out[6] == 0) && (out[7] == 0) && (out[8] == 255) && (out[9] == 255) &&
                  (out[10] == 255) && (out[11] == 255),
              "rgb32: bottom-up rows are flipped and R, G, B is read from B, G, R");
        CoopWebcam_Rgb32ToRgb(topDown, 2, 2, -8, out);
        Check((out[0] == 255) && (out[1] == 0) && (out[2] == 0) && (out[3] == 0) && (out[4] == 255) &&
                  (out[5] == 0) && (out[6] == 0) && (out[7] == 0) && (out[8] == 255) && (out[9] == 255) &&
                  (out[10] == 255) && (out[11] == 255),
              "rgb32: negative pitch is top-down and gives the same picture");
        {
            static const uint8_t one[8] = { 0, 0, 255, 0, 0, 255, 0, 0 };

            CoopWebcam_Rgb32ToRgb(one, 2, 1, 0, out);
            Check((out[0] == 255) && (out[1] == 0) && (out[2] == 0) && (out[3] == 0) && (out[4] == 255) &&
                      (out[5] == 0),
                  "rgb32: pitch 0 is bottom-up with no padding");
        }
        memset(out, 0xAA, sizeof(out));
        CoopWebcam_Rgb32ToRgb(bottomUp, 2, 2, 4, out);
        Check((out[0] == 0) && (out[11] == 0) && (out[12] == 0xAA), "rgb32: short pitch gives a black picture");
        memset(out, 0xAA, sizeof(out));
        CoopWebcam_Rgb32ToRgb(NULL, 2, 2, 8, out);
        Check((out[0] == 0) && (out[11] == 0) && (out[12] == 0xAA), "rgb32: no frame gives a black picture");
    }
    // RGB32, 1 x 1.
    {
        static const uint8_t one[4] = { 10, 20, 30, 0 };

        CoopWebcam_Rgb32ToRgb(one, 1, 1, 4, out);
        Check((out[0] == 30) && (out[1] == 20) && (out[2] == 10), "rgb32: 1 x 1");
    }
}

// ---- Frame fitting ----

static void TestFit(void) {
    static uint8_t src[192 * 96 * 3];
    uint8_t out[COOP_AVATAR_BYTES];
    int x, y;
    int ok;

    // 48 x 48: one source pixel per picture pixel, and the mirror flips left and right only.
    for (y = 0; y < 48; y++) {
        for (x = 0; x < 48; x++) {
            uint8_t* p = src + ((size_t) y * 48 + (size_t) x) * 3;

            p[0] = (uint8_t) (x * 5);
            p[1] = (uint8_t) (y * 5);
            p[2] = (uint8_t) ((x + y) * 2);
        }
    }
    CoopWebcam_FitFrame(src, 48, 48, false, out);
    ok = 1;
    for (y = 0; y < 48; y++) {
        for (x = 0; x < 48; x++) {
            const uint8_t* p = src + ((size_t) y * 48 + (size_t) x) * 3;

            if ((out[(y * 48 + x) * 3 + 0] != p[0]) || (out[(y * 48 + x) * 3 + 1] != p[1]) ||
                (out[(y * 48 + x) * 3 + 2] != p[2])) {
                ok = 0;
            }
        }
    }
    Check(ok, "fit: 48 x 48 is one to one without mirror");
    CoopWebcam_FitFrame(src, 48, 48, true, out);
    ok = 1;
    for (y = 0; y < 48; y++) {
        for (x = 0; x < 48; x++) {
            const uint8_t* p = src + ((size_t) y * 48 + (size_t) x) * 3;
            const uint8_t* q = out + ((size_t) y * 48 + (size_t) (47 - x)) * 3;

            if ((q[0] != p[0]) || (q[1] != p[1]) || (q[2] != p[2])) {
                ok = 0;
            }
        }
    }
    Check(ok, "fit: mirror flips left and right");

    // A 144 x 48 picture keeps its centre square: red | green | blue gives all green.
    for (y = 0; y < 48; y++) {
        for (x = 0; x < 144; x++) {
            uint8_t* p = src + ((size_t) y * 144 + (size_t) x) * 3;

            p[0] = (x < 48) ? 255 : 0;
            p[1] = ((x >= 48) && (x < 96)) ? 255 : 0;
            p[2] = (x >= 96) ? 255 : 0;
        }
    }
    CoopWebcam_FitFrame(src, 144, 48, false, out);
    ok = 1;
    for (x = 0; x < COOP_AVATAR_BYTES; x += 3) {
        if ((out[x] != 0) || (out[x + 1] != 255) || (out[x + 2] != 0)) {
            ok = 0;
        }
    }
    Check(ok, "fit: a wide picture is cropped to its centre square");

    // 96 x 96, two source pixels per picture pixel: box average and mirror.
    for (y = 0; y < 96; y++) {
        for (x = 0; x < 96; x++) {
            uint8_t* p = src + ((size_t) y * 96 + (size_t) x) * 3;

            p[0] = (uint8_t) ((x & 1) ? 120 : 100);
            p[1] = (uint8_t) ((y & 1) ? 170 : 150);
            p[2] = (uint8_t) ((x & 1) ? 220 : 200);
        }
    }
    CoopWebcam_FitFrame(src, 96, 96, false, out);
    Check((out[0] == 110) && (out[1] == 160) && (out[2] == 210), "fit: 2 x 2 block averaged");
    for (y = 0; y < 96; y++) {
        for (x = 0; x < 96; x++) {
            uint8_t* p = src + ((size_t) y * 96 + (size_t) x) * 3;

            if (x < 48) {
                p[0] = 0;
                p[1] = 0;
                p[2] = 255;
            } else {
                p[0] = 255;
                p[1] = 0;
                p[2] = 0;
            }
        }
    }
    CoopWebcam_FitFrame(src, 96, 96, false, out);
    Check((out[(0 * 48 + 0) * 3 + 2] == 255) && (out[(0 * 48 + 23) * 3 + 2] == 255) &&
              (out[(47 * 48 + 24) * 3 + 0] == 255) && (out[(47 * 48 + 47) * 3 + 0] == 255),
          "fit: 96 x 96 halves land in columns 0-23 and 24-47");
    CoopWebcam_FitFrame(src, 96, 96, true, out);
    Check((out[(0 * 48 + 0) * 3 + 0] == 255) && (out[(0 * 48 + 47) * 3 + 2] == 255) &&
              (out[1] == 0) && (out[2] == 0),
          "fit: 96 x 96 mirrored swaps the halves");

    // Smaller than the picture: nearest pixel, no empty count.
    for (x = 0; x < 16; x++) {
        src[x * 3 + 0] = 1;
        src[x * 3 + 1] = 2;
        src[x * 3 + 2] = 3;
    }
    CoopWebcam_FitFrame(src, 4, 4, false, out);
    ok = 1;
    for (x = 0; x < COOP_AVATAR_BYTES; x += 3) {
        if ((out[x] != 1) || (out[x + 1] != 2) || (out[x + 2] != 3)) {
            ok = 0;
        }
    }
    Check(ok, "fit: a 4 x 4 picture fills the picture");

    // Empty or missing source: a black picture.
    memset(out, 7, sizeof(out));
    CoopWebcam_FitFrame(NULL, 10, 10, false, out);
    ok = 1;
    for (x = 0; x < COOP_AVATAR_BYTES; x++) {
        if (out[x] != 0) {
            ok = 0;
        }
    }
    Check(ok, "fit: no source gives a black picture");
    memset(out, 7, sizeof(out));
    CoopWebcam_FitFrame(src, 0, 0, false, out);
    Check(out[0] == 0, "fit: zero size gives a black picture");
}

// ---- The module state machine ----

static void TestState(void) {
    uint8_t out[COOP_AVATAR_BYTES];
    uint8_t a[COOP_AVATAR_BYTES];
    uint8_t b[COOP_AVATAR_BYTES];
    uint8_t c[COOP_AVATAR_BYTES];
    uint8_t d[COOP_AVATAR_BYTES];
    uint8_t e[COOP_AVATAR_BYTES];
    uint8_t f[COOP_AVATAR_BYTES];
    uint8_t g[COOP_AVATAR_BYTES];
    uint8_t h[COOP_AVATAR_BYTES];
    int startsBefore;
    int stopsBefore;

    ResetAll();

    // Off: nothing happens.
    memset(out, 0xEE, sizeof(out));
    Check(!CoopWebcam_Update(500, out) && (out[0] == 0xEE), "off: Update false, rgbOut untouched");
    Check(CoopWebcam_Status()[0] == '\0', "off: empty status");
    Check(CoopWebcam_Preview() == NULL, "off: no preview");
    Check((sStartCalls == 0) && (sStopCalls == 0), "off: camera neither opened nor stopped");
    Check(!CoopWebcam_Update(500, NULL), "Update with no output buffer is false");

    // On: opens the default camera once.
    sCvarOn = 1;
    Check(!CoopWebcam_Update(1000, out), "on, no frame yet: Update false");
    Check((sStartCalls == 1) && (strcmp(sStartDevice, "") == 0), "on: opened the system default camera");
    Check(strcmp(CoopWebcam_Status(), "Webcam: Camera A (640 x 480)") == 0, "on: status names the camera and size");
    Check(CoopWebcam_Preview() == NULL, "on, no frame yet: no preview");
    Check(!CoopWebcam_Update(1010, out) && (sStartCalls == 1), "on: not opened twice");

    // The first picture goes out at once; the same picture is not sent again.
    Fill(a, 1, 2, 3);
    CoopWebcam_PushFrame(a);
    Check(CoopWebcam_Update(1020, out) && Same(out, a), "first picture delivered");
    Check((CoopWebcam_Preview() != NULL) && Same(CoopWebcam_Preview(), a), "preview is the first picture");
    CoopWebcam_PushFrame(a);
    Check(!CoopWebcam_Update(1100, out), "same picture not delivered again");

    // A changed picture waits for the rate limit (4 fps = 250 ms); the preview is current at once.
    Fill(b, 10, 20, 30);
    CoopWebcam_PushFrame(b);
    Check(!CoopWebcam_Update(1200, out), "changed picture held by the rate limit");
    Check((CoopWebcam_Preview() != NULL) && Same(CoopWebcam_Preview(), b), "preview follows the newest frame");
    Check(!CoopWebcam_Update(1269, out), "4 fps: 249 ms is not enough");
    Check(CoopWebcam_Update(1270, out) && Same(out, b), "4 fps: 250 ms delivers");

    // FPS bounds: 10 fps = 100 ms; 0 clamps to 1 fps = 1000 ms; 100 clamps to 10 fps = 100 ms.
    sCvarFps = 10;
    Fill(c, 40, 50, 60);
    CoopWebcam_PushFrame(c);
    Check(!CoopWebcam_Update(1360, out), "10 fps: 90 ms held");
    Check(CoopWebcam_Update(1370, out) && Same(out, c), "10 fps: 100 ms delivers");
    sCvarFps = 0;
    Fill(d, 70, 80, 90);
    CoopWebcam_PushFrame(d);
    Check(!CoopWebcam_Update(2360, out), "fps 0 clamps to 1: 990 ms held");
    Check(CoopWebcam_Update(2370, out) && Same(out, d), "fps 0 clamps to 1: 1000 ms delivers");
    sCvarFps = 100;
    Fill(e, 5, 6, 7);
    CoopWebcam_PushFrame(e);
    Check(!CoopWebcam_Update(2420, out), "fps 100 clamps to 10: 50 ms held");
    Check(CoopWebcam_Update(2470, out) && Same(out, e), "fps 100 clamps to 10: 100 ms delivers");

    // Another camera: the old one closes, the new one opens, the old picture is forgotten.
    sCvarFps = COOP_WEBCAM_FPS_DEFAULT;
    Fill(f, 9, 8, 7);
    CoopWebcam_PushFrame(f);
    snprintf(sCvarDevice, sizeof(sCvarDevice), "Camera B");
    snprintf(sStartName, sizeof(sStartName), "Camera B");
    startsBefore = sStartCalls;
    stopsBefore = sStopCalls;
    Check(!CoopWebcam_Update(2500, out), "device change: no picture from the new camera yet");
    Check(sStopCalls == stopsBefore + 1, "device change: old camera closed");
    Check((sStartCalls == startsBefore + 1) && (strcmp(sStartDevice, "Camera B") == 0),
          "device change: new camera opened by name");
    Check(strcmp(CoopWebcam_Status(), "Webcam: Camera B (640 x 480)") == 0, "device change: status names the new camera");
    Check(CoopWebcam_Preview() == NULL, "device change: old picture forgotten");
    Fill(g, 11, 22, 33);
    CoopWebcam_PushFrame(g);
    Check(CoopWebcam_Update(2510, out) && Same(out, g), "device change: new camera picture delivered");

    // Untick: closes the camera and clears the status and preview; tick: opens again.
    sCvarOn = 0;
    stopsBefore = sStopCalls;
    Check(!CoopWebcam_Update(2600, out), "untick: Update false");
    Check(sStopCalls == stopsBefore + 1, "untick: camera closed");
    Check((CoopWebcam_Status()[0] == '\0') && (CoopWebcam_Preview() == NULL), "untick: status and preview cleared");
    Check(!CoopWebcam_Update(2610, out) && (sStopCalls == stopsBefore + 1), "off: stays closed");
    sCvarOn = 1;
    startsBefore = sStartCalls;
    Check(!CoopWebcam_Update(2620, out) && (sStartCalls == startsBefore + 1), "tick again: camera opened again");
    Check(strcmp(CoopWebcam_Status(), "Webcam: Camera B (640 x 480)") == 0, "tick again: status names the camera");

    // A camera that fails to open: one try, the reason is the status, no retry every tick; off and on tries again.
    ResetAll();
    sCvarOn = 1;
    sStartOk = 0;
    snprintf(sStartErr, sizeof(sStartErr), "No webcam found. Connect a webcam and try again.");
    Check(!CoopWebcam_Update(3000, out), "failed start: Update false");
    Check(strcmp(CoopWebcam_Status(), "No webcam found. Connect a webcam and try again.") == 0,
          "failed start: status is the reason");
    Check(sStartCalls == 1, "failed start: one try");
    Check(!CoopWebcam_Update(3010, out) && !CoopWebcam_Update(4000, out) && (sStartCalls == 1),
          "failed start: no retry every tick");

    // Another camera after a failed start opens at once, without ticking off and on.
    sStartOk = 1;
    snprintf(sStartName, sizeof(sStartName), "Camera B");
    snprintf(sCvarDevice, sizeof(sCvarDevice), "Camera B");
    startsBefore = sStartCalls;
    Check(!CoopWebcam_Update(4010, out) && (sStartCalls == startsBefore + 1), "failed start, new device: tried at once");
    Check((strcmp(sStartDevice, "Camera B") == 0) && (strcmp(CoopWebcam_Status(), "Webcam: Camera B (640 x 480)") == 0),
          "failed start, new device: open and named");
    Check(CoopWebcam_Preview() == NULL, "failed start, new device: no preview before a frame");

    sCvarOn = 0;
    Check(!CoopWebcam_Update(4020, out) && (CoopWebcam_Status()[0] == '\0'), "untick clears the failed status");
    sCvarOn = 1;
    sStartOk = 1;
    snprintf(sStartName, sizeof(sStartName), "Camera A");
    Check(!CoopWebcam_Update(4030, out) && (sStartCalls == startsBefore + 2), "tick again tries again");
    Check(strcmp(CoopWebcam_Status(), "Webcam: Camera A (640 x 480)") == 0, "tick again: camera open");

    // A camera that fails without a message gets a plain line.
    ResetAll();
    sCvarOn = 1;
    sStartOk = 0;
    Check(!CoopWebcam_Update(3000, out) && (strcmp(CoopWebcam_Status(), "Could not open the webcam.") == 0),
          "failed start with no message: plain status");

    // A camera lost in play: the status says why, one cleanup, no retry until off and on.
    ResetAll();
    sCvarOn = 1;
    CoopWebcam_Update(4000, out);
    Fill(a, 1, 1, 1);
    CoopWebcam_PushFrame(a);
    Check(CoopWebcam_Update(4010, out) && Same(out, a), "picture before the loss");
    CoopWebcam_CaptureStopped("The webcam was disconnected or stopped.");
    stopsBefore = sStopCalls;
    Check(!CoopWebcam_Update(4020, out), "lost camera: Update false");
    Check(strcmp(CoopWebcam_Status(), "Webcam stopped: The webcam was disconnected or stopped.") == 0,
          "lost camera: status says why");
    Check(sStopCalls == stopsBefore + 1, "lost camera: closed once");
    Check(CoopWebcam_Preview() == NULL, "lost camera: picture forgotten");
    startsBefore = sStartCalls;
    Check(!CoopWebcam_Update(4030, out) && !CoopWebcam_Update(5000, out), "lost camera: no retry");
    Check((sStartCalls == startsBefore) && (sStopCalls == stopsBefore + 1), "lost camera: stays closed");

    // Another camera after a lost camera opens at once, without ticking off and on.
    snprintf(sStartName, sizeof(sStartName), "Camera B");
    snprintf(sCvarDevice, sizeof(sCvarDevice), "Camera B");
    Check(!CoopWebcam_Update(5010, out) && (sStartCalls == startsBefore + 1), "lost camera, new device: tried at once");
    Check((strcmp(sStartDevice, "Camera B") == 0) && (strcmp(CoopWebcam_Status(), "Webcam: Camera B (640 x 480)") == 0),
          "lost camera, new device: open and named");
    Check((sStopCalls == stopsBefore + 1) && (CoopWebcam_Preview() == NULL),
          "lost camera, new device: nothing to close, no stale preview");
    Fill(h, 44, 55, 66);
    CoopWebcam_PushFrame(h);
    Check(CoopWebcam_Update(5015, out) && Same(out, h), "lost camera, new device: its picture is delivered");

    sCvarOn = 0;
    CoopWebcam_Update(5020, out);
    sCvarOn = 1;
    Check(!CoopWebcam_Update(5030, out) && (sStartCalls == startsBefore + 2), "lost camera: off and on opens it again");
    Check(CoopWebcam_Preview() == NULL, "lost camera: no preview before a new frame");

    // Shutdown closes the camera and clears everything.
    stopsBefore = sStopCalls;
    CoopWebcam_Shutdown();
    Check(sStopCalls == stopsBefore + 1, "shutdown closes the camera");
    Check((CoopWebcam_Status()[0] == '\0') && (CoopWebcam_Preview() == NULL), "shutdown clears status and preview");
    sCvarOn = 0;
    Check(!CoopWebcam_Update(6000, out) && (sStartCalls == startsBefore + 2), "after shutdown with the option off: stays off");

    // Camera list.
    Check(CoopWebcam_DeviceCount() == 2, "device count");
    Check((strcmp(CoopWebcam_DeviceName(0), "Camera A") == 0) && (strcmp(CoopWebcam_DeviceName(1), "Camera B") == 0),
          "device names");
    Check((CoopWebcam_DeviceName(-1) == NULL) && (CoopWebcam_DeviceName(2) == NULL),
          "device index out of range is NULL");
}

int main(void) {
    TestConvert();
    TestFit();
    TestState();
    if (sFails != 0) {
        printf("FAIL %d of %d checks failed\n", sFails, sChecks);
        return 1;
    }
    printf("PASS %d checks, 0 failed\n", sChecks);
    return 0;
}
