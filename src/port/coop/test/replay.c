// Input recording and replay for tests (WP-03). See replay.h for how to switch it on.
//
// The port reads the controllers once per game frame in Graphics_ThreadUpdate (src/sys/sys_main.c):
// Controller_UpdateInput fills gControllerHold and gControllerPress, then Game_Update runs and fires
// GamePreUpdateEvent before any game logic. This module listens to that event: when recording it stores
// both arrays, when playing it overwrites them with the stored values. In co-op it leaves that to the input
// layer and is the input source of the players (src/port/coop/game/input.h). The RNG seeds are stored on the
// first frame and restored on playback, because Rand_Init seeds them from the clock at boot.
//
// Each frame also stores a small checkpoint (game state, level, player 0 state and position, RNG seeds).
// Playback compares it and reports the first frame that differs. The file holds raw structs, so it is
// only valid for the same build on the same platform.

#include "replay.h"
#include "pilot.h"
#include "start_level.h"
#include "stop_signal.h"
#include "switches.h"
#include "test_pad.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "global.h"
#include "port/coop/game/input.h"
#include "port/coop/game/players.h"
#include "port/coop/log/log_spdlog.h"
#include "port/hooks/Events.h"

#if defined(__linux__) && !defined(__ANDROID__)
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>
#define REPLAY_CRASH_END 1 // CoopReplay_EndCrash, see CoopStopSignal_AddCrashEnd (stop_signal.h)
#endif

// src/sys/sys_math.c
extern s32 sRandSeed1;
extern s32 sRandSeed2;
extern s32 sRandSeed3;
extern s32 sSeededRandSeed1;
extern s32 sSeededRandSeed2;
extern s32 sSeededRandSeed3;

#define REPLAY_MAGIC "SFCR"
#define REPLAY_VERSION 2
#define REPLAY_PADS 4

typedef enum {
    REPLAY_OFF,
    REPLAY_RECORD,
    REPLAY_PLAY,
    REPLAY_DONE,
} ReplayMode;

typedef struct {
    char magic[4];
    u32 version;
    u32 padSize;
    u32 frameSize;
    s32 seeds[6];
} ReplayHeader;

typedef struct {
    s32 gameState;
    s32 level;
    s32 playState;
    s32 playerState;
    f32 pos[3];
    s32 seeds[3];
} ReplayCheckpoint;

typedef struct {
    u32 frame;
    OSContPad hold[REPLAY_PADS];
    OSContPad press[REPLAY_PADS];
    ReplayCheckpoint cp;
} ReplayFrame;

static ReplayMode sMode = REPLAY_OFF;
static FILE* sFile = NULL;
static const char* sReportPath = "replay-report.txt";
static bool sStarted = false;
static u32 sFrame = 0;
static u32 sRecordedFrames = 0;
static u32 sRecordFrames = 0; // SF64_COOP_REPLAY_RECORD_FRAMES, 0 for none
static s64 sFirstMismatch = -1;
static ReplayCheckpoint sMismatchWant;
static ReplayCheckpoint sMismatchGot;
static s64 sLevelCompleteFrame = -1;
static s32 sLevelCompleteLevel = -1;
static bool sLiveLocal = false;
static ReplayFrame sPlaying; // the frame being played, for the input source below
static FILE* sPilotFile = NULL; // what the pilot flew, as a replay (pilot.h)
#ifdef REPLAY_CRASH_END
static int sRecordFd = -1;                    // sFile's file while recording, for CoopReplay_EndCrash
static volatile sig_atomic_t sReportDone = 0; // a report is in its file
#endif

static void CoopReplay_TakeCheckpoint(ReplayCheckpoint* cp) {
    memset(cp, 0, sizeof(*cp));
    cp->gameState = gGameState;
    cp->level = gCurrentLevel;
    cp->playState = gPlayState;
    cp->playerState = -1;
    // Not while a level is being entered (PLAY_STANDBY, PLAY_INIT): gPlayer still points into memory that
    // Game_SetGameState freed (src/engine/fox_game.c:95-118), and a checkpoint entering Meteo held junk (#121, #142).
    if ((gGameState == GSTATE_PLAY) && (gPlayState >= PLAY_UPDATE) && (gPlayer != NULL)) {
        cp->playerState = gPlayer[0].state;
        cp->pos[0] = gPlayer[0].pos.x;
        cp->pos[1] = gPlayer[0].pos.y;
        cp->pos[2] = gPlayer[0].pos.z;
    }
    cp->seeds[0] = sRandSeed1;
    cp->seeds[1] = sRandSeed2;
    cp->seeds[2] = sRandSeed3;
}

static int32_t CoopReplay_ReadPlayer(void* user, int32_t player, CoopInputFrame* out) {
    (void) user;
    out->hold = sPlaying.hold[player];
    out->press = sPlaying.press[player];
    return 1;
}

static const CoopInputSource sReplaySource = { CoopReplay_ReadPlayer, NULL };

// A replay flies every player, unless the local one stays on the live controller.
static void CoopReplay_TakeInput(void) {
    s32 i;

    for (i = 0; i < REPLAY_PADS; i++) {
        CoopInput_SetSource(i, &sReplaySource);
    }
    if (!sLiveLocal) {
        CoopInput_SetLocalSource(&sReplaySource);
    }
}

static void CoopReplay_NoteLevelComplete(const ReplayCheckpoint* cp) {
    if ((sLevelCompleteFrame < 0) && (cp->gameState == GSTATE_PLAY) &&
        (cp->playerState == PLAYERSTATE_LEVEL_COMPLETE)) {
        sLevelCompleteFrame = sFrame;
        sLevelCompleteLevel = cp->level;
    }
}

static void CoopReplay_FormatCheckpoint(char* buf, size_t size, const ReplayCheckpoint* cp) {
    snprintf(buf, size, "gamestate=%d level=%d playstate=%d playerstate=%d pos=(%.3f,%.3f,%.3f) seeds=(%d,%d,%d)",
             cp->gameState, cp->level, cp->playState, cp->playerState, cp->pos[0], cp->pos[1], cp->pos[2], cp->seeds[0],
             cp->seeds[1], cp->seeds[2]);
}

static void CoopReplay_WriteReport(const char* mode, const char* result) {
    FILE* f = fopen(sReportPath, "w");
    char want[256];
    char got[256];
    ReplayCheckpoint now;

    if (f == NULL) {
        return;
    }
    // Before the report is there for the tool to see: the logger is asynchronous, and a Windows game that the tool stops
    // runs no exit handler, so its log (test switches, no draw, speed) is flushed now or never (tools/coop/replay_test.py).
    CoopLogSpdlog_Flush();
    CoopReplay_TakeCheckpoint(&now);
    CoopReplay_FormatCheckpoint(got, sizeof(got), &now);
    fprintf(f, "mode=%s\n", mode);
    fprintf(f, "start=%s\n", CoopTestStart_Name());
    fprintf(f, "frames=%u\n", sFrame);
    fprintf(f, "recorded_frames=%u\n", sRecordedFrames);
    fprintf(f, "first_mismatch=%lld\n", (long long) sFirstMismatch);
    if (sFirstMismatch >= 0) {
        CoopReplay_FormatCheckpoint(want, sizeof(want), &sMismatchWant);
        fprintf(f, "mismatch_want=%s\n", want);
        CoopReplay_FormatCheckpoint(want, sizeof(want), &sMismatchGot);
        fprintf(f, "mismatch_got=%s\n", want);
    }
    fprintf(f, "level_complete_frame=%lld\n", (long long) sLevelCompleteFrame);
    fprintf(f, "level_complete_level=%d\n", sLevelCompleteLevel);
    fprintf(f, "final=%s\n", got);
    // Written last: tools/coop/replay.py waits for this line.
    fprintf(f, "result=%s\n", result);
    fflush(f);
#ifdef REPLAY_CRASH_END
    sReportDone = 1;
#endif
    fclose(f);
}

// failure is the result of a playback that did not reach a clean end of the file, NULL for one that did. It wins over a
// mismatch: player_trace.py accepts FAIL_MISMATCH with two or more players, and that must not hide a damaged file.
static void CoopReplay_FinishPlayback(const char* failure) {
    const char* result;

    if (sFile != NULL) {
        fclose(sFile);
        sFile = NULL;
    }
    if (sPilotFile != NULL) {
        fclose(sPilotFile);
        sPilotFile = NULL;
    }
    // Only the replay's own: a session's lockstep took the input over when its level began, and a replay file that
    // runs out in that level must leave it there (#324). The game then flew its own player from its own pad with no
    // input delay, and the session parted.
    CoopInput_ClearSource(&sReplaySource);
    if (failure != NULL) {
        result = failure;
    } else if (sFirstMismatch >= 0) {
        result = "FAIL_MISMATCH";
    } else {
        result = "PASS";
    }
    CoopReplay_WriteReport("play", result);
    sMode = REPLAY_DONE;
}

static void CoopReplay_OnExit(void) {
    if (sMode == REPLAY_RECORD) {
        if (sFile != NULL) {
            fclose(sFile);
            sFile = NULL;
        }
        sRecordedFrames = sFrame;
        CoopReplay_WriteReport("record", "RECORDED");
    } else if (sMode == REPLAY_PLAY) {
        // Window closed before the replay ended.
        CoopReplay_FinishPlayback("FAIL_INCOMPLETE");
    }
}

#ifdef REPLAY_CRASH_END
// The report, from a signal handler, when a crash handler did not get to exit() (stop_signal.h, #158): what
// CoopReplay_OnExit writes, without stdio and without the checkpoint lines, which say so. A recording counts the whole
// frames in its file, as each frame is flushed, and cuts off one it ends inside.
static void CoopReplay_EndCrash(void) {
    CoopCrashText t;
    u32 frames = sFrame;
    int fd;

    if (sReportDone || ((sMode != REPLAY_RECORD) && (sMode != REPLAY_PLAY))) {
        return;
    }
    sReportDone = 1;
    if ((sMode == REPLAY_RECORD) && (sRecordFd >= 0)) {
        struct stat st;

        frames = 0;
        if ((fstat(sRecordFd, &st) == 0) && (st.st_size >= (off_t) sizeof(ReplayHeader))) {
            const off_t body = st.st_size - (off_t) sizeof(ReplayHeader);

            frames = (u32) (body / (off_t) sizeof(ReplayFrame));
            if ((body % (off_t) sizeof(ReplayFrame)) != 0) {
                (void) ftruncate(sRecordFd,
                                 (off_t) sizeof(ReplayHeader) + (off_t) frames * (off_t) sizeof(ReplayFrame));
            }
        }
    }
    t.used = 0;
    CoopCrashText_Add(&t, (sMode == REPLAY_RECORD) ? "mode=record\nstart=" : "mode=play\nstart=");
    CoopCrashText_Add(&t, CoopTestStart_Name());
    CoopCrashText_Add(&t, "\nframes=");
    CoopCrashText_AddNumber(&t, frames);
    CoopCrashText_Add(&t, "\nrecorded_frames=");
    CoopCrashText_AddNumber(&t, (sMode == REPLAY_RECORD) ? frames : sRecordedFrames);
    CoopCrashText_Add(&t, "\nfirst_mismatch=");
    CoopCrashText_AddNumber(&t, sFirstMismatch);
    CoopCrashText_Add(&t, "\nlevel_complete_frame=");
    CoopCrashText_AddNumber(&t, sLevelCompleteFrame);
    CoopCrashText_Add(&t, "\nlevel_complete_level=");
    CoopCrashText_AddNumber(&t, sLevelCompleteLevel);
    CoopCrashText_Add(&t, "\ncrash=the crash handler did not finish: no checkpoint lines (stop_signal.h)\nresult=");
    CoopCrashText_Add(&t, (sMode == REPLAY_RECORD) ? "RECORDED\n" : "FAIL_INCOMPLETE\n");
    fd = open(sReportPath, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        (void) write(fd, t.text, t.used);
        close(fd);
    }
}
#endif

static bool CoopReplay_StartRecord(void) {
    ReplayHeader header;

    memset(&header, 0, sizeof(header));
    memcpy(header.magic, REPLAY_MAGIC, 4);
    header.version = REPLAY_VERSION;
    header.padSize = sizeof(OSContPad);
    header.frameSize = sizeof(ReplayFrame);
    header.seeds[0] = sRandSeed1;
    header.seeds[1] = sRandSeed2;
    header.seeds[2] = sRandSeed3;
    header.seeds[3] = sSeededRandSeed1;
    header.seeds[4] = sSeededRandSeed2;
    header.seeds[5] = sSeededRandSeed3;
    return fwrite(&header, sizeof(header), 1, sFile) == 1;
}

static bool CoopReplay_StartPlay(void) {
    ReplayHeader header;

    if ((fread(&header, sizeof(header), 1, sFile) != 1) || (memcmp(header.magic, REPLAY_MAGIC, 4) != 0) ||
        (header.version != REPLAY_VERSION) || (header.padSize != sizeof(OSContPad)) ||
        (header.frameSize != sizeof(ReplayFrame))) {
        return false;
    }
    sRandSeed1 = header.seeds[0];
    sRandSeed2 = header.seeds[1];
    sRandSeed3 = header.seeds[2];
    sSeededRandSeed1 = header.seeds[3];
    sSeededRandSeed2 = header.seeds[4];
    sSeededRandSeed3 = header.seeds[5];
    if (sPilotFile != NULL) {
        fwrite(&header, sizeof(header), 1, sPilotFile);
    }
    return true;
}

// The read that found no whole frame got lastRead bytes. A file that ends inside a frame (a recording killed mid-write
// leaves one) or holds no frames at all proves nothing, however well the frames before it matched.
static const char* CoopReplay_FileEndFailure(size_t lastRead) {
    if ((lastRead != 0) || ferror(sFile)) {
        return "FAIL_TRUNCATED";
    }
    return (sFrame == 0) ? "FAIL_NO_FRAMES" : NULL;
}

static void CoopReplay_OnGamePreUpdate(IEvent* event) {
    ReplayFrame frame;
    ReplayCheckpoint cp;
    size_t lastRead;

    (void) event;
    if ((sMode != REPLAY_RECORD) && (sMode != REPLAY_PLAY)) {
        return;
    }

    // The Nintendo logo at boot waits 1000 ms of wall-clock time (Timer_CreateTask in fox_game.c, GSTATE_CHECK_SAVE),
    // so the number of boot frames differs from run to run. Start counting at GSTATE_START, right after the logo.
    if (!sStarted) {
        if (gGameState != GSTATE_START) {
            if (sMode == REPLAY_PLAY) {
                memset(gControllerHold, 0, sizeof(OSContPad) * REPLAY_PADS);
                memset(gControllerPress, 0, sizeof(OSContPad) * REPLAY_PADS);
            }
            return;
        }
        sStarted = true;
    }

    if (sFrame == 0) {
        bool ok = (sMode == REPLAY_RECORD) ? CoopReplay_StartRecord() : CoopReplay_StartPlay();
        if (!ok) {
            CoopReplay_WriteReport(sMode == REPLAY_RECORD ? "record" : "play", "ERROR_BAD_FILE");
            fclose(sFile);
            sFile = NULL;
            sMode = REPLAY_DONE;
            return;
        }
        if (sMode == REPLAY_PLAY) {
            CoopReplay_TakeInput();
        }
    }

    CoopReplay_TakeCheckpoint(&cp);
    CoopReplay_NoteLevelComplete(&cp);

    if (sMode == REPLAY_RECORD) {
        memset(&frame, 0, sizeof(frame));
        frame.frame = sFrame;
        memcpy(frame.hold, gControllerHold, sizeof(frame.hold));
        memcpy(frame.press, gControllerPress, sizeof(frame.press));
        frame.cp = cp;
        fwrite(&frame, sizeof(frame), 1, sFile);
        // Every frame: the file then holds whole frames, including after a crash handler that never gets to exit()
        // (CoopReplay_EndCrash, #158).
        fflush(sFile);
        sFrame++;
        // The report is written here, not at exit: on Windows a tool can only end the game with TerminateProcess,
        // which runs no atexit handler (#156).
        if ((sRecordFrames != 0) && (sFrame >= sRecordFrames)) {
            fclose(sFile);
            sFile = NULL;
            sRecordedFrames = sFrame;
            CoopReplay_WriteReport("record", "RECORDED");
            sMode = REPLAY_DONE;
        }
        return;
    }

    lastRead = fread(&frame, 1, sizeof(frame), sFile);
    if (lastRead != sizeof(frame)) {
        CoopReplay_FinishPlayback(CoopReplay_FileEndFailure(lastRead));
        return;
    }
    sRecordedFrames = frame.frame + 1;
    if ((sFirstMismatch < 0) && ((frame.frame != sFrame) || (memcmp(&frame.cp, &cp, sizeof(cp)) != 0))) {
        sFirstMismatch = sFrame;
        sMismatchWant = frame.cp;
        sMismatchGot = cp;
    }
    if (CoopPilot_IsOn()) {
        CoopPilot_Fly(frame.hold, frame.press);
        frame.cp = cp;
        if (sPilotFile != NULL) {
            fwrite(&frame, sizeof(frame), 1, sPilotFile);
        }
    }
    sPlaying = frame;
    if (!CoopPlayers_IsCoop()) {
        memcpy(gControllerHold, frame.hold, sizeof(frame.hold));
        memcpy(gControllerPress, frame.press, sizeof(frame.press));
    }
    sFrame++;
}

void CoopReplay_Init(void) {
    const char* recordPath = getenv("SF64_COOP_REPLAY_RECORD");
    const char* playPath = getenv("SF64_COOP_REPLAY_PLAY");
    const char* reportPath = getenv("SF64_COOP_REPLAY_REPORT");
    const char* recordFrames = getenv("SF64_COOP_REPLAY_RECORD_FRAMES");
    const char* liveLocal = getenv("SF64_COOP_REPLAY_LIVE_LOCAL");
    const char* pilotPath = getenv("SF64_COOP_PILOT");

    // Test switches (WP-02) apply before the first game frame, with or without a replay.
    CoopTestSwitches_Init();
    CoopTestPad_Init();

    if ((reportPath != NULL) && (reportPath[0] != '\0')) {
        sReportPath = reportPath;
    }
    sLiveLocal = (liveLocal != NULL) && (liveLocal[0] != '\0');
    if ((recordPath != NULL) && (recordPath[0] != '\0')) {
        sFile = fopen(recordPath, "wb");
        sMode = REPLAY_RECORD;
        if ((recordFrames != NULL) && (recordFrames[0] != '\0')) {
            sRecordFrames = (u32) strtoul(recordFrames, NULL, 10);
        }
    } else if ((playPath != NULL) && (playPath[0] != '\0')) {
        sFile = fopen(playPath, "rb");
        sMode = REPLAY_PLAY;
    } else {
        return;
    }

    if (sFile == NULL) {
        CoopReplay_WriteReport(sMode == REPLAY_RECORD ? "record" : "play", "ERROR_OPEN_FILE");
        sMode = REPLAY_OFF;
        return;
    }
    if ((sMode == REPLAY_PLAY) && (pilotPath != NULL) && (pilotPath[0] != '\0')) {
        sPilotFile = fopen(pilotPath, "wb");
        CoopPilot_Init();
    }
    // Listeners run in ascending priority (src/port/hooks/impl/EventSystem.cpp:27-29), so LOW runs first: the input
    // and the restored seeds are in place before any other listener, such as the input layer (WP-14) and the state hash
    // (WP-04), looks at them.
    REGISTER_LISTENER(GamePreUpdateEvent, CoopReplay_OnGamePreUpdate, EVENT_PRIORITY_LOW);
    atexit(CoopReplay_OnExit);
#ifdef REPLAY_CRASH_END
    sRecordFd = (sMode == REPLAY_RECORD) ? fileno(sFile) : -1;
    CoopStopSignal_AddCrashEnd(CoopReplay_EndCrash);
#endif
}
