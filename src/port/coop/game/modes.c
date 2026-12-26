#include "modes.h"

#include <string.h>

#include "global.h"
#include "port/coop/game/balance.h"
#include "port/coop/game/rules.h"
#include "players.h"
#include "port/coop/log/coop_log.h"
#include "port/hooks/Events.h"

int32_t gCoopGameMode = COOP_MODE_CAMPAIGN;

typedef struct {
    uint8_t level;
    uint8_t phase;
    uint8_t checkpoint;
    const char* name;
} CoopModeStage;

static const CoopModeStage sBossRushStages[] = {
    { LEVEL_METEO, 1, 0, "Meteo Crusher" },
    { LEVEL_SECTOR_X, 1, 0, "Spyborg" },
    { LEVEL_KATINA, 0, 1, "Saucerer" },
    { LEVEL_VENOM_ANDROSS, 1, 0, "Andross" },
};

static const CoopModeStage sArcadeStages[] = {
    { LEVEL_CORNERIA, 0, 0, "Corneria" }, { LEVEL_METEO, 0, 0, "Meteo" },
    { LEVEL_SECTOR_Y, 0, 0, "Sector Y" }, { LEVEL_FORTUNA, 0, 0, "Fortuna" },
    { LEVEL_KATINA, 0, 0, "Katina" },     { LEVEL_AQUAS, 0, 0, "Aquas" },
    { LEVEL_SOLAR, 0, 0, "Solar" },       { LEVEL_VENOM_ANDROSS, 0, 0, "Venom (Andross)" },
};

static const char* const sModeNames[COOP_MODE_COUNT] = {
    "Campaign",
    "Endless survival",
    "Boss Rush",
    "Arcade",
};

static const char* const sModeDescriptions[COOP_MODE_COUNT] = {
    "Fly the normal campaign from the level you pick.",
    "Training arena, all-range. Enemies keep coming; the team's lives are the only limit.",
    "Four boss fights in a row, no map: Meteo, Sector X, Katina and Andross.",
    "Eight stages in a row, no map, from Corneria to Venom.",
};

static int32_t Mode_Clamp(int32_t mode) {
    return ((mode >= 0) && (mode < COOP_MODE_COUNT)) ? mode : COOP_MODE_CAMPAIGN;
}

static int32_t Stage_Find(const CoopModeStage* stages, int32_t count, uint8_t level) {
    int32_t i;

    for (i = 0; i < count; i++) {
        if (stages[i].level == level) {
            return i;
        }
    }
    return -1;
}

int32_t CoopModes_Count(void) {
    return COOP_MODE_COUNT;
}

const char* CoopModes_Name(int32_t mode) {
    return sModeNames[Mode_Clamp(mode)];
}

const char* CoopModes_Description(int32_t mode) {
    return sModeDescriptions[Mode_Clamp(mode)];
}

int32_t CoopModes_IsEndless(void) {
    return gCoopGameMode == COOP_MODE_ENDLESS;
}

void CoopModes_Reset(void) {
    gCoopGameMode = COOP_MODE_CAMPAIGN;
    CoopBalance_Set(COOP_BALANCE_ORIGINAL);
}

void CoopModes_FillStart(CoopLevelStart* out, int32_t mode, uint8_t campaignLevel) {
    uint8_t level = campaignLevel;
    uint8_t phase = 0;
    uint8_t checkpoint = 0;
    int32_t index;

    mode = Mode_Clamp(mode);
    if (mode == COOP_MODE_ENDLESS) {
        level = LEVEL_TRAINING;
        phase = 0;
    } else if (mode == COOP_MODE_BOSS_RUSH) {
        level = sBossRushStages[0].level;
        phase = sBossRushStages[0].phase;
        checkpoint = sBossRushStages[0].checkpoint;
    } else if (mode == COOP_MODE_ARCADE) {
        level = sArcadeStages[0].level;
        phase = sArcadeStages[0].phase;
        checkpoint = sArcadeStages[0].checkpoint;
    }
    CoopLevelStart_FromGame(out, level, phase);
    index = CoopLevelStart_ValueIndex(&gCoopGameMode);
    if (index >= 0) {
        out->values[index] = mode;
    }
    index = CoopLevelStart_ValueIndex(&gCoopBalance);
    if (index >= 0) {
        out->values[index] = CoopBalance_On() ? COOP_BALANCE_COOP : COOP_BALANCE_ORIGINAL;
    }
    index = CoopLevelStart_ValueIndex(&gCoopSharedLives);
    if (index >= 0) {
        out->values[index] = CoopRules_SharedLives() ? COOP_RULES_SHARED_LIVES : COOP_RULES_SEPARATE_LIVES;
    }
    index = CoopLevelStart_ValueIndex(&gCoopLives);
    if (index >= 0) {
        out->values[index] = CoopRules_Lives();
    }
    index = CoopLevelStart_ValueIndex(&gCoopFriendlyFire);
    if (index >= 0) {
        out->values[index] = CoopRules_FriendlyFireLevel();
    }
    if (checkpoint != 0) {
        CoopLevelStart_SetAllRangeCheckpoint(out, checkpoint);
    }
}

// The stage after the finished level on this mode's route, or NULL for the last stage and for a level not on it.
static const CoopModeStage* Mode_NextStage(int32_t mode, uint8_t level) {
    const CoopModeStage* stages;
    int32_t count;
    int32_t index;

    if (mode == COOP_MODE_BOSS_RUSH) {
        stages = sBossRushStages;
        count = (int32_t) ARRAY_COUNT(sBossRushStages);
    } else if (mode == COOP_MODE_ARCADE) {
        stages = sArcadeStages;
        count = (int32_t) ARRAY_COUNT(sArcadeStages);
    } else {
        return NULL;
    }
    index = Stage_Find(stages, count, level);
    if ((index < 0) || (index + 1 >= count)) {
        return NULL;
    }
    return &stages[index + 1];
}

// Boss Rush and Arcade: a cleared stage goes straight to the next stage, without the map. The level start is
// built and entered the way a session's level start is (CoopLevelStart_Enter), so every game resets its sound and
// enters the next stage on the same frame, and the session takes it as the new restart point.
static void CoopModes_OnGamePreUpdate(IEvent* event) {
    const CoopModeStage* next;
    CoopLevelStart start;
    uint8_t roster[COOP_PLAYERS_MAX];
    int32_t mode = gCoopGameMode;
    int32_t i;

    (void) event;
    if ((mode != COOP_MODE_BOSS_RUSH) && (mode != COOP_MODE_ARCADE)) {
        return;
    }
    if ((gGameState != GSTATE_MAP) || (gNextGameState != GSTATE_NONE) || (gLastGameState != GSTATE_PLAY)) {
        return;
    }
    next = Mode_NextStage(mode, (uint8_t) gCurrentLevel);
    if (next == NULL) {
        return;
    }
    // As Map_PlayLevel leaves the hit count for the next level.
    gHitCount = 0;
    gNextLevel = next->level;
    gNextLevelPhase = next->phase;
    CoopLevelStart_Entering(&start);
    start.level = next->level;
    start.phase = next->phase;
    for (i = 0; i < COOP_PLAYERS_MAX; i++) {
        roster[i] = (uint8_t) CoopPlayers_Character(i);
    }
    memcpy(start.roster, roster, sizeof(start.roster));
    if (next->checkpoint != 0) {
        CoopLevelStart_SetAllRangeCheckpoint(&start, next->checkpoint);
    }
    CoopLog_Write(COOP_LOG_SESSION, false, "mode %d: stage clear, next level %d phase %d checkpoint %d (%s)",
                  (int) mode, (int) next->level, (int) next->phase, (int) next->checkpoint, next->name);
    CoopLevelStart_Enter(&start);
}

void CoopModes_OnPlayInit(void) {
    if (CoopModes_IsEndless() && (gCurrentLevel == LEVEL_TRAINING)) {
        // The next Play_Main frame takes the game into the arena: Training_Setup360, gScenery360, ALL_RANGE and
        // the player at the arena's start, before Player_Setup runs.
        gChangeTo360 = true;
    }
}

void CoopModes_Init(void) {
    // NORMAL: after the state hash and the lockstep input of the frame, before Game_SetGameState takes the
    // transition up.
    REGISTER_LISTENER(GamePreUpdateEvent, CoopModes_OnGamePreUpdate, EVENT_PRIORITY_NORMAL);
}
