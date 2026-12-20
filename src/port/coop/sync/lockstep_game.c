// Lockstep in the game, see lockstep_game.h.

#include "lockstep_game.h"

#ifdef USE_NETWORKING

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL2/SDL.h>

#include "global.h"
#include "public/bridge/consolevariablebridge.h"
#include "port/coop/game/app_folder.h"
#include "port/coop/game/input.h"
#include "port/coop/game/players.h"
#include "port/coop/game/save.h"
#include "port/coop/game/split.h"
#include "port/coop/log/coop_log.h"
#include "port/coop/math/atan.h"
#include "port/coop/math/sincos.h"
#include "port/coop/net/protocol.h"
#include "port/coop/ui/status_game.h"
#include "port/hooks/Events.h"
#include "desync.h"
#include "desync_game.h"
#include "lockstep.h"
#include "repair_game.h"
#include "session_record.h"

// A frame that has to wait looks again this often, and hands over to the window after this long: a message that is
// nearly here costs no frame, and a long wait still keeps the window alive.
#define SYNC_WAIT_STEP_MS 1
#define SYNC_WAIT_SLICE_MS 16
// A wait shorter than this says nothing: it is a frame or two.
#define SYNC_WAIT_SHOWN_MS 1000
#define SYNC_TEXT_SIZE 192
// A desync names the frame, the level, the players, the regions and the report's path (desync_game.c).
#define SYNC_DESYNC_TEXT_SIZE 1536
// The co-op log (#172): a hold this long is worth a line at the quiet level, and a summary comes this often.
#define SYNC_LOG_HOLD_MS 200
#define SYNC_LOG_SUMMARY_MS 10000

// A recovery that does not help: the games part again within this many frames of a level start. After
// SYNC_QUICK_PARTS of those in a row the session ends as it did before there was a recovery, or it would start the
// level again for ever: a client on another save, for example, parts at frame 0 of every level start.
#define SYNC_QUICK_FRAMES 300
#define SYNC_QUICK_PARTS 2

typedef enum {
    SYNC_OFF,
    SYNC_ARMED,   // the session started a level, and this game is on its way there
    SYNC_RUNNING, // every frame belongs to lockstep
    SYNC_PAUSED,  // the session is going to start the level again: no lockstep until then (CoopSyncGame_Pause)
} SyncState;

static SyncState sState = SYNC_OFF;
static CoopSyncLink sLink;
static CoopLockstep sLockstep;
static CoopLockstepConfig sConfig;
static uint32_t sWaitSinceMs = 0;
static bool sWaiting = false;
static bool sMuted = false;
static bool sNoExchange = false;
static uint32_t sHeldFrames = 0;
static uint32_t sHeldMs = 0;
static int32_t sWaitPlayer = -1;
static uint32_t sSummaryMs = 0;
static uint8_t sRun = 0;         // the level start's number in its session: the first byte of every sync message
static uint32_t sOtherRuns = 0;  // messages of another run, dropped
static bool sStallAsked = false; // host: the session was asked to drop the player this frame waits for
static uint32_t sQuickParts = 0; // desyncs in a row that came within SYNC_QUICK_FRAMES of their level start
static int32_t sLastGameState = GSTATE_PLAY; // gGameState on the lockstep frame before this one
static char sDesyncText[SYNC_DESYNC_TEXT_SIZE]; // client: the desync's line, for when the host makes no repair offer
static CoopSessionRecordWriter sRecord; // follow-up item 10: gCoopRecord on, open from the first level start to the end
static char sRecordPath[640];
// Host: a client that came back and has been asked whether it can go on where it was (decision 0016 part A).
static struct {
    bool pending;
    uint32_t sinceMs;
} sResume[COOP_NET_MAX_PEERS];

// Lockstep cannot go on: the log hears why, then the session's owner.
static void Sync_Fail(const char* text) {
    CoopLog_Write(COOP_LOG_ERROR, false, "%s", text);
    sLink.fail(text);
}

static int32_t Source_Read(void* user, int32_t player, CoopInputFrame* out) {
    (void) user;
    CoopLockstep_Read(&sLockstep, sLockstep.frame, player, out);
    return 1;
}

static const CoopInputSource sSource = { Source_Read, NULL };

// Every sync message goes out with the run in front (lockstep_game.h, CoopSyncGame_Begin).
static bool Run_Send(int peer, uint16_t msgId, const void* data, uint16_t size, CoopNetLane lane) {
    uint8_t message[COOP_NET_MAX_MESSAGE];

    if ((size_t) size + 1 > sizeof(message)) {
        return false;
    }
    message[0] = sRun;
    memcpy(message + 1, data, size);
    return sLink.send(peer, msgId, message, (uint16_t) (size + 1), lane);
}

static bool Send(void* user, int peer, const void* data, uint16_t size) {
    (void) user;
    return sMuted || Run_Send(peer, COOP_MSG_SYNC_INPUT, data, size, COOP_NET_UNRELIABLE);
}

// The desync check's messages take the session link as they are: a mute is about input.
static bool Desync_Send(int peer, uint16_t msgId, const void* data, uint16_t size, CoopNetLane lane) {
    return Run_Send(peer, msgId, data, size, lane);
}

// The dump of a desync frame names its own run, and goes on while the next run starts (#189).
static bool Dump_Send(int peer, uint16_t msgId, const void* data, uint16_t size, CoopNetLane lane) {
    return sLink.send(peer, msgId, data, size, lane);
}

static void Desync_Identity(int peer, char* out, size_t cap) {
    out[0] = '\0';
    if (sLink.identity != NULL) {
        sLink.identity(peer, out, cap);
    }
}

// Follow-up item 10: one record file per game and session in the game's own folder, only when gCoopRecord is on.
static void Record_Open(uint8_t localMask) {
    char folder[512];

    if (sRecord.open || (CVarGetInteger("gCoopRecord", 0) == 0) || sConfig.spectator) {
        return;
    }
    CoopAppFolder_Path(folder, sizeof(folder));
    if (folder[0] == '\0') {
        snprintf(folder, sizeof(folder), ".");
    }
    snprintf(sRecordPath, sizeof(sRecordPath), "%s/coop-record-%08x-player%d.sfcrec", folder, (unsigned) SDL_GetTicks(),
             (int) sConfig.self + 1);
    if (!CoopSessionRecord_Open(&sRecord, sRecordPath, (uint8_t) sConfig.self, localMask)) {
        CoopLog_Write(COOP_LOG_ERROR, false, "could not open the session record %s", sRecordPath);
        sRecordPath[0] = '\0';
        return;
    }
    CoopLog_Write(COOP_LOG_SESSION, false, "recording the session to %s", sRecordPath);
}

static void Record_Close(void) {
    if (!sRecord.open) {
        return;
    }
    CoopSessionRecord_Close(&sRecord);
    CoopLog_Write(COOP_LOG_SESSION, false, "session record closed: %u level starts, %u input frames, %s",
                  (unsigned) sRecord.starts, (unsigned) sRecord.frames, sRecordPath);
    sRecordPath[0] = '\0';
}

void CoopSyncGame_RecordStart(const CoopLevelStart* start) {
    uint8_t present = 0;
    int32_t i;

    if (!sRecord.open || (start == NULL)) {
        return;
    }
    for (i = 0; i < COOP_PLAYERS_MAX; i++) {
        if (start->roster[i] != 0) {
            present |= (uint8_t) (1u << i);
        }
    }
    if (!CoopSessionRecord_Start(&sRecord, start, present)) {
        CoopLog_Write(COOP_LOG_ERROR, false, "could not write a level start to the session record %s", sRecordPath);
    }
}

static void Sync_Start(void) {
    CoopDesyncGameLink desync = { Desync_Send, Desync_Identity, Dump_Send, sRun };
    int32_t i;

    CoopLockstep_Start(&sLockstep, &sConfig, SDL_GetTicks());
    for (i = 0; i < COOP_PLAYERS_MAX; i++) {
        CoopInput_SetSource(i, &sSource);
    }
    CoopInput_SetLocalSource(&sSource);
    if (!sConfig.spectator) {
        CoopDesyncGame_Begin(&desync, sConfig.self, sConfig.host, sConfig.present, sConfig.delay);
        {
            CoopRepairLink repair = { Desync_Send, Dump_Send, sLink.notice, sConfig.host, sConfig.self, sConfig.present,
                                      sConfig.delay, sRun };

            CoopRepair_Begin(&repair);
        }
    }
    sState = SYNC_RUNNING;
    sLastGameState = gGameState;
    sSummaryMs = SDL_GetTicks();
    CoopLog_Write(COOP_LOG_LOCKSTEP, false, "lockstep started at frame 0: input delay %u frames, players 0x%x, %s",
                  (unsigned) sConfig.delay, (unsigned) sConfig.present, sConfig.host ? "host" : "client");
}

// A desync that the repair did not take, or none could: the session starts the level again for everyone, and where it
// cannot (WP-23, as it was) the session ends with the text, as with a lost player.
static void Sync_Recover(const char* text) {
    char over[SYNC_DESYNC_TEXT_SIZE + 160];

    // Every game of the session counts the same frames, so they give up on the same desync.
    sQuickParts = (sLockstep.frame < SYNC_QUICK_FRAMES) ? sQuickParts + 1 : 0;
    if (sQuickParts >= SYNC_QUICK_PARTS) {
        snprintf(over, sizeof(over),
                 "%s The level started again and the games parted again at once, so the session is over, and "
                 "the level goes on here alone.",
                 text);
        Sync_Fail(over);
    } else if ((sLink.recover == NULL) || !sLink.recover(COOP_SYNC_RECOVER_DESYNC, -1, text)) {
        snprintf(over, sizeof(over), "%s The session is over, and the level goes on here alone.", text);
        Sync_Fail(over);
    }
}

// A desync that is complete: the games are put in step again where that can be done (repair_game.h), and otherwise the
// level starts again, as before.
static void Sync_CheckDesync(void) {
    char text[SYNC_DESYNC_TEXT_SIZE];

    if ((sState == SYNC_RUNNING) && !sConfig.spectator && CoopDesyncGame_Check(SDL_GetTicks(), text, sizeof(text))) {
        if (CoopRepair_Found(CoopDesyncGame_FoundFrame(), sLockstep.frame, SDL_GetTicks(), text)) {
            snprintf(sDesyncText, sizeof(sDesyncText), "%s", text);
            return;
        }
        Sync_Recover(text);
    }
}

// A player sent no input for COOP_LOCKSTEP_STALL_MS. The host has the session drop that player and start the level
// again with the others, and ends the session where that cannot be. A client leaves it to the host, and ends the
// session only after SYNC_CLIENT_STALL_MS.
static void Sync_Stalled(int32_t player) {
    char text[SYNC_TEXT_SIZE];
    uint32_t waited = SDL_GetTicks() - sLockstep.progressMs;

    if (sConfig.spectator) {
        return; // follow-up item 1: only players end or recover a session
    }
    if (!sConfig.host && (waited < SYNC_CLIENT_STALL_MS)) {
        return;
    }
    if (sStallAsked) {
        return; // the session's answer is on its way: CoopSyncGame_Pause
    }
    if (sConfig.host && (sLink.away != NULL) && sLink.away(player)) {
        return; // its connection was lost and its slot is kept: the session waits for it (decision 0016 part A)
    }
    if (sConfig.host) {
        int peer = (sLink.peerOfPlayer != NULL) ? sLink.peerOfPlayer(player) : (int) player - 1;

        if ((peer >= 0) && (peer < COOP_NET_MAX_PEERS) && sResume[peer].pending) {
            return; // it came back and is being asked to go on: the wait is over, its input follows
        }
    }
    snprintf(text, sizeof(text), "Player %d stopped sending input, so the session is over.", (int) player + 1);
    CoopLog_Write(COOP_LOG_LOCKSTEP, false, "stall: no input from player %d for %u ms at frame %u", (int) player + 1,
                  (unsigned) waited, (unsigned) sLockstep.frame);
    if (sConfig.host && (sLink.recover != NULL) && sLink.recover(COOP_SYNC_RECOVER_STALL, player, text)) {
        sStallAsked = true;
        return;
    }
    Sync_Fail(text);
}

bool CoopSyncGame_ResumeOn(void) {
    const char* off = getenv("SF64_COOP_TEST_NO_RESUME");

    return (off == NULL) || (off[0] == '\0');
}

// The host's word that the returned client has to go on where it stands failed or was not answered: the level starts again.
static void Sync_ResumeFailed(int peer, const char* why) {
    char text[SYNC_TEXT_SIZE];

    sResume[peer].pending = false;
    snprintf(text, sizeof(text), "Player %d came back, but its game could not go on where it was (%s).", peer + 2, why);
    CoopLog_Write(COOP_LOG_LOCKSTEP, false, "resume of player %d failed: %s", peer + 2, why);
    if ((sLink.recover == NULL) || !sLink.recover(COOP_SYNC_RECOVER_RESUME, peer + 1, text)) {
        Sync_Fail(text);
    }
}

bool CoopSyncGame_ResumeClient(int peer) {
    uint8_t message[5];

    if ((sState != SYNC_RUNNING) || !sConfig.host || (peer < 0) || (peer >= COOP_NET_MAX_PEERS)) {
        return false;
    }
    message[0] = sRun;
    message[1] = (uint8_t) sLockstep.frame;
    message[2] = (uint8_t) (sLockstep.frame >> 8);
    message[3] = (uint8_t) (sLockstep.frame >> 16);
    message[4] = (uint8_t) (sLockstep.frame >> 24);
    if (!sLink.send(peer, COOP_MSG_SYNC_RESUME, message, sizeof(message), COOP_NET_RELIABLE)) {
        return false;
    }
    sResume[peer].pending = true;
    sResume[peer].sinceMs = SDL_GetTicks();
    sLockstep.progressMs = sResume[peer].sinceMs; // the wait for its input starts over
    CoopLog_Write(COOP_LOG_LOCKSTEP, false, "player %d came back: asked whether its game can go on at frame %u", peer + 2,
                  (unsigned) sLockstep.frame);
    return true;
}

static void Sync_ResumeTick(uint32_t nowMs) {
    int peer;

    for (peer = 0; peer < COOP_NET_MAX_PEERS; peer++) {
        if (sResume[peer].pending && ((nowMs - sResume[peer].sinceMs) >= COOP_SYNC_RESUME_MS)) {
            Sync_ResumeFailed(peer, "no answer");
        }
    }
}

// Client: the host asks whether this game, which stood still while the connection was gone, can go on where it is. It
// can when it is in the host's run and within half the input ring of its frame, and no repair is under way; then what the
// host confirmed is forgotten, and the lockstep frames flow again.
static void Sync_OnResume(int peer, const uint8_t* data, uint16_t size) {
    uint8_t answer[6];
    uint32_t hostFrame;
    uint32_t mine;
    bool ok;

    if ((size != 5) || (peer != 0) || sConfig.host || (sState == SYNC_OFF)) {
        return; // not from the host, or this game never began lockstep: nothing to answer with
    }
    hostFrame = (uint32_t) data[1] | ((uint32_t) data[2] << 8) | ((uint32_t) data[3] << 16) | ((uint32_t) data[4] << 24);
    mine = sLockstep.frame;
    if ((getenv("SF64_COOP_TEST_RESUME_MUTE") != NULL) && (getenv("SF64_COOP_TEST_RESUME_MUTE")[0] != '\0')) {
        // Test only (#262): no answer reaches the host, which waits COOP_SYNC_RESUME_MS and starts the level again.
        CoopLog_Write(COOP_LOG_LOCKSTEP, false,
                      "host asks to go on at frame %u (mine %u): not answered (SF64_COOP_TEST_RESUME_MUTE)",
                      (unsigned) hostFrame, (unsigned) mine);
        return;
    }
    ok = (sState == SYNC_RUNNING) && (data[0] == sRun) && !CoopRepair_Busy() && (getenv("SF64_COOP_TEST_RESUME_REFUSE") == NULL) &&
         ((mine > hostFrame ? mine - hostFrame : hostFrame - mine) <= COOP_LOCKSTEP_RING / 2);
    answer[0] = data[0];
    answer[1] = ok ? 0 : 1;
    answer[2] = (uint8_t) mine;
    answer[3] = (uint8_t) (mine >> 8);
    answer[4] = (uint8_t) (mine >> 16);
    answer[5] = (uint8_t) (mine >> 24);
    if (ok) {
        CoopLockstep_Reopen(&sLockstep, 0);
        sLockstep.progressMs = SDL_GetTicks();
    }
    sLink.send(0, COOP_MSG_SYNC_RESUMED, answer, sizeof(answer), COOP_NET_RELIABLE);
    CoopLog_Write(COOP_LOG_LOCKSTEP, false, "host asks to go on at frame %u (mine %u, run %u of %u): %s",
                  (unsigned) hostFrame, (unsigned) mine, (unsigned) data[0], (unsigned) sRun, ok ? "yes" : "no");
    if (ok && (sLink.notice != NULL)) {
        sLink.notice("The connection to the host is back. The level goes on.");
    }
}

// Host: the answer of the returned client.
static void Sync_OnResumed(int peer, const uint8_t* data, uint16_t size) {
    char line[SYNC_TEXT_SIZE];

    if ((size != 6) || (sState == SYNC_OFF) || !sConfig.host || (peer < 0) || (peer >= COOP_NET_MAX_PEERS) || !sResume[peer].pending ||
        (data[0] != sRun)) {
        return;
    }
    if (data[1] != 0) {
        Sync_ResumeFailed(peer, "it says so");
        return;
    }
    sResume[peer].pending = false;
    CoopLockstep_Reopen(&sLockstep, peer);
    sLockstep.progressMs = SDL_GetTicks();
    sStallAsked = false;
    CoopLog_Write(COOP_LOG_LOCKSTEP, false, "player %d is back: the level goes on at frame %u", peer + 2,
                  (unsigned) sLockstep.frame);
    if (sLink.notice != NULL) {
        snprintf(line, sizeof(line), "Player %d is back. The level goes on.", peer + 2);
        sLink.notice(line);
    }
}

// True when this frame can run.
static bool Sync_FrameIsReady(void) {
    uint32_t start = SDL_GetTicks();

    while (true) {
        uint32_t now;
        int32_t stalled;

        sLink.pump();
        CoopDesyncGame_Pump(SDL_GetTicks());
        Sync_CheckDesync();
        if (sState != SYNC_RUNNING) {
            return true; // the session ended: this game goes on alone
        }
        now = SDL_GetTicks();
        CoopLockstep_Tick(&sLockstep, now);
        Sync_ResumeTick(now);
        if (CoopRepair_OfferExpired(now)) {
            Sync_Recover(sDesyncText); // the host made no offer: the level starts again, as before
            if (sState != SYNC_RUNNING) {
                return true;
            }
        }
        {
            char late[SYNC_DESYNC_TEXT_SIZE];

            // Past the barrier, or a barrier that is never reached, whatever input is in or missing.
            if (CoopRepair_Check(sLockstep.frame, now, late, sizeof(late)) < 0) {
                Sync_Recover(late);
                return true;
            }
        }
        if (CoopLockstep_Waiting(&sLockstep) < 0) {
            char text[SYNC_DESYNC_TEXT_SIZE];
            int held = CoopRepair_Hold(sLockstep.frame, now, text, sizeof(text));

            if (held == 0) {
                return true;
            }
            if (held < 0) {
                Sync_Recover(text);
                return true;
            }
            // Held for a repair: the window answers, the state comes in.
            if ((now - start) >= SYNC_WAIT_SLICE_MS) {
                return false;
            }
            SDL_Delay(SYNC_WAIT_STEP_MS);
            continue;
        }
        if (!sWaiting) {
            sWaiting = true;
            sWaitSinceMs = now;
            sWaitPlayer = CoopLockstep_Waiting(&sLockstep);
            CoopLog_Write(COOP_LOG_LOCKSTEP, true, "frame %u waits for player %d", (unsigned) sLockstep.frame,
                          (int) sWaitPlayer + 1);
        }
        stalled = CoopLockstep_StalledOn(&sLockstep, now);
        if (stalled >= 0) {
            Sync_Stalled(stalled);
            if (sState != SYNC_RUNNING) {
                return true;
            }
        }
        if ((now - start) >= SYNC_WAIT_SLICE_MS) {
            return false;
        }
        SDL_Delay(SYNC_WAIT_STEP_MS);
    }
}

int32_t CoopSyncGame_HoldFrame(void) {
    CoopLevelStart_AfterEntry(); // a level start at a checkpoint: the checkpoint, one frame after the level was entered
    if (sState == SYNC_ARMED) {
        // Play_Init ran on the last frame, and this is the first one in the level.
        if ((gGameState != GSTATE_PLAY) || (gPlayState != PLAY_UPDATE)) {
            return 0;
        }
        Sync_Start();
    }
    if (sState != SYNC_RUNNING) {
        return 0;
    }
    if (!Sync_FrameIsReady()) {
        sHeldFrames++;
        // The last frame again, with the wait line on it, so the window answers and the player sees why it waits.
        CoopStatusGame_PushHeldFrame();
        return 1;
    }
    if (sWaiting) {
        uint32_t held = SDL_GetTicks() - sWaitSinceMs;

        sHeldMs += held;
        CoopLog_Write(COOP_LOG_LOCKSTEP, held < SYNC_LOG_HOLD_MS, "frame %u held %u ms for player %d",
                      (unsigned) sLockstep.frame, (unsigned) held, (int) sWaitPlayer + 1);
    }
    sWaiting = false;
    return 0;
}

// After the input layer (EVENT_PRIORITY_NORMAL), which read the local controller and this frame's inputs.
static void CoopSyncGame_OnGamePreUpdate(IEvent* event) {
    (void) event;
    if (sState != SYNC_OFF) {
        CoopDesyncGame_Pump(SDL_GetTicks()); // #189: the dump of a desync frame, also while the level starts again
    }
    if (sState == SYNC_RUNNING) {
        uint32_t now = SDL_GetTicks();

        // The state this frame starts from, hashed before anything of the frame runs, then the frame's input.
        CoopDesyncGame_Frame(sLockstep.frame, now);
        {
            uint32_t local = sConfig.localMask;
            CoopInputFrame frames[COOP_PLAYERS_MAX];
            int32_t count = 0;
            int32_t p;

            for (p = 0; p < COOP_PLAYERS_MAX; p++) {
                int32_t k;

                if ((local & (1u << p)) == 0) {
                    continue;
                }
                // Which local controller port drives this slot; port 0 when none is mapped.
                for (k = 0; k < CoopPlayers_LocalCount(); k++) {
                    if (CoopPlayers_LocalSeat(k) == p) {
                        break;
                    }
                }
                if (k >= CoopPlayers_LocalCount()) {
                    k = 0;
                }
                frames[count] = *CoopInput_ControllerAt(k);
                if (count < COOP_PLAYERS_MAX) {
                    count++;
                }
            }
            uint32_t recordFrame = sLockstep.frame;

            CoopLockstep_AdvanceSeats(&sLockstep, frames, count, now);
            if (sRecord.open) {
                CoopInputFrame all[COOP_PLAYERS_MAX];
                uint8_t present = (uint8_t) sConfig.present;
                int32_t q;

                memset(all, 0, sizeof(all));
                for (q = 0; q < COOP_PLAYERS_MAX; q++) {
                    if ((present & (1u << q)) != 0) {
                        CoopLockstep_Read(&sLockstep, recordFrame, q, &all[q]);
                    }
                }
                if (!CoopSessionRecord_Inputs(&sRecord, sRun, recordFrame, present, all)) {
                    CoopLog_Write(COOP_LOG_ERROR, false, "could not write frame %u to the session record %s",
                                  (unsigned) recordFrame, sRecordPath);
                }
            }
        }
        Sync_CheckDesync();
        // The host's game goes into a level by itself: what it enters from is what a recovery starts again. A level
        // jumps to the next with gNextGameState, which Game_SetGameState takes right after this event; the map sets
        // the game state itself (Map_PlayLevel), and this is the first frame after it, before the level is set up.
        if (sConfig.host && (sLink.entering != NULL)) {
            CoopLevelStart start;

            if (gNextGameState == GSTATE_PLAY) {
                CoopLevelStart_Entering(&start);
                sLink.entering(&start);
            } else if ((gGameState == GSTATE_PLAY) && (gPlayState == PLAY_STANDBY) && (sLastGameState != GSTATE_PLAY)) {
                CoopLevelStart_Entered(&start);
                sLink.entering(&start);
            }
        }
        sLastGameState = gGameState;
        if (now - sSummaryMs >= SYNC_LOG_SUMMARY_MS) {
            sSummaryMs = now;
            CoopLog_Write(COOP_LOG_LOCKSTEP, false, "frame %u: %u frames held for %u ms so far",
                          (unsigned) sLockstep.frame, (unsigned) sHeldFrames, (unsigned) sHeldMs);
        }
    }
}

void CoopSyncGame_Init(void) {
    const char* delay = getenv("SF64_COOP_TEST_INPUT_DELAY");

    memset(&sConfig, 0, sizeof(sConfig));
    sConfig.delay = COOP_LOCKSTEP_INPUT_DELAY;
    if ((delay != NULL) && (delay[0] != '\0')) {
        int value = atoi(delay);

        if ((value >= 1) && (value <= COOP_LOCKSTEP_MAX_DELAY)) {
            sConfig.delay = (uint32_t) value;
        }
    }
    CoopDesyncGame_Init();
    REGISTER_LISTENER(GamePreUpdateEvent, CoopSyncGame_OnGamePreUpdate, EVENT_PRIORITY_HIGH);
}

// The N64's sine, cosine and arctangent from here until CoopSyncGame_End (decision 0011, #186). Begin is where the menu
// and the test join driver both arm the lockstep, before the level is set up. The line is the same on every platform,
// so two logs side by side show that both games use them.
static void Sync_MathOn(void) {
    uint32_t sinIn = 0x406A927Fu;  // 210 degrees as SIN_DEG hands it to __sinf: the input of the first desync (#186)
    uint32_t atanIn = 0x3F000000u; // 0.5
    uint32_t sinOut, atanOut;
    float x, s, a;

    CoopMath_SetSession(1);
    memcpy(&x, &sinIn, sizeof(x));
    s = CoopMath_Sinf(x);
    memcpy(&sinOut, &s, sizeof(sinOut));
    memcpy(&x, &atanIn, sizeof(x));
    a = CoopMath_FAtanF(x);
    memcpy(&atanOut, &a, sizeof(atanOut));
    CoopLog_Write(COOP_LOG_SESSION, false,
                  "math the N64's sine, cosine and arctangent are on for this session (sin of 0x%08x = 0x%08x, atan of "
                  "0x%08x = 0x%08x)",
                  (unsigned) sinIn, (unsigned) sinOut, (unsigned) atanIn, (unsigned) atanOut);
}

static void Sync_Begin(const CoopSyncLink* link, const uint8_t* roster, int32_t self, uint32_t localMask,
                       const uint32_t* peerMask, uint32_t spectatorPeers, bool host, bool spectator, uint8_t run) {
    uint32_t present = 0;
    int32_t players = 0;
    int32_t i;

    for (i = 0; i < COOP_PLAYERS_MAX; i++) {
        if (roster[i] != 0) {
            present |= 1u << i;
            players++;
        }
    }
    if (spectator) {
        localMask = 0;
    } else if (localMask == 0) {
        localMask = (self >= 0 && self < COOP_PLAYERS_MAX) ? (1u << self) : 1u;
    }
    {
        int32_t seats[COOP_SPLIT_VIEWS];
        int32_t count = 0;
        int32_t p;

        for (p = 0; p < COOP_PLAYERS_MAX; p++) {
            if (((localMask & (1u << p)) != 0) && (count < COOP_SPLIT_VIEWS)) {
                seats[count++] = p;
            }
        }
        if (count == 2) {
            CoopPlayers_SetLocalSeats(seats, 2);
        } else {
            CoopPlayers_SetLocalIndex((self >= 0) ? self : 0);
        }
    }
    if (sState == SYNC_RUNNING) {
        CoopSyncGame_Pause(); // a level start in a level that runs: the old run ends here
    }
    if ((players < 2) || sNoExchange) {
        Record_Close();
        sState = SYNC_OFF; // a restart that left this game alone, or the control run
        return;
    }
    sLink = *link;
    sRun = run;
    sStallAsked = false;
    memset(sResume, 0, sizeof(sResume));
    sConfig.send = Send;
    sConfig.self = self;
    sConfig.host = host;
    sConfig.present = present;
    sConfig.localMask = localMask;
    sConfig.spectatorPeers = spectatorPeers;
    sConfig.spectator = spectator;
    memset(sConfig.peerMask, 0, sizeof(sConfig.peerMask));
    if (peerMask != NULL) {
        memcpy(sConfig.peerMask, peerMask, sizeof(sConfig.peerMask));
    }
    Record_Open((uint8_t) localMask); // follow-up item 10: needs this end's seat mask and self seat
    sWaiting = false;
    sMuted = false;
    sState = SYNC_ARMED;
    Sync_MathOn();
}

void CoopSyncGame_BeginSeats(const CoopSyncLink* link, const uint8_t* roster, int32_t self, uint32_t localMask,
                             const uint32_t* peerMask, uint32_t spectatorPeers, bool host, uint8_t run) {
    Sync_Begin(link, roster, self, localMask, peerMask, spectatorPeers, host, false, run);
}

void CoopSyncGame_BeginSpectator(const CoopSyncLink* link, const uint8_t* roster, uint8_t run) {
    Sync_Begin(link, roster, -1, 0, NULL, 0, false, true, run);
}

void CoopSyncGame_Begin(const CoopSyncLink* link, const uint8_t* roster, int32_t self, bool host, uint8_t run) {
    CoopSyncGame_BeginSeats(link, roster, self, 0, NULL, 0, host, run);
}

void CoopSyncGame_Receive(int peer, uint16_t msgId, const uint8_t* data, uint16_t size) {
    // The dump of a desync (#189) crosses while the level starts again, so it does not wait for lockstep; it names its
    // own run and frame.
    if (msgId == COOP_MSG_SYNC_DUMP) {
        CoopDesyncGame_ReceiveDump(peer, data, size, SDL_GetTicks());
        return;
    }
    // The resume of a player who came back names its own run (decision 0016 part A).
    if (msgId == COOP_MSG_SYNC_RESUME) {
        Sync_OnResume(peer, data, size);
        return;
    }
    if (msgId == COOP_MSG_SYNC_RESUMED) {
        Sync_OnResumed(peer, data, size);
        return;
    }
    // So does the state of a repair (decision 0016).
    if (msgId == COOP_MSG_SYNC_STATE) {
        CoopRepair_ReceiveState(peer, data, size);
        return;
    }
    // Another game can get to the level first. What it sends before this one is there is dropped, as it repeats it.
    if (sState != SYNC_RUNNING) {
        return;
    }
    if ((msgId != COOP_MSG_SYNC_INPUT) && !CoopDesync_IsMessage(msgId) && !CoopRepair_IsMessage(msgId)) {
        return;
    }
    // The run in front: what was sent in the level before a restart is not for this one.
    if ((size < 1) || (data[0] != sRun)) {
        sOtherRuns++;
        CoopLog_Write(COOP_LOG_LOCKSTEP, true, "dropped a sync message 0x%x of run %d in run %d", (unsigned) msgId,
                      (size >= 1) ? (int) data[0] : -1, (int) sRun);
        return;
    }
    data++;
    size--;
    if (CoopDesync_IsMessage(msgId)) {
        if (!CoopDesyncGame_Receive(peer, msgId, data, size, SDL_GetTicks())) {
            Sync_Fail("Another player sent a state hash that could not be read, so the session is over.");
        }
        Sync_CheckDesync();
        return;
    }
    if (CoopRepair_IsMessage(msgId)) {
        if (!CoopRepair_Receive(peer, msgId, data, size, SDL_GetTicks())) {
            Sync_Fail("Another player sent a repair message that could not be read, so the session is over.");
        }
        return;
    }
    if (msgId != COOP_MSG_SYNC_INPUT) {
        return;
    }
    if (!CoopLockstep_Receive(&sLockstep, peer, data, size, SDL_GetTicks())) {
        Sync_Fail("Another player sent input that could not be read, so the session is over.");
    }
}

void CoopSyncGame_Pause(void) {
    if (sState == SYNC_OFF) {
        return;
    }
    if (sState == SYNC_RUNNING) {
        CoopInput_ClearSources();
        CoopLog_Write(COOP_LOG_LOCKSTEP, false,
                      "lockstep stopped at frame %u for a new level start: %u frames held for %u ms in all",
                      (unsigned) sLockstep.frame, (unsigned) sHeldFrames, (unsigned) sHeldMs);
    }
    CoopDesyncGame_End();
    CoopRepair_End();
    memset(sResume, 0, sizeof(sResume));
    sState = SYNC_PAUSED;
    sWaiting = false;
}

void CoopSyncGame_End(void) {
    // Every way a session ends comes through here, the host's leaving and a failure included: this game's own save
    // back from its file (decision 0009 item 8). Nothing if the session never got to its level start.
    CoopSave_Leave();
    if (sState == SYNC_RUNNING) {
        CoopInput_ClearSources();
        CoopLog_Write(COOP_LOG_LOCKSTEP, false, "lockstep ended at frame %u: %u frames held for %u ms in all",
                      (unsigned) sLockstep.frame, (unsigned) sHeldFrames, (unsigned) sHeldMs);
    }
    CoopDesyncGame_End();
    CoopRepair_End();
    memset(sResume, 0, sizeof(sResume));
    CoopDesyncGame_DropDump(); // #189: nobody is left to send it, so the log says what is missing
    Record_Close(); // follow-up item 10: the session record ends with the session
    sQuickParts = 0;
    CoopMath_SetSession(0); // the C library again, as upstream (decision 0011)
    sState = SYNC_OFF;
    sWaiting = false;
}

int32_t CoopSyncGame_IsOn(void) {
    return sState != SYNC_OFF;
}

int32_t CoopSyncGame_Frame(void) {
    return (sState == SYNC_RUNNING) ? (int32_t) sLockstep.frame : -1;
}

uint32_t CoopSyncGame_Waiting(int32_t* player) {
    uint32_t waited;

    if ((sState != SYNC_RUNNING) || !sWaiting) {
        return 0;
    }
    waited = SDL_GetTicks() - sWaitSinceMs;
    if (waited < SYNC_WAIT_SHOWN_MS) {
        return 0;
    }
    *player = CoopLockstep_Waiting(&sLockstep);
    return (*player >= 0) ? waited : 0;
}

void CoopSyncGame_Read(int32_t player, void* frame) {
    CoopLockstep_Read(&sLockstep, sLockstep.frame, player, (CoopInputFrame*) frame);
}

uint32_t CoopSyncGame_Delay(void) {
    return sConfig.delay;
}

void CoopSyncGame_Mute(void) {
    sMuted = true;
}

uint32_t CoopSyncGame_HeldFrames(void) {
    return sHeldFrames;
}

uint32_t CoopSyncGame_HeldMs(void) {
    return sHeldMs;
}

void CoopSyncGame_SetOff(bool off) {
    sNoExchange = off;
}

#else

void CoopSyncGame_RecordStart(const CoopLevelStart* start) {
    (void) start;
}

bool CoopSyncGame_ResumeOn(void) {
    return false;
}

bool CoopSyncGame_ResumeClient(int peer) {
    (void) peer;
    return false;
}

void CoopSyncGame_Init(void) {
}

void CoopSyncGame_Begin(const CoopSyncLink* link, const uint8_t* roster, int32_t self, bool host, uint8_t run) {
    (void) link;
    (void) roster;
    (void) self;
    (void) host;
    (void) run;
}

void CoopSyncGame_BeginSeats(const CoopSyncLink* link, const uint8_t* roster, int32_t self, uint32_t localMask,
                             const uint32_t* peerMask, uint32_t spectatorPeers, bool host, uint8_t run) {
    (void) link;
    (void) roster;
    (void) self;
    (void) localMask;
    (void) peerMask;
    (void) spectatorPeers;
    (void) host;
    (void) run;
}

void CoopSyncGame_BeginSpectator(const CoopSyncLink* link, const uint8_t* roster, uint8_t run) {
    (void) link;
    (void) roster;
    (void) run;
}

void CoopSyncGame_Pause(void) {
}

void CoopSyncGame_Receive(int peer, uint16_t msgId, const uint8_t* data, uint16_t size) {
    (void) peer;
    (void) msgId;
    (void) data;
    (void) size;
}

void CoopSyncGame_End(void) {
}

int32_t CoopSyncGame_HoldFrame(void) {
    return 0;
}

int32_t CoopSyncGame_IsOn(void) {
    return 0;
}

int32_t CoopSyncGame_Frame(void) {
    return -1;
}

uint32_t CoopSyncGame_Waiting(int32_t* player) {
    (void) player;
    return 0;
}

void CoopSyncGame_Read(int32_t player, void* frame) {
    (void) player;
    (void) frame;
}

uint32_t CoopSyncGame_Delay(void) {
    return 0;
}

void CoopSyncGame_Mute(void) {
}

uint32_t CoopSyncGame_HeldFrames(void) {
    return 0;
}

uint32_t CoopSyncGame_HeldMs(void) {
    return 0;
}

void CoopSyncGame_SetOff(bool off) {
    (void) off;
}

#endif
