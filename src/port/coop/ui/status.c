// The on-screen wait line, see status.h.

#ifdef USE_NETWORKING

#include "status.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "port/coop/game/names.h"

// What the game's small font draws: upper-case letters, digits, space and - . ! : ; everything else becomes a space,
// with one space between words and none at the ends.
static void Filter(const char* in, char* out, size_t cap) {
    size_t n = 0;
    bool gap = false;

    if (cap == 0) {
        return;
    }
    for (; *in != '\0'; in++) {
        char c = (char) toupper((unsigned char) *in);

        if ((c == ' ') || (strchr(COOP_NAME_CHARS, c) == NULL)) {
            gap = (n > 0);
            continue;
        }
        if (gap) {
            if (n + 2 >= cap) {
                break;
            }
            out[n++] = ' ';
        }
        gap = false;
        if (n + 1 >= cap) {
            break;
        }
        out[n++] = c;
    }
    out[n] = '\0';
}

void CoopStatus_Line(const CoopMenuView* menu, int32_t pausedBy, CoopStatusView* out) {
    char text[COOP_STATUS_LINE_SIZE * 2];

    memset(out, 0, sizeof(*out));
    if ((menu != NULL) && menu->rejoining) {
        snprintf(text, sizeof(text), "Waiting for the host - %u s left", (unsigned) menu->rejoinSecondsLeft);
    } else if ((menu != NULL) && menu->recovering) {
        snprintf(text, sizeof(text), "Waiting for the level to start again");
    } else if (pausedBy >= 0) {
        snprintf(text, sizeof(text), "Paused by player %d", (int) pausedBy + 1);
    } else if ((menu != NULL) && menu->waiting) {
        snprintf(text, sizeof(text), "Waiting for player %d - %u s", (int) menu->waitingPlayer + 1,
                 (unsigned) menu->waitingSeconds);
    } else {
        return;
    }
    // The widest line, "WAITING FOR PLAYER 4 - 4294967295 S", is 281 pixels at the small font's advances: inside the
    // 288 pixels of the screen's text lines without a cut.
    Filter(text, out->line, sizeof(out->line));
    out->show = out->line[0] != '\0';
}

#endif
