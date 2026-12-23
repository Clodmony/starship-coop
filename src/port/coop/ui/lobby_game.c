// The in-game co-op lobby on the game's title screen, see lobby_game.h.

#include "lobby_game.h"

#ifdef USE_NETWORKING

#include <SDL2/SDL.h>
#include <string.h>

#include "lobby_rml.h"
#include "menu_game.h"
#include "menu_window.h"

#include "global.h"
#include "port/coop/chat/chat.h"
#include "port/coop/game/key_state.h"
#include "port/coop/game/players.h"
#include "port/coop/session/identity_game.h"
#include "port/coop/voice/voice.h"

static CoopLobby sLobby;
static s32 sStickDir;  // the stick's last vertical direction: 1 up, -1 down, 0 in the middle
static s32 sStickXDir; // the stick's last horizontal direction: 1 right, -1 left, 0 in the middle
static bool sCounting; // host: a 3 second start countdown is running, and sCountdownAt holds its start
static bool sAutoCounting; // host: that countdown began by itself (every player ready), so losing that cancels it
static uint32_t sCountdownAt;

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

// Seconds left of the host's start countdown (3, 2, 1), 0 when none runs.
static uint8_t CountdownLeft(void) {
    uint32_t elapsed;

    if (!sCounting) {
        return 0;
    }
    elapsed = SDL_GetTicks() - sCountdownAt;
    if (elapsed >= 3000u) {
        return 0;
    }
    return (uint8_t) (3u - elapsed / 1000u);
}

static void CountdownBegin(void) {
    sCounting = true;
    sAutoCounting = false;
    sCountdownAt = SDL_GetTicks();
    sLobby.autoDone = true; // a manual start counts as the auto start for this all-ready state
}

// Ends a running countdown: by time, by a cancel, or because the lobby closed. The auto-start rule keeps its state.
static void CountdownEnd(void) {
    sCounting = false;
    sAutoCounting = false;
}

// A quick emote or message from the lobby: it goes through the chat system (COOP_MSG_CHAT), so every player sees it
// in the lobby footer, in the Co-op window's chat history and, when it is recent enough, on the game's screen.
static void Lobby_Emote(CoopMenu* menu, const char* text) {
    if ((menu != NULL) && (menu->session != NULL)) {
        CoopChat_Send(CoopChat_Game(), menu->session, text, SDL_GetTicks());
    }
}

// Sends the quick emotes CoopLobby_Emotes asked for (pad B, Z and R; the raw keyboard letter B) as chat messages.
static void Lobby_Emotes(CoopMenu* menu, uint8_t emotes) {
    if ((emotes & COOP_LOBBY_EMOTE_HI) != 0) {
        Lobby_Emote(menu, "Hi!");
    }
    if ((emotes & COOP_LOBBY_EMOTE_GOOD_LUCK) != 0) {
        Lobby_Emote(menu, "Good luck!");
    }
    if ((emotes & COOP_LOBBY_EMOTE_READY) != 0) {
        Lobby_Emote(menu, "Ready?");
    }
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
        CoopLobby_SetPictures(out, CoopSession_Avatars(menu->session));
        CoopLobby_SetChat(out, CoopChat_Game(), SDL_GetTicks());
        if (out->host) {
            out->countdown = CountdownLeft();
        }
    }
    return out->active;
}

bool CoopLobbyGame_BeginStart(void) {
    CoopMenu* menu = CoopMenuGame_Menu();
    CoopMenuView mv;
    CoopLobbyView lv;
    int32_t row;

    if ((menu == NULL) || (gGameState != GSTATE_TITLE)) {
        return false;
    }
    CoopMenu_View(menu, &mv);
    CoopLobby_View(&sLobby, &mv, &lv);
    row = (lv.active && lv.host) ? CoopLobby_StartRow(&lv) : -1;
    if (row < 0) {
        return false;
    }
    sLobby.selected = row;
    if (!(sCounting && sAutoCounting)) {
        // A click on the window's Start button during the automatic countdown keeps that countdown as it is: the
        // timer is not restarted, and it still cancels when a player unreadies or leaves.
        CountdownBegin();
    }
    return true;
}

void CoopLobbyGame_ChooseRow(int32_t row) {
    CoopMenu* menu = CoopMenuGame_Menu();
    CoopMenuView mv;
    CoopLobbyView lv;

    if ((menu == NULL) || (gGameState != GSTATE_TITLE)) {
        return;
    }
    CoopMenu_View(menu, &mv);
    CoopLobby_View(&sLobby, &mv, &lv);
    if (lv.active && lv.host && (row >= 0) && (CoopLobby_StartRow(&lv) == row)) {
        // The host's click on Start begins the 3-2-1 countdown like A or Start does.
        sLobby.selected = row;
        CountdownBegin();
        return;
    }
    // Any other click is navigation: it cancels a countdown that is running.
    CountdownEnd();
    CoopLobby_Choose(&sLobby, menu, row);
}

void CoopLobbyGame_Tick(void) {
    CoopMenu* menu = CoopMenuGame_Menu();
    CoopMenuView mv;
    CoopLobbyView lv;
    u16 press;
    int32_t pad;
    uint32_t now;
    bool up;
    bool down;
    bool left;
    bool right;
    bool autoOk;
    int32_t startRow;

    if (menu == NULL) {
        return;
    }
    now = SDL_GetTicks();
    CoopMenu_View(menu, &mv);
    CoopLobby_Tick(&sLobby, &mv, now);
    CoopLobby_View(&sLobby, &mv, &lv);
    if (!lv.active || (gGameState != GSTATE_TITLE)) {
        CoopLobby_Reset(&sLobby);
        sStickDir = 0;
        sStickXDir = 0;
        CountdownEnd();
        (void) CoopLobby_Emotes(&sLobby, false, 0, CoopKey_NameDown("B"), false);
        if (menu->phase == COOP_MENU_HOSTING) {
            // A level that just started (or a lobby that closed) clears a published countdown, so a late joiner during
            // the level never gets a stale number in SESSION_ROOM.
            CoopMenuGame_PublishRoom(0);
        }
        CoopLobbyRml_Update(NULL);
        return;
    }
    // Host auto start: with the ready check on and at least one other player present, the 3 s countdown begins by
    // itself once every player is ready (then the Start row is enabled). A player who unreadies or leaves cancels it;
    // a cancel keeps it off until the room is no longer ready and becomes ready again.
    startRow = CoopLobby_StartRow(&lv);
    autoOk = lv.host && mv.readyCheck && (lv.playerLines >= 2) && (startRow >= 0);
    if (sCounting && sAutoCounting && !autoOk) {
        CountdownEnd();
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
    if (sCounting) {
        // Moving the selection, A on a row, or the countdown running out ends the countdown; the level starts when it
        // ends by time.
        if (up || down || left || right || ((press & A_BUTTON) != 0)) {
            CountdownEnd();
        } else if (CountdownLeft() == 0) {
            CountdownEnd();
            CoopLobby_Key(&sLobby, menu, COOP_LOBBY_START);
        }
    } else if (up) {
        CoopLobby_Key(&sLobby, menu, COOP_LOBBY_UP);
    } else if (down) {
        CoopLobby_Key(&sLobby, menu, COOP_LOBBY_DOWN);
    } else if (left) {
        CoopLobby_Key(&sLobby, menu, COOP_LOBBY_LEFT);
    } else if (right) {
        CoopLobby_Key(&sLobby, menu, COOP_LOBBY_RIGHT);
    } else if ((press & A_BUTTON) != 0) {
        if (lv.host && (lv.selected >= 0) && (CoopLobby_StartRow(&lv) == lv.selected)) {
            CountdownBegin();
        } else {
            CoopLobby_Key(&sLobby, menu, COOP_LOBBY_CONFIRM);
        }
    } else if ((press & START_BUTTON) != 0) {
        if (lv.host && (CoopLobby_StartRow(&lv) >= 0)) {
            CountdownBegin();
        } else {
            CoopLobby_Key(&sLobby, menu, COOP_LOBBY_START);
        }
    }
    if (!sCounting && CoopLobby_AutoStart(&sLobby, autoOk)) {
        sLobby.selected = startRow;
        CountdownBegin();
        sAutoCounting = true; // CountdownBegin clears it: this one began by itself
    }
    Lobby_Emotes(menu, CoopLobby_Emotes(&sLobby, true, press, CoopKey_NameDown("B"), CoopUi_WindowOrTyping()));
    // The lobby owns the pad on this screen: the title screen does not see this frame's press (Start would otherwise
    // open the game's own menu behind the lobby). The hold state stays as it is, for the next frame's edges.
    for (pad = 0; pad < 4; pad++) {
        gControllerPress[pad].button = 0;
        gControllerPress[pad].stick_x = 0;
        gControllerPress[pad].stick_y = 0;
    }
    if (lv.host) {
        // The host shares the room info here, once per lobby frame: a key above may just have changed the rules,
        // the countdown or started the level. Unchanged info sends nothing.
        CoopMenuGame_PublishRoom(CountdownLeft());
    }
    CoopLobbyGame_View(&lv);
    CoopLobbyRml_Update(&lv);
}

void CoopLobbyGame_Listen(void) {
    CoopLobby_SetVersion(CoopIdentity_BuildId(), CoopIdentity_ReleaseTag());
}

#endif
