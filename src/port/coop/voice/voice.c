#ifdef USE_NETWORKING

#include "voice.h"

#include <SDL2/SDL.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "public/bridge/consolevariablebridge.h"

#include "global.h"
#include "port/coop/game/key_state.h"
#include "port/coop/game/players.h"
#include "port/coop/net/protocol.h"
#include "port/coop/net/transport.h"
#include "voice_filter.h"
#include "voice_protocol.h"
#include "voice_route.h"

_Static_assert(COOP_AVATAR_PLAYERS >= 4, "voice supports the four player slots of a session");

#define VOICE_MAX_INPUTS 16
#define VOICE_MAX_OUTPUTS 16
#define VOICE_INPUT_NAME 256
#define VOICE_BEEP_MS 40
#define VOICE_BEEP_SAMPLES (COOP_VOICE_RATE * VOICE_BEEP_MS / 1000)
#define VOICE_BEEP_VOLUME 30
#define VOICE_BEEP_SENDER_OPEN 1200
#define VOICE_BEEP_SENDER_CLOSE 800
#define VOICE_BEEP_TARGET_OPEN 1500
#define VOICE_BEEP_TARGET_CLOSE 700
#define VOICE_PRIVATE_ENABLE_DEFAULT 1
#define VOICE_PRIVATE_VOLUME_DEFAULT 100
// Monitor frames are buffered for 640 ms so a slow game update or a burst of capture chunks never drops speech.
#define VOICE_MON_QUEUE_FRAMES 32
#define VOICE_MON_VOLUME_DEFAULT 100
// The playback queue is topped up to this many 20 ms frames on every update, up to the catch-up limit at once.
#define VOICE_PLAY_TARGET_FRAMES 4
#define VOICE_PLAY_MAX_CATCHUP 8
// Meter and gate display: peak near full scale is clipping; the meter falls smoothly between updates.
#define VOICE_CLIP_PEAK 32000
#define VOICE_CLIP_HOLD_MS 1000
#define VOICE_METER_DECAY 0.80f
#define VOICE_TEST_TONE_FRAMES 25
#define VOICE_TEST_TONE_HZ 660.0f
#define VOICE_RECORD_FRAMES (COOP_VOICE_RATE / COOP_VOICE_FRAME_SAMPLES)
#define VOICE_RECORD_SAMPLES (VOICE_RECORD_FRAMES * COOP_VOICE_FRAME_SAMPLES)

// One received voice stream (team or private): its jitter buffer, radio filter and last-heard time. Team and private
// use the same helpers; only their gain (distance vs private volume) and speaking marker differ.
typedef struct {
    CoopVoiceJitter jitter;
    CoopVoiceRadio radio;
    bool heard;
    uint32_t lastHeard;
} CoopVoiceStream;

static bool sOpen;
static SDL_AudioDeviceID sCapture;
static SDL_AudioDeviceID sPlayback;
static SDL_AudioStream* sCaptureStream; // device format -> 16 kHz mono S16
static SDL_AudioStream* sPlaybackStream; // 16 kHz mono S16 -> device format
static Uint32 sPlaybackFrameBytes; // one 20 ms frame in the playback device's format
static char sStatus[192];
static uint32_t sRetryMs;
static CoopVoiceSequence sSeq;
static int16_t sCapBuf[COOP_VOICE_FRAME_SAMPLES];
static int sCapFill;
static int sGateHold; // extra frames sent after the silence gate opens
static bool sVoiceOn; // voice chat is enabled and a session exists (monitor alone does not send or play peer voice)
static int16_t sMonBuf[COOP_VOICE_FRAME_SAMPLES];
static int sMonFill;
static int16_t sMonQueue[VOICE_MON_QUEUE_FRAMES][COOP_VOICE_FRAME_SAMPLES];
static int sMonHead;
static int sMonCount;
static CoopVoiceRadio sMonRadio;
static bool sMonRadioOn;
static char sMonitorStatus[192];
static bool sOpenFallback;
static bool sOpenOutputFallback;
static bool sCaptureUnsupported;
static int16_t sMix[COOP_VOICE_FRAME_SAMPLES];
static CoopVoiceStream sTeam[COOP_VOICE_PLAYERS];
static CoopVoiceStream sPrivate[COOP_VOICE_PLAYERS];
static uint32_t sSpeakingUntil[COOP_VOICE_PLAYERS];
static uint32_t sPrivateSpeakingUntil[COOP_VOICE_PLAYERS];
static uint32_t sTestSpeaking;
static bool sTestSpeakingOn;
static CoopVoiceRadioKeys sRadioKeys = COOP_VOICE_RADIO_KEYS_INIT;
static bool sUiBlocked;
static bool sPrevPrivateTalk;
static bool sPrevMuteDown;
static bool sPrevSelfMute;
static char sSlotNames[COOP_VOICE_PLAYERS][COOP_NAME_MAX + 1];
static int16_t sBeepBuf[VOICE_BEEP_SAMPLES];
static int sBeepPos;
static int sBeepCount;
static char sInputCvar[VOICE_INPUT_NAME];  // gCoopVoiceInput the open capture device was chosen with
static char sOutputCvar[VOICE_INPUT_NAME]; // gCoopVoiceOutput the open playback device was chosen with
static char sInputNames[VOICE_MAX_INPUTS][VOICE_INPUT_NAME];
static int sInputCount;
static uint32_t sInputsAt;
static bool sInputsValid;
static char sOutputNames[VOICE_MAX_OUTPUTS][VOICE_INPUT_NAME];
static int sOutputCount;
static uint32_t sOutputsAt;
static bool sOutputsValid;
// Microphone meter and gate display, fed by every captured 20 ms frame (even while voice is off or self-muted).
static int16_t sMeterBuf[COOP_VOICE_FRAME_SAMPLES];
static int sMeterFill;
static float sInputPeakNow;
static float sInputLevel;
static bool sInputGateOpen;
static int sInputGateHold;
static uint32_t sInputClipUntil;
// Local monitor tests: a short tone, or one second of raw microphone input replayed through the output.
static int16_t sTestRecord[VOICE_RECORD_SAMPLES];
static int sTestRecordFill;
static int sTestPlayPos;
static bool sTestRecording;
static Uint32 sTestRecordAt;
static int sTestToneFrames;
static float sTestTonePhase;

static void Voice_SetStatus(const char* text) {
    snprintf(sStatus, sizeof(sStatus), "%s", text);
}

static void Voice_SetMonitorStatus(const char* text) {
    snprintf(sMonitorStatus, sizeof(sMonitorStatus), "%s", text);
}

static void Voice_StreamInit(CoopVoiceStream* stream) {
    CoopVoice_JitterInit(&stream->jitter);
    CoopVoice_RadioInit(&stream->radio);
    stream->heard = false;
    stream->lastHeard = 0;
}

static void Voice_ResetPrivate(void) {
    int i;

    for (i = 0; i < COOP_VOICE_PLAYERS; i++) {
        Voice_StreamInit(&sPrivate[i]);
        sPrivateSpeakingUntil[i] = 0;
    }
    // Keep the sequence counters in sSeq: team and private sequence numbers continue across a voice close and reopen.
    CoopVoice_RadioKeysInit(&sRadioKeys);
    sPrevPrivateTalk = false;
    memset(sSlotNames, 0, sizeof(sSlotNames));
}

// Drops any monitor samples and clears the radio filter state, so old speech never plays after off or reopen.
static void Voice_ResetMonitor(void) {
    sMonFill = 0;
    sMonHead = 0;
    sMonCount = 0;
    CoopVoice_RadioInit(&sMonRadio);
    sMonRadioOn = false;
}

static void Voice_ResetTest(void) {
    sTestRecording = false;
    sTestRecordAt = 0;
    sTestRecordFill = 0;
    sTestPlayPos = 0;
    sTestToneFrames = 0;
    sTestTonePhase = 0.0f;
}

static void Voice_ResetAllStreams(void) {
    int i;

    for (i = 0; i < COOP_VOICE_PLAYERS; i++) {
        Voice_StreamInit(&sTeam[i]);
        sSpeakingUntil[i] = 0;
    }
    Voice_ResetPrivate();
    Voice_ResetMonitor();
    Voice_ResetTest();
    sGateHold = 0;
    sCapFill = 0;
    sBeepPos = 0;
    sBeepCount = 0;
    sMeterFill = 0;
    sInputPeakNow = 0.0f;
    sInputLevel = 0.0f;
    sInputGateOpen = false;
    sInputGateHold = 0;
    sInputClipUntil = 0;
    sPrevSelfMute = false;
}

static bool Voice_KeyDown(const char* cvar, const char* fallback) {
    return CoopKey_Down(cvar, fallback);
}

static int Voice_LocalPad(void) {
    int pad = CoopPlayers_IsCoop() ? CoopPlayers_LocalIndex() : -1;

    if ((pad < 0) || (pad >= 4)) {
        pad = gMainController;
    }
    if ((pad < 0) || (pad >= 4)) {
        pad = 0;
    }
    return pad;
}

static void Voice_Close(void) {
    if (sCaptureStream != NULL) {
        SDL_FreeAudioStream(sCaptureStream);
        sCaptureStream = NULL;
    }
    if (sPlaybackStream != NULL) {
        SDL_FreeAudioStream(sPlaybackStream);
        sPlaybackStream = NULL;
    }
    if (sCapture != 0) {
        SDL_PauseAudioDevice(sCapture, 1);
        SDL_CloseAudioDevice(sCapture);
        sCapture = 0;
    }
    if (sPlayback != 0) {
        SDL_PauseAudioDevice(sPlayback, 1);
        SDL_CloseAudioDevice(sPlayback);
        sPlayback = 0;
    }
    Voice_ResetAllStreams();
    CoopVoice_SeqClose(&sSeq);
    sPlaybackFrameBytes = 0;
    sInputCvar[0] = '\0';
    sOutputCvar[0] = '\0';
    sOpenFallback = false;
    sOpenOutputFallback = false;
    sCaptureUnsupported = false;
    sOpen = false;
}

// Bytes one 20 ms frame takes in a device's format.
static Uint32 Voice_FrameBytes(const SDL_AudioSpec* spec) {
    Uint64 bytes = (Uint64) spec->freq * 20u / 1000u * (Uint64) spec->channels *
                   (Uint64) SDL_AUDIO_BITSIZE(spec->format) / 8u;

    return (bytes > 0) ? (Uint32) bytes : (Uint32) COOP_VOICE_FRAME_BYTES;
}

// Opens the default playback and the chosen capture device (the system default when gCoopVoiceInput is empty). If the
// chosen device is gone, the default microphone is used and the status says so. Without a microphone the playback side
// still runs (the player hears the others); without an output device voice is off and tries again later. The devices
// may use another rate, channel count or sample format; SDL audio streams convert between that and the 16 kHz mono S16
// of the voice packets.
static bool Voice_Open(bool voiceChat, bool monitorOn) {
    SDL_AudioSpec want;
    SDL_AudioSpec playbackHave;
    SDL_AudioSpec captureHave;
    char wanted[VOICE_INPUT_NAME];
    char wantedOut[VOICE_INPUT_NAME];
    const int allowed = SDL_AUDIO_ALLOW_FREQUENCY_CHANGE | SDL_AUDIO_ALLOW_CHANNELS_CHANGE |
                        SDL_AUDIO_ALLOW_FORMAT_CHANGE;
    bool fallback = false;
    bool outputFallback = false;

    // The same 255-byte cut as the sInputCvar/sOutputCvar snapshots, so a very long config value cannot force a reopen
    // every tick.
    snprintf(wanted, sizeof(wanted), "%s", CVarGetString("gCoopVoiceInput", ""));
    snprintf(wantedOut, sizeof(wantedOut), "%s", CVarGetString("gCoopVoiceOutput", ""));

    if (SDL_WasInit(SDL_INIT_AUDIO) == 0) {
        if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
            if (voiceChat) {
                Voice_SetStatus("Voice chat is off: audio is not available.");
            }
            if (monitorOn) {
                Voice_SetMonitorStatus("Monitor is off: audio is not available.");
            }
            return false;
        }
    }
    SDL_zero(want);
    SDL_zero(playbackHave);
    SDL_zero(captureHave);
    want.freq = COOP_VOICE_RATE;
    want.format = AUDIO_S16SYS;
    want.channels = 1;
    want.samples = 512;
    if (wantedOut[0] != '\0') {
        sPlayback = SDL_OpenAudioDevice(wantedOut, 0, &want, &playbackHave, allowed);
        if (sPlayback == 0) {
            SDL_zero(playbackHave);
            sPlayback = SDL_OpenAudioDevice(NULL, 0, &want, &playbackHave, allowed);
            outputFallback = true;
        }
    } else {
        sPlayback = SDL_OpenAudioDevice(NULL, 0, &want, &playbackHave, allowed);
    }
    if (sPlayback == 0) {
        if (voiceChat) {
            Voice_SetStatus("Voice chat is off: no sound output device was found.");
        }
        if (monitorOn) {
            Voice_SetMonitorStatus("Monitor is off: no sound output device was found.");
        }
        return false;
    }
    sPlaybackStream = NULL;
    if ((playbackHave.freq != COOP_VOICE_RATE) || (playbackHave.format != AUDIO_S16SYS) ||
        (playbackHave.channels != 1)) {
        sPlaybackStream = SDL_NewAudioStream(AUDIO_S16SYS, 1, COOP_VOICE_RATE, playbackHave.format,
                                             playbackHave.channels, playbackHave.freq);
        if (sPlaybackStream == NULL) {
            SDL_CloseAudioDevice(sPlayback);
            sPlayback = 0;
            if (voiceChat) {
                Voice_SetStatus("Voice chat is off: the sound output format is not supported.");
            }
            if (monitorOn) {
                Voice_SetMonitorStatus("Monitor is off: the sound output format is not supported.");
            }
            return false;
        }
    }
    sPlaybackFrameBytes = Voice_FrameBytes(&playbackHave);
    SDL_PauseAudioDevice(sPlayback, 0);

    SDL_zero(captureHave);
    sCapture = 0;
    sCaptureUnsupported = false;
    if (wanted[0] != '\0') {
        sCapture = SDL_OpenAudioDevice(wanted, 1, &want, &captureHave, allowed);
        if (sCapture == 0) {
            SDL_zero(captureHave);
            sCapture = SDL_OpenAudioDevice(NULL, 1, &want, &captureHave, allowed);
            fallback = true;
        }
    } else {
        sCapture = SDL_OpenAudioDevice(NULL, 1, &want, &captureHave, allowed);
    }
    sCaptureStream = NULL;
    Voice_ResetAllStreams(); // the static jitter buffers are zeroed before the first close: start them here too
    sOpen = true;
    sOpenFallback = fallback;
    sOpenOutputFallback = outputFallback;
    CoopVoice_SeqOpen(&sSeq);
    snprintf(sInputCvar, sizeof(sInputCvar), "%s", wanted);
    snprintf(sOutputCvar, sizeof(sOutputCvar), "%s", wantedOut);
    if (sCapture == 0) {
        return true;
    }
    if ((captureHave.freq != COOP_VOICE_RATE) || (captureHave.format != AUDIO_S16SYS) ||
        (captureHave.channels != 1)) {
        sCaptureStream = SDL_NewAudioStream(captureHave.format, captureHave.channels, captureHave.freq,
                                            AUDIO_S16SYS, 1, COOP_VOICE_RATE);
        if (sCaptureStream == NULL) {
            SDL_CloseAudioDevice(sCapture);
            sCapture = 0;
            sCaptureUnsupported = true;
            return true;
        }
    }
    SDL_PauseAudioDevice(sCapture, 0);
    return true;
}

// One status line per active part: voice chat (only when enabled) and the microphone monitor (only when on).
static void Voice_RefreshOpenStatus(bool voiceOn, bool enabled, bool monitorOn) {
    if (!sOpen) {
        return;
    }
    if (voiceOn) {
        if (sCapture == 0) {
            if (sCaptureUnsupported) {
                Voice_SetStatus("Voice chat is on, but the microphone is not supported. You can still hear others.");
            } else {
                Voice_SetStatus(sOpenFallback
                                    ? "Voice chat is on, but the chosen microphone and no default microphone were found. "
                                      "You can still hear others."
                                    : "Voice chat is on, but no microphone was found. You can still hear others.");
            }
        } else if (sOpenFallback && sOpenOutputFallback) {
            Voice_SetStatus("Voice chat is on (the chosen microphone and sound output were not found; using the "
                            "defaults). Use headphones to avoid echo.");
        } else if (sOpenFallback) {
            Voice_SetStatus("Voice chat is on (the chosen microphone was not found; using the default). "
                            "Use headphones to avoid echo.");
        } else if (sOpenOutputFallback) {
            Voice_SetStatus("Voice chat is on (the chosen sound output was not found; using the default). "
                            "Use headphones to avoid echo.");
        } else {
            Voice_SetStatus("Voice chat is on. Use headphones to avoid echo.");
        }
    } else if (enabled) {
        Voice_SetStatus("Voice chat starts when you enter a session.");
    } else {
        sStatus[0] = '\0';
    }
    if (monitorOn) {
        if (sCapture == 0) {
            Voice_SetMonitorStatus(sCaptureUnsupported ? "Monitor is on, but the microphone is not supported."
                                                       : "Monitor is on, but no microphone was found.");
        } else if (sOpenFallback && sOpenOutputFallback) {
            Voice_SetMonitorStatus("Monitoring the microphone (the chosen microphone and sound output were not "
                                   "found; using the defaults). Use headphones to avoid echo.");
        } else if (sOpenFallback) {
            Voice_SetMonitorStatus("Monitoring the microphone (the chosen microphone was not found; using the default). "
                                   "Use headphones to avoid echo.");
        } else if (sOpenOutputFallback) {
            Voice_SetMonitorStatus("Monitoring the microphone (the chosen sound output was not found; using the "
                                   "default). Use headphones to avoid echo.");
        } else {
            Voice_SetMonitorStatus("Monitoring the microphone. Use headphones to avoid echo.");
        }
    } else {
        sMonitorStatus[0] = '\0';
    }
}

// The parts of the session that routing needs, copied into a pure view (voice_route.h). Host peers are 0 to 2 (peer 0
// is the first client); on a client peer 0 is the host.
static void Voice_RouteView(const CoopSession* session, CoopVoiceRouteView* view) {
    int self = CoopSession_Self(session);
    int i;
    int peer;
    int k;

    memset(view, 0, sizeof(*view));
    view->self = self;
    if (self < 0) {
        return;
    }
    for (i = 0; i < COOP_VOICE_PLAYERS; i++) {
        if (CoopSession_IsSelf(session, i)) {
            view->ownMask |= 1u << i;
        }
        view->playerPeer[i] = -1;
    }
    if (self == 0) {
        view->peerCount = COOP_NET_MAX_PEERS;
        for (peer = 0; peer < COOP_NET_MAX_PEERS; peer++) {
            int count = CoopSession_PeerSeatCount(session, peer);

            if (count < 0) {
                count = 0;
            } else if (count > 2) {
                count = 2;
            }
            view->peerSeatCount[peer] = count;
            for (k = 0; k < count; k++) {
                view->peerSeat[peer][k] = CoopSession_PeerSeat(session, peer, k);
            }
        }
        for (i = 1; i < COOP_VOICE_PLAYERS; i++) {
            view->playerPeer[i] = CoopSession_PlayerPeer(session, i);
        }
    } else {
        view->peerCount = 1;
        view->playerPeer[0] = 0; // the host's slot
    }
}

// Sends one packet: a client to its host, the host to every client. Unreliable; a dropped frame is just a short
// silence, and a full window is ignored.
static void Voice_Send(CoopSession* session, const uint8_t* packet) {
    CoopVoiceRouteView view;
    int peers[COOP_NET_MAX_PEERS];
    int count;
    int i;

    if (session == NULL) {
        return;
    }
    Voice_RouteView(session, &view);
    count = CoopVoice_RouteTeamOutgoing(&view, peers, COOP_NET_MAX_PEERS);
    for (i = 0; i < count; i++) {
        CoopSession_Send(session, peers[i], COOP_MSG_VOICE, packet, COOP_VOICE_PACKET_BYTES, COOP_NET_UNRELIABLE);
    }
}

// Sends one private packet: a client to its host, the host to the target's peer only. Unreliable; a dropped frame is
// just a short silence, and a full window is ignored.
static void Voice_SendPrivate(CoopSession* session, int target, const uint8_t* packet) {
    CoopVoiceRouteView view;
    int route;

    if (session == NULL) {
        return;
    }
    Voice_RouteView(session, &view);
    route = CoopVoice_RoutePrivateOutgoing(&view, (uint8_t) target);
    if (route >= 0) {
        CoopSession_Send(session, route, COOP_MSG_VOICE_PRIVATE, packet, COOP_VOICE_PRIVATE_PACKET_BYTES,
                         COOP_NET_UNRELIABLE);
    }
}

// Queues the mixed 20 ms frame on the playback device, converted to the device's format when it differs.
static void Voice_QueueMix(void) {
    uint8_t out[4096];

    if (sPlaybackStream == NULL) {
        SDL_QueueAudio(sPlayback, sMix, COOP_VOICE_FRAME_BYTES);
        return;
    }
    if (SDL_AudioStreamPut(sPlaybackStream, sMix, COOP_VOICE_FRAME_BYTES) != 0) {
        return;
    }
    for (;;) {
        int avail = SDL_AudioStreamAvailable(sPlaybackStream);
        int want = (avail > (int) sizeof(out)) ? (int) sizeof(out) : avail;
        int got;

        if (want <= 0) {
            break;
        }
        got = SDL_AudioStreamGet(sPlaybackStream, out, want);
        if (got <= 0) {
            break;
        }
        SDL_QueueAudio(sPlayback, out, (Uint32) got);
    }
}

static void Voice_PlayBeep(int freqHz) {
    if (!sOpen) {
        return;
    }
    CoopVoice_BeepWrite(sBeepBuf, VOICE_BEEP_SAMPLES, freqHz, VOICE_BEEP_VOLUME);
    sBeepPos = 0;
    sBeepCount = VOICE_BEEP_SAMPLES;
}

// Adds queued beep samples to the mixed frame, so the local radio click never goes over the network.
static void Voice_MixBeep(void) {
    int k;

    for (k = 0; (k < COOP_VOICE_FRAME_SAMPLES) && (sBeepPos < sBeepCount); k++, sBeepPos++) {
        int32_t v = (int32_t) sMix[k] + (int32_t) sBeepBuf[sBeepPos];

        if (v > 32767) {
            v = 32767;
        } else if (v < -32768) {
            v = -32768;
        }
        sMix[k] = (int16_t) v;
    }
    if (sBeepPos >= sBeepCount) {
        sBeepPos = 0;
        sBeepCount = 0;
    }
}

// True when a stream has been silent for more than 600 ms: its jitter buffer and radio filter start over.
static bool Voice_StreamExpire(CoopVoiceStream* stream, uint32_t nowMs) {
    int32_t age = (int32_t) (nowMs - stream->lastHeard);

    if (age < 0) {
        // A packet stamped after this tick's clock (the clock was read later): keep the buffer, do not expire it.
        stream->lastHeard = nowMs;
        age = 0;
    }
    if (stream->heard && (age > 600)) {
        CoopVoice_JitterInit(&stream->jitter);
        CoopVoice_RadioInit(&stream->radio);
        stream->heard = false;
        return true;
    }
    return false;
}

// Same gain rule for team and private frames: master volume times the sender's per-slot volume, or zero when muted.
static float Voice_SlotGain(int slot, int muteMask, float master) {
    char slotKey[32];
    int32_t slotVolume;
    bool muted = ((muteMask & (1 << slot)) != 0);

    snprintf(slotKey, sizeof(slotKey), "gCoopVoiceVolumeP%d", slot + 1);
    slotVolume = (int32_t) CVarGetInteger(slotKey, 100);
    return master * CoopVoice_PlayerGain(slotVolume, muted);
}

// Pops one frame from a stream, filters it when the radio filter is on, and adds it to sMix at gain. A frame at gain
// 0 is still drained so old speech never plays late. True when a frame was popped.
static bool Voice_MixStream(CoopVoiceStream* stream, float gain, bool radio) {
    int16_t frame[COOP_VOICE_FRAME_SAMPLES];
    int k;

    if (!CoopVoice_JitterGet(&stream->jitter, frame)) {
        return false;
    }
    if (radio) {
        CoopVoice_RadioFrame(&stream->radio, frame, COOP_VOICE_FRAME_SAMPLES);
    }
    if (gain > 0.0f) {
        for (k = 0; k < COOP_VOICE_FRAME_SAMPLES; k++) {
            int32_t v = (int32_t) sMix[k] + (int32_t) (frame[k] * gain);

            if (v > 32767) {
                v = 32767;
            } else if (v < -32768) {
                v = -32768;
            }
            sMix[k] = (int16_t) v;
        }
    }
    return true;
}

// Adds the oldest queued local monitor frame to sMix, if there is one. Monitor audio never goes to the network.
static bool Voice_MixMonitor(void) {
    int k;

    if (sMonCount <= 0) {
        return false;
    }
    for (k = 0; k < COOP_VOICE_FRAME_SAMPLES; k++) {
        int32_t v = (int32_t) sMix[k] + (int32_t) sMonQueue[sMonHead][k];

        if (v > 32767) {
            v = 32767;
        } else if (v < -32768) {
            v = -32768;
        }
        sMix[k] = (int16_t) v;
    }
    sMonHead = (sMonHead + 1) % VOICE_MON_QUEUE_FRAMES;
    sMonCount--;
    return true;
}

// Adds the next slice of the one-second monitor recording to sMix, if a recording is playing back.
static bool Voice_MixTestRecord(void) {
    int n;
    int k;

    if (sTestRecording || (sTestPlayPos >= sTestRecordFill)) {
        return false;
    }
    n = sTestRecordFill - sTestPlayPos;
    if (n > COOP_VOICE_FRAME_SAMPLES) {
        n = COOP_VOICE_FRAME_SAMPLES;
    }
    for (k = 0; k < n; k++) {
        int32_t v = (int32_t) sMix[k] + (int32_t) sTestRecord[sTestPlayPos + k];

        if (v > 32767) {
            v = 32767;
        } else if (v < -32768) {
            v = -32768;
        }
        sMix[k] = (int16_t) v;
    }
    sTestPlayPos += n;
    if (sTestPlayPos >= sTestRecordFill) {
        sTestPlayPos = 0;
        sTestRecordFill = 0;
    }
    return true;
}

// Adds a short 660 Hz test tone to sMix, so the output device and monitor volume can be checked without a microphone.
static bool Voice_MixTestTone(void) {
    const float step = 6.28318530717958647692f * VOICE_TEST_TONE_HZ / (float) COOP_VOICE_RATE;
    int k;

    if (sTestToneFrames <= 0) {
        return false;
    }
    for (k = 0; k < COOP_VOICE_FRAME_SAMPLES; k++) {
        int32_t v = (int32_t) sMix[k] + (int32_t) lrintf(7000.0f * sinf(sTestTonePhase));

        if (v > 32767) {
            v = 32767;
        } else if (v < -32768) {
            v = -32768;
        }
        sMix[k] = (int16_t) v;
        sTestTonePhase += step;
        if (sTestTonePhase >= 6.28318530717958647692f) {
            sTestTonePhase -= 6.28318530717958647692f;
        }
    }
    sTestToneFrames--;
    return true;
}

// Plays one 20 ms frame of every sender that has one, each at its proximity volume, and queues the mix on the
// playback device. In a lobby (no level started) every other player is heard at full volume. Private radio plays at
// full volume times gCoopVoicePrivateVolume, with the same per-slot volume and mute settings. The local microphone
// monitor and the monitor tests are added even with voice chat off or no session. False when nothing was mixed, so
// the caller stops topping up the playback queue.
static bool Voice_MixFrame(CoopSession* session, uint32_t nowMs) {
    int volume = (int) CVarGetInteger("gCoopVoiceVolume", 100);
    int privateVolume = (int) CVarGetInteger("gCoopVoicePrivateVolume", VOICE_PRIVATE_VOLUME_DEFAULT);
    int nearDist = (int) CVarGetInteger("gCoopVoiceNear", COOP_VOICE_NEAR_DEFAULT);
    int farDist = (int) CVarGetInteger("gCoopVoiceFar", COOP_VOICE_FAR_DEFAULT);
    int muteMask = (int) CVarGetInteger("gCoopVoiceMute", 0);
    bool privateOn = CVarGetInteger("gCoopVoicePrivate", VOICE_PRIVATE_ENABLE_DEFAULT) != 0;
    bool inPlay = (session != NULL) && (gGameState == GSTATE_PLAY) && (gPlayer != NULL) && CoopPlayers_IsCoop() &&
                  CoopSession_LevelStarted(session);
    bool lobby = (session != NULL) && !CoopSession_LevelStarted(session) && (gGameState != GSTATE_PLAY);
    bool radio = CVarGetInteger("gCoopVoiceRadio", 1) != 0;
    int self = (session != NULL) ? (int) CoopSession_Self(session) : -1;
    int local = inPlay ? (int) CoopPlayers_LocalIndex() : -1;
    float master;
    float privateMaster;
    int i;
    bool had = false;

    memset(sMix, 0, sizeof(sMix));
    if (volume < 0) {
        volume = 0;
    } else if (volume > 100) {
        volume = 100;
    }
    if (privateVolume < 0) {
        privateVolume = 0;
    } else if (privateVolume > 100) {
        privateVolume = 100;
    }
    master = (float) volume / 100.0f;
    privateMaster = (float) privateVolume / 100.0f;
    if (nearDist < 0) {
        nearDist = 0;
    }

    if (sVoiceOn) {
        for (i = 0; i < COOP_VOICE_PLAYERS; i++) {
            float gain = 0.0f;

            Voice_StreamExpire(&sTeam[i], nowMs);
            if (sTeam[i].heard && ((i != self) || (self < 0))) {
                bool positioned = inPlay && (local >= 0) && (local < CoopPlayers_Count()) && (i < CoopPlayers_Count()) &&
                                  (i != local) && !CoopPlayers_IsParked(local) && !CoopPlayers_IsParked(i);

                if (positioned || lobby) {
                    float place = 1.0f;

                    if (positioned) {
                        const Player* a = &gPlayer[local];
                        const Player* b = &gPlayer[i];
                        float dx = a->pos.x - b->pos.x;
                        float dy = a->pos.y - b->pos.y;
                        float dz = (a->trueZpos + a->zPath) - (b->trueZpos + b->zPath);
                        float distance = sqrtf(dx * dx + dy * dy + dz * dz);

                        place = CoopVoice_GainForDistance(distance, (float) nearDist, (float) farDist);
                    }
                    gain = place * Voice_SlotGain(i, muteMask, master);
                }
            }
            if (Voice_MixStream(&sTeam[i], gain, radio)) {
                had = true;
            }
        }
        for (i = 0; i < COOP_VOICE_PLAYERS; i++) {
            float gain = 0.0f;

            if (Voice_StreamExpire(&sPrivate[i], nowMs)) {
                Voice_PlayBeep(VOICE_BEEP_TARGET_CLOSE);
            }
            if (privateOn && sPrivate[i].heard && ((i != self) || (self < 0))) {
                gain = Voice_SlotGain(i, muteMask, privateMaster);
            }
            if (Voice_MixStream(&sPrivate[i], gain, radio)) {
                had = true;
            }
        }
        if (sBeepCount > 0) {
            Voice_MixBeep();
            had = true;
        }
    }
    if (Voice_MixMonitor()) {
        had = true;
    }
    if (Voice_MixTestRecord()) {
        had = true;
    }
    if (Voice_MixTestTone()) {
        had = true;
    }
    if (!had) {
        return false;
    }
    Voice_QueueMix();
    return true;
}

// Tops the playback queue up to VOICE_PLAY_TARGET_FRAMES (80 ms) from the buffered monitor, received and test frames,
// with up to VOICE_PLAY_MAX_CATCHUP frames in one call. After a slow game update the queue is refilled at once
// instead of one frame per update, so speech never starves or repeats.
static void Voice_ServicePlayback(CoopSession* session, uint32_t nowMs) {
    Uint32 target;
    int frames = 0;

    if ((sPlayback == 0) || (sPlaybackFrameBytes == 0)) {
        return;
    }
    target = sPlaybackFrameBytes * VOICE_PLAY_TARGET_FRAMES;
    while ((frames < VOICE_PLAY_MAX_CATCHUP) && (SDL_GetQueuedAudioSize(sPlayback) < target)) {
        if (!Voice_MixFrame(session, nowMs)) {
            break;
        }
        frames++;
    }
}

// True when monitor audio may play now: always, unless "Monitor only while talking" is on. Then it plays while
// push-to-talk or private radio is held, or (with an open microphone) while the silence gate is open.
static bool Voice_MonitorTalkAllowed(void) {
    if (CVarGetInteger("gCoopVoiceMonitorTalkOnly", 0) == 0) {
        return true;
    }
    if (CoopVoice_PttDown()) {
        return true;
    }
    // Private radio counts only with voice chat on, private radio allowed and a target selected: a held private key
    // with no target (or with voice chat off) is not talking.
    if (sVoiceOn && sRadioKeys.talkHeld && (sRadioKeys.target >= 0) &&
        (CVarGetInteger("gCoopVoicePrivate", VOICE_PRIVATE_ENABLE_DEFAULT) != 0)) {
        return true;
    }
    if (CVarGetInteger("gCoopVoicePushToTalk", 0) != 0) {
        return false;
    }
    return sInputGateOpen;
}

// Processes one complete 20 ms microphone frame for local monitoring: optional in-game comms filter and monitor
// volume, then queues it for playback. It never touches sCapBuf, the gate or the network send path. A self-muted
// microphone, or one blocked by "only while talking", does not queue monitor audio. The one-second test recording
// takes the raw input before the filter, mute or gate.
static void Voice_MonitorFrame(const int16_t* input) {
    int16_t frame[COOP_VOICE_FRAME_SAMPLES];
    int volume = (int) CVarGetInteger("gCoopVoiceMonitorVolume", VOICE_MON_VOLUME_DEFAULT);
    bool radio = CVarGetInteger("gCoopVoiceMonitorRadio", 0) != 0;
    int i;

    if (sTestRecording) {
        int n = VOICE_RECORD_SAMPLES - sTestRecordFill;

        if (n > COOP_VOICE_FRAME_SAMPLES) {
            n = COOP_VOICE_FRAME_SAMPLES;
        }
        if (n > 0) {
            memcpy(sTestRecord + sTestRecordFill, input, (size_t) n * sizeof(int16_t));
            sTestRecordFill += n;
        }
        if (sTestRecordFill >= VOICE_RECORD_SAMPLES) {
            sTestRecording = false;
            sTestPlayPos = 0;
        }
    }
    if (CVarGetInteger("gCoopVoiceSelfMute", 0) != 0) {
        return;
    }
    if (!Voice_MonitorTalkAllowed()) {
        return;
    }
    memcpy(frame, input, sizeof(frame));
    if (radio) {
        if (!sMonRadioOn) {
            CoopVoice_RadioInit(&sMonRadio);
            sMonRadioOn = true;
        }
        CoopVoice_RadioFrame(&sMonRadio, frame, COOP_VOICE_FRAME_SAMPLES);
    } else if (sMonRadioOn) {
        CoopVoice_RadioInit(&sMonRadio);
        sMonRadioOn = false;
    }
    if (volume < 0) {
        volume = 0;
    } else if (volume > 100) {
        volume = 100;
    }
    for (i = 0; i < COOP_VOICE_FRAME_SAMPLES; i++) {
        frame[i] = (int16_t) ((int32_t) frame[i] * volume / 100);
    }
    if (sMonCount >= VOICE_MON_QUEUE_FRAMES) {
        // A long stall filled the ring: drop the oldest frame, never the newest, so latency stays bounded and current.
        sMonHead = (sMonHead + 1) % VOICE_MON_QUEUE_FRAMES;
        sMonCount--;
    }
    {
        int slot = (sMonHead + sMonCount) % VOICE_MON_QUEUE_FRAMES;

        memcpy(sMonQueue[slot], frame, sizeof(frame));
        sMonCount++;
    }
}

// Accumulates captured 16 kHz mono S16 bytes into monitor frames. Independent of voice send state.
static void Voice_MonitorPcm(const uint8_t* bytes, int byteCount) {
    int count = byteCount / 2;
    int i;

    for (i = 0; i < count; i++) {
        int16_t sample;

        memcpy(&sample, bytes + i * 2, 2);
        sMonBuf[sMonFill++] = sample;
        if (sMonFill == COOP_VOICE_FRAME_SAMPLES) {
            Voice_MonitorFrame(sMonBuf);
            sMonFill = 0;
        }
    }
}

// Feeds the live microphone meter and the open/closed gate display from every captured 20 ms frame: decaying peak
// level, clip hold, and the silence gate state with its hold frames.
static void Voice_MeterPcm(const uint8_t* bytes, int byteCount, uint32_t nowMs) {
    int count = byteCount / 2;
    int i;

    for (i = 0; i < count; i++) {
        int16_t sample;
        int magnitude;

        memcpy(&sample, bytes + i * 2, 2);
        magnitude = (sample < 0) ? -(int) sample : (int) sample;
        if (magnitude >= VOICE_CLIP_PEAK) {
            sInputClipUntil = nowMs + VOICE_CLIP_HOLD_MS;
        }
        if (((float) magnitude / 32768.0f) > sInputPeakNow) {
            sInputPeakNow = (float) magnitude / 32768.0f;
        }
        sMeterBuf[sMeterFill++] = sample;
        if (sMeterFill == COOP_VOICE_FRAME_SAMPLES) {
            int gateDb = (int) CVarGetInteger("gCoopVoiceGate", COOP_VOICE_GATE_DEFAULT_DB);
            bool open = CoopVoice_GateOpen(sMeterBuf, COOP_VOICE_FRAME_SAMPLES, gateDb);

            sMeterFill = 0;
            if (open) {
                sInputGateHold = COOP_VOICE_GATE_HOLD_FRAMES;
            } else if (sInputGateHold > 0) {
                sInputGateHold--;
                open = true;
            }
            sInputGateOpen = open;
        }
    }
}

static void Voice_CapturePcm(CoopSession* session, const uint8_t* bytes, int byteCount, bool voiceOn, bool monitorOn,
                             uint32_t nowMs) {
    int count = byteCount / 2;
    int self;
    int i;
    bool inLevel = (session != NULL) && CoopSession_LevelStarted(session) && (gGameState == GSTATE_PLAY) &&
                   (gPlayer != NULL) && CoopPlayers_IsCoop();
    bool lobby = (session != NULL) && !CoopSession_LevelStarted(session) && (gGameState != GSTATE_PLAY);
    bool privateOn = CVarGetInteger("gCoopVoicePrivate", VOICE_PRIVATE_ENABLE_DEFAULT) != 0;
    bool privateSend;
    int radioTarget;
    uint16_t padButtons;
    bool padModifier;
    bool padDpad;

    if ((bytes != NULL) && (byteCount >= 2)) {
        Voice_MeterPcm(bytes, byteCount, nowMs);
        if (monitorOn) {
            Voice_MonitorPcm(bytes, byteCount);
        }
    }
    if (CVarGetInteger("gCoopVoiceSelfMute", 0) != 0) {
        sCapFill = 0;
        sGateHold = 0;
        return;
    }
    if (!voiceOn || (session == NULL) || (!inLevel && !lobby) || ((self = CoopSession_Self(session)) < 0) || sUiBlocked) {
        sCapFill = 0;
        sGateHold = 0;
        return;
    }
    radioTarget = sRadioKeys.target;
    privateSend = privateOn && sRadioKeys.talkHeld && (radioTarget >= 0) && (radioTarget < COOP_VOICE_PLAYERS) &&
                  (radioTarget != self) && !CoopSession_IsSelf(session, radioTarget);
    // L3 with a D-pad button is a radio control: select/target/talk gestures do not also send team voice.
    padButtons = gControllerHold[Voice_LocalPad()].button;
    padModifier = (padButtons & L_TRIG) != 0;
    padDpad = (padButtons & (U_JPAD | D_JPAD | L_JPAD | R_JPAD)) != 0;
    if (!privateSend && CoopVoice_PadRadioControl(padModifier, padDpad)) {
        sCapFill = 0;
        sGateHold = 0;
        return;
    }
    // Push-to-talk: with the setting on, hold the push-to-talk key to send; the microphone keeps draining so old
    // speech is not sent. Private radio has its own hold key and takes priority over team capture while held.
    if (!privateSend && (CVarGetInteger("gCoopVoicePushToTalk", 0) != 0) && !CoopVoice_PttDown()) {
        sCapFill = 0;
        sGateHold = 0;
        return;
    }
    for (i = 0; i < count; i++) {
        int16_t sample;

        memcpy(&sample, bytes + i * 2, 2); // SDL gives S16SYS, the host's order
        sCapBuf[sCapFill++] = sample;
        if (sCapFill == COOP_VOICE_FRAME_SAMPLES) {
            int gateDb = (int) CVarGetInteger("gCoopVoiceGate", COOP_VOICE_GATE_DEFAULT_DB);
            bool gateOpen;

            sCapFill = 0;
            gateOpen = CoopVoice_GateOpen(sCapBuf, COOP_VOICE_FRAME_SAMPLES, gateDb);
            if (gateOpen) {
                sGateHold = COOP_VOICE_GATE_HOLD_FRAMES;
            } else if (sGateHold > 0) {
                sGateHold--;
                gateOpen = true;
            }
            if (!gateOpen) {
                continue;
            }
            if (privateSend) {
                uint8_t privatePacket[COOP_VOICE_PRIVATE_PACKET_BYTES];
                uint8_t seq;

                if (CoopVoice_SeqNextPrivate(&sSeq, &seq) &&
                    CoopVoice_PrivatePacketWrite(privatePacket, (uint8_t) self, (uint8_t) radioTarget, seq, sCapBuf) !=
                        0) {
                    Voice_SendPrivate(session, radioTarget, privatePacket);
                }
            } else {
                uint8_t packet[COOP_VOICE_PACKET_BYTES];
                uint8_t seq;

                if (CoopVoice_SeqNextTeam(&sSeq, &seq) &&
                    CoopVoice_PacketWrite(packet, (uint8_t) self, seq, sCapBuf) != 0) {
                    Voice_Send(session, packet);
                    if (CoopVoice_Loud(sCapBuf, COOP_VOICE_FRAME_SAMPLES) && (self >= 0) &&
                        (self < COOP_VOICE_PLAYERS)) {
                        int partner = CoopSession_Partner(session, self);

                        sSpeakingUntil[self] = SDL_GetTicks() + 400;
                        if ((self == CoopPlayers_LocalIndex()) && (partner >= 0) && (partner < COOP_VOICE_PLAYERS)) {
                            sSpeakingUntil[partner] = sSpeakingUntil[self];
                        }
                    }
                }
            }
        }
    }
}

// Drains the microphone; in a level or the lobby the samples become packets, otherwise they are thrown away so that
// no old speech stays queued in the device. Monitor samples are taken before any voice gate and never become packets.
static void Voice_CaptureDrain(CoopSession* session, bool voiceOn, bool monitorOn, uint32_t nowMs) {
    uint8_t raw[2048];
    uint8_t converted[2048];
    Uint32 avail;

    if (sCapture == 0) {
        return;
    }
    while ((avail = SDL_GetQueuedAudioSize(sCapture)) > 0) {
        Uint32 want = (avail > sizeof(raw)) ? (Uint32) sizeof(raw) : avail;
        Uint32 got;

        want &= ~1u;
        if (want == 0) {
            break;
        }
        got = SDL_DequeueAudio(sCapture, raw, want);
        if (got == 0) {
            break;
        }
        if (sCaptureStream == NULL) {
            Voice_CapturePcm(session, raw, (int) got, voiceOn, monitorOn, nowMs);
        } else {
            if (SDL_AudioStreamPut(sCaptureStream, raw, (int) got) != 0) {
                continue;
            }
            while ((avail = (Uint32) SDL_AudioStreamAvailable(sCaptureStream)) > 0) {
                int wantOut = (avail > sizeof(converted)) ? (int) sizeof(converted) : (int) avail;
                int n = SDL_AudioStreamGet(sCaptureStream, converted, wantOut);

                if (n <= 0) {
                    break;
                }
                Voice_CapturePcm(session, converted, n, voiceOn, monitorOn, nowMs);
            }
        }
    }
}

// Active player slots and this game's own seats, as bit masks (bit 0 = player 0). In a level an active target holds
// a picked character; in the lobby any joined, unpicked seat can also be a target. Empty slots and spectators are
// never active. Private radio target selection is local display state only.
static void Voice_RadioMasks(const CoopSession* session, bool inLevel, uint32_t* activeMask, uint32_t* ownMask) {
    const CoopRoster* roster = CoopSession_Roster(session);
    uint32_t active = 0;
    uint32_t own = 0;
    int i;

    for (i = 0; i < COOP_VOICE_PLAYERS; i++) {
        if (roster != NULL) {
            uint8_t character = roster->character[i];

            if (inLevel ? ((character >= COOP_CHARACTER_FOX) && (character < COOP_CHARACTER_COUNT))
                        : (character != COOP_CHARACTER_NO_PLAYER)) {
                active |= 1u << i;
            }
        }
        if (CoopSession_IsSelf(session, i)) {
            own |= 1u << i;
        }
    }
    *activeMask = active;
    *ownMask = own;
}

static void Voice_SlotLabel(const CoopSession* session, int slot, char* out, size_t cap) {
    const CoopSessionNames* names = CoopSession_Names(session);
    const CoopRoster* roster = CoopSession_Roster(session);

    out[0] = '\0';
    if ((names != NULL) && (slot >= 0) && (slot < COOP_SESSION_PLAYERS) && (names->name[slot][0] != '\0')) {
        snprintf(out, cap, "%s", names->name[slot]);
        return;
    }
    if ((roster != NULL) && (slot >= 0) && (slot < COOP_SESSION_PLAYERS) &&
        (roster->character[slot] >= COOP_CHARACTER_FOX) && (roster->character[slot] < COOP_CHARACTER_COUNT)) {
        const char* hero = CoopSession_CharacterName(roster->character[slot]);

        if ((hero != NULL) && (hero[0] != '\0')) {
            snprintf(out, cap, "%s", hero);
            return;
        }
    }
    snprintf(out, cap, "P%d", slot + 1);
}

// Reads the private radio inputs in a level or in the lobby. The pure state helper handles target cycling, direct
// keys, gamepad L3 + D-pad, the blocked gate, held-key edges and the notice timer. The caller passes whether the
// Co-op window is open or a text field is typing, so the voice module does not depend on the UI window module.
static void Voice_UpdateRadio(CoopSession* session, uint32_t nowMs, bool uiBlocked) {
    uint32_t active;
    uint32_t own;
    int self = CoopSession_Self(session);
    bool inLevel = (self >= 0) && (gGameState == GSTATE_PLAY) && (gPlayer != NULL) && CoopPlayers_IsCoop() &&
                   CoopSession_LevelStarted(session);
    bool lobby = (self >= 0) && !CoopSession_LevelStarted(session) && (gGameState != GSTATE_PLAY);
    bool privateOn = CVarGetInteger("gCoopVoicePrivate", VOICE_PRIVATE_ENABLE_DEFAULT) != 0;
    bool allowed = (inLevel || lobby) && privateOn;
    CoopVoiceRadioInput input = COOP_VOICE_RADIO_INPUT_INIT;
    uint16_t padButtons;
    bool modifierDown;
    int k;

    input.targetDown = Voice_KeyDown("gCoopVoiceRadioTargetKey", "T");
    input.talkDown = Voice_KeyDown("gCoopVoiceRadioKey", "G");
    for (k = 0; k < COOP_VOICE_PLAYERS; k++) {
        if (CoopKey_DigitDown(k + 1)) {
            input.directTarget = k;
            break;
        }
    }
    padButtons = gControllerHold[Voice_LocalPad()].button;
    modifierDown = (padButtons & L_TRIG) != 0;
    input.modifierDown = modifierDown;
    input.padLeft = (padButtons & L_JPAD) != 0;
    input.padRight = (padButtons & R_JPAD) != 0;
    input.padDown = (padButtons & D_JPAD) != 0;
    input.padUp = (padButtons & U_JPAD) != 0;

    Voice_RadioMasks(session, inLevel, &active, &own);
    if (!privateOn) {
        // Turning private radio off refuses incoming voice and resets the local target to OFF.
        active = 0;
        own = 0;
    }
    CoopVoice_RadioKeysUpdateInput(&sRadioKeys, allowed, uiBlocked, &input, active, own, nowMs);
    for (k = 0; k < COOP_VOICE_PLAYERS; k++) {
        Voice_SlotLabel(session, k, sSlotNames[k], sizeof(sSlotNames[k]));
    }
}

void CoopVoice_Update(CoopSession* session, uint32_t nowMs, bool uiBlocked) {
    bool enabled = CVarGetInteger("gCoopVoice", 0) != 0;
    bool monitorOn = CVarGetInteger("gCoopVoiceMonitor", 0) != 0;
    bool voiceOn = enabled && (session != NULL);
    bool privateOn;
    bool privateTalking;
    bool muteDown;
    bool selfMute;

    sUiBlocked = uiBlocked;
    sVoiceOn = voiceOn;
    // Quick mute: one fresh press of the mute key in play (not while the Co-op window takes input) toggles self mute.
    muteDown = CoopKey_Down("gCoopVoiceMuteKey", "M");
    if (muteDown && !sPrevMuteDown && !uiBlocked && (voiceOn || monitorOn)) {
        CVarSetInteger("gCoopVoiceSelfMute", (CVarGetInteger("gCoopVoiceSelfMute", 0) != 0) ? 0 : 1);
    }
    sPrevMuteDown = muteDown;
    if (!monitorOn) {
        Voice_ResetMonitor();
        Voice_ResetTest();
        sMonitorStatus[0] = '\0';
    }
    if (!voiceOn && !monitorOn) {
        if (sOpen) {
            Voice_Close();
        }
        Voice_ResetPrivate();
        Voice_SetStatus(enabled ? "Voice chat starts when you enter a session." : "");
        sRetryMs = 0;
        return;
    }
    if (!voiceOn) {
        Voice_ResetPrivate(); // no radio input, private playback or speaking marks while voice chat is off
        if (!enabled) {
            sStatus[0] = '\0';
        }
    }
    if (sOpen) {
        char wanted[VOICE_INPUT_NAME];
        char wantedOut[VOICE_INPUT_NAME];

        snprintf(wanted, sizeof(wanted), "%s", CVarGetString("gCoopVoiceInput", ""));
        snprintf(wantedOut, sizeof(wantedOut), "%s", CVarGetString("gCoopVoiceOutput", ""));
        if ((strcmp(wanted, sInputCvar) != 0) || (strcmp(wantedOut, sOutputCvar) != 0)) {
            Voice_Close(); // another microphone or sound output was chosen: open again with it
        }
    }
    if (!sOpen) {
        if ((sRetryMs != 0) && ((int32_t) (nowMs - sRetryMs) < 0)) {
            return;
        }
        sRetryMs = 0;
        if (!Voice_Open(voiceOn, monitorOn)) {
            sRetryMs = nowMs + 2000;
            return;
        }
        sCapFill = 0;
        sGateHold = 0;
    }
    Voice_RefreshOpenStatus(voiceOn, enabled, monitorOn);
    selfMute = CVarGetInteger("gCoopVoiceSelfMute", 0) != 0;
    if (selfMute != sPrevSelfMute) {
        sPrevSelfMute = selfMute;
        if (selfMute) {
            Voice_ResetMonitor(); // do not play frames queued before the mute
        }
    }
    if (voiceOn) {
        Voice_UpdateRadio(session, nowMs, uiBlocked);
        privateOn = CVarGetInteger("gCoopVoicePrivate", VOICE_PRIVATE_ENABLE_DEFAULT) != 0;
        privateTalking = privateOn && sRadioKeys.talkHeld && (sRadioKeys.target >= 0);
        if (privateTalking != sPrevPrivateTalk) {
            Voice_PlayBeep(privateTalking ? VOICE_BEEP_SENDER_OPEN : VOICE_BEEP_SENDER_CLOSE);
            sPrevPrivateTalk = privateTalking;
        }
    } else {
        sPrevPrivateTalk = false;
        sBeepPos = 0;
        sBeepCount = 0;
    }
    if (sTestRecording && ((sCapture == 0) || ((Uint32) (SDL_GetTicks() - sTestRecordAt) > 2500u))) {
        Voice_ResetTest(); // capture gone or stalled: never leave the record button stuck on "Recording"
    }
    Voice_ServicePlayback(session, nowMs);
    Voice_CaptureDrain(session, voiceOn, monitorOn, nowMs);
    if (sInputPeakNow > sInputLevel) {
        sInputLevel = sInputPeakNow;
    } else {
        sInputLevel *= VOICE_METER_DECAY;
    }
    sInputPeakNow = 0.0f;
    if (sInputLevel < 0.0005f) {
        sInputLevel = 0.0f;
    }
}

void CoopVoice_Message(CoopSession* session, int peer, const uint8_t* data, uint16_t size) {
    CoopVoiceRouteView view;
    int forward[COOP_NET_MAX_PEERS];
    int forwardCount = 0;
    uint8_t sender;
    uint8_t seq;
    int16_t samples[COOP_VOICE_FRAME_SAMPLES];
    int i;

    if ((session == NULL) || !CoopVoice_PacketRead(data, size, &sender, &seq, samples)) {
        return;
    }
    Voice_RouteView(session, &view);
    if (!CoopVoice_RouteTeamIncoming(&view, peer, sender, forward, COOP_NET_MAX_PEERS, &forwardCount)) {
        return;
    }
    for (i = 0; i < forwardCount; i++) {
        CoopSession_Send(session, forward[i], COOP_MSG_VOICE, data, size, COOP_NET_UNRELIABLE);
    }
    if (!sOpen || !sVoiceOn) {
        return;
    }
    if (CoopVoice_JitterPut(&sTeam[sender].jitter, seq, samples)) {
        if (!sTeam[sender].heard) {
            CoopVoice_RadioInit(&sTeam[sender].radio);
        }
        sTeam[sender].heard = true;
        sTeam[sender].lastHeard = SDL_GetTicks();
        if (CoopVoice_Loud(samples, COOP_VOICE_FRAME_SAMPLES)) {
            int partner = CoopSession_Partner(session, (int) sender);

            sSpeakingUntil[sender] = sTeam[sender].lastHeard + 400;
            if ((partner >= 0) && (partner < COOP_VOICE_PLAYERS)) {
                sSpeakingUntil[partner] = sSpeakingUntil[sender];
            }
        }
    }
}

void CoopVoice_PrivateMessage(CoopSession* session, int peer, const uint8_t* data, uint16_t size) {
    CoopVoiceRouteView view;
    uint8_t sender;
    uint8_t target;
    uint8_t seq;
    int16_t samples[COOP_VOICE_FRAME_SAMPLES];
    int route;

    if ((session == NULL) || !CoopVoice_PrivatePacketRead(data, size, &sender, &target, &seq, samples)) {
        return;
    }
    Voice_RouteView(session, &view);
    route = CoopVoice_RoutePrivateIncoming(&view, peer, sender, target);
    if (route == COOP_VOICE_ROUTE_DROP) {
        return;
    }
    if (route >= 0) {
        // The host relays one copy to the target's client only, even when the host itself refuses private radio.
        CoopSession_Send(session, route, COOP_MSG_VOICE_PRIVATE, data, size, COOP_NET_UNRELIABLE);
        return;
    }
    // COOP_VOICE_ROUTE_LOCAL: the target is this game (the host's own slot or a client's own seat).
    if (!sOpen || !sVoiceOn || (CVarGetInteger("gCoopVoicePrivate", VOICE_PRIVATE_ENABLE_DEFAULT) == 0)) {
        return;
    }
    if (CoopVoice_JitterPut(&sPrivate[sender].jitter, seq, samples)) {
        bool first = !sPrivate[sender].heard;

        if (first) {
            CoopVoice_RadioInit(&sPrivate[sender].radio);
            Voice_PlayBeep(VOICE_BEEP_TARGET_OPEN);
        }
        sPrivate[sender].heard = true;
        sPrivate[sender].lastHeard = SDL_GetTicks();
        if (CoopVoice_Loud(samples, COOP_VOICE_FRAME_SAMPLES)) {
            sPrivateSpeakingUntil[sender] = sPrivate[sender].lastHeard + 400;
        }
    }
}

void CoopVoice_Shutdown(void) {
    if (sOpen) {
        Voice_Close();
    }
    Voice_ResetPrivate();
    Voice_ResetMonitor();
    Voice_ResetTest();
    sVoiceOn = false;
    sStatus[0] = '\0';
    sMonitorStatus[0] = '\0';
    sRetryMs = 0;
    sPrevMuteDown = false;
    sPrevSelfMute = false;
    sInputPeakNow = 0.0f;
    sInputLevel = 0.0f;
    sInputGateOpen = false;
    sInputGateHold = 0;
    sInputClipUntil = 0;
}

const char* CoopVoice_Status(void) {
    return sStatus;
}

const char* CoopVoice_MonitorStatus(void) {
    return sMonitorStatus;
}

bool CoopVoice_InputAvailable(void) {
    return sOpen && (sCapture != 0);
}

float CoopVoice_InputLevel(void) {
    if (!sOpen) {
        return 0.0f;
    }
    if (sInputLevel < 0.0f) {
        return 0.0f;
    }
    if (sInputLevel > 1.0f) {
        return 1.0f;
    }
    return sInputLevel;
}

bool CoopVoice_InputClipping(void) {
    return sOpen && ((int32_t) (sInputClipUntil - SDL_GetTicks()) > 0);
}

bool CoopVoice_GateOpenNow(void) {
    return sOpen && sInputGateOpen;
}

bool CoopVoice_SelfMuted(void) {
    return (CVarGetInteger("gCoopVoiceSelfMute", 0) != 0) &&
           (sVoiceOn || (sOpen && (CVarGetInteger("gCoopVoiceMonitor", 0) != 0)));
}

void CoopVoice_TestTone(void) {
    if (!sOpen || sTestRecording || (sTestPlayPos < sTestRecordFill)) {
        return;
    }
    sTestTonePhase = 0.0f;
    sTestToneFrames = VOICE_TEST_TONE_FRAMES;
}

void CoopVoice_MonitorTestStart(void) {
    if (!sOpen || (sCapture == 0) || sTestRecording || (sTestPlayPos < sTestRecordFill)) {
        return;
    }
    sTestRecordFill = 0;
    sTestPlayPos = 0;
    sTestToneFrames = 0;
    sTestRecordAt = SDL_GetTicks();
    sTestRecording = true;
}

int32_t CoopVoice_MonitorTestState(void) {
    if (sTestRecording) {
        return 1;
    }
    if (sTestPlayPos < sTestRecordFill) {
        return 2;
    }
    return 0;
}

// Keeps a device list for up to one second: the co-op window asks for it every frame while it is open. Input and output
// lists share this helper; duplicates and empty names are skipped.
static void Voice_RefreshDeviceList(int capture, char names[][VOICE_INPUT_NAME], int maxCount, int* countOut,
                                    uint32_t* atOut, bool* validOut) {
    uint32_t now = SDL_GetTicks();
    int n;
    int i;
    int j;
    int count = 0;

    if (*validOut && ((uint32_t) (now - *atOut) < 1000)) {
        return;
    }
    *validOut = true;
    *atOut = now;
    *countOut = 0;
    if (SDL_WasInit(SDL_INIT_AUDIO) == 0) {
        if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
            return;
        }
    }
    n = SDL_GetNumAudioDevices(capture ? 1 : 0);
    for (i = 0; (i < n) && (count < maxCount); i++) {
        const char* name = SDL_GetAudioDeviceName(i, capture ? 1 : 0);
        bool duplicate = false;

        if ((name == NULL) || (name[0] == '\0')) {
            continue;
        }
        for (j = 0; j < count; j++) {
            if (strcmp(names[j], name) == 0) {
                duplicate = true;
                break;
            }
        }
        if (duplicate) {
            continue;
        }
        snprintf(names[count], VOICE_INPUT_NAME, "%s", name);
        count++;
    }
    *countOut = count;
}

static void Voice_RefreshInputs(void) {
    Voice_RefreshDeviceList(1, sInputNames, VOICE_MAX_INPUTS, &sInputCount, &sInputsAt, &sInputsValid);
}

static void Voice_RefreshOutputs(void) {
    Voice_RefreshDeviceList(0, sOutputNames, VOICE_MAX_OUTPUTS, &sOutputCount, &sOutputsAt, &sOutputsValid);
}

int32_t CoopVoice_InputCount(void) {
    Voice_RefreshInputs();
    return sInputCount;
}

const char* CoopVoice_InputName(int32_t index) {
    Voice_RefreshInputs();
    if ((index < 0) || (index >= sInputCount)) {
        return NULL;
    }
    return sInputNames[index];
}

int32_t CoopVoice_OutputCount(void) {
    Voice_RefreshOutputs();
    return sOutputCount;
}

const char* CoopVoice_OutputName(int32_t index) {
    Voice_RefreshOutputs();
    if ((index < 0) || (index >= sOutputCount)) {
        return NULL;
    }
    return sOutputNames[index];
}

void CoopVoice_TestSpeaking(uint32_t mask) {
    sTestSpeaking = mask & ((1u << COOP_VOICE_PLAYERS) - 1u);
    sTestSpeakingOn = true;
}

static uint32_t Voice_LiveSpeakingMask(uint32_t* until) {
    uint32_t mask = 0;
    uint32_t now;
    int i;

    if (!sOpen || !sVoiceOn) {
        return 0;
    }
    now = SDL_GetTicks();
    for (i = 0; i < COOP_VOICE_PLAYERS; i++) {
        if ((until[i] != 0) && ((int32_t) (until[i] - now) > 0)) {
            mask |= 1u << i;
        } else {
            until[i] = 0;
        }
    }
    return mask;
}

uint32_t CoopVoice_SpeakingMask(void) {
    if (sTestSpeakingOn) {
        return sTestSpeaking;
    }
    return Voice_LiveSpeakingMask(sSpeakingUntil);
}

uint32_t CoopVoice_PrivateSpeakingMask(void) {
    return Voice_LiveSpeakingMask(sPrivateSpeakingUntil);
}

bool CoopVoice_IsSpeaking(int32_t slot) {
    if ((slot < 0) || (slot >= COOP_VOICE_PLAYERS)) {
        return false;
    }
    return (CoopVoice_SpeakingMask() & (1u << slot)) != 0;
}

bool CoopVoice_PttDown(void) {
    uint16_t buttons;
    bool modifierDown;
    bool dpadAny;

    if (Voice_KeyDown("gCoopVoicePushToTalkKey", "V")) {
        return true;
    }
    buttons = gControllerHold[Voice_LocalPad()].button;
    modifierDown = (buttons & L_TRIG) != 0;
    dpadAny = (buttons & (U_JPAD | D_JPAD | L_JPAD | R_JPAD)) != 0;
    return CoopVoice_PadTeamPtt(modifierDown, dpadAny);
}

int CoopVoice_RadioTarget(void) {
    return (sOpen && sVoiceOn) ? sRadioKeys.target : -1;
}

bool CoopVoice_RadioTalking(void) {
    return sOpen && sVoiceOn && sRadioKeys.talkHeld && (sRadioKeys.target >= 0);
}

int CoopVoice_RadioNotice(void) {
    if (!sOpen || !sVoiceOn) {
        return -2;
    }
    return CoopVoice_RadioKeysNotice(&sRadioKeys, SDL_GetTicks());
}

bool CoopVoice_RadioLine(char* out, size_t cap) {
    uint32_t privateMask;
    int target;
    int notice;
    int sender;
    const char* key;

    if ((out == NULL) || (cap == 0)) {
        return false;
    }
    out[0] = '\0';
    if (!sOpen || !sVoiceOn) {
        return false;
    }
    privateMask = CoopVoice_PrivateSpeakingMask();
    if (privateMask != 0) {
        for (sender = 0; (sender < COOP_VOICE_PLAYERS) && ((privateMask & (1u << sender)) == 0); sender++) {
        }
        snprintf(out, cap, "RADIO: %s -> YOU",
                 (sSlotNames[sender][0] != '\0') ? sSlotNames[sender] : "PLAYER");
        return true;
    }
    target = sRadioKeys.target;
    notice = CoopVoice_RadioKeysNotice(&sRadioKeys, SDL_GetTicks());
    if ((target >= 0) && (target < COOP_VOICE_PLAYERS)) {
        const char* label = (sSlotNames[target][0] != '\0') ? sSlotNames[target] : "PLAYER";

        if (CoopVoice_RadioTalking()) {
            snprintf(out, cap, "RADIO: %s - TALKING", label);
        } else {
            key = CVarGetString("gCoopVoiceRadioKey", "G");
            if ((key == NULL) || (key[0] == '\0')) {
                key = "G";
            }
            snprintf(out, cap, "RADIO: %s [%s / L3+UP]", label, key);
        }
        return true;
    }
    if (notice == -1) {
        snprintf(out, cap, "RADIO: OFF");
        return true;
    }
    return false;
}

#endif
