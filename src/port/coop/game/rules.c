#include "rules.h"

#include <stddef.h>

int32_t gCoopSharedLives = COOP_RULES_SHARED_LIVES;
int32_t gCoopLives = COOP_RULES_LIVES_DEFAULT;
int32_t gCoopFriendlyFire = COOP_RULES_FRIENDLY_FIRE_OFF;

bool CoopRules_SharedLives(void) {
    return gCoopSharedLives != COOP_RULES_SEPARATE_LIVES;
}

int32_t CoopRules_FriendlyFireLevel(void) {
    if ((gCoopFriendlyFire < COOP_RULES_FRIENDLY_FIRE_OFF) || (gCoopFriendlyFire > COOP_RULES_FRIENDLY_FIRE_FULL)) {
        return COOP_RULES_FRIENDLY_FIRE_OFF;
    }
    return gCoopFriendlyFire;
}

bool CoopRules_FriendlyFire(void) {
    return CoopRules_FriendlyFireLevel() != COOP_RULES_FRIENDLY_FIRE_OFF;
}

int32_t CoopRules_FriendlyDamage(int32_t fullDamage) {
    if (fullDamage <= 0) {
        return 0;
    }
    switch (CoopRules_FriendlyFireLevel()) {
        case COOP_RULES_FRIENDLY_FIRE_FULL:
            return fullDamage;
        case COOP_RULES_FRIENDLY_FIRE_HALF:
            return (fullDamage + 1) / 2;
        default:
            return 0;
    }
}

int32_t CoopRules_Lives(void) {
    if ((gCoopLives < COOP_RULES_LIVES_MIN) || (gCoopLives > COOP_RULES_LIVES_MAX)) {
        return COOP_RULES_LIVES_DEFAULT;
    }
    return gCoopLives;
}

const char* CoopRules_FriendlyFireName(int32_t level) {
    switch (level) {
        case COOP_RULES_FRIENDLY_FIRE_HALF:
            return "Half damage";
        case COOP_RULES_FRIENDLY_FIRE_FULL:
            return "Full damage";
        default:
            return "Off";
    }
}

void CoopRules_SetSharedLives(int32_t on) {
    gCoopSharedLives = (on != 0) ? COOP_RULES_SHARED_LIVES : COOP_RULES_SEPARATE_LIVES;
}

void CoopRules_SetLives(int32_t lives) {
    gCoopLives = ((lives >= COOP_RULES_LIVES_MIN) && (lives <= COOP_RULES_LIVES_MAX)) ? lives : COOP_RULES_LIVES_DEFAULT;
}

void CoopRules_SetFriendlyFire(int32_t level) {
    if ((level < COOP_RULES_FRIENDLY_FIRE_OFF) || (level > COOP_RULES_FRIENDLY_FIRE_FULL)) {
        level = COOP_RULES_FRIENDLY_FIRE_OFF;
    }
    gCoopFriendlyFire = level;
}
