// The in-game co-op lobby on the game's title screen, see lobby_game.h.

#include "lobby_game.h"

#ifdef USE_NETWORKING

#include <string.h>

#include "lobby_rml.h"
#include "menu_game.h"

#include "global.h"
#include "port/coop/game/players.h"
#include "port/coop/session/identity_game.h"
#include "port/coop/voice/voice.h"

static CoopLobby sLobby;
static s32 sStickDir;  // the stick's last vertical direction: 1 up, -1 down, 0 in the middle
static s32 sStickXDir; // the stick's last horizontal direction: 1 right, -1 left, 0 in the middle

static int32_t Lobby_Pad(void) {
    // In co-op the input route puts this game's pad in the local player's slot; outside co-op it stays on the main pad.
    if (CoopPlayers_IsCoop()) {
        int32_t local = CoopPlayers_LocalIndex();

        if ((local >= 0) && (local < 4)) {
            return local;
        }
    }
    return ((gMainController >= 0) && (gMainController < 4)) ? (int32_t) gMainController : 0;
}

bool CoopLobbyGame_View(CoopLobbyView* out) {
    CoopMenu* menu = CoopMenuGame_Menu();
    CoopMenuView mv;

    if (out == NULL) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->selected = -1;
    if ((menu == NULL) || (gGameState != GSTATE_TITLE)) {
        return false;
    }
    CoopMenu_View(menu, &mv);
    CoopLobby_View(&sLobby, &mv, out);
    if (out->active) {
        CoopVoice_RadioLine(out->radio, sizeof(out->radio));
    }
    return out->active;
}

void CoopLobbyGame_ChooseRow(int32_t row) {
    CoopMenu* menu = CoopMenuGame_Menu();

    if ((menu == NULL) || (gGameState != GSTATE_TITLE)) {
        return;
    }
    CoopLobby_Choose(&sLobby, menu, row);
}

void CoopLobbyGame_Tick(void) {
    CoopMenu* menu = CoopMenuGame_Menu();
    CoopMenuView mv;
    CoopLobbyView lv;
    u16 press;
    int32_t pad;
    bool up;
    bool down;
    bool left;
    bool right;

    if (menu == NULL) {
        return;
    }
    CoopMenu_View(menu, &mv);
    CoopLobby_View(&sLobby, &mv, &lv);
    if (!lv.active || (gGameState != GSTATE_TITLE)) {
        CoopLobby_Reset(&sLobby);
        sStickDir = 0;
        sStickXDir = 0;
        CoopLobbyRml_Update(NULL);
        return;
    }
    pad = Lobby_Pad();
    press = gControllerPress[pad].button;
    if ((gControllerHold[pad].button & L_TRIG) != 0) {
        // L3 + D-pad is the private radio control (voice.c reads it before the lobby consumes presses).
        press &= (u16) ~(U_JPAD | D_JPAD | L_JPAD | R_JPAD);
    }
    {
        s32 stickY = gControllerHold[pad].stick_y;
        s32 dirY = (stickY > 30) ? 1 : (stickY < -30) ? -1 : 0;
        s32 stickX = gControllerHold[pad].stick_x;
        s32 dirX = (stickX > 30) ? 1 : (stickX < -30) ? -1 : 0;

        up = ((press & (U_JPAD | U_CBUTTONS)) != 0) || ((dirY > 0) && (sStickDir <= 0));
        down = ((press & (D_JPAD | D_CBUTTONS)) != 0) || ((dirY < 0) && (sStickDir >= 0));
        left = ((press & (L_JPAD | L_CBUTTONS)) != 0) || ((dirX < 0) && (sStickXDir >= 0));
        right = ((press & (R_JPAD | R_CBUTTONS)) != 0) || ((dirX > 0) && (sStickXDir <= 0));
        sStickDir = dirY;
        sStickXDir = dirX;
    }
    if (up) {
        CoopLobby_Key(&sLobby, menu, COOP_LOBBY_UP);
    } else if (down) {
        CoopLobby_Key(&sLobby, menu, COOP_LOBBY_DOWN);
    } else if (left) {
        CoopLobby_Key(&sLobby, menu, COOP_LOBBY_LEFT);
    } else if (right) {
        CoopLobby_Key(&sLobby, menu, COOP_LOBBY_RIGHT);
    } else if ((press & A_BUTTON) != 0) {
        CoopLobby_Key(&sLobby, menu, COOP_LOBBY_CONFIRM);
    } else if ((press & START_BUTTON) != 0) {
        CoopLobby_Key(&sLobby, menu, COOP_LOBBY_START);
    }
    // The lobby owns the pad on this screen: the title screen does not see this frame's press (Start would otherwise
    // open the game's own menu behind the lobby). The hold state stays as it is, for the next frame's edges.
    for (pad = 0; pad < 4; pad++) {
        gControllerPress[pad].button = 0;
        gControllerPress[pad].stick_x = 0;
        gControllerPress[pad].stick_y = 0;
    }
    CoopLobbyGame_View(&lv);
    CoopLobbyRml_Update(&lv);
}

void CoopLobbyGame_Listen(void) {
    CoopLobby_SetVersion(CoopIdentity_BuildId(), CoopIdentity_ReleaseTag());
}

#endif
