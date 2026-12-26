#pragma once

// What the game shows on screen while it waits (item 14): who paused the game, the countdown of a player who is
// coming back, or the hold while the level starts again. status.c is the text, with no game headers (tools/coop/menutest
// drives it); status_game.c draws it on the game's screen while a level runs.

#include <stdbool.h>
#include <stdint.h>

#include "port/coop/ui/menu.h"

#ifdef __cplusplus
extern "C" {
#endif

#define COOP_STATUS_LINE_SIZE 96

typedef struct {
    bool show;
    char line[COOP_STATUS_LINE_SIZE]; // upper-case letters, digits, space and - . ! : only (the small font)
} CoopStatusView;

// The line for the screen. `pausedBy` is the player (0-based) who paused the game, or -1 when it is not paused;
// `menu` (may be NULL) says whether the game waits for a player, for a player coming back, or for the level to start
// again. The longest line is inside the 288 pixels of the lobby's lines.
void CoopStatus_Line(const CoopMenuView* menu, int32_t pausedBy, CoopStatusView* out);

#ifdef __cplusplus
}
#endif
