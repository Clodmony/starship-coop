#pragma once

// Co-op room rules: shared or separate lives, a life count, and friendly fire strength. The host picks them in the room;
// they travel in the level start values as gCoopSharedLives (1 shared, 0 separate), gCoopLives (0 default, 1 to 9) and
// gCoopFriendlyFire (0 off, 1 half, 2 full), so every game plays by the same rules and the state hash matches.
//
// Shared lives (default): the team has one pool, gLifeCount[0], as the co-op design has always done. Separate lives:
// every human has its own count in gLifeCount[its slot], and spends its own life when it comes back after going down.
// The life count default (0) keeps the game's own pool size: 2 + one per extra human when shared, 2 each when separate.
// A value 1 to 9 sets the shared pool count, or the lives each human has when separate. Player 0's own count still
// decides the mission's game over, as in the base game.
//
// Friendly fire (default off): off, a human's shots and bombs never hurt another human. Half or Full lets them hurt
// another human for half (rounded up) or all of the damage the same hit does to a player in versus. Enemy fire is not
// changed by this switch.

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define COOP_RULES_SEPARATE_LIVES 0
#define COOP_RULES_SHARED_LIVES 1
#define COOP_RULES_FRIENDLY_FIRE_OFF 0
#define COOP_RULES_FRIENDLY_FIRE_HALF 1
#define COOP_RULES_FRIENDLY_FIRE_FULL 2
#define COOP_RULES_FRIENDLY_FIRE_COUNT 3
#define COOP_RULES_LIVES_DEFAULT 0
#define COOP_RULES_LIVES_MIN 1
#define COOP_RULES_LIVES_MAX 9

// Simulation state, part of the level start values and the state hash.
extern int32_t gCoopSharedLives;
extern int32_t gCoopLives;
extern int32_t gCoopFriendlyFire;

bool CoopRules_SharedLives(void);
bool CoopRules_FriendlyFire(void);
int32_t CoopRules_FriendlyFireLevel(void);
// Full damage a hit does to a human in versus; returns the part friendly fire lets through: all, half rounded up, or 0.
int32_t CoopRules_FriendlyDamage(int32_t fullDamage);
// 0 keeps the game's default; 1 to 9 sets the shared pool count or the lives each human has when separate.
int32_t CoopRules_Lives(void);
const char* CoopRules_FriendlyFireName(int32_t level);
void CoopRules_SetSharedLives(int32_t on);
void CoopRules_SetLives(int32_t lives);
void CoopRules_SetFriendlyFire(int32_t level);

#ifdef __cplusplus
}
#endif
