#pragma once

// Minimal SDL stand-ins for voice_entry_test.c: enough for voice.c to compile and run without a real audio device.

#include <stddef.h>
#include <stdint.h>

typedef uint8_t Uint8;
typedef uint32_t Uint32;
typedef uint64_t Uint64;
typedef int32_t SDL_AudioDeviceID;
typedef struct SDL_AudioStream SDL_AudioStream;

typedef struct {
    int freq;
    uint16_t format;
    uint8_t channels;
    uint16_t samples;
} SDL_AudioSpec;

#define AUDIO_S16SYS 0x8010
#define SDL_AUDIO_BITSIZE(x) 16
#define SDL_INIT_AUDIO 0x00000010u
#define SDL_INIT_VIDEO 0x00000020u
#define SDL_INIT_EVENTS 0x00004000u
#define SDL_AUDIO_ALLOW_FREQUENCY_CHANGE 0x00000001u
#define SDL_AUDIO_ALLOW_FORMAT_CHANGE 0x00000002u
#define SDL_AUDIO_ALLOW_CHANNELS_CHANGE 0x00000004u

typedef int SDL_Scancode;
#define SDL_SCANCODE_UNKNOWN 0
#define SDL_SCANCODE_1 4

#define SDL_zero(x) memset(&(x), 0, sizeof(x))

Uint32 SDL_WasInit(Uint32 flags);
int SDL_InitSubSystem(Uint32 flags);
const Uint8* SDL_GetKeyboardState(int* numkeys);
SDL_Scancode SDL_GetScancodeFromName(const char* name);
Uint32 SDL_GetTicks(void);
SDL_AudioDeviceID SDL_OpenAudioDevice(const char* name, int iscapture, const SDL_AudioSpec* desired,
                                      SDL_AudioSpec* obtained, int allowed_changes);
void SDL_PauseAudioDevice(SDL_AudioDeviceID dev, int pause_on);
void SDL_CloseAudioDevice(SDL_AudioDeviceID dev);
Uint32 SDL_GetQueuedAudioSize(SDL_AudioDeviceID dev);
Uint32 SDL_DequeueAudio(SDL_AudioDeviceID dev, void* data, Uint32 len);
int SDL_QueueAudio(SDL_AudioDeviceID dev, const void* data, Uint32 len);
SDL_AudioStream* SDL_NewAudioStream(uint16_t src_format, uint8_t src_channels, int src_rate, uint16_t dst_format,
                                    uint8_t dst_channels, int dst_rate);
void SDL_FreeAudioStream(SDL_AudioStream* stream);
int SDL_AudioStreamPut(SDL_AudioStream* stream, const void* buf, int len);
int SDL_AudioStreamAvailable(SDL_AudioStream* stream);
int SDL_AudioStreamGet(SDL_AudioStream* stream, void* buf, int len);
int SDL_GetNumAudioDevices(int iscapture);
const char* SDL_GetAudioDeviceName(int index, int iscapture);

void FakeSdl_Reset(void);
void FakeSdl_SetKey(int scancode, int down);
void FakeSdl_SetTicks(Uint32 ticks);
void FakeSdl_ClearMic(void);
void FakeSdl_FeedLoudFrame(void);
void FakeSdl_FeedQuietFrame(void);
void FakeSdl_FeedTone(float amp, float hz);
void FakeSdl_FeedFrames(int frames, float amp, float hz);
void FakeSdl_ClearPlayback(void);
Uint32 FakeSdl_PlaybackSize(void);
const uint8_t* FakeSdl_PlaybackData(void);
int FakeSdl_DeviceIsOpen(int capture);
const char* FakeSdl_OpenedName(int capture);
