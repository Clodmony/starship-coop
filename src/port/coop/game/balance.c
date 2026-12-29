#include "balance.h"

#include <math.h>

int32_t gCoopBalance = COOP_BALANCE_ORIGINAL;

bool CoopBalance_On(void) {
    return gCoopBalance != COOP_BALANCE_ORIGINAL;
}

void CoopBalance_Set(int32_t on) {
    gCoopBalance = (on != 0) ? COOP_BALANCE_COOP : COOP_BALANCE_ORIGINAL;
}

float CoopBalance_Factor(int32_t players) {
    if (players <= 1) {
        return 1.0f;
    }
    if (players > COOP_PLAYERS_MAX) {
        players = COOP_PLAYERS_MAX;
    }
    // 2 -> 1.5, 3 -> 2.0, 4 -> 2.5: half a player's share for each player past the first.
    return 1.0f + 0.5f * (float) (players - 1);
}

int32_t CoopBalance_Health(int32_t base, int32_t players) {
    float scaled;

    if ((base <= 0) || !CoopBalance_On()) {
        return (base > 0) ? base : 0;
    }
    scaled = (float) base * CoopBalance_Factor(players);
    if (scaled > 32767.0f) {
        scaled = 32767.0f;
    }
    return (int32_t) lroundf(scaled);
}

int32_t CoopBalance_MedalHits(int32_t base, int32_t players) {
    float scaled;

    if (base <= 0) {
        return 0;
    }
    if (!CoopBalance_On()) {
        return base;
    }
    scaled = (float) base * CoopBalance_Factor(players);
    if (scaled > 65535.0f) {
        scaled = 65535.0f;
    }
    return (int32_t) ceilf(scaled);
}

int32_t CoopBalance_Damage(int32_t base, int32_t players) {
    float scaled;

    if (base <= 0) {
        return 0;
    }
    if (!CoopBalance_On()) {
        return base;
    }
    scaled = (float) base * CoopBalance_Factor(players);
    if (scaled > 32767.0f) {
        scaled = 32767.0f;
    }
    if (scaled < 1.0f) {
        scaled = 1.0f;
    }
    return (int32_t) lroundf(scaled);
}

int32_t CoopBalance_FireTimer(int32_t base, int32_t players) {
    float scaled;

    if (base <= 0) {
        return 0;
    }
    if (!CoopBalance_On() || (players <= 1)) {
        return base;
    }
    scaled = (float) base / CoopBalance_Factor(players);
    if (scaled < 1.0f) {
        scaled = 1.0f;
    }
    return (int32_t) lroundf(scaled);
}

int32_t CoopBalance_ExtraShots(int32_t players) {
    if (!CoopBalance_On() || (players <= 2)) {
        return 0;
    }
    if (players > COOP_PLAYERS_MAX) {
        players = COOP_PLAYERS_MAX;
    }
    return players - 2;
}

