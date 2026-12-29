#include "input.h"

#include <string.h>

static const CoopInputSource* sSources[COOP_PLAYERS_MAX];
static const CoopInputSource* sLocalSource = NULL;
// Follow-up item 8: one captured frame per local controller port (0 for a single player, 0 and 1 for a split pair).
static CoopInputFrame sControllers[COOP_PLAYERS_MAX];
static int32_t sControllerRead[COOP_PLAYERS_MAX];

void CoopInput_SetSource(int32_t player, const CoopInputSource* source) {
    if ((player >= 0) && (player < COOP_PLAYERS_MAX)) {
        sSources[player] = source;
    }
}

void CoopInput_SetLocalSource(const CoopInputSource* source) {
    sLocalSource = source;
}

void CoopInput_ClearSources(void) {
    memset(sSources, 0, sizeof(sSources));
    sLocalSource = NULL;
}

void CoopInput_ClearSource(const CoopInputSource* source) {
    int32_t i;

    for (i = 0; i < COOP_PLAYERS_MAX; i++) {
        if (sSources[i] == source) {
            sSources[i] = NULL;
        }
    }
    if (sLocalSource == source) {
        sLocalSource = NULL;
    }
}

// hold and press are port k, fresh from Controller_UpdateInput. Hold and the sticks of press can be trusted, as both
// come from the hardware read. The buttons of press cannot: Controller_UpdateInput compares with what the slot held at
// the end of the last frame, and that was a stream if that player is not local (NOTES.md, 2026-11-06, #68).
static void CoopInput_ReadControllerAt(int32_t index, const OSContPad* hold, const OSContPad* press) {
    uint16_t last = sControllerRead[index] ? sControllers[index].hold.button : hold->button;

    sControllers[index].hold = *hold;
    sControllers[index].press = *press;
    sControllers[index].press.button = hold->button & ~last;
    sControllerRead[index] = 1;
}

static void CoopInput_ReadPlayer(int32_t player, int32_t count, const int32_t* localSeats, int32_t localCount,
                                 CoopInputFrame* out) {
    const CoopInputSource* source = sSources[player];
    int32_t local = -1;
    int32_t k;

    memset(out, 0, sizeof(*out));
    for (k = 0; k < localCount; k++) {
        if (localSeats[k] == player) {
            local = k;
            break;
        }
    }
    if (local >= 0) {
        if (sLocalSource == NULL) {
            if (player < count) {
                *out = sControllers[local];
            }
            return;
        }
        source = sLocalSource;
    }
    if (player >= count) {
        return;
    }
    if (source != NULL) {
        if (!source->read(source->user, player, out)) {
            memset(out, 0, sizeof(*out));
        }
    }
}

void CoopInput_RouteSeats(int32_t count, const int32_t* localSeats, int32_t localCount, OSContPad* hold,
                          OSContPad* press) {
    CoopInputFrame frame;
    int32_t i;
    int32_t k;

    if (localCount < 0) {
        localCount = 0;
    }
    if (localCount > COOP_PLAYERS_MAX) {
        localCount = COOP_PLAYERS_MAX;
    }
    // First, because the slots are about to get players' input, which can be another player's on a client.
    for (k = 0; k < localCount; k++) {
        CoopInput_ReadControllerAt(k, &hold[k], &press[k]);
    }
    for (i = 0; i < COOP_PLAYERS_MAX; i++) {
        CoopInput_ReadPlayer(i, count, localSeats, localCount, &frame);
        hold[i] = frame.hold;
        press[i] = frame.press;
    }
}

void CoopInput_Route(int32_t count, int32_t local, OSContPad* hold, OSContPad* press) {
    int32_t seats[1];

    seats[0] = local;
    CoopInput_RouteSeats(count, seats, 1, hold, press);
}

void CoopInput_Rest(void) {
    memset(sControllerRead, 0, sizeof(sControllerRead));
}

const CoopInputFrame* CoopInput_Controller(void) {
    return &sControllers[0];
}

const CoopInputFrame* CoopInput_ControllerAt(int32_t index) {
    if ((index < 0) || (index >= COOP_PLAYERS_MAX)) {
        index = 0;
    }
    return &sControllers[index];
}

int32_t CoopInput_RumbleSlot(int32_t player, int32_t local) {
    if (player == local) {
        return 0;
    }
    return (player == 0) ? local : player;
}
