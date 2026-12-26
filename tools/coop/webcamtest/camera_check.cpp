// Real-camera smoke test for the webcam picture (webcam.h, webcam_capture_win.cpp): lists the cameras, opens the
// default one through the same code the game uses, lets it deliver pictures for about 3 seconds and checks that
// frames arrive and the preview appears. No image is saved or shown; it prints only counts, the mean colour and the
// brightness range. Windows only, needs a connected webcam (the camera light comes on for the run).
//
//   cmake --build build/x64 --config Release --target coop_webcam_camera_test
//   build/x64/coop-menu-test/Release/coop_webcam_camera_test.exe
//
// Not part of the automated tests (needs real hardware).

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <windows.h>

extern "C" {
#include "port/coop/game/webcam.h"
}

// The module reads its options from CVars; the game's config is not loaded here (vfakes header for webcam.c).
static int sCvarOn = 1;
static int sCvarFps = COOP_WEBCAM_FPS_DEFAULT;
static char sCvarDevice[COOP_WEBCAM_DEVICE_NAME] = "";

extern "C" int CVarGetInteger(const char* name, int defaultValue) {
    if (std::strcmp(name, "gCoopWebcam") == 0) {
        return sCvarOn;
    }
    if (std::strcmp(name, "gCoopWebcamFps") == 0) {
        return sCvarFps;
    }
    return defaultValue;
}

extern "C" const char* CVarGetString(const char* name, const char* defaultValue) {
    if (std::strcmp(name, "gCoopWebcamDevice") == 0) {
        return sCvarDevice;
    }
    return defaultValue;
}

extern "C" void CVarSetInteger(const char* name, int value) {
    (void) name;
    (void) value;
}

static uint32_t Hash(const uint8_t* data, size_t len) {
    uint32_t h = 2166136261u;

    for (size_t i = 0; i < len; i++) {
        h ^= data[i];
        h *= 16777619u;
    }
    return h;
}

int main(void) {
    uint8_t rgb[COOP_AVATAR_BYTES];
    char camera[128] = "";
    int32_t count = CoopWebcam_DeviceCount();
    ULONGLONG start;
    ULONGLONG firstAt = 0;
    int deliveries = 0;
    int changes = 0;
    uint32_t lastHash = 0;
    unsigned long long sumR = 0, sumG = 0, sumB = 0;
    int minLuma = 255, maxLuma = 0, bright = 0;
    bool got = false;
    bool previewSeen = false;
    bool statusOk;

    std::printf("cameras: %d\n", (int) count);
    for (int32_t i = 0; i < count; i++) {
        std::printf("  [%d] %s\n", (int) i, CoopWebcam_DeviceName(i));
    }
    if (count <= 0) {
        std::printf("FAIL no camera listed; connect a webcam and run again\n");
        return 1;
    }
    std::snprintf(camera, sizeof(camera), "%s", CoopWebcam_DeviceName(0));

    start = GetTickCount64();
    while ((GetTickCount64() - start) < 3000) {
        if (CoopWebcam_Update((uint32_t) GetTickCount64(), rgb)) {
            uint32_t h = Hash(rgb, COOP_AVATAR_BYTES);

            if (!got) {
                got = true;
                firstAt = GetTickCount64() - start;
                for (int i = 0; i < COOP_AVATAR_SIZE * COOP_AVATAR_SIZE; i++) {
                    int r = rgb[i * 3 + 0];
                    int g = rgb[i * 3 + 1];
                    int b = rgb[i * 3 + 2];
                    int luma = (r * 30 + g * 59 + b * 11) / 100;

                    sumR += (unsigned) r;
                    sumG += (unsigned) g;
                    sumB += (unsigned) b;
                    if (luma < minLuma) {
                        minLuma = luma;
                    }
                    if (luma > maxLuma) {
                        maxLuma = luma;
                    }
                    if (luma > 64) {
                        bright++;
                    }
                }
            }
            if ((deliveries == 0) || (h != lastHash)) {
                changes++;
            }
            lastHash = h;
            deliveries++;
        }
        if (CoopWebcam_Preview() != NULL) {
            previewSeen = true;
        }
        Sleep(15);
    }
    statusOk = std::strncmp(CoopWebcam_Status(), "Webcam: ", 8) == 0;
    std::printf("status: %s\n", CoopWebcam_Status());
    std::printf("pictures delivered in 3 s: %d (first after %llu ms, %d of them changed), preview: %s\n", deliveries,
                firstAt, changes, previewSeen ? "yes" : "no");
    if (got) {
        const unsigned pixels = COOP_AVATAR_SIZE * COOP_AVATAR_SIZE;

        std::printf("first picture mean RGB: %llu %llu %llu; luma %d to %d; %d of %u pixels brighter than 64\n",
                    sumR / pixels, sumG / pixels, sumB / pixels, minLuma, maxLuma, bright, pixels);
    }
    {
        ULONGLONG stopStart = GetTickCount64();

        CoopWebcam_Shutdown();
        std::printf("shutdown took %llu ms\n", GetTickCount64() - stopStart);
    }
    if (!statusOk || !got || (deliveries < 1) || !previewSeen) {
        std::printf("FAIL the camera did not deliver a picture; see the status line above\n");
        return 1;
    }
    std::printf("PASS camera %s: %d pictures in 3 s, first after %llu ms, preview shown, shutdown clean\n", camera,
                deliveries, firstAt);
    return 0;
}
