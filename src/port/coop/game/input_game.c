#include "input_game.h"

#include "input.h"
#include "mouse_aim.h"
#include "players.h"
#include "split.h"

#include "global.h"
#include "port/hooks/Events.h"

// COOP: mouse aim changes local port 0 before routing, so the same pad goes to lockstep and the other games.
// Declared in src/sys/sys_joybus.c (the same function Controller_UpdateInput calls).
extern void Controller_AddDeadZone(s32 contrNum);

// Co-op off: the pads stay as Controller_UpdateInput and a replay left them, as upstream.
static void CoopInput_OnGamePreUpdate(IEvent* event) {
    (void) event;
    CoopSplit_Tick(); // COOP: local split screen: start from the test switch, end when the game leaves the level
    {
        // COOP: mouse aim feeds the chosen local seat's port before route/lockstep (port k is local seat k: split
        // screen's pad pair, or the one routed local seat on a single-player PC).
        s32 seat = CoopMouseAim_Seat();

        if (CoopMouseAim_Update(&gControllerHold[seat])) {
            Controller_AddDeadZone(seat);
        }
    }
    if (CoopSplit_Active() && !CoopSplit_Online()) {
        CoopInput_Rest(); // COOP: offline split screen: port i already drives player i, no routing
        return;
    }
    if (!CoopPlayers_IsCoop()) {
        CoopInput_Rest();
        return;
    }
    // Follow-up item 8: by session player, for every local seat (one, or both of a split-screen pair); the same as the
    // slot unless the lead swap spike moved one (#183).
    {
        int32_t seats[COOP_PLAYERS_MAX];
        int32_t count = CoopPlayers_LocalCount();
        int32_t k;

        for (k = 0; k < count; k++) {
            seats[k] = CoopPlayers_LocalSeat(k);
        }
        CoopInput_RouteSeats(CoopPlayers_Count(), seats, count, gControllerHold, gControllerPress);
    }
    if (CoopPlayers_LeadSwapCount() > 0) {
        OSContPad hold[COOP_PLAYERS_MAX];
        OSContPad press[COOP_PLAYERS_MAX];
        s32 i;

        for (i = 0; i < COOP_PLAYERS_MAX; i++) {
            hold[i] = gControllerHold[CoopPlayers_SeatOfSlot(i)];
            press[i] = gControllerPress[CoopPlayers_SeatOfSlot(i)];
        }
        for (i = 0; i < COOP_PLAYERS_MAX; i++) {
            gControllerHold[i] = hold[i];
            gControllerPress[i] = press[i];
        }
    }
}

void CoopInput_Init(void) {
    // NORMAL: after the replay (LOW), which has this frame's pads ready by then.
    REGISTER_LISTENER(GamePreUpdateEvent, CoopInput_OnGamePreUpdate, EVENT_PRIORITY_NORMAL);
}
