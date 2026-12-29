// Tests the real voice entry points in voice.c (CoopVoice_Update, CoopVoice_Message, CoopVoice_PrivateMessage,
// CoopVoice_SpeakingMask, CoopVoice_PrivateSpeakingMask, CoopVoice_RadioLine) with fake SDL, CVar, player and
// session/transport stubs. The fakes satisfy the compiler; nothing here is a real SDL or session implementation.

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "SDL2/SDL.h"

#include "port/coop/net/protocol.h"
#include "port/coop/session/session.h"
#include "port/coop/voice/voice.h"
#include "port/coop/voice/voice_protocol.h"
#include "port/coop/voice/voice_route.h"

#include "global.h"

#define FAKE_ROW 64

typedef struct {
    int peer;
    uint16_t msgId;
    uint16_t size;
    uint8_t data[256];
} SentPacket;

struct CoopSession {
    int self;
    uint32_t ownMask;
    bool levelStarted;
    int peerSeatCount[COOP_NET_MAX_PEERS];
    int peerSeat[COOP_NET_MAX_PEERS][2];
    int playerPeer[COOP_SESSION_PLAYERS];
    int partner[COOP_SESSION_PLAYERS];
    CoopRoster roster;
    CoopSessionNames names;
};

static CoopSession sSession;
static Player sPlayers[4];
static SentPacket sSent[FAKE_ROW];
static int sSentCount;
static int sCheckCount;
static int sFailCount;
static int sCvarVoice;
static int sCvarPushToTalk;
static int sCvarGate;
static int sCvarPrivate;
static int sCvarPrivateVolume;
static int sCvarRadio;
static int sCvarMute;
static int sCvarSlotVolume[4];
static int sCvarMonitor;
static int sCvarMonitorRadio;
static int sCvarMonitorVolume;
static int sCvarMonitorTalkOnly;
static int sCvarSelfMute;
static char sCvarKeyTap[16];
static char sCvarKeyTalk[16];
static char sCvarKeyPtt[16];
static char sCvarKeyMute[16];
static char sCvarInput[128];
static char sCvarOutput[128];
static bool sIsCoop;
static int sLocalIndex;
static int sPlayerCount;
static int sParked[4];

int gGameState = GSTATE_PLAY;
Player* gPlayer = sPlayers;
int gMainController;
OSContPad gControllerHold[4];

static void Check(int ok, const char* what) {
    sCheckCount++;
    if (!ok) {
        sFailCount++;
        printf("FAIL %s\n", what);
    }
}

int CVarGetInteger(const char* name, int defaultValue) {
    if (strcmp(name, "gCoopVoice") == 0) {
        return sCvarVoice;
    }
    if (strcmp(name, "gCoopVoicePushToTalk") == 0) {
        return sCvarPushToTalk;
    }
    if (strcmp(name, "gCoopVoiceGate") == 0) {
        return sCvarGate;
    }
    if (strcmp(name, "gCoopVoicePrivate") == 0) {
        return sCvarPrivate;
    }
    if (strcmp(name, "gCoopVoicePrivateVolume") == 0) {
        return sCvarPrivateVolume;
    }
    if (strcmp(name, "gCoopVoiceRadio") == 0) {
        return sCvarRadio;
    }
    if (strcmp(name, "gCoopVoiceMonitor") == 0) {
        return sCvarMonitor;
    }
    if (strcmp(name, "gCoopVoiceMonitorRadio") == 0) {
        return sCvarMonitorRadio;
    }
    if (strcmp(name, "gCoopVoiceMonitorVolume") == 0) {
        return sCvarMonitorVolume;
    }
    if (strcmp(name, "gCoopVoiceMonitorTalkOnly") == 0) {
        return sCvarMonitorTalkOnly;
    }
    if (strcmp(name, "gCoopVoiceSelfMute") == 0) {
        return sCvarSelfMute;
    }
    if (strcmp(name, "gCoopVoiceMute") == 0) {
        return sCvarMute;
    }
    if (strncmp(name, "gCoopVoiceVolumeP", 17) == 0) {
        int slot = name[17] - '1';
        if ((slot >= 0) && (slot < 4)) {
            return sCvarSlotVolume[slot];
        }
    }
    return defaultValue;
}

void CVarSetInteger(const char* name, int value) {
    if (strcmp(name, "gCoopVoiceSelfMute") == 0) {
        sCvarSelfMute = value;
    } else if (strcmp(name, "gCoopVoice") == 0) {
        sCvarVoice = value;
    } else if (strcmp(name, "gCoopVoiceMonitor") == 0) {
        sCvarMonitor = value;
    }
}

const char* CVarGetString(const char* name, const char* defaultValue) {
    if (strcmp(name, "gCoopVoiceRadioTargetKey") == 0) {
        return sCvarKeyTap;
    }
    if (strcmp(name, "gCoopVoiceRadioKey") == 0) {
        return sCvarKeyTalk;
    }
    if (strcmp(name, "gCoopVoicePushToTalkKey") == 0) {
        return sCvarKeyPtt;
    }
    if (strcmp(name, "gCoopVoiceMuteKey") == 0) {
        return sCvarKeyMute;
    }
    if (strcmp(name, "gCoopVoiceInput") == 0) {
        return sCvarInput;
    }
    if (strcmp(name, "gCoopVoiceOutput") == 0) {
        return sCvarOutput;
    }
    return defaultValue;
}

// ---- Fake SDL ----
static Uint32 sTicks;
static Uint8 sKeys[32];
static uint8_t sMic[65536];
static Uint32 sMicLen;
static Uint32 sMicPos;
static uint8_t sFakePlayback[65536];
static Uint32 sFakePlaybackLen;
static int sFakeOpenCapture;
static int sFakeOpenPlayback;
static char sFakeOpenCaptureName[128];
static char sFakeOpenPlaybackName[128];
static const char* const sFakeInputs[] = { "Mic A", "Mic B" };
static const char* const sFakeOutputs[] = { "Speakers A", "Headphones B" };

void FakeSdl_Reset(void) {
    sTicks = 0;
    memset(sKeys, 0, sizeof(sKeys));
    sMicLen = 0;
    sMicPos = 0;
    sFakePlaybackLen = 0;
    sFakeOpenCapture = 0;
    sFakeOpenPlayback = 0;
    sFakeOpenCaptureName[0] = '\0';
    sFakeOpenPlaybackName[0] = '\0';
}

const char* FakeSdl_OpenedName(int capture) {
    return capture ? sFakeOpenCaptureName : sFakeOpenPlaybackName;
}

void FakeSdl_ClearPlayback(void) {
    sFakePlaybackLen = 0;
}

Uint32 FakeSdl_PlaybackSize(void) {
    return sFakePlaybackLen;
}

const uint8_t* FakeSdl_PlaybackData(void) {
    return sFakePlayback;
}

int FakeSdl_DeviceIsOpen(int capture) {
    return capture ? (sFakeOpenCapture > 0) : (sFakeOpenPlayback > 0);
}

void FakeSdl_SetKey(int scancode, int down) {
    if ((scancode > 0) && (scancode < (int) sizeof(sKeys))) {
        sKeys[scancode] = down ? 1 : 0;
    }
}

void FakeSdl_SetTicks(Uint32 ticks) {
    sTicks = ticks;
}

void FakeSdl_ClearMic(void) {
    sMicLen = 0;
    sMicPos = 0;
}

void FakeSdl_FeedFrames(int frames, float amp, float hz) {
    int f;
    int i;

    if (frames < 1) {
        frames = 1;
    }
    for (f = 0; f < frames; f++) {
        for (i = 0; i < COOP_VOICE_FRAME_SAMPLES; i++) {
            float v = amp * sinf(2.0f * 3.14159265358979323846f * hz * (float) i / (float) COOP_VOICE_RATE);
            int16_t sample = (int16_t) lrintf(v);

            if (sMicLen + 2 <= sizeof(sMic)) {
                memcpy(sMic + sMicLen, &sample, 2);
                sMicLen += 2;
            }
        }
    }
}

void FakeSdl_FeedTone(float amp, float hz) {
    sMicLen = 0;
    sMicPos = 0;
    FakeSdl_FeedFrames(1, amp, hz);
}

void FakeSdl_FeedLoudFrame(void) {
    FakeSdl_FeedTone(12000.0f, 440.0f);
}

void FakeSdl_FeedQuietFrame(void) {
    FakeSdl_FeedTone(1.0f, 440.0f);
}

Uint32 SDL_WasInit(Uint32 flags) {
    (void) flags;
    return SDL_INIT_AUDIO | SDL_INIT_VIDEO | SDL_INIT_EVENTS;
}

int SDL_InitSubSystem(Uint32 flags) {
    (void) flags;
    return 0;
}

const Uint8* SDL_GetKeyboardState(int* numkeys) {
    if (numkeys != NULL) {
        *numkeys = (int) sizeof(sKeys);
    }
    return sKeys;
}

SDL_Scancode SDL_GetScancodeFromName(const char* name) {
    static const char* names[] = { "?", "T", "G", "V", "1", "2", "3", "4", "M", "F8" };
    int i;

    if (name == NULL) {
        return SDL_SCANCODE_UNKNOWN;
    }
    for (i = 1; i < (int) (sizeof(names) / sizeof(names[0])); i++) {
        if (strcmp(name, names[i]) == 0) {
            return i;
        }
    }
    return SDL_SCANCODE_UNKNOWN;
}

Uint32 SDL_GetTicks(void) {
    return sTicks;
}

SDL_AudioDeviceID SDL_OpenAudioDevice(const char* name, int iscapture, const SDL_AudioSpec* desired,
                                      SDL_AudioSpec* obtained, int allowed_changes) {
    (void) allowed_changes;
    if ((name != NULL) && (name[0] != '\0')) {
        const char* const* list = iscapture ? sFakeInputs : sFakeOutputs;
        int count = iscapture ? (int) (sizeof(sFakeInputs) / sizeof(sFakeInputs[0]))
                              : (int) (sizeof(sFakeOutputs) / sizeof(sFakeOutputs[0]));
        int found = 0;
        int i;

        for (i = 0; i < count; i++) {
            if (strcmp(list[i], name) == 0) {
                found = 1;
                break;
            }
        }
        if (!found) {
            return 0;
        }
    }
    if (obtained != NULL) {
        *obtained = *desired;
    }
    if (iscapture) {
        sFakeOpenCapture++;
        snprintf(sFakeOpenCaptureName, sizeof(sFakeOpenCaptureName), "%s", (name != NULL) ? name : "");
    } else {
        sFakeOpenPlayback++;
        snprintf(sFakeOpenPlaybackName, sizeof(sFakeOpenPlaybackName), "%s", (name != NULL) ? name : "");
    }
    return iscapture ? 2 : 1;
}

void SDL_PauseAudioDevice(SDL_AudioDeviceID dev, int pause_on) {
    (void) dev;
    (void) pause_on;
}

void SDL_CloseAudioDevice(SDL_AudioDeviceID dev) {
    if ((dev == 2) && (sFakeOpenCapture > 0)) {
        sFakeOpenCapture--;
    } else if ((dev == 1) && (sFakeOpenPlayback > 0)) {
        sFakeOpenPlayback--;
    }
}

Uint32 SDL_GetQueuedAudioSize(SDL_AudioDeviceID dev) {
    if (dev == 2) {
        return sMicLen - sMicPos;
    }
    return 0; // playback queue is always empty, so every tick mixes
}

Uint32 SDL_DequeueAudio(SDL_AudioDeviceID dev, void* data, Uint32 len) {
    Uint32 avail;
    Uint32 take;

    if (dev != 2) {
        return 0;
    }
    avail = sMicLen - sMicPos;
    take = (len < avail) ? len : avail;
    if (take > 0) {
        memcpy(data, sMic + sMicPos, take);
        sMicPos += take;
    }
    return take;
}

int SDL_QueueAudio(SDL_AudioDeviceID dev, const void* data, Uint32 len) {
    if ((dev == 1) && (data != NULL) && (len > 0)) {
        Uint32 room = (Uint32) sizeof(sFakePlayback) - sFakePlaybackLen;
        Uint32 take = (len < room) ? len : room;

        if (take > 0) {
            memcpy(sFakePlayback + sFakePlaybackLen, data, take);
            sFakePlaybackLen += take;
        }
    }
    return 0;
}

SDL_AudioStream* SDL_NewAudioStream(uint16_t src_format, uint8_t src_channels, int src_rate, uint16_t dst_format,
                                    uint8_t dst_channels, int dst_rate) {
    (void) src_format;
    (void) src_channels;
    (void) src_rate;
    (void) dst_format;
    (void) dst_channels;
    (void) dst_rate;
    return NULL;
}

void SDL_FreeAudioStream(SDL_AudioStream* stream) {
    (void) stream;
}

int SDL_AudioStreamPut(SDL_AudioStream* stream, const void* buf, int len) {
    (void) stream;
    (void) buf;
    (void) len;
    return 0;
}

int SDL_AudioStreamAvailable(SDL_AudioStream* stream) {
    (void) stream;
    return 0;
}

int SDL_AudioStreamGet(SDL_AudioStream* stream, void* buf, int len) {
    (void) stream;
    (void) buf;
    (void) len;
    return 0;
}

int SDL_GetNumAudioDevices(int iscapture) {
    return iscapture ? (int) (sizeof(sFakeInputs) / sizeof(sFakeInputs[0]))
                     : (int) (sizeof(sFakeOutputs) / sizeof(sFakeOutputs[0]));
}

const char* SDL_GetAudioDeviceName(int index, int iscapture) {
    const char* const* list = iscapture ? sFakeInputs : sFakeOutputs;
    int count = iscapture ? (int) (sizeof(sFakeInputs) / sizeof(sFakeInputs[0]))
                          : (int) (sizeof(sFakeOutputs) / sizeof(sFakeOutputs[0]));

    if ((index < 0) || (index >= count)) {
        return NULL;
    }
    return list[index];
}

// ---- Fake session and player queries ----
bool CoopSession_Send(CoopSession* s, int peer, uint16_t msgId, const void* data, uint16_t size, CoopNetLane lane) {
    (void) s;
    (void) lane;
    if (sSentCount < FAKE_ROW) {
        SentPacket* packet = &sSent[sSentCount];

        packet->peer = peer;
        packet->msgId = msgId;
        packet->size = size;
        memset(packet->data, 0, sizeof(packet->data));
        if ((data != NULL) && (size <= sizeof(packet->data))) {
            memcpy(packet->data, data, size);
        }
    }
    sSentCount++;
    return true;
}

int CoopSession_Self(const CoopSession* s) {
    return s->self;
}

bool CoopSession_IsSelf(const CoopSession* s, int player) {
    return (player >= 0) && (player < COOP_SESSION_PLAYERS) && ((s->ownMask & (1u << player)) != 0);
}

int CoopSession_PeerSeatCount(const CoopSession* s, int peer) {
    if ((peer < 0) || (peer >= COOP_NET_MAX_PEERS)) {
        return -1;
    }
    return s->peerSeatCount[peer];
}

int CoopSession_PeerSeat(const CoopSession* s, int peer, int index) {
    if ((peer < 0) || (peer >= COOP_NET_MAX_PEERS) || (index < 0) || (index >= 2)) {
        return -1;
    }
    return s->peerSeat[peer][index];
}

int CoopSession_PlayerPeer(const CoopSession* s, int player) {
    if ((player < 0) || (player >= COOP_SESSION_PLAYERS)) {
        return -1;
    }
    return s->playerPeer[player];
}

bool CoopSession_LevelStarted(const CoopSession* s) {
    return s->levelStarted;
}

const CoopRoster* CoopSession_Roster(const CoopSession* s) {
    return &s->roster;
}

const CoopSessionNames* CoopSession_Names(const CoopSession* s) {
    return &s->names;
}

int CoopSession_Partner(const CoopSession* s, int player) {
    if ((player < 0) || (player >= COOP_SESSION_PLAYERS)) {
        return -1;
    }
    return s->partner[player];
}

const char* CoopSession_CharacterName(uint8_t character) {
    static const char* names[] = {"", "UNPICKED", "FOX", "FALCO", "SLIPPY", "PEPPY"};

    return (character < (sizeof(names) / sizeof(names[0]))) ? names[character] : NULL;
}

int32_t CoopPlayers_IsCoop(void) {
    return sIsCoop ? 1 : 0;
}

int32_t CoopPlayers_LocalIndex(void) {
    return sLocalIndex;
}

int32_t CoopPlayers_Count(void) {
    return sPlayerCount;
}

int32_t CoopPlayers_IsParked(int32_t index) {
    if ((index < 0) || (index >= 4)) {
        return 0;
    }
    return sParked[index];
}

// ---- Test helpers ----
static void ResetAll(bool host) {
    int i;

    memset(&sSession, 0, sizeof(sSession));
    for (i = 0; i < COOP_SESSION_PLAYERS; i++) {
        sSession.playerPeer[i] = -1;
        sSession.partner[i] = -1;
    }
    sCvarVoice = 1;
    sCvarPushToTalk = 0;
    sCvarGate = COOP_VOICE_GATE_DEFAULT_DB;
    sCvarPrivate = 1;
    sCvarPrivateVolume = 100;
    sCvarRadio = 1;
    sCvarMonitor = 0;
    sCvarMonitorRadio = 0;
    sCvarMonitorVolume = 100;
    sCvarMonitorTalkOnly = 0;
    sCvarSelfMute = 0;
    sCvarMute = 0;
    for (i = 0; i < 4; i++) {
        sCvarSlotVolume[i] = 100;
        sPlayers[i].pos.x = 0.0f;
        sPlayers[i].pos.y = 0.0f;
        sPlayers[i].trueZpos = 0.0f;
        sPlayers[i].zPath = 0.0f;
        sParked[i] = 0;
    }
    strcpy(sCvarKeyTap, "T");
    strcpy(sCvarKeyTalk, "G");
    strcpy(sCvarKeyPtt, "V");
    strcpy(sCvarKeyMute, "M");
    sCvarInput[0] = '\0';
    sCvarOutput[0] = '\0';
    sIsCoop = true;
    sLocalIndex = 0;
    sPlayerCount = 4;
    gGameState = GSTATE_PLAY;
    gMainController = 0;
    memset(gControllerHold, 0, sizeof(gControllerHold));
    FakeSdl_Reset();
    sSentCount = 0;
    sSession.levelStarted = true;
    sSession.roster.character[0] = COOP_CHARACTER_FOX;
    sSession.roster.character[1] = COOP_CHARACTER_FALCO;
    sSession.roster.character[2] = COOP_CHARACTER_SLIPPY;
    sSession.roster.character[3] = COOP_CHARACTER_PEPPY;
    strcpy(sSession.names.name[0], "ALICE");
    strcpy(sSession.names.name[1], "BOB");
    strcpy(sSession.names.name[2], "CAROL");
    strcpy(sSession.names.name[3], "DAVE");
    if (host) {
        sSession.self = 0;
        sSession.ownMask = 1u << 0;
        for (i = 0; i < COOP_NET_MAX_PEERS; i++) {
            sSession.peerSeatCount[i] = 1;
            sSession.peerSeat[i][0] = i + 1;
            sSession.playerPeer[i + 1] = i;
        }
    } else {
        sSession.self = 1;
        sSession.ownMask = 1u << 1;
        sSession.peerSeatCount[0] = 1;
        sSession.peerSeat[0][0] = 1;
        sSession.playerPeer[0] = 0;
    }
}

static void OpenVoice(CoopSession* s, Uint32 now) {
    FakeSdl_SetTicks(now);
    CoopVoice_Update(s, now, false);
}

static void CloseVoice(CoopSession* s, Uint32 now) {
    int saved = sCvarVoice;

    sCvarVoice = 0;
    FakeSdl_SetTicks(now);
    CoopVoice_Update(s, now, false);
    sCvarVoice = saved;
}

static int CountSentTo(int peer, uint16_t msgId) {
    int i;
    int count = 0;

    for (i = 0; (i < sSentCount) && (i < FAKE_ROW); i++) {
        if ((sSent[i].peer == peer) && (sSent[i].msgId == msgId)) {
            count++;
        }
    }
    return count;
}

static int LastSent(uint16_t msgId, SentPacket* out) {
    int i;

    for (i = sSentCount - 1; i >= 0; i--) {
        if ((i < FAKE_ROW) && (sSent[i].msgId == msgId)) {
            *out = sSent[i];
            return 1;
        }
    }
    return 0;
}

static int FirstSentTo(int peer, uint16_t msgId, SentPacket* out) {
    int i;

    for (i = 0; (i < sSentCount) && (i < FAKE_ROW); i++) {
        if ((sSent[i].peer == peer) && (sSent[i].msgId == msgId)) {
            *out = sSent[i];
            return 1;
        }
    }
    return 0;
}

static void FillLoud(int16_t* samples) {
    int i;

    for (i = 0; i < COOP_VOICE_FRAME_SAMPLES; i++) {
        samples[i] = (int16_t) lrintf(12000.0f * sinf(2.0f * 3.14159265358979323846f * 440.0f * (float) i /
                                                         (float) COOP_VOICE_RATE));
    }
}

static void TestHostEntryRouting(void) {
    int16_t samples[COOP_VOICE_FRAME_SAMPLES];
    uint8_t team[COOP_VOICE_PACKET_BYTES];
    uint8_t priv[COOP_VOICE_PRIVATE_PACKET_BYTES];
    SentPacket packet;
    char line[128];

    ResetAll(true);
    OpenVoice(&sSession, 100);
    Check(CoopVoice_Status()[0] != '\0', "entry host voice opens");
    FillLoud(samples);
    Check(CoopVoice_PacketWrite(team, 1, 0, samples) == COOP_VOICE_PACKET_BYTES, "entry team packet write");
    sSentCount = 0;
    CoopVoice_Message(&sSession, 0, team, COOP_VOICE_PACKET_BYTES);
    Check((sSentCount == 2) && (CountSentTo(1, COOP_MSG_VOICE) == 1) && (CountSentTo(2, COOP_MSG_VOICE) == 1),
          "entry host relays team packet to the other two clients only");
    Check(!FirstSentTo(0, COOP_MSG_VOICE, &packet), "entry host does not echo client team packet");
    Check(FirstSentTo(1, COOP_MSG_VOICE, &packet) && (packet.size == COOP_VOICE_PACKET_BYTES) &&
              (memcmp(packet.data, team, COOP_VOICE_PACKET_BYTES) == 0),
          "entry host relay keeps team packet bytes");

    // A forged sender (peer 0 owns slot 1, not slot 2) is dropped.
    sSentCount = 0;
    Check(CoopVoice_PacketWrite(team, 2, 0, samples) == COOP_VOICE_PACKET_BYTES, "entry forged team packet write");
    CoopVoice_Message(&sSession, 0, team, COOP_VOICE_PACKET_BYTES);
    Check(sSentCount == 0, "entry host drops team packet with a forged sender");

    // Private from client slot 1 to client slot 2: one copy to peer 1 (its seat 2), peer 0 not included.
    Check(CoopVoice_PrivatePacketWrite(priv, 1, 2, 0, samples) == COOP_VOICE_PRIVATE_PACKET_BYTES,
          "entry private packet write");
    sSentCount = 0;
    CoopVoice_PrivateMessage(&sSession, 0, priv, COOP_VOICE_PRIVATE_PACKET_BYTES);
    Check((sSentCount == 1) && (CountSentTo(1, COOP_MSG_VOICE_PRIVATE) == 1),
          "entry host relays private packet to the target client only");
    Check(FirstSentTo(1, COOP_MSG_VOICE_PRIVATE, &packet) && (packet.size == COOP_VOICE_PRIVATE_PACKET_BYTES) &&
              (memcmp(packet.data, priv, COOP_VOICE_PRIVATE_PACKET_BYTES) == 0),
          "entry host private relay keeps packet bytes");

    // Forged private sender peer 0 (owns slot 1) claims sender 2.
    sSentCount = 0;
    Check(CoopVoice_PrivatePacketWrite(priv, 2, 1, 0, samples) == COOP_VOICE_PRIVATE_PACKET_BYTES,
          "entry forged private packet write");
    CoopVoice_PrivateMessage(&sSession, 0, priv, COOP_VOICE_PRIVATE_PACKET_BYTES);
    Check(sSentCount == 0, "entry host drops forged private packet");

    // Private to the host's own slot 0 is played locally and not sent anywhere.
    Check(CoopVoice_PrivatePacketWrite(priv, 1, 0, 0, samples) == COOP_VOICE_PRIVATE_PACKET_BYTES,
          "entry private to host packet write");
    sSentCount = 0;
    CoopVoice_PrivateMessage(&sSession, 0, priv, COOP_VOICE_PRIVATE_PACKET_BYTES);
    Check(sSentCount == 0, "entry host plays private-to-host locally only");
    FakeSdl_SetTicks(140);
    Check((CoopVoice_PrivateSpeakingMask() & (1u << 1)) != 0, "entry host private speaking mask from client 1");
    Check(CoopVoice_RadioLine(line, sizeof(line)) && (strstr(line, "RADIO: BOB -> YOU") != NULL),
          "entry private speaking line names the sender");

    // Host disables private playback: still relays client-to-client, does not play locally.
    CloseVoice(&sSession, 160);
    sCvarPrivate = 0;
    OpenVoice(&sSession, 180);
    Check(CoopVoice_PrivatePacketWrite(priv, 2, 3, 0, samples) == COOP_VOICE_PRIVATE_PACKET_BYTES,
          "entry private relay with private off packet write");
    sSentCount = 0;
    CoopVoice_PrivateMessage(&sSession, 1, priv, COOP_VOICE_PRIVATE_PACKET_BYTES);
    Check((sSentCount == 1) && (CountSentTo(2, COOP_MSG_VOICE_PRIVATE) == 1),
          "entry host still relays private voice with local private radio off");
    Check(CoopVoice_PrivatePacketWrite(priv, 1, 0, 0, samples) == COOP_VOICE_PRIVATE_PACKET_BYTES,
          "entry private to host with private off packet write");
    sSentCount = 0;
    CoopVoice_PrivateMessage(&sSession, 0, priv, COOP_VOICE_PRIVATE_PACKET_BYTES);
    FakeSdl_SetTicks(200);
    Check((CoopVoice_PrivateSpeakingMask() & (1u << 1)) == 0,
          "entry host refuses local private playback when private radio is off");
    CoopVoice_Shutdown();
}

static void TestClientEntryRouting(void) {
    int16_t samples[COOP_VOICE_FRAME_SAMPLES];
    uint8_t priv[COOP_VOICE_PRIVATE_PACKET_BYTES];
    char line[128];

    ResetAll(false);
    OpenVoice(&sSession, 100);
    FillLoud(samples);
    // Only the host (peer 0) may send private voice to our own seat 1.
    Check(CoopVoice_PrivatePacketWrite(priv, 0, 1, 0, samples) == COOP_VOICE_PRIVATE_PACKET_BYTES,
          "entry client private from host packet write");
    CoopVoice_PrivateMessage(&sSession, 0, priv, COOP_VOICE_PRIVATE_PACKET_BYTES);
    FakeSdl_SetTicks(120);
    Check((CoopVoice_PrivateSpeakingMask() & (1u << 0)) != 0, "entry client accepts private from host for own seat");
    Check(CoopVoice_RadioLine(line, sizeof(line)) && (strstr(line, "RADIO: ALICE -> YOU") != NULL),
          "entry client private line names the host");
    // Wrong target (seat 2 is not ours): drop.
    Check(CoopVoice_PrivatePacketWrite(priv, 0, 2, 0, samples) == COOP_VOICE_PRIVATE_PACKET_BYTES,
          "entry client private wrong target packet write");
    CoopVoice_PrivateMessage(&sSession, 0, priv, COOP_VOICE_PRIVATE_PACKET_BYTES);
    FakeSdl_SetTicks(600);
    Check((CoopVoice_PrivateSpeakingMask() & (1u << 0)) == 0, "entry client drops private for another seat");
    // A non-host peer is not trusted; peer 1 is not connected for a simple client session.
    Check(CoopVoice_PrivatePacketWrite(priv, 0, 1, 1, samples) == COOP_VOICE_PRIVATE_PACKET_BYTES,
          "entry client private non-host packet write");
    CoopVoice_PrivateMessage(&sSession, 1, priv, COOP_VOICE_PRIVATE_PACKET_BYTES);
    FakeSdl_SetTicks(620);
    Check((CoopVoice_PrivateSpeakingMask() & (1u << 0)) == 0, "entry client drops private from a non-host peer");
    CoopVoice_Shutdown();
}

static void TestCaptureAndSequences(void) {
    int16_t samples[COOP_VOICE_FRAME_SAMPLES];
    SentPacket packet;
    uint8_t sender;
    uint8_t seq;
    uint8_t target;
    int i;

    ResetAll(true);
    OpenVoice(&sSession, 100);
    sSentCount = 0;

    // Open microphone: one loud frame sends one team packet to each client, sender 0, sequence 0.
    FakeSdl_FeedLoudFrame();
    FakeSdl_SetTicks(120);
    CoopVoice_Update(&sSession, 120, false);
    Check((CountSentTo(0, COOP_MSG_VOICE) == 1) && (CountSentTo(1, COOP_MSG_VOICE) == 1) &&
              (CountSentTo(2, COOP_MSG_VOICE) == 1),
          "entry capture team packet goes to all three clients");
    Check(LastSent(COOP_MSG_VOICE, &packet) && CoopVoice_PacketRead(packet.data, packet.size, &sender, &seq, samples) &&
              (sender == 0) && (seq == 0) && (packet.size == COOP_VOICE_PACKET_BYTES),
          "entry capture team packet has sender 0 and sequence 0");

    // Second frame keeps incrementing the team sequence.
    FakeSdl_FeedLoudFrame();
    FakeSdl_SetTicks(140);
    CoopVoice_Update(&sSession, 140, false);
    Check(LastSent(COOP_MSG_VOICE, &packet) && CoopVoice_PacketRead(packet.data, packet.size, &sender, &seq, samples) &&
              (seq == 1),
          "entry capture team sequence increments");

    // UI blocked: loud capture sends nothing (team).
    sSentCount = 0;
    FakeSdl_FeedLoudFrame();
    FakeSdl_SetTicks(160);
    CoopVoice_Update(&sSession, 160, true);
    Check(sSentCount == 0, "entry capture blocked while UI is open or typing");

    // Silence gate: quiet frame is not sent, -80 turns the gate off.
    FakeSdl_FeedQuietFrame();
    FakeSdl_SetTicks(180);
    CoopVoice_Update(&sSession, 180, false);
    Check(sSentCount == 0, "entry silence gate drops a quiet team frame");
    sCvarGate = -80;
    FakeSdl_FeedQuietFrame();
    FakeSdl_SetTicks(200);
    CoopVoice_Update(&sSession, 200, false);
    Check(CountSentTo(0, COOP_MSG_VOICE) == 1, "entry gate -80 sends a quiet team frame");
    sCvarGate = COOP_VOICE_GATE_DEFAULT_DB;
    sSentCount = 0;

    // Push-to-talk with gamepad L3 alone sends team voice; L3 + D-pad suppresses it.
    sCvarPushToTalk = 1;
    gControllerHold[0].button = L_TRIG;
    FakeSdl_FeedLoudFrame();
    FakeSdl_SetTicks(220);
    CoopVoice_Update(&sSession, 220, false);
    Check(CountSentTo(0, COOP_MSG_VOICE) == 1, "entry L3 alone is team push-to-talk");
    sSentCount = 0;
    gControllerHold[0].button = L_TRIG | L_JPAD;
    FakeSdl_FeedLoudFrame();
    FakeSdl_SetTicks(240);
    CoopVoice_Update(&sSession, 240, false);
    Check(CountSentTo(0, COOP_MSG_VOICE) == 0, "entry L3 + D-pad suppresses team voice");
    gControllerHold[0].button = 0;
    sCvarPushToTalk = 0;
    sSentCount = 0;

    // Close and reopen: select target 1 with T, hold G, capture a frame. Private sequence starts at 0.
    CloseVoice(&sSession, 260);
    OpenVoice(&sSession, 280);
    sSentCount = 0;
    FakeSdl_SetKey(1, 1); // T
    FakeSdl_SetTicks(300);
    CoopVoice_Update(&sSession, 300, false);
    FakeSdl_SetKey(1, 0);
    Check(CoopVoice_RadioTarget() == 1, "entry radio target key selects slot 1 after reopen");
    FakeSdl_SetKey(2, 1); // G
    FakeSdl_FeedLoudFrame();
    FakeSdl_SetTicks(320);
    CoopVoice_Update(&sSession, 320, false);
    Check((sSentCount == 1) && (CountSentTo(0, COOP_MSG_VOICE_PRIVATE) == 1),
          "entry private capture sends to the target peer only");
    Check(LastSent(COOP_MSG_VOICE_PRIVATE, &packet) &&
              CoopVoice_PrivatePacketRead(packet.data, packet.size, &sender, &target, &seq, samples) &&
              (sender == 0) && (target == 1) && (seq == 0),
          "entry private capture packet header and sequence 0");

    // UI blocked private capture sends nothing.
    sSentCount = 0;
    FakeSdl_FeedLoudFrame();
    FakeSdl_SetTicks(340);
    CoopVoice_Update(&sSession, 340, true);
    Check(sSentCount == 0, "entry private capture blocked while UI is open or typing");

    // Close/reopen again: radio target resets OFF, private sequence continues at 1.
    FakeSdl_SetKey(2, 0);
    CloseVoice(&sSession, 360);
    OpenVoice(&sSession, 380);
    Check(CoopVoice_RadioTarget() == -1, "entry radio target resets to OFF after close/reopen");
    FakeSdl_SetTicks(400);
    CoopVoice_Update(&sSession, 400, false);
    FakeSdl_SetKey(1, 1);
    FakeSdl_SetTicks(420);
    CoopVoice_Update(&sSession, 420, false);
    FakeSdl_SetKey(1, 0);
    FakeSdl_SetKey(2, 1);
    sSentCount = 0;
    FakeSdl_FeedLoudFrame();
    FakeSdl_SetTicks(440);
    CoopVoice_Update(&sSession, 440, false);
    Check(LastSent(COOP_MSG_VOICE_PRIVATE, &packet) &&
              CoopVoice_PrivatePacketRead(packet.data, packet.size, &sender, &target, &seq, samples) &&
              (seq == 1),
          "entry private sequence continues across voice close/reopen");
    FakeSdl_SetKey(2, 0);

    // Direct target key: hold T and press 3 to select slot 2 (P3); release then direct select.
    FakeSdl_SetKey(1, 1);
    FakeSdl_SetKey(6, 1); // key "3"
    FakeSdl_SetTicks(460);
    CoopVoice_Update(&sSession, 460, false);
    Check(CoopVoice_RadioTarget() == 2, "entry direct 1-4 key selects a target while target key is held");
    FakeSdl_SetKey(1, 0);
    FakeSdl_SetKey(6, 0);
    FakeSdl_SetTicks(480);
    CoopVoice_Update(&sSession, 480, false);

    // L3 + D-pad right cycles the target from slot 2 to slot 3; D-pad down turns it OFF.
    gControllerHold[0].button = L_TRIG | R_JPAD;
    FakeSdl_SetTicks(500);
    CoopVoice_Update(&sSession, 500, false);
    Check(CoopVoice_RadioTarget() == 3, "entry L3 + D-pad right cycles private target");
    gControllerHold[0].button = 0;
    FakeSdl_SetTicks(520);
    CoopVoice_Update(&sSession, 520, false);
    gControllerHold[0].button = L_TRIG | D_JPAD;
    FakeSdl_SetTicks(540);
    CoopVoice_Update(&sSession, 540, false);
    Check(CoopVoice_RadioTarget() == -1, "entry L3 + D-pad down turns private target off");
    gControllerHold[0].button = 0;
    FakeSdl_SetTicks(560);
    CoopVoice_Update(&sSession, 560, false);

    for (i = 0; i < COOP_VOICE_FRAME_SAMPLES; i++) {
        samples[i] = 0;
    }
    CoopVoice_Shutdown();
}

static void TestLobbyRadioAndFallbackName(void) {
    char line[128];
    int16_t samples[COOP_VOICE_FRAME_SAMPLES];
    uint8_t priv[COOP_VOICE_PRIVATE_PACKET_BYTES];

    ResetAll(true);
    sSession.levelStarted = false;
    gGameState = GSTATE_PLAY - 1;
    // Lobby: slot 1 is joined but unpicked, slot 2 unpicked, slot 3 nobody.
    sSession.roster.character[0] = COOP_CHARACTER_FOX;
    sSession.roster.character[1] = COOP_CHARACTER_UNPICKED;
    sSession.roster.character[2] = COOP_CHARACTER_UNPICKED;
    sSession.roster.character[3] = COOP_CHARACTER_NO_PLAYER;
    strcpy(sSession.names.name[1], "LOUIE");
    sSession.names.name[2][0] = '\0';
    OpenVoice(&sSession, 100);
    Check(CoopVoice_RadioLine(line, sizeof(line)) == false, "entry lobby has no radio line at startup");

    // T cycles through joined unpicked seats in the lobby.
    FakeSdl_SetKey(1, 1);
    FakeSdl_SetTicks(120);
    CoopVoice_Update(&sSession, 120, false);
    FakeSdl_SetKey(1, 0);
    Check(CoopVoice_RadioTarget() == 1, "entry lobby cycle includes unpicked joined seat");
    Check(CoopVoice_RadioLine(line, sizeof(line)) && (strstr(line, "RADIO: LOUIE [G / L3+UP]") != NULL),
          "entry lobby radio line uses session name and talk key hint");

    // Release T and let one tick see it, so the next press is a fresh rising edge.
    FakeSdl_SetTicks(130);
    CoopVoice_Update(&sSession, 130, false);
    // Next target uses P<n> fallback when neither a name nor a picked character exists.
    FakeSdl_SetKey(1, 1);
    FakeSdl_SetTicks(140);
    CoopVoice_Update(&sSession, 140, false);
    FakeSdl_SetKey(1, 0);
    Check(CoopVoice_RadioTarget() == 2, "entry lobby cycle reaches the next unpicked joined seat");
    Check(CoopVoice_RadioLine(line, sizeof(line)) && (strstr(line, "RADIO: P3 [G / L3+UP]") != NULL),
          "entry radio line falls back to P<n> for an unnamed unpicked seat");

    // An incoming private frame to the host's own slot in the lobby sets the private mark and line.
    FillLoud(samples);
    Check(CoopVoice_PrivatePacketWrite(priv, 1, 0, 0, samples) == COOP_VOICE_PRIVATE_PACKET_BYTES,
          "entry lobby private packet write");
    CoopVoice_PrivateMessage(&sSession, 0, priv, COOP_VOICE_PRIVATE_PACKET_BYTES);
    FakeSdl_SetTicks(160);
    Check((CoopVoice_PrivateSpeakingMask() & (1u << 1)) != 0, "entry lobby private speaking mask");
    Check(CoopVoice_RadioLine(line, sizeof(line)) && (strstr(line, "RADIO: LOUIE -> YOU") != NULL),
          "entry lobby private mark names the sender");
    CoopVoice_Shutdown();
}

static void FillTone(int16_t* samples, float amp, float hz) {
    int i;

    for (i = 0; i < COOP_VOICE_FRAME_SAMPLES; i++) {
        samples[i] = (int16_t) lrintf(amp * sinf(2.0f * 3.14159265358979323846f * hz * (float) i /
                                         (float) COOP_VOICE_RATE));
    }
}

static double RmsOf(const int16_t* samples, int count) {
    double sum = 0.0;
    int i;

    for (i = 0; i < count; i++) {
        sum += (double) samples[i] * (double) samples[i];
    }
    return sqrt(sum / (double) count);
}

static int PlaybackAllZero(Uint32 bytes) {
    const uint8_t* data = FakeSdl_PlaybackData();
    Uint32 i;

    for (i = 0; i < bytes; i++) {
        if (data[i] != 0) {
            return 0;
        }
    }
    return 1;
}

static void TestMicMonitor(void) {
    int16_t expected[COOP_VOICE_FRAME_SAMPLES];
    int16_t raw[COOP_VOICE_FRAME_SAMPLES];
    const int16_t* out;
    double rawRms;
    double filteredRms;
    int i;

    // Monitor only: no session, voice off, UI blocked (as in the Co-op window).
    ResetAll(true);
    sCvarVoice = 0;
    sCvarMonitor = 1;
    sCvarMonitorRadio = 0;
    sCvarMonitorVolume = 100;
    FakeSdl_ClearPlayback();
    FakeSdl_FeedLoudFrame();
    FakeSdl_SetTicks(100);
    CoopVoice_Update(NULL, 100, true);
    Check(CoopVoice_MonitorStatus()[0] != '\0', "monitor opens with no session and voice off");
    Check(FakeSdl_DeviceIsOpen(0) && FakeSdl_DeviceIsOpen(1), "monitor opens playback and microphone");
    Check(CoopVoice_Status()[0] == '\0', "voice status stays empty in monitor-only mode");
    FakeSdl_ClearPlayback();
    FakeSdl_SetTicks(120);
    CoopVoice_Update(NULL, 120, true);
    FillLoud(expected);
    Check(FakeSdl_PlaybackSize() == COOP_VOICE_FRAME_BYTES, "monitor queues one 20 ms frame while UI blocked");
    Check(memcmp(FakeSdl_PlaybackData(), expected, COOP_VOICE_FRAME_BYTES) == 0,
          "unfiltered monitor at 100 percent plays the captured frame");
    CoopVoice_Shutdown();
    Check(!FakeSdl_DeviceIsOpen(0) && !FakeSdl_DeviceIsOpen(1), "shutdown closes monitor audio devices");

    // Monitor only with a session: no voice packets go out and radio stays off.
    ResetAll(true);
    sCvarVoice = 0;
    sCvarMonitor = 1;
    sCvarMonitorRadio = 0;
    sCvarMonitorVolume = 100;
    FakeSdl_FeedLoudFrame();
    FakeSdl_SetTicks(100);
    CoopVoice_Update(&sSession, 100, false);
    Check(sSentCount == 0, "monitor-only session sends no team packets");
    Check((CoopVoice_RadioTarget() == -1) && (CoopVoice_SpeakingMask() == 0),
          "monitor-only session leaves radio and speaking marks off");
    FakeSdl_ClearPlayback();
    FakeSdl_SetTicks(120);
    CoopVoice_Update(&sSession, 120, false);
    Check(FakeSdl_PlaybackSize() == COOP_VOICE_FRAME_BYTES, "monitor plays with a session while voice is off");
    CoopVoice_Shutdown();

    // Voice on, UI blocked: voice capture stays blocked, monitor still plays.
    ResetAll(true);
    sCvarVoice = 1;
    sCvarMonitor = 1;
    sCvarMonitorRadio = 0;
    sCvarMonitorVolume = 100;
    FakeSdl_FeedLoudFrame();
    FakeSdl_SetTicks(100);
    CoopVoice_Update(&sSession, 100, true);
    Check(sSentCount == 0, "monitor with UI blocked still sends no voice packets");
    FakeSdl_ClearPlayback();
    FakeSdl_SetTicks(120);
    CoopVoice_Update(&sSession, 120, true);
    Check(FakeSdl_PlaybackSize() == COOP_VOICE_FRAME_BYTES, "monitor plays while UI blocks voice capture");
    CoopVoice_Shutdown();

    // Voice on, open microphone: sending still works and monitor plays the same frame locally.
    ResetAll(true);
    sCvarVoice = 1;
    sCvarMonitor = 1;
    sCvarMonitorRadio = 0;
    sCvarMonitorVolume = 100;
    FakeSdl_FeedLoudFrame();
    FakeSdl_SetTicks(100);
    CoopVoice_Update(&sSession, 100, false);
    Check(CountSentTo(0, COOP_MSG_VOICE) == 1, "voice and monitor together still send a team packet");
    FakeSdl_ClearPlayback();
    FakeSdl_SetTicks(120);
    CoopVoice_Update(&sSession, 120, false);
    Check(FakeSdl_PlaybackSize() == COOP_VOICE_FRAME_BYTES, "monitor plays alongside voice capture");
    CoopVoice_Shutdown();

    // Comms filter on monitor: the same 6 kHz tone is strongly quieter through the low pass.
    ResetAll(true);
    sCvarVoice = 0;
    sCvarMonitor = 1;
    sCvarMonitorRadio = 1;
    sCvarMonitorVolume = 100;
    FakeSdl_FeedTone(12000.0f, 6000.0f);
    FillTone(raw, 12000.0f, 6000.0f);
    FakeSdl_SetTicks(100);
    CoopVoice_Update(NULL, 100, true);
    FakeSdl_ClearPlayback();
    FakeSdl_SetTicks(120);
    CoopVoice_Update(NULL, 120, true);
    out = (const int16_t*) (const void*) FakeSdl_PlaybackData();
    rawRms = RmsOf(raw, COOP_VOICE_FRAME_SAMPLES);
    filteredRms = RmsOf(out, COOP_VOICE_FRAME_SAMPLES);
    Check(FakeSdl_PlaybackSize() == COOP_VOICE_FRAME_BYTES, "filtered monitor queues one frame");
    Check((rawRms > 1000.0) && (filteredRms > 0.0) && (filteredRms < rawRms * 0.5),
          "radio filter on monitor cuts a 6 kHz tone");
    Check(memcmp(FakeSdl_PlaybackData(), raw, COOP_VOICE_FRAME_BYTES) != 0,
          "radio filter on monitor changes the captured frame");
    CoopVoice_Shutdown();

    // Monitor volume scales the frame.
    ResetAll(true);
    sCvarVoice = 0;
    sCvarMonitor = 1;
    sCvarMonitorRadio = 0;
    sCvarMonitorVolume = 50;
    FakeSdl_FeedLoudFrame();
    FakeSdl_SetTicks(100);
    CoopVoice_Update(NULL, 100, true);
    FakeSdl_ClearPlayback();
    FakeSdl_SetTicks(120);
    CoopVoice_Update(NULL, 120, true);
    FillLoud(expected);
    for (i = 0; i < COOP_VOICE_FRAME_SAMPLES; i++) {
        expected[i] = (int16_t) ((int32_t) expected[i] * 50 / 100);
    }
    Check(FakeSdl_PlaybackSize() == COOP_VOICE_FRAME_BYTES, "half-volume monitor queues one frame");
    Check(memcmp(FakeSdl_PlaybackData(), expected, COOP_VOICE_FRAME_BYTES) == 0,
          "monitor volume 50 halves the samples");
    CoopVoice_Shutdown();

    // Monitor off closes devices and clears status; voice with monitor off plays no microphone audio.
    ResetAll(true);
    sCvarVoice = 0;
    sCvarMonitor = 1;
    FakeSdl_SetTicks(100);
    CoopVoice_Update(NULL, 100, true);
    Check(FakeSdl_DeviceIsOpen(0) && FakeSdl_DeviceIsOpen(1), "monitor on opens devices before switch off");
    sCvarMonitor = 0;
    FakeSdl_SetTicks(120);
    CoopVoice_Update(NULL, 120, true);
    Check(!FakeSdl_DeviceIsOpen(0) && !FakeSdl_DeviceIsOpen(1), "monitor off closes both audio devices");
    Check(CoopVoice_MonitorStatus()[0] == '\0', "monitor status clears when monitor is off");
    CoopVoice_Shutdown();
    ResetAll(true);
    sCvarVoice = 1;
    sCvarMonitor = 0;
    FakeSdl_SetTicks(100);
    CoopVoice_Update(&sSession, 100, true);
    FakeSdl_ClearPlayback();
    FakeSdl_FeedLoudFrame();
    FakeSdl_SetTicks(120);
    CoopVoice_Update(&sSession, 120, true);
    FakeSdl_ClearPlayback();
    FakeSdl_SetTicks(140);
    CoopVoice_Update(&sSession, 140, true);
    Check(FakeSdl_PlaybackSize() == 0, "monitor off plays no microphone audio");
    Check(sSentCount == 0, "voice with monitor off and UI blocked sends nothing");
    CoopVoice_Shutdown();
}

static void TestMonitorMeterAndJitter(void) {
    int i;

    ResetAll(true);
    sCvarVoice = 0;
    sCvarMonitor = 1;
    sCvarMonitorRadio = 0;
    sCvarMonitorVolume = 100;
    FakeSdl_SetTicks(100);
    CoopVoice_Update(NULL, 100, true);
    Check(CoopVoice_InputLevel() == 0.0f, "entry meter starts at zero");
    Check(!CoopVoice_GateOpenNow() && !CoopVoice_InputClipping(), "entry gate and clipping start off");

    // A burst of three captured frames is held in the monitor ring and queued in one update (no drops, no ticks lost).
    FakeSdl_FeedFrames(3, 6000.0f, 440.0f);
    FakeSdl_SetTicks(120);
    CoopVoice_Update(NULL, 120, true);
    FakeSdl_ClearPlayback();
    FakeSdl_SetTicks(140);
    CoopVoice_Update(NULL, 140, true);
    Check(FakeSdl_PlaybackSize() == 3 * COOP_VOICE_FRAME_BYTES,
          "entry monitor burst queues three frames in one update");
    Check((CoopVoice_InputLevel() > 0.1f) && (CoopVoice_InputLevel() < 0.5f), "entry meter reports the frame peak");
    Check(CoopVoice_GateOpenNow(), "entry gate display opens on a loud frame");
    Check(!CoopVoice_InputClipping(), "entry normal loud frame is not clipping");

    // Full-scale input shows clipping, held for one second.
    FakeSdl_FeedTone(32767.0f, 1000.0f);
    FakeSdl_SetTicks(160);
    CoopVoice_Update(NULL, 160, true);
    Check(CoopVoice_InputClipping(), "entry full-scale input shows clipping");
    Check(CoopVoice_InputLevel() > 0.9f, "entry meter shows full-scale peak");

    // Quiet frames close the gate after its hold frames and lower the meter drop-off.
    for (i = 0; i < COOP_VOICE_GATE_HOLD_FRAMES + 11; i++) {
        Uint32 tick = (Uint32) (180 + i * 20);

        FakeSdl_FeedTone(1.0f, 440.0f);
        FakeSdl_SetTicks(tick);
        CoopVoice_Update(NULL, tick, true);
    }
    Check(!CoopVoice_GateOpenNow(), "entry gate display closes after quiet hold frames");
    Check(CoopVoice_InputLevel() < 0.05f, "entry meter falls after quiet frames");
    Check(CoopVoice_InputClipping(), "entry clipping hold stays through the quiet frames");
    FakeSdl_SetTicks(1300);
    CoopVoice_Update(NULL, 1300, true);
    Check(!CoopVoice_InputClipping(), "entry clipping hold ends after one second");

    // A 36-frame burst fills the 32-frame monitor ring without stalling playback; catch-up is capped at 8 frames.
    FakeSdl_FeedFrames(36, 6000.0f, 440.0f);
    FakeSdl_SetTicks(1320);
    CoopVoice_Update(NULL, 1320, true);
    FakeSdl_ClearPlayback();
    FakeSdl_SetTicks(1340);
    CoopVoice_Update(NULL, 1340, true);
    Check(FakeSdl_PlaybackSize() == 8 * COOP_VOICE_FRAME_BYTES,
          "entry monitor catch-up is limited to eight frames per update");
    CoopVoice_Shutdown();
    Check(CoopVoice_InputLevel() == 0.0f && !CoopVoice_GateOpenNow(), "entry meter clears on shutdown");
}

static void TestMonitorTalkOnlyAndMute(void) {
    // Open microphone: monitor only while the silence gate is open.
    ResetAll(true);
    sCvarVoice = 0;
    sCvarMonitor = 1;
    sCvarMonitorRadio = 0;
    sCvarMonitorVolume = 100;
    sCvarMonitorTalkOnly = 1;
    FakeSdl_SetTicks(100);
    CoopVoice_Update(NULL, 100, true);
    FakeSdl_ClearPlayback();
    FakeSdl_FeedQuietFrame();
    FakeSdl_SetTicks(120);
    CoopVoice_Update(NULL, 120, true);
    FakeSdl_SetTicks(140);
    CoopVoice_Update(NULL, 140, true);
    Check(FakeSdl_PlaybackSize() == 0, "entry talk-only monitor drops quiet open-mic audio");
    FakeSdl_ClearPlayback();
    FakeSdl_FeedLoudFrame();
    FakeSdl_SetTicks(160);
    CoopVoice_Update(NULL, 160, true);
    FakeSdl_SetTicks(180);
    CoopVoice_Update(NULL, 180, true);
    Check(FakeSdl_PlaybackSize() == COOP_VOICE_FRAME_BYTES, "entry talk-only monitor plays a loud open-mic frame");
    CoopVoice_Shutdown();

    // Push-to-talk: quiet audio plays only while the talk key is held.
    ResetAll(true);
    sCvarVoice = 0;
    sCvarMonitor = 1;
    sCvarMonitorRadio = 0;
    sCvarMonitorVolume = 100;
    sCvarMonitorTalkOnly = 1;
    sCvarPushToTalk = 1;
    FakeSdl_SetTicks(100);
    CoopVoice_Update(NULL, 100, true);
    FakeSdl_ClearPlayback();
    FakeSdl_FeedQuietFrame();
    FakeSdl_SetTicks(120);
    CoopVoice_Update(NULL, 120, true);
    FakeSdl_SetTicks(140);
    CoopVoice_Update(NULL, 140, true);
    Check(FakeSdl_PlaybackSize() == 0, "entry talk-only PTT drops audio without the talk key");
    FakeSdl_SetKey(3, 1); // V
    FakeSdl_ClearPlayback();
    FakeSdl_FeedQuietFrame();
    FakeSdl_SetTicks(160);
    CoopVoice_Update(NULL, 160, true);
    FakeSdl_SetTicks(180);
    CoopVoice_Update(NULL, 180, true);
    Check(FakeSdl_PlaybackSize() == COOP_VOICE_FRAME_BYTES, "entry talk-only PTT plays while V is held below the gate");
    FakeSdl_SetKey(3, 0);
    CoopVoice_Shutdown();

    // Private radio key with no target (or voice chat off) is not talking: quiet audio stays dropped.
    ResetAll(true);
    sCvarVoice = 0;
    sCvarMonitor = 1;
    sCvarMonitorRadio = 0;
    sCvarMonitorVolume = 100;
    sCvarMonitorTalkOnly = 1;
    FakeSdl_SetTicks(100);
    CoopVoice_Update(NULL, 100, true);
    FakeSdl_ClearPlayback();
    FakeSdl_SetKey(2, 1); // G
    FakeSdl_FeedQuietFrame();
    FakeSdl_SetTicks(120);
    CoopVoice_Update(NULL, 120, true);
    FakeSdl_SetTicks(140);
    CoopVoice_Update(NULL, 140, true);
    Check(FakeSdl_PlaybackSize() == 0,
          "entry talk-only monitor ignores the private radio key with no target and voice chat off");
    FakeSdl_ClearPlayback();
    gControllerHold[0].button = L_TRIG | U_JPAD;
    FakeSdl_FeedQuietFrame();
    FakeSdl_SetTicks(160);
    CoopVoice_Update(NULL, 160, true);
    FakeSdl_SetTicks(180);
    CoopVoice_Update(NULL, 180, true);
    Check(FakeSdl_PlaybackSize() == 0,
          "entry talk-only monitor ignores L3 + D-pad up with no private target");
    FakeSdl_SetKey(2, 0);
    gControllerHold[0].button = 0;
    CoopVoice_Shutdown();

    // With voice chat on and a private target selected, holding the private key or L3 + D-pad up does play the
    // monitor while the gate is closed.
    ResetAll(true);
    sCvarVoice = 1;
    sCvarMonitor = 1;
    sCvarMonitorRadio = 0;
    sCvarMonitorVolume = 100;
    sCvarMonitorTalkOnly = 1;
    FakeSdl_SetTicks(100);
    CoopVoice_Update(&sSession, 100, false);
    FakeSdl_SetKey(1, 1); // T
    FakeSdl_SetTicks(120);
    CoopVoice_Update(&sSession, 120, false);
    FakeSdl_SetKey(1, 0);
    Check(CoopVoice_RadioTarget() == 1, "entry talk-only private radio target selected");
    FakeSdl_ClearPlayback();
    FakeSdl_SetKey(2, 1); // G
    FakeSdl_FeedQuietFrame();
    FakeSdl_SetTicks(140);
    CoopVoice_Update(&sSession, 140, false);
    FakeSdl_SetTicks(160);
    CoopVoice_Update(&sSession, 160, false);
    Check((FakeSdl_PlaybackSize() >= COOP_VOICE_FRAME_BYTES) && !PlaybackAllZero(FakeSdl_PlaybackSize()),
          "entry talk-only monitor plays while the private radio key is held with a target");
    FakeSdl_SetKey(2, 0);
    FakeSdl_SetTicks(180);
    CoopVoice_Update(&sSession, 180, false);
    FakeSdl_ClearPlayback();
    gControllerHold[0].button = L_TRIG | U_JPAD;
    FakeSdl_FeedQuietFrame();
    FakeSdl_SetTicks(200);
    CoopVoice_Update(&sSession, 200, false);
    FakeSdl_SetTicks(220);
    CoopVoice_Update(&sSession, 220, false);
    Check((FakeSdl_PlaybackSize() >= COOP_VOICE_FRAME_BYTES) && !PlaybackAllZero(FakeSdl_PlaybackSize()),
          "entry talk-only monitor plays while L3 + D-pad up is held with a target");
    gControllerHold[0].button = 0;
    CoopVoice_Shutdown();

    // Quick mute hotkey: one fresh press toggles self mute; outgoing voice and monitor go silent, meter stays live.
    ResetAll(true);
    sCvarVoice = 1;
    sCvarMonitor = 1;
    sCvarMonitorRadio = 0;
    sCvarMonitorVolume = 100;
    FakeSdl_SetTicks(100);
    CoopVoice_Update(&sSession, 100, false);
    FakeSdl_SetKey(8, 1); // M
    FakeSdl_SetTicks(120);
    CoopVoice_Update(&sSession, 120, false);
    Check((CVarGetInteger("gCoopVoiceSelfMute", 0) == 1) && CoopVoice_SelfMuted(), "entry quick mute toggles self mute on");
    sSentCount = 0;
    FakeSdl_ClearPlayback();
    FakeSdl_FeedLoudFrame();
    FakeSdl_SetTicks(140);
    CoopVoice_Update(&sSession, 140, false);
    Check(sSentCount == 0, "entry self mute blocks outgoing team voice");
    FakeSdl_SetTicks(160);
    CoopVoice_Update(&sSession, 160, false);
    Check(FakeSdl_PlaybackSize() == 0, "entry self mute silences the local monitor");
    Check(CoopVoice_InputLevel() > 0.0f, "entry self mute keeps the input meter moving");
    FakeSdl_SetKey(8, 0);
    FakeSdl_SetTicks(180);
    CoopVoice_Update(&sSession, 180, false);
    FakeSdl_SetKey(8, 1);
    FakeSdl_SetTicks(200);
    CoopVoice_Update(&sSession, 200, false);
    Check((CVarGetInteger("gCoopVoiceSelfMute", 0) == 0) && !CoopVoice_SelfMuted(),
          "entry quick mute toggles self mute off");
    FakeSdl_SetKey(8, 0);
    FakeSdl_SetTicks(220);
    CoopVoice_Update(&sSession, 220, false);
    sSentCount = 0;
    FakeSdl_ClearPlayback();
    FakeSdl_FeedLoudFrame();
    FakeSdl_SetTicks(240);
    CoopVoice_Update(&sSession, 240, false);
    FakeSdl_SetTicks(260);
    CoopVoice_Update(&sSession, 260, false);
    Check(CountSentTo(0, COOP_MSG_VOICE) == 1, "entry unmute sends team voice again");
    Check(FakeSdl_PlaybackSize() == COOP_VOICE_FRAME_BYTES, "entry unmute restores the local monitor");
    // A press while the Co-op window takes input does not toggle mute.
    FakeSdl_SetKey(8, 1);
    FakeSdl_SetTicks(280);
    CoopVoice_Update(&sSession, 280, true);
    Check(CVarGetInteger("gCoopVoiceSelfMute", 0) == 0, "entry mute hotkey is ignored while UI takes input");
    FakeSdl_SetKey(8, 0);
    CoopVoice_Shutdown();
}

static void TestOutputPickerAndMonitorTest(void) {
    int i;
    Uint32 tick;

    // Device lists come from SDL's output and capture devices.
    ResetAll(true);
    Check((CoopVoice_OutputCount() == 2) && (strcmp(CoopVoice_OutputName(0), "Speakers A") == 0) &&
              (strcmp(CoopVoice_OutputName(1), "Headphones B") == 0),
          "entry output device list names SDL outputs");
    Check((CoopVoice_InputCount() == 2) && (strcmp(CoopVoice_InputName(1), "Mic B") == 0),
          "entry input device list names SDL microphones");
    Check((CoopVoice_OutputName(-1) == NULL) && (CoopVoice_OutputName(2) == NULL), "entry output name bounds");

    // A chosen output opens directly; a new choice reopens without a restart; a missing one falls back to default.
    ResetAll(true);
    sCvarVoice = 0;
    sCvarMonitor = 1;
    sCvarMonitorRadio = 0;
    sCvarMonitorVolume = 100;
    strcpy(sCvarOutput, "Headphones B");
    FakeSdl_SetTicks(100);
    CoopVoice_Update(NULL, 100, true);
    Check(FakeSdl_DeviceIsOpen(0) && (strcmp(FakeSdl_OpenedName(0), "Headphones B") == 0),
          "entry chosen sound output opens");
    strcpy(sCvarOutput, "Speakers A");
    FakeSdl_SetTicks(120);
    CoopVoice_Update(NULL, 120, true);
    Check(FakeSdl_DeviceIsOpen(0) && (strcmp(FakeSdl_OpenedName(0), "Speakers A") == 0),
          "entry sound output change reopens without a restart");
    strcpy(sCvarOutput, "Missing Output");
    FakeSdl_SetTicks(140);
    CoopVoice_Update(NULL, 140, true);
    Check(FakeSdl_DeviceIsOpen(0) && (FakeSdl_OpenedName(0)[0] == '\0'),
          "entry missing sound output falls back to the default");
    Check(strstr(CoopVoice_MonitorStatus(), "sound output") != NULL,
          "entry monitor status names the missing sound output");
    FakeSdl_SetTicks(160);
    CoopVoice_Update(NULL, 160, true);
    Check(strstr(CoopVoice_MonitorStatus(), "sound output") != NULL,
          "entry missing sound output does not reopen every update");
    strcpy(sCvarOutput, "");
    strcpy(sCvarInput, "Mic B");
    FakeSdl_SetTicks(180);
    CoopVoice_Update(NULL, 180, true);
    Check(FakeSdl_DeviceIsOpen(1) && (strcmp(FakeSdl_OpenedName(1), "Mic B") == 0),
          "entry microphone change reopens without a restart");
    CoopVoice_Shutdown();

    // Test tone plays through the output without a microphone frame.
    ResetAll(true);
    sCvarVoice = 0;
    sCvarMonitor = 1;
    sCvarMonitorRadio = 0;
    sCvarMonitorVolume = 100;
    FakeSdl_SetTicks(100);
    CoopVoice_Update(NULL, 100, true);
    FakeSdl_ClearPlayback();
    CoopVoice_TestTone();
    FakeSdl_SetTicks(120);
    CoopVoice_Update(NULL, 120, true);
    Check((FakeSdl_PlaybackSize() >= COOP_VOICE_FRAME_BYTES) && !PlaybackAllZero(FakeSdl_PlaybackSize()),
          "entry test tone queues non-silent audio");
    CoopVoice_Shutdown();

    // Record one second from the microphone and play it back locally, then return to idle.
    ResetAll(true);
    sCvarVoice = 0;
    sCvarMonitor = 1;
    sCvarMonitorRadio = 0;
    sCvarMonitorVolume = 100;
    FakeSdl_SetTicks(100);
    CoopVoice_Update(NULL, 100, true);
    FakeSdl_ClearPlayback();
    Check(CoopVoice_InputAvailable(), "entry monitor input is available while the microphone is open");
    CoopVoice_MonitorTestStart();
    Check(CoopVoice_MonitorTestState() == 1, "entry monitor recording starts");
    for (i = 0; i < COOP_VOICE_RATE / COOP_VOICE_FRAME_SAMPLES; i++) {
        tick = (Uint32) (120 + i * 20);
        FakeSdl_FeedLoudFrame();
        FakeSdl_SetTicks(tick);
        CoopVoice_Update(NULL, tick, true);
    }
    Check(CoopVoice_MonitorTestState() == 2, "entry one-second recording switches to playback");
    FakeSdl_ClearPlayback();
    tick = (Uint32) (120 + (COOP_VOICE_RATE / COOP_VOICE_FRAME_SAMPLES) * 20);
    FakeSdl_SetTicks(tick);
    CoopVoice_Update(NULL, tick, true);
    Check((FakeSdl_PlaybackSize() >= COOP_VOICE_FRAME_BYTES) && !PlaybackAllZero(FakeSdl_PlaybackSize()),
          "entry recorded monitor test plays back audio");
    for (i = 0; i < 12; i++) {
        tick += 20;
        FakeSdl_SetTicks(tick);
        CoopVoice_Update(NULL, tick, true);
    }
    Check(CoopVoice_MonitorTestState() == 0, "entry recorded monitor test finishes playback");
    // A stalled recording (no microphone frames) times out instead of leaving the button stuck on "Recording".
    CoopVoice_MonitorTestStart();
    Check(CoopVoice_MonitorTestState() == 1, "entry monitor recording starts again after playback");
    tick += 2600;
    FakeSdl_SetTicks(tick);
    CoopVoice_Update(NULL, tick, true);
    Check(CoopVoice_MonitorTestState() == 0, "entry stalled monitor recording times out");
    CoopVoice_Shutdown();
    Check(!CoopVoice_InputAvailable(), "entry monitor input is unavailable after shutdown");

    // The tone is ignored while idle or while a recording is running.
    ResetAll(true);
    sCvarVoice = 0;
    sCvarMonitor = 0;
    FakeSdl_SetTicks(100);
    CoopVoice_Update(NULL, 100, true);
    CoopVoice_TestTone();
    CoopVoice_MonitorTestStart();
    Check(CoopVoice_MonitorTestState() == 0, "entry monitor tests need an open monitor");
    CoopVoice_Shutdown();
}

int main(void) {
    TestHostEntryRouting();
    TestClientEntryRouting();
    TestCaptureAndSequences();
    TestLobbyRadioAndFallbackName();
    TestMicMonitor();
    TestMonitorMeterAndJitter();
    TestMonitorTalkOnlyAndMute();
    TestOutputPickerAndMonitorTest();
    printf("%s %d checks, %d failed\n", (sFailCount == 0) ? "PASS" : "FAIL", sCheckCount, sFailCount);
    return (sFailCount == 0) ? 0 : 1;
}
