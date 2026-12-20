// What the co-op menu needs from the game itself, see menu_game.h.

#ifdef USE_NETWORKING

#include "menu_game.h"
#include "menu_window.h"

#include <SDL2/SDL.h>

#include "global.h"
#include "chat_game.h"
#include "lobby_game.h"
#include "status_game.h"
#include "port/coop/chat/chat.h"
#include "port/coop/game/avatar.h"
#include "port/coop/game/balance.h"
#include "port/coop/game/modes.h"
#include "port/coop/game/players.h"
#include "port/coop/game/save.h"
#include "port/coop/game/ship_color.h"
#include "port/coop/game/split.h"
#include "port/coop/net/protocol.h"
#include "port/coop/sync/handover_game.h"
#include "port/coop/sync/lockstep.h"
#include "port/coop/sync/lockstep_game.h"
#include "port/coop/test/menu_driver.h"
#include "port/coop/test/switches.h"
#include "port/coop/voice/voice.h"
#include "port/hooks/Events.h"

static CoopMenu* sMenu = NULL;

_Static_assert(COOP_AVATAR_PLAYERS == COOP_SESSION_PLAYERS, "one picture slot per player");
_Static_assert(COOP_SHIP_COLOR_PLAYERS == COOP_SESSION_PLAYERS, "one ship color slot per player");

// Hands every player's picture to the display module (avatar.h); with no session every slot is cleared.
static void Game_SyncAvatars(void) {
    const CoopSessionAvatars* avatars =
        ((sMenu != NULL) && (sMenu->session != NULL)) ? CoopSession_Avatars(sMenu->session) : NULL;
    int i;

    for (i = 0; i < COOP_AVATAR_PLAYERS; i++) {
        bool on = (avatars != NULL) && avatars->present[i];

        CoopAvatar_Set(i, on ? avatars->rgb[i] : NULL, on);
    }
}

// Hands every player's ship color scheme to the draw module (ship_color.h); with no session every slot is Standard.
static void Game_SyncShips(void) {
    const CoopSessionShips* ships =
        ((sMenu != NULL) && (sMenu->session != NULL)) ? CoopSession_Ships(sMenu->session) : NULL;
    int i;

    for (i = 0; i < COOP_SHIP_COLOR_PLAYERS; i++) {
        CoopShipColor_Set(i, (ships != NULL) ? ships->scheme[i] : COOP_SHIP_SCHEME_DEFAULT);
    }
}

static void CoopMenuGame_OnGamePreUpdate(IEvent* event) {
    uint32_t now;

    (void) event;
    // The logo adds 1 to gGameState after a second of real time (Timer_CreateTask in Game_Update). A level start in
    // that second would turn GSTATE_PLAY into GSTATE_ENDING, so nothing reaches the game before that is over. A window
    // opens that fast only for a script, and the session waits for less than the transport's timeout.
    if ((gGameState >= GSTATE_BOOT) && (gGameState <= GSTATE_LOGO_WAIT)) {
        return;
    }
    now = SDL_GetTicks();
    // Times the gaps the other games see, for menu_test.py; nothing without SF64_COOP_TEST_MENU.
    CoopMenuDriver_Tick(now, sMenu->session != NULL);
    CoopMenu_Tick(sMenu, now);
    Game_SyncAvatars();
    Game_SyncShips();
    CoopVoice_Update(sMenu->session, now, CoopUi_WindowOrTyping());
    CoopLobbyGame_Tick();
}

void CoopMenuGame_Listen(CoopMenu* menu) {
    sMenu = menu;
    // After the state hash (EVENT_PRIORITY_NORMAL): a frame's hash shows what came before this frame's session.
    REGISTER_LISTENER(GamePreUpdateEvent, CoopMenuGame_OnGamePreUpdate, EVENT_PRIORITY_HIGH);
    CoopLobbyGame_Listen();
    CoopStatusGame_Listen();
    CoopChatGame_Listen();
}

CoopMenu* CoopMenuGame_Menu(void) {
    return sMenu;
}

// The levels the lobby offers (#211). Left out: Training and Versus, which are no campaign levels, and the two ids the
// game leaves unnamed (LEVEL_UNK_4, LEVEL_UNK_15). Phase 0 for all; the route state a campaign builds on the way is not
// there, and the map after a level started this way is untested (NOTES.md, #211).
static const struct {
    uint8_t level;
    const char* name;
} sStartLevels[] = {
    { LEVEL_CORNERIA, "Corneria" }, { LEVEL_METEO, "Meteo" },
    { LEVEL_SECTOR_Y, "Sector Y" }, { LEVEL_FORTUNA, "Fortuna" },
    { LEVEL_KATINA, "Katina" },     { LEVEL_AQUAS, "Aquas" },
    { LEVEL_SOLAR, "Solar" },       { LEVEL_ZONESS, "Zoness" },
    { LEVEL_SECTOR_X, "Sector X" }, { LEVEL_TITANIA, "Titania" },
    { LEVEL_MACBETH, "Macbeth" },   { LEVEL_SECTOR_Z, "Sector Z" },
    { LEVEL_BOLSE, "Bolse" },       { LEVEL_AREA_6, "Area 6" },
    { LEVEL_VENOM_1, "Venom" },     { LEVEL_VENOM_ANDROSS, "Venom (Andross)" },
    { LEVEL_VENOM_2, "Venom 2" },
};
static int32_t sStartIndex = 0; // Corneria
static int32_t sMode = COOP_MODE_CAMPAIGN;

int32_t CoopMenuGame_ModeCount(void) {
    return CoopModes_Count();
}

const char* CoopMenuGame_ModeName(int32_t index) {
    return CoopModes_Name(index);
}

const char* CoopMenuGame_ModeDescription(int32_t index) {
    return CoopModes_Description(index);
}

int32_t CoopMenuGame_Mode(void) {
    return sMode;
}

void CoopMenuGame_SetMode(int32_t index) {
    if ((index >= 0) && (index < CoopModes_Count())) {
        sMode = index;
    }
}

int32_t CoopMenuGame_StartLevelCount(void) {
    return (int32_t) ARRAY_COUNT(sStartLevels);
}

const char* CoopMenuGame_StartLevelName(int32_t index) {
    return ((index >= 0) && (index < CoopMenuGame_StartLevelCount())) ? sStartLevels[index].name : "";
}

int32_t CoopMenuGame_StartLevelIndex(void) {
    return sStartIndex;
}

uint8_t CoopMenuGame_StartLevelId(void) {
    return sStartLevels[sStartIndex].level;
}

void CoopMenuGame_SetStartLevel(int32_t index) {
    if ((index >= 0) && (index < CoopMenuGame_StartLevelCount())) {
        sStartIndex = index;
    }
}

void CoopMenuGame_Level(CoopLevelStart* out) {
    // Follow-up item 10: the host's balance choice travels in the level start values.
    gCoopBalance = (sMenu != NULL && sMenu->balanceCoop) ? COOP_BALANCE_COOP : COOP_BALANCE_ORIGINAL;
    CoopModes_FillStart(out, sMode, sStartLevels[sStartIndex].level);
    CoopTestSwitches_StartSeeds(out->values);
}

static bool Link_Send(int peer, uint16_t msgId, const void* data, uint16_t size, CoopNetLane lane) {
    return (sMenu->session != NULL) && CoopSession_Send(sMenu->session, peer, msgId, data, size, lane);
}

// A frame that waits for input pumps the session from here, so this is a session tick too: without the driver's
// tick a lockstep wait would read as a stall, though the other games hear from this one the whole time.
static void Link_Pump(void) {
    uint32_t now = SDL_GetTicks();

    CoopMenuDriver_Tick(now, sMenu->session != NULL);
    CoopMenu_Tick(sMenu, now);
    Game_SyncAvatars();
    Game_SyncShips();
    CoopVoice_Update(sMenu->session, now, CoopUi_WindowOrTyping());
}

static void Link_Fail(const char* text) {
    CoopMenu_Fail(sMenu, text);
}

// The session survives: a desync, or on the host a player who sends no input, starts the level again instead of
// ending the session, where the session can do that (session.h, "Recovery"). The text is in the co-op log already;
// what the player reads is the RECOVER event's line.
static bool Link_Recover(int32_t reason, int32_t player, const char* text) {
    uint32_t now = SDL_GetTicks();

    (void) text;
    if (sMenu->session == NULL) {
        return false;
    }
    if (reason == COOP_SYNC_RECOVER_STALL) {
        int peer = CoopSession_PlayerPeer(sMenu->session, player);

        return (sMenu->phase == COOP_MENU_HOSTING) && (peer >= 0) && CoopSession_Kick(sMenu->session, peer, now);
    }
    if (reason == COOP_SYNC_RECOVER_RESUME) {
        return CoopSession_Recover(sMenu->session, COOP_RECOVER_LOST, now);
    }
    return CoopSession_Recover(sMenu->session, COOP_RECOVER_DESYNC, now);
}

// Host: the level this game enters by itself is what a recovery starts again from here on.
static void Link_Entering(const CoopLevelStart* start) {
    if (sMenu->session != NULL) {
        CoopSession_SetRestart(sMenu->session, start);
    }
    CoopSyncGame_RecordStart(start); // follow-up item 10
}

// For a desync report: this game's identity from the menu's backend, a peer's as the session holds it.
static void Link_Identity(int peer, char* out, size_t cap) {
    const CoopIdentity* id = NULL;
    CoopIdentity own;

    out[0] = '\0';
    if (peer < 0) {
        sMenu->backend->identity(&own);
        id = &own;
    } else if (sMenu->session != NULL) {
        id = CoopSession_PeerIdentity(sMenu->session, peer);
    }
    if (id != NULL) {
        CoopIdentity_Line(id, out, cap);
    }
}

// The games parted and are put in step again (decision 0016): the co-op window says so. The co-op log has it already.
static void Link_Notice(const char* text) {
    if (sMenu != NULL) {
        snprintf(sMenu->message, sizeof(sMenu->message), "%s", text);
    }
}

// Host: is this player's connection lost with its slot kept (decision 0016 part A)?
static bool Link_Away(int32_t player) {
    return (sMenu->session != NULL) && CoopSession_IsAway(sMenu->session, player);
}

// Follow-up item 8: a split-screen pair owns two seats at one peer.
static int Link_PeerOfPlayer(int32_t player) {
    return (sMenu->session != NULL) ? CoopSession_PlayerPeer(sMenu->session, player) : -1;
}

_Static_assert(SYNC_CLIENT_STALL_MS > COOP_LOCKSTEP_STALL_MS + COOP_SESSION_RESUME_MS + COOP_SYNC_RESUME_MS + 10000,
               "a client that did not drop has to wait longer than the host does for a player who did");

bool CoopMenuGame_ResumeOn(void) {
    return CoopSyncGame_ResumeOn();
}

bool CoopMenuGame_Resume(int peer) {
    return CoopSyncGame_ResumeClient(peer);
}

static const CoopSyncLink sLink = { Link_Send,    Link_Pump,     Link_Fail,    Link_Identity,
                                    Link_Recover, Link_Entering, Link_Notice,  Link_Away,
                                    Link_PeerOfPlayer };

void CoopMenuGame_EnterLevel(const CoopLevelStart* start) {
    uint32_t localMask = 0;
    uint32_t peerMask[COOP_NET_MAX_PEERS] = { 0 };
    uint32_t spectatorPeers = 0;
    uint32_t presentMask = 0;
    bool spectator = (sMenu->session != NULL) && CoopSession_IsSpectator(sMenu->session);
    bool pair = (sMenu->session != NULL) && (CoopSession_SelfCount(sMenu->session) == 2);
    int i;

    for (i = 0; i < COOP_PLAYERS_MAX; i++) {
        if (start->roster[i] != 0) {
            presentMask |= 1u << i;
        }
    }
    if (sMenu->session != NULL) {
        for (i = 0; i < CoopSession_SelfCount(sMenu->session); i++) {
            int seat = CoopSession_SelfSeat(sMenu->session, i);

            if (seat >= 0) {
                localMask |= 1u << seat;
            }
        }
        for (i = 0; i < COOP_NET_MAX_PEERS; i++) {
            int k;
            int count = CoopSession_PeerSeatCount(sMenu->session, i);

            if (CoopSession_PeerIsSpectator(sMenu->session, i)) {
                // Follow-up item 1: the host sends every player's input to a spectator and takes none from it.
                spectatorPeers |= 1u << i;
                continue;
            }
            for (k = 0; k < count; k++) {
                int seat = CoopSession_PeerSeat(sMenu->session, i, k);

                if (seat >= 0) {
                    peerMask[i] |= 1u << seat;
                }
            }
        }
    }
    if (pair) {
        CoopSplit_OnlineBegin(CoopSession_SelfSeat(sMenu->session, 0), CoopSession_SelfSeat(sMenu->session, 1));
    }
    if (!spectator) {
        CoopSave_Enter(start->save); // the host's progress for the session, until CoopSyncGame_End (decision 0009 item 8)
    }
    CoopLevelStart_Enter(start);
    if (spectator) {
        CoopSyncGame_BeginSpectator(&sLink, start->roster, start->run);
    } else {
        CoopSyncGame_BeginSeats(&sLink, start->roster, sMenu->self, localMask, peerMask, spectatorPeers,
                                sMenu->phase == COOP_MENU_HOSTING, start->run);
    }
    CoopSyncGame_RecordStart(start); // follow-up item 10
}

void CoopMenuGame_SessionEnded(void) {
    CoopSplit_OnlineClear();
    CoopSyncGame_End();
    CoopVoice_Shutdown();
    CoopChat_Reset(CoopChat_Game());
    CoopAvatar_ClearAll();
    CoopShipColor_ClearAll();
    CoopPlayers_SetRoster(NULL);
    CoopModes_Reset(); // the game goes on alone as Campaign, not in the mode the session ran
    sStartIndex = 0; // the next session starts at Corneria again unless its host picks another level (#211)
    sMode = COOP_MODE_CAMPAIGN; // and in Campaign unless it picks a mode
    if (sMenu != NULL) {
        CoopMenu_SetBalance(sMenu, false); // the next session starts with the original balance again
    }
}

void CoopMenuGame_Message(int peer, uint16_t msgId, const uint8_t* data, uint16_t size) {
    char text[COOP_SESSION_TEXT];

    if (msgId == COOP_MSG_HANDOVER) {
        if ((sMenu->session != NULL) && CoopHandoverGame_Heard(sMenu->session, peer, data, size, text, sizeof(text))) {
            CoopMenu_Fail(sMenu, text);
        }
        return;
    }
    if (msgId == COOP_MSG_VOICE) {
        CoopVoice_Message(sMenu->session, peer, data, size);
        return;
    }
    if (msgId == COOP_MSG_VOICE_PRIVATE) {
        CoopVoice_PrivateMessage(sMenu->session, peer, data, size);
        return;
    }
    if (msgId == COOP_MSG_CHAT) {
        CoopChat_Message(CoopChat_Game(), sMenu->session, peer, data, size, SDL_GetTicks());
        return;
    }
    if (msgId == COOP_MSG_CALLOUT) {
        CoopChat_CalloutMessage(CoopChat_Game(), sMenu->session, peer, data, size, SDL_GetTicks());
        return;
    }
    CoopSyncGame_Receive(peer, msgId, data, size);
}

void CoopMenuGame_Recover(void) {
    CoopLevelStart start;

    // Host, as lockstep stops: if this game reached a checkpoint in the level, the level starts again there, and at
    // its start otherwise (the restart point taken when the level was entered stays). Later calls of one recovery find
    // lockstep stopped and change nothing: by then this game flies on alone.
    if ((sMenu->phase == COOP_MENU_HOSTING) && (sMenu->session != NULL) && (CoopSyncGame_Frame() >= 0) &&
        CoopLevelStart_AtCheckpoint(&start)) {
        CoopSession_SetRestart(sMenu->session, &start);
    }
    CoopSyncGame_Pause();
}

void CoopMenuGame_Handover(CoopSession* s, bool leaving) {
    CoopSyncGame_End();
    CoopHandoverGame_Run(s, leaving);
}

uint32_t CoopMenuGame_Waiting(int32_t* player) {
    return CoopSyncGame_Waiting(player);
}

#endif
