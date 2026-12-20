// Input for a game in a session, for tests (#20). See lockstep_driver.h.

#include "lockstep_driver.h"

#ifdef USE_NETWORKING

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL2/SDL.h>

#include "global.h"
#include "pilot.h"
#include "port/coop/game/input.h"
#include "port/coop/game/players.h"
#include "port/coop/game/save.h"
#include "port/coop/game/score.h"
#include "port/coop/sync/lockstep_game.h"
#include "port/coop/sync/state_hash.h"
#include "switches.h"
#include "port/hooks/Events.h"
#include "public/bridge/consolevariablebridge.h"

// src/sys/sys_math.c
extern s32 sRandSeed1;
extern s32 sRandSeed2;
extern s32 sRandSeed3;

#define DRIVER_RULE_START 60 // as hash_check.py: input by rule presses A every 30 frames from here on
#define DRIVER_RULE_PERIOD 30
#define DRIVER_ALIVE_PERIOD 120
#define DRIVER_LINE_SIZE 256
#define ITEM_SETUP_BREAK_0 (1 << 0)      // SF64_COOP_LOCKSTEP_ITEM setup: player 0's wings are broken
#define ITEM_SETUP_BREAK_1 (1 << 1)      // player 1's wings are broken
#define ITEM_SETUP_TWIN_0 (1 << 2)       // player 0 has twin lasers
#define ITEM_SETUP_NO_WING_HP_1 (1 << 3) // player 1's wing health is 0

typedef struct {
    s16 hold[3];
    s16 press[3];
} FeedPad;

typedef struct {
    FeedPad pad[COOP_PLAYERS_MAX];
} FeedRow;

static FILE* sReport = NULL;
static FILE* sLog = NULL;
static FeedRow* sFeed = NULL;
static s32 sFeedRows = 0;
static bool sPilot = false;
static s32 sClearFrames = -1; // SF64_COOP_LOCKSTEP_CLEAR: frames active in each stage before clearing it
static s32 sClearCount = 0;
static s32 sClearLevel = -1;
static s32 sEndFrame = -1;
static s32 sMuteFrame = -1;
static s32 sPokeFrame = -1;
static s32 sZeroFrame = -1;
static s32 sZeroSeed = 0;
static s32 sSlowEvery = 0;
static s32 sSlowMs = 0;
static s32 sLastFrame = -1;
static s32 sOwnFrame = -1;
static s32 sFramesAfter = 0;
static bool sOverSaid = false;
static s32 sRuns = 1;            // lockstep runs of this game: one per level start of its session
static s32 sPokeAfter = -1;      // SF64_COOP_LOCKSTEP_POKE_AFTER=<frames>
static s32 sPokeAfterFrame = -1; // the frame that makes
static s32 sSeenLoad = 0;        // the checkpoint last reported: gSavedObjectLoadIndex, gAllRangeCheckpoint
static s32 sSeenAllRange = 0;
static s32 sStateRun = 0;       // the run whose `run_state` line is out
static s32 sPokeLevel = -1;     // SF64_COOP_LOCKSTEP_POKE_IN_LEVEL=<n>:<frames>: the n-th level this game entered
static s32 sPokeLevelAfter = 0; // and how many frames into it
static s32 sLevelsEntered = 0;
static s32 sLevelFrames = 0;
static bool sInLevel = false;
static bool sStartSaid = false;
static s32 sItemFrame = -1; // SF64_COOP_LOCKSTEP_ITEM=<frame>:<player>
static s32 sItemPlayer = 0;
static bool sItemPlaced = false;
static s32 sItemSeen[COOP_PLAYERS_MAX * 4] = { -1 };
static s32 sItemKind = 0;
static s32 sItemSetup = 0;
static bool sItemDropSaid = false;

static void Report(const char* format, ...) {
    va_list args;

    if (sReport == NULL) {
        return;
    }
    va_start(args, format);
    vfprintf(sReport, format, args);
    va_end(args);
    fputc('\n', sReport);
    fflush(sReport);
}

typedef enum ItemKind { ITEM_KIND_LASERS, ITEM_KIND_REPAIR, ITEM_KIND_CRATE, ITEM_KIND_CHECKPOINT } ItemKind;

static void Item_BreakWings(s32 player) {
    gPlayer[player].arwing.rightWingState = gPlayer[player].arwing.leftWingState = WINGSTATE_BROKEN;
}

// SF64_COOP_LOCKSTEP_ITEM, on its frame: the setup (which wings are broken, who has twin lasers), then a laser item, a
// wing repair or a supply crate about to burst, where the player will be on the next frame (players move before
// objects). From then on a line for every change of the lasers, the wings or their state of players 0 and 1, and, for
// a crate, one for the item it drops.
static void Item_Place(s32 frame) {
    Player* p = &gPlayer[sItemPlayer];
    s32 i;

    if (sItemSetup & ITEM_SETUP_BREAK_0) {
        Item_BreakWings(0);
    }
    if (sItemSetup & ITEM_SETUP_BREAK_1) {
        Item_BreakWings(1);
    }
    if (sItemSetup & ITEM_SETUP_TWIN_0) {
        gLaserStrength[0] = LASERS_TWIN;
    }
    if (sItemSetup & ITEM_SETUP_NO_WING_HP_1) {
        gLeftWingHealth[1] = gRightWingHealth[1] = 0;
    }
    if (sItemKind == ITEM_KIND_CRATE) {
        Actor* crate = NULL;

        for (i = ARRAY_COUNT(gActors) - 1; i >= 50; i--) {
            if (gActors[i].obj.status == OBJ_FREE) {
                crate = &gActors[i];
                break;
            }
        }
        if (crate == NULL) {
            return;
        }
        Actor_Initialize(crate);
        crate->obj.status = OBJ_ACTIVE;
        crate->obj.id = OBJ_ACTOR_SUPPLIES;
        Object_SetInfo(&crate->info, OBJ_ACTOR_SUPPLIES);
        crate->obj.pos.x = p->pos.x + p->vel.x;
        crate->obj.pos.y = p->pos.y + p->vel.y;
        crate->obj.pos.z = p->trueZpos + p->vel.z;
        crate->health = 1;
        crate->damage = 10;
        crate->dmgType = DMG_BEAM;
    } else {
        Item* item = NULL;

        for (i = 0; i < ARRAY_COUNT(gItems); i++) {
            if (gItems[i].obj.status == OBJ_FREE) {
                item = &gItems[i];
                break;
            }
        }
        if (item == NULL) {
            return;
        }
        Item_Initialize(item);
        item->obj.status = OBJ_ACTIVE;
        item->obj.id = (sItemKind == ITEM_KIND_REPAIR)       ? OBJ_ITEM_WING_REPAIR
                       : (sItemKind == ITEM_KIND_CHECKPOINT) ? OBJ_ITEM_CHECKPOINT
                                                             : OBJ_ITEM_LASERS;
        Object_SetInfo(&item->info, item->obj.id);
        item->obj.pos.x = p->pos.x + p->vel.x;
        item->obj.pos.y = p->pos.y + p->vel.y;
        item->obj.pos.z = p->trueZpos + p->vel.z;
        item->unk_50 = 90.0f;
        if (sItemKind == ITEM_KIND_REPAIR) {
            item->timer_48 = 1000;
        }
    }
    sItemPlaced = true;
    Report("item placed frame=%d player=%d kind=%d", (int) frame, (int) sItemPlayer, (int) sItemKind);
}

static void Driver_Item(s32 frame) {
    s32 now[COOP_PLAYERS_MAX * 4];
    s32 i;

    if ((sItemFrame < 0) || (gGameState != GSTATE_PLAY)) {
        return;
    }
    // A checkpoint ring waits for a place the game could have one at: its restart from a checkpoint loads the 40
    // objects before the saved index (func_enmy_80062568, src/engine/fox_enmy.c:540), so an index below 40 would read
    // from before the level's table.
    if (!sItemPlaced && ((frame == sItemFrame) || ((sItemKind == ITEM_KIND_CHECKPOINT) && (frame > sItemFrame))) &&
        ((sItemKind != ITEM_KIND_CHECKPOINT) || (gObjectLoadIndex > 40))) {
        Item_Place(frame);
    }
    if (!sItemPlaced) {
        return;
    }
    if (!sItemDropSaid && (sItemKind == ITEM_KIND_CRATE) && (frame > sItemFrame)) {
        for (i = 0; i < ARRAY_COUNT(gItems); i++) {
            if (gItems[i].obj.status != OBJ_FREE) {
                sItemDropSaid = true;
                Report("drop frame=%d id=%d lasers=%d", (int) frame, (int) gItems[i].obj.id,
                       (int) (gItems[i].obj.id == OBJ_ITEM_LASERS));
                break;
            }
        }
    }
    for (i = 0; i < COOP_PLAYERS_MAX; i++) {
        now[i * 4] = gLaserStrength[i];
        now[i * 4 + 1] = gLeftWingHealth[i];
        now[i * 4 + 2] = gRightWingHealth[i];
        now[i * 4 + 3] = (gPlayer[i].arwing.leftWingState * 10) + gPlayer[i].arwing.rightWingState;
    }
    if (memcmp(now, sItemSeen, sizeof(now)) != 0) {
        memcpy(sItemSeen, now, sizeof(now));
        Report("lasers frame=%d strength=%d,%d wings=%d,%d states=%d,%d", (int) frame, (int) now[0], (int) now[4],
               (int) now[1], (int) now[5], (int) now[3], (int) now[7]);
    }
}

static void Feed_Load(const char* path) {
    FILE* f = fopen(path, "r");
    char line[DRIVER_LINE_SIZE];
    s32 capacity = 0;

    if (f == NULL) {
        Report("error cannot read the feed");
        return;
    }
    while (fgets(line, sizeof(line), f) != NULL) {
        FeedRow row;
        char* at = line;
        long frame = strtol(at, &at, 10);
        s32 i;
        s32 j;

        (void) strtol(at, &at, 10); // game state
        (void) strtol(at, &at, 10); // play state
        memset(&row, 0, sizeof(row));
        for (i = 0; i < COOP_PLAYERS_MAX; i++) {
            for (j = 0; j < 3; j++) {
                row.pad[i].hold[j] = (s16) strtol(at, &at, 10);
            }
            for (j = 0; j < 3; j++) {
                row.pad[i].press[j] = (s16) strtol(at, &at, 10);
            }
        }
        if (frame >= capacity) {
            s32 grown = (capacity != 0) ? capacity * 2 : 4096;

            while (frame >= grown) {
                grown *= 2;
            }
            sFeed = realloc(sFeed, sizeof(FeedRow) * grown);
            memset(&sFeed[capacity], 0, sizeof(FeedRow) * (grown - capacity));
            capacity = grown;
        }
        sFeed[frame] = row;
        if (frame >= sFeedRows) {
            sFeedRows = (s32) frame + 1;
        }
    }
    fclose(f);
}

// What this client's person does now. With a delay of d, a line of the feed has to go in d frames before its own frame.
static void Driver_Pad(s32 frame) {
    s32 self = CoopPlayers_SeatIndex(); // the feed's column is the session player's (#183)

    memset(&gControllerHold[0], 0, sizeof(gControllerHold[0]));
    memset(&gControllerPress[0], 0, sizeof(gControllerPress[0]));
    if (sPilot) {
        OSContPad hold[COOP_PLAYERS_MAX];
        OSContPad press[COOP_PLAYERS_MAX];

        memset(hold, 0, sizeof(hold));
        memset(press, 0, sizeof(press));
        if ((frame >= DRIVER_RULE_START) && ((frame % DRIVER_RULE_PERIOD) == 0)) {
            hold[0].button = press[0].button = A_BUTTON;
        }
        CoopPilot_Fly(hold, press);
        gControllerHold[0] = hold[self];
        gControllerPress[0] = press[self];
    } else if (sFeed != NULL) {
        s32 row = frame + (s32) CoopSyncGame_Delay();

        if (row < sFeedRows) {
            const FeedPad* pad = &sFeed[row].pad[self];

            gControllerHold[0].button = (u16) pad->hold[0];
            gControllerHold[0].stick_x = (s8) pad->hold[1];
            gControllerHold[0].stick_y = (s8) pad->hold[2];
            gControllerPress[0].button = (u16) pad->press[0];
            gControllerPress[0].stick_x = (s8) pad->press[1];
            gControllerPress[0].stick_y = (s8) pad->press[2];
        }
    }
}

// SF64_COOP_LOCKSTEP_CLEAR: clear each stage the way its own fadeout does (PLAYERSTATE_NEXT, fadeout type 4, black
// screen), after sClearFrames consecutive frames with player 0 active. The level then sets GSTATE_MAP with
// gLastGameState GSTATE_PLAY, as after a real clear. Every game of a test does it on its own lockstep frame.
static void Driver_Clear(s32 frame) {
    if (sClearFrames < 0) {
        return;
    }
    if ((gGameState != GSTATE_PLAY) || (gPlayState != PLAY_UPDATE) || (gPlayer[0].state != PLAYERSTATE_ACTIVE)) {
        sClearCount = 0;
        sClearLevel = -1;
        return;
    }
    if (gCurrentLevel != sClearLevel) {
        sClearLevel = gCurrentLevel;
        sClearCount = 0;
    }
    if (++sClearCount < sClearFrames) {
        return;
    }
    sClearCount = 0;
    sClearLevel = -1;
    gMissionStatus = MISSION_ACCOMPLISHED;
    gPlayer[0].state = PLAYERSTATE_NEXT;
    gPlayer[0].csTimer = 0;
    gFadeoutType = 4;
    gFillScreenAlpha = gFillScreenAlphaTarget = 255;
    Report("clear frame=%d level=%d", (int) frame, (int) gCurrentLevel);
}

static void Driver_Log(s32 frame) {
    CoopInputFrame input;
    s32 i;

    if (sLog == NULL) {
        return;
    }
    fprintf(sLog, "%d %d %d", (int) frame, (int) gGameState, (int) gPlayState);
    for (i = 0; i < COOP_PLAYERS_MAX; i++) {
        CoopSyncGame_Read(i, &input);
        fprintf(sLog, " %u %d %d %u %d %d", input.hold.button, input.hold.stick_x, input.hold.stick_y,
                input.press.button, input.press.stick_x, input.press.stick_y);
    }
    fputc('\n', sLog);
    fflush(sLog);
}

// SF64_COOP_LOCKSTEP_POKE_IN_LEVEL: the levels this game has entered in its first run, the session's own first and
// then each one the map starts, and the frames since. True on the frame the bit has to be flipped.
static bool Driver_PokeInLevel(void) {
    bool inLevel = gGameState == GSTATE_PLAY;

    if (sRuns != 1) {
        return false;
    }
    if (inLevel && !sInLevel) {
        sLevelsEntered++;
        sLevelFrames = 0;
    }
    sInLevel = inLevel;
    if (!inLevel || (gPlayState != PLAY_UPDATE)) {
        return false;
    }
    sLevelFrames++;
    return (sLevelsEntered == sPokeLevel) && (sLevelFrames == sPokeLevelAfter);
}

// `checkpoint` whenever the game's checkpoint changes in a level, and `run_state` once
// per lockstep run, a few frames in, when the level's setup has read the checkpoint: where the level started.
static void Driver_Checkpoints(s32 frame) {
    if ((gGameState != GSTATE_PLAY) || (gPlayState != PLAY_UPDATE)) {
        return;
    }
    if ((gSavedObjectLoadIndex != sSeenLoad) || (gAllRangeCheckpoint != sSeenAllRange)) {
        sSeenLoad = gSavedObjectLoadIndex;
        sSeenAllRange = gAllRangeCheckpoint;
        if ((sSeenLoad != 0) || (sSeenAllRange != 0)) {
            Report("checkpoint frame=%d run=%d load=%d allrange=%d path=%d hits=%d", (int) frame, (int) sRuns,
                   (int) sSeenLoad, (int) sSeenAllRange, (int) gSavedPathProgress, (int) gSavedHitCount);
            if ((sPokeAfter >= 0) && (sPokeAfterFrame < 0) && (sRuns == 1)) {
                sPokeAfterFrame = frame + sPokeAfter;
            }
        }
    }
    if ((frame == 5) && (sStateRun != sRuns)) {
        sStateRun = sRuns;
        Report("run_state run=%d frame=%d level=%d mode=%d load=%d saved_load=%d allrange=%d path=%d hits=%d "
               "player0=%d lives=%d",
               (int) sRuns, (int) frame, (int) gCurrentLevel, (int) gLevelMode, (int) gObjectLoadIndex,
               (int) gSavedObjectLoadIndex, (int) gAllRangeCheckpoint, (int) gPathProgress, (int) gHitCount,
               (int) gPlayer[0].state, (int) gLifeCount[0]);
    }
}

// #267, the session survives beyond its first level: places (lockstep_driver.h), their `route` lines, and a bit
// flipped or the input stopped at one of them. Only on lockstep frames, so every game of a session counts alike.
#define GAPS_AT_MAX 4
#define GAPS_PATHS 22 // gPlanetPathStatus, src/engine/fox_context.c: the header gives it no size

typedef struct {
    s32 run;
    char kind; // 'L' a level, 'M' the map
    s32 index;
    s32 frames;
} GapsAt;

static GapsAt sGapsPoke[GAPS_AT_MAX];
static s32 sGapsPokeCount = 0;
static GapsAt sGapsMute[GAPS_AT_MAX];
static s32 sGapsMuteCount = 0;
static GapsAt sGapsFreeze[GAPS_AT_MAX];
static s32 sGapsFreezeCount = 0;
static bool sGapsRoute = false;
static bool sGapsCheats = false;
static s32 sGapsRingTo = -1; // SF64_COOP_LOCKSTEP_RING_TO: the player the level's own ring is put in front of
static bool sGapsRingSaid = false;
static s32 sGapsRun = 0;    // the run the counts below belong to
static s32 sGapsLevels = 0; // levels this game entered in that run
static s32 sGapsMaps = 0;   // maps
static char sGapsKind = 0;  // where it is now: 'L', 'M', or 0 on its way between them
static s32 sGapsFrames = 0; // frames there

static s32 Gaps_Parse(const char* text, GapsAt* out) {
    const char* at = text;
    s32 n = 0;

    while ((at != NULL) && (*at != '\0') && (n < GAPS_AT_MAX)) {
        int run = 0;
        int index = 0;
        int frames = 0;
        char kind = 0;

        if ((sscanf(at, "%d:%c%d:%d", &run, &kind, &index, &frames) == 4) && ((kind == 'L') || (kind == 'M'))) {
            out[n].run = run;
            out[n].kind = kind;
            out[n].index = index;
            out[n].frames = frames;
            n++;
        }
        at = strchr(at, ',');
        if (at != NULL) {
            at++;
        }
    }
    return n;
}

static void Gaps_Words(char* out, size_t size, const s32* values, s32 count) {
    size_t used = 0;
    s32 i;

    out[0] = '\0';
    for (i = 0; (i < count) && (used < size); i++) {
        used += (size_t) snprintf(out + used, size - used, "%s%d", (i != 0) ? "," : "", (int) values[i]);
    }
}

// What a campaign carries from level to level and the map reads (level_start.c lists them), and the save's progress,
// the part every game of a session holds alike (save.h).
static void Gaps_Route(s32 frame) {
    char planets[96];
    char missionHits[96];
    char medals[96];
    char team[96];
    char paths[GAPS_PATHS * 12];
    char clear[ARRAY_COUNT(gLeveLClearStatus) * 4];
    char save[2 * COOP_SAVE_SIZE + 1];
    s32 clearValues[ARRAY_COUNT(gLeveLClearStatus)];
    const CoopSaveRange* ranges;
    s32 count = CoopSave_ProgressRanges(&ranges);
    size_t used = 0;
    s32 i;
    s32 k;

    Gaps_Words(planets, sizeof(planets), (const s32*) gMissionPlanet, ARRAY_COUNT(gMissionPlanet));
    Gaps_Words(missionHits, sizeof(missionHits), gMissionHitCount, ARRAY_COUNT(gMissionHitCount));
    Gaps_Words(medals, sizeof(medals), gMissionMedal, ARRAY_COUNT(gMissionMedal));
    Gaps_Words(team, sizeof(team), gMissionTeamStatus, ARRAY_COUNT(gMissionTeamStatus));
    Gaps_Words(paths, sizeof(paths), gPlanetPathStatus, GAPS_PATHS);
    for (i = 0; i < ARRAY_COUNT(gLeveLClearStatus); i++) {
        clearValues[i] = gLeveLClearStatus[i];
    }
    Gaps_Words(clear, sizeof(clear), clearValues, ARRAY_COUNT(clearValues));
    save[0] = '\0';
    for (i = 0; i < count; i++) {
        for (k = 0; (k < ranges[i].size) && (used + 2 < sizeof(save)); k++) {
            used +=
                (size_t) snprintf(save + used, sizeof(save) - used, "%02x", gSaveFile.save.raw[ranges[i].offset + k]);
        }
    }
    Report("route frame=%d run=%d place=%c%d state=%d level=%d phase=%d mission=%d planets=%s mission_hits=%s "
           "medals=%s team=%s paths=%s total=%d clear=%s status=%d lives=%d save=%s",
           (int) frame, (int) sRuns, sGapsKind, (int) ((sGapsKind == 'L') ? sGapsLevels : sGapsMaps), (int) gGameState,
           (int) gCurrentLevel, (int) gLevelPhase, (int) gMissionNumber, planets, missionHits, medals, team, paths,
           (int) gTotalHits, clear, (int) gMissionStatus, (int) gLifeCount[0], save);
}

static bool Gaps_Here(const GapsAt* at) {
    return (at->run == sRuns) && (at->kind == sGapsKind) &&
           (at->index == ((sGapsKind == 'L') ? sGapsLevels : sGapsMaps)) && (at->frames == sGapsFrames);
}

// The cheats tools/coop/campaign.py gives a level of its own, here for a session that goes from level to level. A
// simulation CVar, which every game of the session sets on the same lockstep frame.
static void Gaps_Cheat(const char* name, s32 on) {
    if (CVarGetInteger(name, 0) != on) {
        CVarSetInteger(name, on);
    }
}

// SF64_COOP_LOCKSTEP_RING_TO: in the first run, the level's own checkpoint ring, while nobody has flown through it,
// is put across the path where that player is (x and y; its depth stays), so the player flies through it where the
// level has it: the checkpoint it saves is the level's own (object index, path, ground). A pilot does not steer for
// rings.
static void Gaps_RingTo(s32 frame) {
    Player* p = &gPlayer[sGapsRingTo];
    s32 i;

    if ((sRuns != 1) || (gGameState != GSTATE_PLAY) || (gPlayState != PLAY_UPDATE) ||
        (sGapsRingTo >= CoopPlayers_Count())) {
        return;
    }
    for (i = 0; i < ARRAY_COUNT(gItems); i++) {
        Item* ring = &gItems[i];

        if ((ring->obj.status != OBJ_ACTIVE) || (ring->obj.id != OBJ_ITEM_CHECKPOINT) || (ring->state != 0) ||
            ring->collected) {
            continue;
        }
        ring->obj.pos.x = p->pos.x;
        ring->obj.pos.y = p->pos.y + ((p->form == FORM_LANDMASTER) ? 50.0f : 0.0f);
        if (!sGapsRingSaid) {
            sGapsRingSaid = true;
            Report("ring_to frame=%d player=%d slot=%d z=%d", (int) frame, (int) sGapsRingTo, (int) i,
                   (int) ring->obj.pos.z);
        }
    }
}

static void Gaps_Frame(s32 frame) {
    s32 i;

    if (sGapsRingTo >= 0) {
        Gaps_RingTo(frame);
    }
    if (!sGapsRoute) {
        return;
    }
    if (sGapsRun != sRuns) {
        sGapsRun = sRuns;
        sGapsLevels = sGapsMaps = 0;
        sGapsKind = 0;
    }
    if (sGapsCheats && (gGameState == GSTATE_PLAY)) {
        Gaps_Cheat("gInvincible", gCurrentLevel != LEVEL_CORNERIA);
        Gaps_Cheat("gInfiniteBombs", (gCurrentLevel == LEVEL_ZONESS) || (gCurrentLevel == LEVEL_VENOM_ANDROSS));
    }
    if (gGameState == GSTATE_MAP) {
        if (sGapsKind != 'M') {
            sGapsKind = 'M';
            sGapsMaps++;
            sGapsFrames = 0;
        }
    } else if ((gGameState == GSTATE_PLAY) && (gPlayState == PLAY_UPDATE)) {
        if (sGapsKind != 'L') {
            sGapsKind = 'L';
            sGapsLevels++;
            sGapsFrames = 0;
        }
    } else if (!((gGameState == GSTATE_PLAY) && (gPlayState == PLAY_PAUSE) && (sGapsKind == 'L'))) {
        sGapsKind = 0; // on the way: a level's setup, or a state that is neither
        return;
    } else {
        return; // the pause menu: the same level, and its frames do not count
    }
    sGapsFrames++;
    if (sGapsFrames == 1) {
        Gaps_Route(frame);
    }
    for (i = 0; i < sGapsPokeCount; i++) {
        if (Gaps_Here(&sGapsPoke[i])) {
            Report("poke_at frame=%d run=%d place=%c%d state=%d level=%d", (int) frame, (int) sRuns, sGapsKind,
                   (int) sGapsPoke[i].index, (int) gGameState, (int) gCurrentLevel);
            CoopStateHash_PokeNow();
        }
    }
    for (i = 0; i < sGapsMuteCount; i++) {
        if (Gaps_Here(&sGapsMute[i])) {
            Report("mute_at frame=%d run=%d place=%c%d state=%d level=%d", (int) frame, (int) sRuns, sGapsKind,
                   (int) sGapsMute[i].index, (int) gGameState, (int) gCurrentLevel);
            CoopSyncGame_Mute();
        }
    }
    for (i = 0; i < sGapsFreezeCount; i++) {
        if (Gaps_Here(&sGapsFreeze[i])) {
            Report("freeze_at frame=%d run=%d place=%c%d state=%d level=%d", (int) frame, (int) sRuns, sGapsKind,
                   (int) sGapsFreeze[i].index, (int) gGameState, (int) gCurrentLevel);
            CoopTestSwitches_FreezeNow();
        }
    }
}

// With no lockstep to count frames, the control run of the test counts them from the same place.
static s32 Driver_Frame(void) {
    s32 frame = CoopSyncGame_Frame();

    if (frame >= 0) {
        return frame;
    }
    if ((sOwnFrame < 0) && !CoopSyncGame_IsOn() && CoopPlayers_IsCoop() && (gGameState == GSTATE_PLAY) &&
        (gPlayState == PLAY_UPDATE) && (sLastFrame < 0)) {
        sOwnFrame = 0;
    }
    return (sOwnFrame >= 0) ? sOwnFrame++ : -1;
}

static void Driver_After(void) {
    if (sLastFrame < 0) {
        return;
    }
    if (!sOverSaid) {
        sOverSaid = true;
        Report("over frame=%d", (int) sLastFrame);
    }
    sFramesAfter++;
    if ((sFramesAfter % DRIVER_ALIVE_PERIOD) == 0) {
        Report("alive frames=%d", (int) sFramesAfter);
    }
}

static void CoopLockstepDriver_OnGamePreUpdate(IEvent* event) {
    s32 frame;

    (void) event;
    frame = Driver_Frame();
    if (frame < 0) {
        Driver_After();
        return;
    }
    if (!sStartSaid) {
        sStartSaid = true;
        Report("start");
    }
    if (CoopSyncGame_Frame() >= 0) {
        // The session started the level again (the session survives): a new run, counted from frame 0, and `over`
        // is said again when it ends. The log keeps the runs apart with a line.
        if (sOverSaid) {
            sOverSaid = false;
            sFramesAfter = 0;
            sRuns++;
            Report("again run=%d", (int) sRuns);
            if (sLog != NULL) {
                fprintf(sLog, "# run %d\n", (int) sRuns);
            }
        }
        sLastFrame = frame;
        Driver_Log(frame);
    }
    Driver_Pad(frame);
    Driver_Clear(frame);
    Driver_Item(frame);
    if (CoopSyncGame_Frame() >= 0) {
        Driver_Checkpoints(frame);
        Gaps_Frame(frame);
    }
    // Once each, in the first run: a level the session starts again plays on without them.
    if ((frame == sMuteFrame) && (sRuns == 1)) {
        CoopSyncGame_Mute();
    }
    if (((frame == sPokeFrame) || (frame == sPokeAfterFrame)) && (sRuns == 1)) {
        CoopStateHash_PokeNow();
    }
    if ((CoopSyncGame_Frame() >= 0) && Driver_PokeInLevel()) {
        Report("poke_in_level frame=%d level=%d", (int) frame, (int) gCurrentLevel);
        CoopStateHash_PokeNow();
    }
    if (frame == sZeroFrame) {
        *((sZeroSeed == 1) ? &sRandSeed1 : (sZeroSeed == 2) ? &sRandSeed2 : &sRandSeed3) = 0;
    }
    if ((sSlowEvery > 0) && ((frame % sSlowEvery) == 0)) {
        SDL_Delay((u32) sSlowMs);
    }
    if (frame == sEndFrame) {
        Report("done frame=%d held=%u held_ms=%u", (int) frame, (unsigned) CoopSyncGame_HeldFrames(),
               (unsigned) CoopSyncGame_HeldMs());
    }
}

static const char* Env_Text(const char* name) {
    const char* value = getenv(name);

    return ((value != NULL) && (value[0] != '\0')) ? value : NULL;
}

static s32 Env_Number(const char* name) {
    const char* value = Env_Text(name);

    return (value != NULL) ? atoi(value) : -1;
}

void CoopLockstepDriver_Init(void) {
    const char* report = Env_Text("SF64_COOP_LOCKSTEP_REPORT");
    const char* log = Env_Text("SF64_COOP_LOCKSTEP_LOG");
    const char* feed = Env_Text("SF64_COOP_LOCKSTEP_FEED");
    const char* clear = Env_Text("SF64_COOP_LOCKSTEP_CLEAR");
    const char* slow = Env_Text("SF64_COOP_LOCKSTEP_SLOW");
    const char* zero = Env_Text("SF64_COOP_LOCKSTEP_ZERO_SEED");
    const char* item = Env_Text("SF64_COOP_LOCKSTEP_ITEM");

    if (report != NULL) {
        sReport = fopen(report, "w");
    }
    if (log != NULL) {
        sLog = fopen(log, "w");
    }
    if (feed != NULL) {
        Feed_Load(feed);
    }
    sPilot = Env_Text("SF64_COOP_LOCKSTEP_PILOT") != NULL;
    if (clear != NULL) {
        sClearFrames = atoi(clear);
    }
    sEndFrame = Env_Number("SF64_COOP_LOCKSTEP_END");
    sMuteFrame = Env_Number("SF64_COOP_LOCKSTEP_MUTE");
    sPokeFrame = Env_Number("SF64_COOP_LOCKSTEP_POKE");
    sPokeAfter = Env_Number("SF64_COOP_LOCKSTEP_POKE_AFTER");
    if (Env_Text("SF64_COOP_LOCKSTEP_POKE_IN_LEVEL") != NULL) {
        const char* spec = Env_Text("SF64_COOP_LOCKSTEP_POKE_IN_LEVEL");

        sPokeLevel = atoi(spec);
        sPokeLevelAfter = (strchr(spec, ':') != NULL) ? atoi(strchr(spec, ':') + 1) : 1;
    }
    if (Env_Text("SF64_COOP_LOCKSTEP_POKE_AT") != NULL) {
        sGapsPokeCount = Gaps_Parse(Env_Text("SF64_COOP_LOCKSTEP_POKE_AT"), sGapsPoke);
    }
    if (Env_Text("SF64_COOP_LOCKSTEP_MUTE_AT") != NULL) {
        sGapsMuteCount = Gaps_Parse(Env_Text("SF64_COOP_LOCKSTEP_MUTE_AT"), sGapsMute);
    }
    if (Env_Text("SF64_COOP_LOCKSTEP_FREEZE_AT") != NULL) {
        sGapsFreezeCount = Gaps_Parse(Env_Text("SF64_COOP_LOCKSTEP_FREEZE_AT"), sGapsFreeze);
    }
    sGapsCheats = Env_Text("SF64_COOP_LOCKSTEP_CAMPAIGN_CHEATS") != NULL;
    sGapsRingTo = Env_Number("SF64_COOP_LOCKSTEP_RING_TO");
    sGapsRoute = (Env_Text("SF64_COOP_LOCKSTEP_ROUTE") != NULL) || (sGapsPokeCount > 0) || (sGapsMuteCount > 0) ||
                 (sGapsFreezeCount > 0) || sGapsCheats;
    if (slow != NULL) {
        sSlowEvery = atoi(slow);
        sSlowMs = (strchr(slow, ':') != NULL) ? atoi(strchr(slow, ':') + 1) : 0;
    }
    if (zero != NULL) {
        sZeroFrame = atoi(zero);
        sZeroSeed = (strchr(zero, ':') != NULL) ? atoi(strchr(zero, ':') + 1) : 1;
    }
    if (item != NULL) {
        sItemFrame = atoi(item);
        sItemPlayer = (strchr(item, ':') != NULL) ? atoi(strchr(item, ':') + 1) : 1;
        // <frame>:<player>:<kind>:<setup>, kind 0 lasers, 1 wing repair, 2 supply crate; setup a sum of the
        // ITEM_SETUP_*
        if ((strchr(item, ':') != NULL) && (strchr(strchr(item, ':') + 1, ':') != NULL)) {
            const char* rest = strchr(strchr(item, ':') + 1, ':') + 1;

            sItemKind = atoi(rest);
            sItemSetup = (strchr(rest, ':') != NULL) ? atoi(strchr(rest, ':') + 1) : 0;
        }
        memset(sItemSeen, 0xff, sizeof(sItemSeen));
    }
    if ((report == NULL) && (log == NULL) && (feed == NULL) && (clear == NULL) && !sPilot) {
        return;
    }
    if (sPilot) {
        CoopPilot_Init();
    }
    // LOW: before the input layer reads port 0. Lockstep's frame is ready by then, as a frame that lacks input never
    // gets this far (CoopSyncGame_HoldFrame).
    REGISTER_LISTENER(GamePreUpdateEvent, CoopLockstepDriver_OnGamePreUpdate, EVENT_PRIORITY_LOW);
}

#else

void CoopLockstepDriver_Init(void) {
}

#endif
