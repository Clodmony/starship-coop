// Windows webcam capture for the webcam picture (webcam.h, webcam_capture.h): Media Foundation lists the cameras,
// opens the chosen one, and a worker thread reads frames, converts them to RGB24 (NV12 or RGB32) and hands each
// picture fitted to 48 x 48 (CoopWebcam_FitFrame, mirrored) to CoopWebcam_PushFrame. Only built on Windows; other
// systems use webcam_capture_stub.c.
//
// No SDK is needed beyond the Windows SDK: mf, mfplat, mfreadwrite, mfuuid and ole32 are system libraries.

#include "webcam_capture.h"

#if defined(_WIN32)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

#include "webcam.h"

#pragma comment(lib, "mf.lib") // MFEnumDeviceSources
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "ole32.lib")

namespace {

constexpr int kMaxDevices = 8;
constexpr DWORD kDeviceCacheMs = 1000;
constexpr int kMaxSide = 4096;

void Fail(char* err, size_t errCap, const char* text) {
    if ((err != NULL) && (errCap > 0)) {
        snprintf(err, errCap, "%s", text);
    }
}

// UTF-16 to UTF-8, cut to fit. Empty on failure.
void WideToUtf8(const wchar_t* wide, char* out, size_t cap) {
    if ((out == NULL) || (cap == 0)) {
        return;
    }
    out[0] = '\0';
    if (wide == NULL) {
        return;
    }
    if (WideCharToMultiByte(CP_UTF8, 0, wide, -1, out, (int) cap, NULL, NULL) <= 0) {
        out[0] = '\0';
    }
    out[cap - 1] = '\0';
}

struct ComScope {
    bool uninit;
    ComScope() : uninit(false) {
        if (SUCCEEDED(CoInitializeEx(NULL, COINIT_MULTITHREADED))) {
            uninit = true;
        }
    }
    ~ComScope() {
        if (uninit) {
            CoUninitialize();
        }
    }
};

// One MFStartup/MFShutdown pair (the calls are reference counted, so every caller pairs them).
struct MfScope {
    bool ok;
    MfScope() : ok(SUCCEEDED(MFStartup(MF_VERSION))) {
    }
    ~MfScope() {
        if (ok) {
            MFShutdown();
        }
    }
};

// ---- Cameras the system reports ----

struct CameraList {
    int count;
    char names[kMaxDevices][128];
    IMFActivate* actives[kMaxDevices];
    CameraList() : count(0) {
        for (int i = 0; i < kMaxDevices; i++) {
            names[i][0] = '\0';
            actives[i] = NULL;
        }
    }
};

void ReleaseList(CameraList* list) {
    for (int i = 0; i < kMaxDevices; i++) {
        if (list->actives[i] != NULL) {
            list->actives[i]->Release();
            list->actives[i] = NULL;
        }
        list->names[i][0] = '\0';
    }
    list->count = 0;
}

// Lists the cameras; false when they could not be listed (the list is empty then too). Each kept activate is owned
// by the list from here on.
bool Enumerate(CameraList* list) {
    IMFAttributes* attrs = NULL;
    IMFActivate** devices = NULL;
    UINT32 count = 0;
    UINT32 i;
    bool listed = false;

    ReleaseList(list);
    if (FAILED(MFCreateAttributes(&attrs, 1))) {
        return false;
    }
    if (SUCCEEDED(attrs->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID)) &&
        SUCCEEDED(MFEnumDeviceSources(attrs, &devices, &count))) {
        listed = true;
        for (i = 0; i < count; i++) {
            WCHAR* wide = NULL;
            UINT32 wideLen = 0;

            if (devices[i] == NULL) {
                continue;
            }
            if (list->count >= kMaxDevices) {
                devices[i]->Release();
                devices[i] = NULL;
                continue;
            }
            if (SUCCEEDED(devices[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &wide, &wideLen))) {
                WideToUtf8(wide, list->names[list->count], sizeof(list->names[list->count]));
                CoTaskMemFree(wide);
            }
            if (list->names[list->count][0] == '\0') {
                snprintf(list->names[list->count], sizeof(list->names[list->count]), "Camera %d", list->count + 1);
            }
            list->actives[list->count] = devices[i];
            devices[i] = NULL; // kept in the list
            list->count++;
        }
    }
    if (devices != NULL) {
        for (i = 0; i < count; i++) {
            if (devices[i] != NULL) {
                devices[i]->Release();
            }
        }
        CoTaskMemFree(devices);
    }
    attrs->Release();
    return listed;
}

std::mutex sDeviceMutex;
CameraList sDeviceList;
bool sDeviceValid;
ULONGLONG sDeviceAt;

void RefreshDevices(void) {
    ULONGLONG now = GetTickCount64();
    std::lock_guard<std::mutex> lock(sDeviceMutex);

    if (sDeviceValid && ((now - sDeviceAt) < kDeviceCacheMs)) {
        return;
    }
    {
        ComScope com;
        MfScope mf;

        if (mf.ok) {
            Enumerate(&sDeviceList);
        } else {
            ReleaseList(&sDeviceList);
        }
    }
    sDeviceValid = true;
    sDeviceAt = now;
}

// ---- Frame conversion ----

// One sample into RGB24 (top-down, width x height x 3) with the pure converters in webcam.c. NV12 is top-down with
// a positive pitch (the layout Media Foundation gives it); RGB32 keeps its sign (positive bottom-up, the Media
// Foundation default, negative top-down). A sample too short for its size is refused instead of read past its end.
bool ConvertSample(IMFSample* sample, bool nv12, int width, int height, LONG stride, std::vector<uint8_t>* rgbOut) {
    IMFMediaBuffer* buffer = NULL;
    IMF2DBuffer* buffer2d = NULL;
    BYTE* data = NULL;
    LONG pitch = stride;
    bool locked2d = false;
    bool locked = false;
    bool haveLength = false;
    DWORD length = 0;
    const uint8_t* src;
    bool ok = true;

    rgbOut->resize((size_t) width * (size_t) height * 3);
    if (FAILED(sample->ConvertToContiguousBuffer(&buffer)) || (buffer == NULL)) {
        return false;
    }
    if (SUCCEEDED(buffer->QueryInterface(IID_PPV_ARGS(&buffer2d))) && (buffer2d != NULL)) {
        if (SUCCEEDED(buffer2d->Lock2D(&data, &pitch))) {
            locked2d = true;
            haveLength = SUCCEEDED(buffer2d->GetContiguousLength(&length));
        } else {
            buffer2d->Release();
            buffer2d = NULL;
        }
    }
    if (!locked2d) {
        BYTE* raw = NULL;

        if (FAILED(buffer->Lock(&raw, NULL, &length))) {
            buffer->Release();
            return false;
        }
        data = raw;
        pitch = stride;
        locked = true;
        haveLength = true;
    }
    src = data;
    if (nv12) {
        const size_t need = (size_t) pitch * (size_t) height * 3 / 2;

        if ((pitch < (LONG) width) || (haveLength && ((size_t) length < need))) {
            ok = false;
        } else {
            CoopWebcam_Nv12ToRgb(src, width, height, (int) pitch, rgbOut->data());
        }
    } else {
        LONG step;

        if (pitch == 0) {
            pitch = (LONG) width * 4;
        }
        step = (pitch > 0) ? pitch : -pitch;
        if ((step < (LONG) width * 4) || (haveLength && ((size_t) length < (size_t) step * (size_t) height))) {
            ok = false;
        } else {
            CoopWebcam_Rgb32ToRgb(src, width, height, (int) pitch, rgbOut->data());
        }
    }
    if (locked2d) {
        buffer2d->Unlock2D();
        buffer2d->Release();
    } else if (locked) {
        buffer->Unlock();
    }
    buffer->Release();
    return ok;
}

// ---- Capture thread ----

struct ThreadArgs {
    IMFSourceReader* reader;
    bool nv12;
    int width; // even: NV12 chroma is shared by pixel pairs
    int height;
    LONG stride;
    std::atomic<bool>* stop;
};

void CaptureThread(ThreadArgs args) {
    std::vector<uint8_t> rgb;
    std::vector<uint8_t> frame(COOP_AVATAR_BYTES);
    const char* reason = NULL;

    const bool com = SUCCEEDED(CoInitializeEx(NULL, COINIT_MULTITHREADED));

    while (!args.stop->load()) {
        DWORD streamIndex = 0;
        DWORD flags = 0;
        LONGLONG timestamp = 0;
        IMFSample* sample = NULL;
        // Blocks until the camera sends a frame (about 30 a second), the device fails, or the stream ends. The
        // output type is fixed by SetCurrentMediaType, so no type change is expected here.
        HRESULT hr = args.reader->ReadSample((DWORD) MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &streamIndex, &flags,
                                             &timestamp, &sample);

        if (args.stop->load()) {
            if (sample != NULL) {
                sample->Release();
            }
            break;
        }
        if (FAILED(hr)) {
            reason = "The webcam was disconnected or stopped.";
            break;
        }
        if ((flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0) {
            reason = "The webcam stopped sending pictures.";
            break;
        }
        if (sample != NULL) {
            if (ConvertSample(sample, args.nv12, args.width, args.height, args.stride, &rgb)) {
                CoopWebcam_FitFrame(rgb.data(), args.width, args.height, true, frame.data());
                CoopWebcam_PushFrame(frame.data());
            }
            sample->Release();
        }
    }
    if (com) {
        CoUninitialize();
    }
    if (!args.stop->load()) {
        CoopWebcam_CaptureStopped((reason != NULL) ? reason : "The webcam stopped.");
    }
}

// ---- The one open camera ----

struct CaptureState {
    std::thread thread;
    IMFSourceReader* reader;
    IMFMediaSource* source;
    std::atomic<bool> stop;
    bool mfStarted; // one Media Foundation reference is held from Start until StopLocked
    CaptureState() : reader(NULL), source(NULL), stop(false), mfStarted(false) {
    }
};

CaptureState sCapture;
std::mutex sCaptureMutex;

void StopLocked(void) {
    if (sCapture.thread.joinable()) {
        sCapture.stop.store(true);
        sCapture.thread.join(); // the pending ReadSample returns with the next frame or error
    }
    if (sCapture.reader != NULL) {
        sCapture.reader->Release();
        sCapture.reader = NULL;
    }
    if (sCapture.source != NULL) {
        sCapture.source->Release();
        sCapture.source = NULL;
    }
    if (sCapture.mfStarted) {
        MFShutdown(); // paired with the MFStartup in CoopWebcamCapture_Start, after all objects are released
        sCapture.mfStarted = false;
    }
    sCapture.stop.store(false);
}

} // namespace

int32_t CoopWebcamCapture_DeviceCount(void) {
    int32_t count;

    RefreshDevices();
    std::lock_guard<std::mutex> lock(sDeviceMutex);
    count = (int32_t) sDeviceList.count;
    return count;
}

const char* CoopWebcamCapture_DeviceName(int32_t index) {
    const char* name = NULL;

    RefreshDevices();
    std::lock_guard<std::mutex> lock(sDeviceMutex);
    if ((index >= 0) && (index < sDeviceList.count)) {
        name = sDeviceList.names[index];
    }
    return name;
}

bool CoopWebcamCapture_Start(const char* device, char* nameOut, size_t nameCap, int* widthOut, int* heightOut,
                             char* err, size_t errCap) {
    CameraList list;
    int chosen = -1;
    HRESULT hr;
    IMFSourceReader* reader = NULL;
    IMFMediaSource* source = NULL;
    IMFMediaType* type = NULL;
    IMFMediaType* current = NULL;
    IMFAttributes* readerAttrs = NULL;
    UINT32 width = 0;
    UINT32 height = 0;
    UINT32 rawStride = 0;
    LONG stride = 0;
    bool nv12 = true;
    bool ok = false;

    std::lock_guard<std::mutex> lock(sCaptureMutex);
    StopLocked();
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
        err[0] = '\0';
    }
    if (device == NULL) {
        device = "";
    }
    // One Media Foundation reference for the whole camera session: taken here and given back in StopLocked, after the
    // capture thread, the reader and the source are gone.
    if (FAILED(MFStartup(MF_VERSION))) {
        Fail(err, errCap, "Could not look for webcams.");
        return false;
    }
    sCapture.mfStarted = true;
    {
        ComScope com;

        if (!Enumerate(&list) || (list.count == 0)) {
            Fail(err, errCap, "No webcam found. Connect a webcam and try again.");
            goto done;
        }
        if (device[0] != '\0') {
            for (int i = 0; i < list.count; i++) {
                if (_stricmp(list.names[i], device) == 0) {
                    chosen = i;
                    break;
                }
            }
        }
        if (chosen < 0) {
            chosen = 0; // the system default camera is the first one Media Foundation lists
        }
        hr = list.actives[chosen]->ActivateObject(IID_PPV_ARGS(&source));
        if (FAILED(hr) || (source == NULL)) {
            Fail(err, errCap,
                 "Could not open the webcam. Close other apps that use it, and check Windows camera privacy settings.");
            goto done;
        }
        if (FAILED(MFCreateAttributes(&readerAttrs, 1)) ||
            FAILED(readerAttrs->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE)) ||
            FAILED(MFCreateSourceReaderFromMediaSource(source, readerAttrs, &reader))) {
            Fail(err, errCap, "Could not open the webcam.");
            goto done;
        }
        // NV12 first (every camera gives YUV; the source reader converts when the camera sends another format),
        // RGB32 when the camera or its driver cannot convert to NV12.
        if (FAILED(MFCreateMediaType(&type))) {
            Fail(err, errCap, "The webcam did not give a video format the game can read.");
            goto done;
        }
        type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
        hr = reader->SetCurrentMediaType((DWORD) MF_SOURCE_READER_FIRST_VIDEO_STREAM, NULL, type);
        type->Release();
        type = NULL;
        if (FAILED(hr)) {
            nv12 = false;
            if (FAILED(MFCreateMediaType(&type))) {
                Fail(err, errCap, "The webcam did not give a video format the game can read.");
                goto done;
            }
            type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
            type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
            hr = reader->SetCurrentMediaType((DWORD) MF_SOURCE_READER_FIRST_VIDEO_STREAM, NULL, type);
            type->Release();
            type = NULL;
            if (FAILED(hr)) {
                Fail(err, errCap, "The webcam did not give a video format the game can read.");
                goto done;
            }
        }
        if (FAILED(reader->GetCurrentMediaType((DWORD) MF_SOURCE_READER_FIRST_VIDEO_STREAM, &current)) ||
            (current == NULL) || FAILED(MFGetAttributeSize(current, MF_MT_FRAME_SIZE, &width, &height)) ||
            (width < 2) || (height < 2) || (width > (UINT32) kMaxSide) || (height > (UINT32) kMaxSide)) {
            Fail(err, errCap, "The webcam gave a picture size the game cannot read.");
            goto done;
        }
        if (SUCCEEDED(current->GetUINT32(MF_MT_DEFAULT_STRIDE, &rawStride))) {
            stride = (LONG) rawStride;
        } else {
            stride = nv12 ? (LONG) width : (LONG) (width * 4);
        }
        {
            ThreadArgs args;
            args.reader = reader;
            args.nv12 = nv12;
            args.width = (int) (width & ~1u);
            args.height = (int) (height & ~1u);
            args.stride = stride;
            args.stop = &sCapture.stop;

            sCapture.reader = reader;
            sCapture.source = source;
            sCapture.stop.store(false);
            try {
                sCapture.thread = std::thread(CaptureThread, args);
            } catch (...) {
                sCapture.reader = NULL; // the local pointers still own these; done: releases them
                sCapture.source = NULL;
                Fail(err, errCap, "Could not start the webcam reader thread.");
                goto done;
            }
            reader = NULL; // owned by sCapture now
            source = NULL;
        }
        if ((nameOut != NULL) && (nameCap > 0)) {
            snprintf(nameOut, nameCap, "%s", list.names[chosen]);
        }
        if (widthOut != NULL) {
            *widthOut = (int) width;
        }
        if (heightOut != NULL) {
            *heightOut = (int) height;
        }
        ok = true;
    }
done:
    if (type != NULL) {
        type->Release();
    }
    if (current != NULL) {
        current->Release();
    }
    if (readerAttrs != NULL) {
        readerAttrs->Release();
    }
    if (reader != NULL) {
        reader->Release();
    }
    if (source != NULL) {
        source->Release();
    }
    ReleaseList(&list);
    if (!ok) {
        StopLocked();
    }
    return ok;
}

void CoopWebcamCapture_Stop(void) {
    std::lock_guard<std::mutex> lock(sCaptureMutex);

    StopLocked();
}

#endif
