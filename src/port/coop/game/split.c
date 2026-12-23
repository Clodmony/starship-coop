#include "split.h"

#include <string.h>

#include <libultraship/luslog.h>

#include "players.h"
#include "level_start.h"
#include "modes.h"
#include "port/coop/session/session.h"
#include "global.h"
#include "macros.h"
#include "public/bridge/consolevariablebridge.h"

static s32 sActive = 0;
static s32 sOnline = 0;          // follow-up item 8: split screen of an online pair client
static u8 sOnlineSeats[COOP_SPLIT_VIEWS] = { 0, 1 }; // session player slots shown by view 0 and 1
static s32 sSeenPlay = 0;        // the split run has been in its level (GSTATE_PLAY)
static s32 sView = -1;           // the view the draw loop draws now, -1 outside it
static s32 sTextureYOffset = 0;  // 2D texture rectangle shift of the view drawn now
static s32 sTextureXOffset = 0;  // side-by-side: left edge of the view drawn now
static f32 sTextureScale = 1.0f; // side-by-side: the HUD is drawn at half size inside the half-width view
static s32 sTestLevel = -1;      // SF64_COOP_TEST_SPLIT: started on the first title frame
static s32 sTestWingman = COOP_CHARACTER_FALCO;

int32_t CoopSplit_Active(void) {
    return sActive;
}

int32_t CoopSplit_Online(void) {
    return sActive && sOnline;
}

int32_t CoopSplit_Layout(void) {
    return (CVarGetInteger("gCoopSplitLayout", 0) == 1) ? 1 : 0;
}

int32_t CoopSplit_Swap(void) {
    return (CVarGetInteger("gCoopSplitSwap", 0) != 0) ? 1 : 0;
}

int32_t CoopSplit_SinglePadPlayer(void) {
    return (CVarGetInteger("gCoopSplitPadPlayer", 2) == 1) ? 1 : 2;
}

int32_t CoopSplit_ViewPlayer(int32_t view) {
    // Which player view this is: view 0 is the top or left view, view 1 the bottom or right view. Swap exchanges
    // which player each one shows.
    const int32_t slot = (CoopSplit_Swap() != 0) ? (1 - view) : view;

    if (sOnline) {
        if ((slot == 1) && !CoopPlayers_IsParked(sOnlineSeats[1])) {
            return sOnlineSeats[1];
        }
        return CoopPlayers_IsParked(sOnlineSeats[0]) ? 0 : sOnlineSeats[0];
    }
    if ((slot == 1) && !CoopPlayers_IsParked(1)) {
        return 1;
    }
    return 0;
}

void CoopSplit_OnlineBegin(int32_t seat0, int32_t seat1) {
    int32_t seats[COOP_SPLIT_VIEWS];

    if ((seat0 < 0) || (seat0 >= COOP_PLAYERS_MAX) || (seat1 < 0) || (seat1 >= COOP_PLAYERS_MAX) || (seat0 == seat1)) {
        return;
    }
    sOnline = 1;
    sOnlineSeats[0] = (u8) seat0;
    sOnlineSeats[1] = (u8) seat1;
    sActive = 1;
    sSeenPlay = 0;
    CoopSplit_ClearView();
    CoopSplitPads_Enable();
    seats[0] = seat0;
    seats[1] = seat1;
    CoopPlayers_SetLocalSeats(seats, COOP_SPLIT_VIEWS);
}

void CoopSplit_OnlineClear(void) {
    if (sActive && sOnline) {
        CoopSplit_End();
    }
}

int32_t CoopSplit_CurrentViewPlayer(void) {
    if (sView < 0) {
        return -1;
    }
    return CoopSplit_ViewPlayer(sView);
}

void CoopSplit_SetView(int32_t view) {
    sView = ((view >= 0) && (view < COOP_SPLIT_VIEWS)) ? view : -1;
}

void CoopSplit_ClearView(void) {
    sView = -1;
    sTextureYOffset = 0;
    sTextureXOffset = 0;
    sTextureScale = 1.0f;
}

int32_t CoopSplit_HudFirst(void) {
    return sView != 1; // the top view (or no view) is the frame's first HUD draw; view 1 is the second
}

void CoopSplit_SetTextureView(int32_t view) {
    if (CoopSplit_Layout() == 1) {
        // Side by side: the logical 320x240 HUD is drawn at half size (160x120) in the middle of the view.
        sTextureXOffset = (view == 1) ? (SCREEN_WIDTH / 2) : 0;
        sTextureYOffset = SCREEN_HEIGHT / 4;
        sTextureScale = 0.5f;
    } else {
        // Stacked: the lower view's HUD moves down by half the screen height.
        sTextureXOffset = 0;
        sTextureYOffset = (view == 1) ? (SCREEN_HEIGHT / 2) : 0;
        sTextureScale = 1.0f;
    }
}

float CoopSplit_TextureX(float x) {
    if (sView < 0) {
        return x;
    }
    return (f32) sTextureXOffset + (x * sTextureScale);
}

float CoopSplit_TextureY(float y) {
    if (sView < 0) {
        return y;
    }
    return (f32) sTextureYOffset + (y * sTextureScale);
}

void CoopSplit_SetTestStart(int32_t level, int32_t wingman) {
    if ((level >= 0) && (level < COOP_LEVEL_START_LEVELS)) {
        sTestLevel = level;
    }
    if ((wingman >= COOP_CHARACTER_FALCO) && (wingman <= COOP_CHARACTER_PEPPY)) {
        sTestWingman = wingman;
    }
}

void CoopSplit_End(void) {
    if (!sActive) {
        return;
    }
    sActive = 0;
    sOnline = 0;
    sSeenPlay = 0;
    CoopSplit_ClearView();
    CoopPlayers_SetLocalIndex(0);
    CoopPlayers_SetRoster(NULL); // the next level is one player again; an offline split cannot run with a session
    CoopModes_Reset(); // a split run starts in Campaign next time
    CoopSplitPads_Disable();
}

void CoopSplit_Stop(void) {
    if (!sActive) {
        return;
    }
    if ((gGameState == GSTATE_PLAY) || (gGameState == GSTATE_MAP) || (gNextGameState == GSTATE_PLAY) ||
        (gNextGameState == GSTATE_MAP)) {
        gNextGameState = GSTATE_TITLE;
    }
    CoopSplit_End();
}

void CoopSplit_Start(int32_t mode, uint8_t level, uint8_t wingman) {
    CoopLevelStart start;
    uint8_t roster[COOP_PLAYERS_MAX] = { COOP_CHARACTER_FOX, COOP_CHARACTER_FALCO, 0, 0 };

    if (sActive || (gGameState < GSTATE_TITLE) || (mode < 0) || (mode >= COOP_MODE_COUNT) ||
        (level >= COOP_LEVEL_START_LEVELS) || (wingman < COOP_CHARACTER_FALCO) ||
        (wingman > COOP_CHARACTER_PEPPY)) {
        return;
    }
    roster[1] = wingman;
    CoopSplitPads_Enable();
    sOnline = 0;
    sOnlineSeats[0] = 0;
    sOnlineSeats[1] = 1;
    sActive = 1;
    sSeenPlay = 0;
    CoopModes_FillStart(&start, mode, level);
    memcpy(start.roster, roster, sizeof(start.roster));
    {
        int32_t seats[COOP_SPLIT_VIEWS] = { 0, 1 };

        CoopPlayers_SetLocalSeats(seats, COOP_SPLIT_VIEWS);
    }
    LUSLOG_INFO("coop: split screen: start mode %d, level %d, player 2 is character %d", (int) mode, (int) level,
                (int) wingman);
    CoopLevelStart_Enter(&start);
}

void CoopSplit_Tick(void) {
    if (!sActive) {
        if ((sTestLevel >= 0) && (gGameState == GSTATE_TITLE)) {
            s32 level = sTestLevel;

            sTestLevel = -1;
            CoopSplit_Start(COOP_MODE_CAMPAIGN, (uint8_t) level, (uint8_t) sTestWingman);
        }
        return;
    }
    CoopSplitPads_Refresh(); // follow-up item 5: gamepads can be plugged in or removed at any time
    if (gGameState == GSTATE_PLAY) {
        if (gNextGameState == GSTATE_PLAY) {
            sSeenPlay = 0; // a level start of the split run is on its way
            return;
        }
        sSeenPlay = 1;
        if ((gNextGameState != GSTATE_NONE) && (gNextGameState != GSTATE_MAP)) {
            CoopSplit_End(); // game over, ending or another state takes over
        }
    } else if (gGameState == GSTATE_MAP) {
        // The campaign goes on through the map: the next level keeps both players. Any other state ends split.
        if ((gNextGameState != GSTATE_NONE) && (gNextGameState != GSTATE_PLAY)) {
            CoopSplit_End();
        }
    } else if (sSeenPlay) {
        CoopSplit_End(); // title, game over, ending
    }
}
