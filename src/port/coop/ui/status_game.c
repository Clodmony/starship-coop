// The on-screen wait line in the game, see status_game.h.

#include "status_game.h"

#ifdef USE_NETWORKING

#include "menu_game.h"
#include "status.h"

#include "global.h"
#include "gfx.h"
#include "port/coop/game/players.h"
#include "port/coop/test/wait_trace.h"
#include "port/hooks/Events.h"
#include "port/mods/PortEnhancements.h"
#include "sys.h"

// src/port/Game.cpp
extern void Graphics_PushFrame(Gfx* data);

#define STATUS_BAR_Y 4
#define STATUS_BAR_H 14
#define STATUS_TEXT_Y 7

static s32 sPausedBy = -1; // the player (0-based) who paused the game, -1 when it is not paused
static s32 sWasPaused = 0;

// The player whose pad pressed Start this frame. In a session the pads are routed by player (input_game.c), and in
// split screen port i drives player i, so pad i is player i in both.
static int32_t Status_Pauser(void) {
    int32_t count = CoopPlayers_Count();
    int32_t i;

    for (i = 0; (i < count) && (i < COOP_PLAYERS_MAX); i++) {
        if ((gControllerPress[i].button & START_BUTTON) != 0) {
            return i;
        }
    }
    return -1;
}

static void Status_Draw(const CoopStatusView* sv) {
    s32 width = Graphics_GetSmallTextWidth((char*) sv->line);
    s32 x = (SCREEN_WIDTH - width) / 2; // a line of 281 pixels or less: x is 19 or more, the bar is on the screen

    Graphics_FillRectangle(&gMasterDisp, OTRGetRectDimensionFromLeftEdge((f32) (x - 8)), STATUS_BAR_Y,
                           OTRGetRectDimensionFromRightEdge((f32) (x + width + 8)), STATUS_BAR_Y + STATUS_BAR_H, 6, 12,
                           32, 220);
    RCP_SetupDL(&gMasterDisp, SETUPDL_83_OPTIONAL);
    gDPSetTextureFilter(gMasterDisp++, G_TF_POINT);
    gDPSetPrimColor(gMasterDisp++, 0x00, 0x00, 255, 230, 120, 255);
    Graphics_DisplaySmallText(x, STATUS_TEXT_Y, 1.0f, 1.0f, (char*) sv->line);
}

// What the line says this frame: who paused, or what the menu waits for. True when there is something to show.
static bool Status_View(CoopStatusView* sv) {
    CoopMenu* menu = CoopMenuGame_Menu();
    CoopMenuView mv;
    bool paused = (gPlayState == PLAY_PAUSE);

    if (paused && !sWasPaused) {
        sPausedBy = Status_Pauser();
    } else if (!paused) {
        sPausedBy = -1;
    }
    sWasPaused = paused;
    if (gGameState != GSTATE_PLAY) {
        sv->show = false;
        return false;
    }
    if (menu != NULL) {
        CoopMenu_View(menu, &mv);
    }
    CoopStatus_Line((menu != NULL) ? &mv : NULL, paused ? sPausedBy : -1, sv);
    return sv->show;
}

static void Status_OnGamePostUpdate(IEvent* event) {
    CoopStatusView sv;

    (void) event;
    if (Status_View(&sv)) {
        Status_Draw(&sv);
    }
}

// The game frame does not run while the game waits for a player or for the host to come back: the frame that is pushed
// again is the last one, and its master display list shows the empty end list (unkDL2) before its sync and end. The line
// is drawn into that end list for this push, which is made empty again after it.
void CoopStatusGame_PushHeldFrame(void) {
    CoopStatusView sv;
    Gfx* master = NULL;

    if (Status_View(&sv)) {
        master = gMasterDisp;
        gMasterDisp = gGfxPool->unkDL2;
        Status_Draw(&sv);
        gSPEndDisplayList(gMasterDisp++);
    }
    CoopWaitTrace_Held(gGfxPool->masterDL); // test trace: the wait line the list draws (wait_trace.h)
    Graphics_PushFrame(gGfxPool->masterDL);
    if (master != NULL) {
        gMasterDisp = master;
        gSPEndDisplayList(gGfxPool->unkDL2);
    }
}

void CoopStatusGame_Listen(void) {
    static bool sListening = false;

    if (sListening) {
        return;
    }
    sListening = true;
    REGISTER_LISTENER(GamePostUpdateEvent, Status_OnGamePostUpdate, EVENT_PRIORITY_NORMAL);
}

#endif
