#pragma once

// Game modes on top of the campaign (#game-modes): Endless survival, Boss Rush and Arcade.
//
// The host's lobby, or the split screen tab, picks a mode and the level start carries it to every game in
// gCoopGameMode. Campaign (0) is the game as it is; every mode leaves the campaign's code as it was.
//
// - Endless survival: the Training arena in all-range from the first frame, no tutorial radio, Fox is refilled in
//   place while the pool holds a life, and at pool 0 Fox goes down and the run ends at game over.
// - Boss Rush: four boss stages in a row, no map: Meteo phase 1, Sector X phase 1, Katina at its all-range
//   checkpoint (Saucerer) and Venom (Andross) phase 1. A cleared stage goes straight to the next one.
// - Arcade: eight stages in a row, no map: Corneria, Meteo, Sector Y, Fortuna, Katina, Aquas, Solar and Venom
//   (Andross). A cleared stage goes straight to the next one; the last one leaves its clear to the game.

#include <stdint.h>

#include "level_start.h"

#ifdef __cplusplus
extern "C" {
#endif

#define COOP_MODE_CAMPAIGN 0
#define COOP_MODE_ENDLESS 1
#define COOP_MODE_BOSS_RUSH 2
#define COOP_MODE_ARCADE 3
#define COOP_MODE_COUNT 4

// Simulation state, part of the level start values and the state hash.
extern int32_t gCoopGameMode;

void CoopModes_Init(void);

int32_t CoopModes_Count(void);
const char* CoopModes_Name(int32_t mode);
const char* CoopModes_Description(int32_t mode);

int32_t CoopModes_IsEndless(void);

// Sets the simulation mode back to Campaign when a split run or a co-op session ends, so the game continues alone
// as the normal game.
void CoopModes_Reset(void);

// Fills the level start of a lobby or split screen selection: the mode's first stage for a mode, or the chosen
// campaign level with the mode's checkpoint where it starts at one, in `out`. Does not change gCoopGameMode:
// CoopLevelStart_Enter does that on every game from the values.
void CoopModes_FillStart(CoopLevelStart* out, int32_t mode, uint8_t campaignLevel);

// Call at the end of Play_Init: starts the Endless survival arena in all-range on the next frame.
void CoopModes_OnPlayInit(void);

#ifdef __cplusplus
}
#endif
