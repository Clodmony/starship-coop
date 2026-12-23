#pragma once

// Proximity voice chat: the SDL audio devices and the glue to the session and the game. The pure packet, distance and
// jitter code is in voice_protocol.h.
//
// Voice is off until the player ticks "Voice chat (proximity)" in the co-op window (CVar gCoopVoice). It opens the
// chosen microphone (CVar gCoopVoiceInput, "" for the system default) and chosen sound output (CVar gCoopVoiceOutput,
// "" for the system default) when that is on and a session exists, and closes them when the session ends or the
// option is turned off. The microphone is sent while the session is open: in a lobby (20 ms packets on the
// unreliable lane, 16 kHz mono IMA ADPCM), and in a level; in a lobby every player is heard at full volume, and in a
// level received voice is filtered with the in-game comms filter (CVar gCoopVoiceRadio, default 1; voice_filter.h)
// and mixed at the volume that fits the sender's ship distance:
// Microphone monitor, for testing the microphone:
//   CVar gCoopVoiceMonitor 1: hear the chosen microphone locally through the sound output (default 0). It works in
//     the Co-op window, with UI blocked, and without a session or with voice chat off; it never sends packets.
//   CVar gCoopVoiceMonitorRadio 1: run monitor audio through the same in-game comms filter as voice chat (default 0).
//   CVar gCoopVoiceMonitorVolume  monitor volume, 0 to 100 (default 100).
//   CVar gCoopVoiceMonitorTalkOnly 1: play the monitor only while talking: while push-to-talk or private radio is
//     held, or (with an open microphone) while the silence gate is open (default 0).
//   Monitor audio goes only to the local playback mix, never to the network. Use headphones to avoid echo.
//   Playback is topped up to a 4-frame (80 ms) target every update, so a slow game frame or a capture burst refills
//   the queue instead of dropping or repeating monitor frames; monitor frames are buffered for up to 640 ms.
//   CVar gCoopVoiceVolume (0 to 100, default 100)
//   CVar gCoopVoiceNear   (world units of full volume, default 200)
//   CVar gCoopVoiceFar    (world units where the voice is gone, default 800)
//   CVar gCoopVoiceGate   silence gate in dBFS, -80 off, default -50 (voice_protocol.h)
// Voice controls (follow-up item 8):
//   CVar gCoopVoicePushToTalk 1: send the microphone only while the push-to-talk key is held (default 0: open microphone)
//   CVar gCoopVoicePushToTalkKey  the push-to-talk key's SDL name, default "V"
//   CVar gCoopVoiceSelfMute 1: mute this microphone for sending and for the local monitor (default 0)
//   CVar gCoopVoiceMuteKey        quick mute hotkey, SDL key name, default "M"; toggles gCoopVoiceSelfMute in play
//   CVar gCoopVoiceMute       bit mask of muted player slots, bit 0 = P1 (default 0)
//   CVar gCoopVoiceVolumeP1 .. gCoopVoiceVolumeP4  each sender's own volume, 0 to 100 (default 100)
//   CVar gCoopVoicePrivate  1 (default): allow private radio; 0 refuses incoming private radio and turns the target off
//   CVar gCoopVoicePrivateVolume  private radio volume, 0 to 100 (default 100), separate from gCoopVoiceVolume
//   Speaking markers: CoopVoice_SpeakingMask() and CoopVoice_IsSpeaking(slot) give the team slots heard now (a loud
//   frame in the last 400 ms); CoopVoice_PrivateSpeakingMask() gives the senders heard privately now, so the target
//   can show a distinct private mark. The lobby, the game screen and the speaking player's ship tag show a mark.
// Private player-to-player radio (in a level or the lobby):
//   CVar gCoopVoiceRadioTargetKey  cycle the private target through the other active players and OFF, default "T"
//   CVar gCoopVoiceRadioKey        hold to talk only to the selected player, default "G"
//   With the target key held, keys 1 to 4 select that player directly. On a gamepad L3 (L_TRIG) alone talks to the
//   team; L3 + D-pad left/right selects a private target, L3 + D-pad down turns it off, and L3 + D-pad up holds
//   private talk. L3 + a D-pad button is a radio control and does not send team voice.
//   The selected target is local only, and all radio input is ignored while the Co-op window is open or an ImGui text
//   field is typing; held keys do not count as fresh presses. A private frame goes on VOICE_PRIVATE to the host; the
//   host sends one copy to the target's client only. The private sequence number continues across a voice close and
//   reopen. Private voice plays at private volume with per-slot volume and mute, and with the comms filter when
//   gCoopVoiceRadio is on. While private talk is held, the microphone is not also sent to the team. Local radio
//   clicks sound on private talk open/close and when private speech starts or ends for the target.
// With three or four players the host passes a client's voice on to the other clients. None of this touches the game
// state, the state hash or lockstep.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "port/coop/session/session.h"

#ifdef __cplusplus
extern "C" {
#endif

// Call every game tick (and while lockstep waits). Opens or closes the devices as the option and the session say, plays
// received voice for the local player, sends microphone frames while a level runs, and plays microphone monitor audio
// locally when gCoopVoiceMonitor is on. nowMs is SDL_GetTicks(). uiBlocked: true while the Co-op window is open or an
// ImGui text field is typing; all voice-chat capture and radio input are then blocked, and a held key must be released
// before it counts as a new press. The local microphone monitor still runs while uiBlocked.
void CoopVoice_Update(CoopSession* session, uint32_t nowMs, bool uiBlocked);
// A COOP_MSG_VOICE message from transport peer `peer`: the host passes it on to the other clients, and every game
// stores it for playback at the sender's proximity volume.
void CoopVoice_Message(CoopSession* session, int peer, const uint8_t* data, uint16_t size);
// A COOP_MSG_VOICE_PRIVATE message from transport peer `peer`: the host checks the sender and target, then passes one
// copy to the target's peer only (or plays it locally when the host is the target). A client accepts it only from the
// host and only when the target is one of its own seats.
void CoopVoice_PrivateMessage(CoopSession* session, int peer, const uint8_t* data, uint16_t size);
// Closes the audio devices and forgets the buffers (session end, game teardown).
void CoopVoice_Shutdown(void);
// One line for the co-op window: what the voice chat is doing now; "" when the option is off or unused.
const char* CoopVoice_Status(void);
// One line for the co-op window: what the microphone monitor is doing now; "" when the monitor is off.
const char* CoopVoice_MonitorStatus(void);
// Capture devices SDL reports, for the microphone picker in the co-op window: the count and a device name (0 to
// count - 1). The list is refreshed at most once a second; 0 when audio is not available.
int32_t CoopVoice_InputCount(void);
const char* CoopVoice_InputName(int32_t index);
// Playback devices SDL reports, for the sound output picker in the co-op window (same caching as the inputs).
int32_t CoopVoice_OutputCount(void);
const char* CoopVoice_OutputName(int32_t index);
// Live microphone meter for the co-op window: decaying peak level 0 to 1, true while a near-full-scale sample
// arrived in the last second (CLIPPING), and true while the silence gate is open now.
// True while a capture device is open (the record monitor test needs one).
bool CoopVoice_InputAvailable(void);
float CoopVoice_InputLevel(void);
bool CoopVoice_InputClipping(void);
bool CoopVoice_GateOpenNow(void);
// True while the local microphone is muted by the quick mute hotkey (gCoopVoiceSelfMute).
bool CoopVoice_SelfMuted(void);
// Monitor tests: play a short tone, or record one second of microphone input and play it back locally. State is 0
// idle, 1 recording, 2 playing back.
void CoopVoice_TestTone(void);
void CoopVoice_MonitorTestStart(void);
int32_t CoopVoice_MonitorTestState(void);
// Bit mask of player slots (bit 0 = P1) heard on team voice now; 0 when voice is off or unused.
uint32_t CoopVoice_SpeakingMask(void);
// Bit mask of player slots whose private radio voice is heard now, for the target's distinct private mark.
uint32_t CoopVoice_PrivateSpeakingMask(void);
// True when player slot (0 to 3) is speaking on team voice now.
bool CoopVoice_IsSpeaking(int32_t slot);
// Test only: force CoopVoice_SpeakingMask to `mask` (bit 0 = P1; 0 forces none), for the view trace when audio is not
// available (SF64_COOP_TEST_SPEAKING). Each call replaces the last. It changes nothing the game simulates.
void CoopVoice_TestSpeaking(uint32_t mask);
// A short test hook: whether the push-to-talk key (V) is held now; NULL means read the keyboard. Used by voice tests.
bool CoopVoice_PttDown(void);
// The selected private radio target slot (0 to 3), or -1 for OFF/none. Local display state only.
int CoopVoice_RadioTarget(void);
// True while the private radio talk key is held with a valid target (for the game-screen radio line).
bool CoopVoice_RadioTalking(void);
// Private radio notice for the game screen: -2 no notice, -1 OFF, 0 to 3 the target that was just selected. It stays
// for 2 seconds after the target changes.
int CoopVoice_RadioNotice(void);
// Writes the line shown on the game screen and in the lobby: "RADIO: <name> -> YOU" while private voice is heard,
// "RADIO: <name> - TALKING", "RADIO: <name> [<key> / L3+UP]" or "RADIO: OFF" after the target changes. False and
// an empty line when there is nothing to show. The name comes from the session name, else the character, else P<n>.
bool CoopVoice_RadioLine(char* out, size_t cap);

#ifdef __cplusplus
}
#endif
