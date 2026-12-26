#pragma once

// Co-op balance (follow-up item 10): the host chooses the original game balance or co-op balance. Co-op balance
// scales enemy and boss health, the damage players take, and the medal hit targets with the number of players:
// 2 players 1.5x, 3 players 2x, 4 players 2.5x. It travels in the level start values as gCoopBalance (0 original, 1
// co-op), so every game scales the same objects and the state hash matches.

#include <stdbool.h>
#include <stdint.h>

#include "port/coop/game/players.h"

#ifdef __cplusplus
extern "C" {
#endif

#define COOP_BALANCE_ORIGINAL 0
#define COOP_BALANCE_COOP 1

// Simulation state, part of the level start values and the state hash.
extern int32_t gCoopBalance;

// True when co-op balance is selected.
bool CoopBalance_On(void);
// Multiplier for a player count: 1.0 for 1 player, 1.5 for 2, 2.0 for 3, 2.5 for 4 (clamped to 1..4).
float CoopBalance_Factor(int32_t players);
// Scaled enemy or boss health for players when co-op balance is on; base is unchanged otherwise. A base of 0 or
// less stays 0.
int32_t CoopBalance_Health(int32_t base, int32_t players);
// Scaled medal hit target for players when co-op balance is on, rounded up; base is unchanged otherwise.
int32_t CoopBalance_MedalHits(int32_t base, int32_t players);
// Scaled damage a player takes from an enemy shot, a boss or a hazard with players when co-op balance is on, rounded to
// nearest and at least 1; base is unchanged otherwise, and 0 or less stays 0.
int32_t CoopBalance_Damage(int32_t base, int32_t players);
// Follow-up item 8: scaled enemy fire interval/cooldown for players when co-op balance is on, rounded to nearest and at
// least 1 frame; base is unchanged otherwise, and 0 or less stays 0. A 3-player game fires twice as often, a 4-player
// game 2.5 times as often (2 players 1.5 times).
int32_t CoopBalance_FireTimer(int32_t base, int32_t players);
// Follow-up item 8: extra enemy projectiles per shot for 3 and 4 players under co-op balance: 0 for original balance or
// 1-2 players, 1 for 3 players, 2 for 4 players.
int32_t CoopBalance_ExtraShots(int32_t players);
// Convenience for game code: the current player count from CoopPlayers_Count().
static inline int32_t CoopBalance_EnemyHealth(int32_t base) {
    return CoopBalance_Health(base, CoopPlayers_Count());
}
static inline int32_t CoopBalance_MedalTarget(int32_t base) {
    return CoopBalance_MedalHits(base, CoopPlayers_Count());
}
static inline int32_t CoopBalance_IncomingDamage(int32_t base) {
    return CoopBalance_Damage(base, CoopPlayers_Count());
}
static inline int32_t CoopBalance_EnemyFireTimer(int32_t base) {
    return CoopBalance_FireTimer(base, CoopPlayers_Count());
}
static inline int32_t CoopBalance_ExtraEnemyShots(void) {
    return CoopBalance_ExtraShots(CoopPlayers_Count());
}
// Sets gCoopBalance from a level start value (0 original, anything else co-op).
void CoopBalance_Set(int32_t on);

#ifdef __cplusplus
}
#endif
