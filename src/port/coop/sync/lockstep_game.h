#pragma once

// Connects lockstep.c to the game (WP-22). Whoever holds the session, the co-op menu or a test driver, starts it when a
// level starts and feeds it what the session hears; sync sits below the session, so it reaches it only through
// CoopSyncLink. See docs/coop/PROTOCOL.md, Lockstep.
//
// A level start puts every game on its way into the level. Each one gets there in its own time, so frame 0 is the first
// frame after Play_Init, the one join_test.py compares from. From there on every game frame belongs to lockstep, in
// menus and on the map too: a frame runs when every player's input for it is here, or it does not run at all. Then
// push_frame() does nothing but keep the window alive, and no audio frame runs either, because radio lines follow the
// sound thread (Audio_GetCurrentVoiceStatus) and that has to stay in step with the game frames.
//
// Outside a session of two or more players nothing here does anything, and CoopSyncGame_HoldFrame returns 0 at once.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "port/coop/game/level_start.h"
#include "port/coop/net/transport.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool (*send)(int peer, uint16_t msgId, const void* data, uint16_t size, CoopNetLane lane);
    // Polls the session, whose messages come back through CoopSyncGame_Receive. A frame that waits needs this, as the
    // listener that usually does it runs inside the frame.
    void (*pump)(void);
    // Lockstep cannot go on: end the session and show this to the player. CoopSyncGame_End follows from there.
    void (*fail)(const char* text);
    // One line on a game's identity for a desync report (WP-23): peer -1 is this game, as the session knows them. May
    // be NULL, or leave "" when it does not know.
    void (*identity)(int peer, char* out, size_t cap);
    // The level cannot go on as it is, and the session may start it again (the session survives): a desync (`player`
    // is -1), or on the host a player who stopped sending input. `text` is what a failure would show. True if a
    // recovery is on its way: the session's owner then calls CoopSyncGame_Pause, and CoopSyncGame_Begin when the new
    // level start comes. False, or NULL: `fail` follows, as it always did.
    bool (*recover)(int32_t reason, int32_t player, const char* text);
    // Host: this game is entering a level by itself, on this frame (the map's next level, a level's next part). start
    // is what a recovery has to start again from here on, as the session's own level start was for the first level.
    // May be NULL.
    void (*entering)(const CoopLevelStart* start);
    // One line for the player: the games parted and are put in step again (decision 0016). May be NULL; the co-op log
    // has the line either way.
    void (*notice)(const char* text);
    // Host: the connection of this player was lost and its slot is kept (CoopSession_IsAway). May be NULL.
    bool (*away)(int32_t player);
    // Follow-up item 8: the transport peer of session player `player` (CoopSession_PlayerPeer), -1 if none. May be
    // NULL: player p then belongs to peer p - 1, as before pairs.
    int (*peerOfPlayer)(int32_t player);
} CoopSyncLink;

// Reasons of CoopSyncLink.recover.
#define COOP_SYNC_RECOVER_DESYNC 1
#define COOP_SYNC_RECOVER_STALL 2
// Host: a player came back and its game could not go on where it was (`player` is it), or did not answer.
#define COOP_SYNC_RECOVER_RESUME 3

void CoopSyncGame_Init(void);

// The session started a level, with these CoopCharacters by player index, and this game is player `self`. The roster
// tells who plays, and the local player's camera, HUD and controller follow `self` from here on. `run` is the level
// start's number in its session (CoopLevelStart.run): every sync message carries it in front, and one of another run
// is dropped, so nothing of the level before a restart is taken for the level after it.
void CoopSyncGame_Begin(const CoopSyncLink* link, const uint8_t* roster, int32_t self, bool host, uint8_t run);
// Follow-up item 8: the same for a client whose local split-screen pair owns the slots in localMask (bit p: player p is
// on this PC), with the host's peerMask[peer] giving the player slots at each transport peer. peerMask may be NULL
// (old peer + 1 rule). Follow-up item 1: on the host, spectatorPeers has a bit for each peer that only watches.
void CoopSyncGame_BeginSeats(const CoopSyncLink* link, const uint8_t* roster, int32_t self, uint32_t localMask,
                             const uint32_t* peerMask, uint32_t spectatorPeers, bool host, uint8_t run);
// Follow-up item 1: the same for a live spectator client: no seat, no input, receives every player's input; no desync
// check or repair runs here.
void CoopSyncGame_BeginSpectator(const CoopSyncLink* link, const uint8_t* roster, uint8_t run);
// Follow-up item 10: tell the session recorder (CVar gCoopRecord) what the level starts from. Called by the menu when
// the session starts a level and when the host enters one by itself. Does nothing when recording is off.
void CoopSyncGame_RecordStart(const CoopLevelStart* start);

// Decision 0016 part A. True unless SF64_COOP_TEST_NO_RESUME is set: the owner turns CoopSession_SetResume on with it and
// keeps the lockstep going when this game's connection to the host is lost, so that the game can go on where it was.
bool CoopSyncGame_ResumeOn(void);
// Host: the client at `peer` came back in the slot it had (JOINED with `resume`): ask its game to go on where it stands.
// The client answers whether it can. False if lockstep is not running here: the owner then has the level start again.
// When the client cannot, or does not answer within COOP_SYNC_RESUME_MS, CoopSyncLink.recover is asked with
// COOP_SYNC_RECOVER_RESUME.
// Test switches on the client: with SF64_COOP_TEST_RESUME_REFUSE=1 its game says it cannot go on, with
// SF64_COOP_TEST_RESUME_MUTE=1 it never answers (#262). Both end in the level start, the second after
// COOP_SYNC_RESUME_MS.
bool CoopSyncGame_ResumeClient(int peer);
#define COOP_SYNC_RESUME_MS 5000
// A client that waits for another player's input leaves that to the host for this long: the host drops a player who
// sends nothing, or the connection to the host times out, and in a session that resumes it then waits for it
// COOP_SESSION_RESUME_MS (30 s) more and for its answer COOP_SYNC_RESUME_MS. So this is clearly more than that sum: a client
// that did not drop must not end its session just before the host starts the level again for it (menu_game.c holds the
// sum against COOP_SESSION_RESUME_MS). Only then does the client end the session by itself.
#define SYNC_CLIENT_STALL_MS 60000

// The level cannot go on as it is and the session is going to start it again (a RECOVER event): lockstep stops, input
// goes back to the local controller and the level goes on in this game until the new level start comes, as after
// CoopSyncGame_End; but the session's save and its sine stay, and the game still counts as in a session.
void CoopSyncGame_Pause(void);

// A message above the session range. Ids that are not lockstep's are left alone.
void CoopSyncGame_Receive(int peer, uint16_t msgId, const uint8_t* data, uint16_t size);

// The session is over, for whatever reason. Input goes back to the local controller, the others idle, and the level
// goes on in this game.
void CoopSyncGame_End(void);

// First thing of a frame. Nonzero means this frame does not run.
int32_t CoopSyncGame_HoldFrame(void);

// Nonzero from the level start to the end of the session: something only this game does would part it from the others.
int32_t CoopSyncGame_IsOn(void);

// The frame that runs next, -1 while no frame belongs to lockstep. Frame 0 is the first one in the level.
int32_t CoopSyncGame_Frame(void);

// How long, in ms, this game has been waiting for player `*player`; 0 if it is not waiting.
uint32_t CoopSyncGame_Waiting(int32_t* player);

// Test only. What `player` does on the current frame; the input delay in use; a send that goes nowhere from now on,
// with the connection left up; the frames that had to wait and the ms they took, since the game started; no lockstep at
// all, as a control.
void CoopSyncGame_Read(int32_t player, void* frame);
uint32_t CoopSyncGame_Delay(void);
void CoopSyncGame_Mute(void);
uint32_t CoopSyncGame_HeldFrames(void);
uint32_t CoopSyncGame_HeldMs(void);
void CoopSyncGame_SetOff(bool off);

#ifdef __cplusplus
}
#endif
