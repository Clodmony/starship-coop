// The text chat on the game's screen, see chat_game.h.

#include "chat_game.h"

#ifdef USE_NETWORKING

#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "menu_game.h"

#include "global.h"
#include "gfx.h"
#include "public/bridge/consolevariablebridge.h"
#include "port/coop/chat/chat.h"
#include "port/coop/chat/chat_font.h"
#include "port/coop/game/mouse_aim.h"
#include "port/coop/game/players.h"
#include "port/coop/ui/menu.h"
#include "port/coop/voice/voice.h"
#include "port/coop/voice/voice_protocol.h"
#include "port/hooks/Events.h"
#include "port/mods/PortEnhancements.h"
#include "sys.h"

#define CHAT_BOX_X 8
// Below the top HUD band (shield, score, lives, boost and bombs, which end at y 48): the box stays off the HUD.
#define CHAT_BOX_Y 52
#define CHAT_LINE_PITCH 10
#define CHAT_BOX_PAD 2
#define CHAT_TRACE_HEARTBEAT_MS 250

// What the chat box draws, for unattended tests (tools/coop/menu_test.py): off unless SF64_COOP_CHAT_TRACE names a
// file. While the box is on the screen, a line is appended when its text changes, or a quarter of a second after the
// last one:
//   chat ms=<SDL ticks> sys=<gSysFrameCount> state=<gGameState> text=<lines, | between, _ for a space>
static FILE* sTrace = NULL;
static uint32_t sLastTraceMs = 0;
static char sLastTraceText[COOP_CHAT_SCREEN_LINES * COOP_CHAT_SCREEN_TEXT + 16];

static void ChatGame_Trace(int32_t count, const CoopChatScreenLine* lines) {
    char text[COOP_CHAT_SCREEN_LINES * COOP_CHAT_SCREEN_TEXT + 16];
    uint32_t now;
    size_t n = 0;
    int32_t i;
    const char* p;

    if (sTrace == NULL) {
        return;
    }
    text[0] = '\0';
    for (i = 0; i < count; i++) {
        if (i > 0) {
            snprintf(text + n, sizeof(text) - n, "|");
            n = strlen(text);
        }
        for (p = lines[i].text; (*p != '\0') && (n + 2 < sizeof(text)); p++) {
            text[n++] = (*p == ' ') ? '_' : *p;
        }
        text[n] = '\0';
    }
    now = SDL_GetTicks();
    if ((strcmp(text, sLastTraceText) == 0) && ((uint32_t) (now - sLastTraceMs) < CHAT_TRACE_HEARTBEAT_MS)) {
        return;
    }
    fprintf(sTrace, "chat ms=%u sys=%u state=%d text=%s\n", (unsigned) now, (unsigned) gSysFrameCount, (int) gGameState,
            text);
    fflush(sTrace);
    snprintf(sLastTraceText, sizeof(sLastTraceText), "%s", text);
    sLastTraceMs = now;
}

static void ChatGame_Draw(const CoopChatScreenLine* lines, int32_t count) {
    s32 top = CHAT_BOX_Y;
    s32 i;

    Graphics_FillRectangle(&gMasterDisp, OTRGetRectDimensionFromLeftEdge((f32) (CHAT_BOX_X - 4)),
                           top - CHAT_BOX_PAD,
                           OTRGetRectDimensionFromRightEdge((f32) (CHAT_BOX_X + COOP_CHAT_SCREEN_WIDTH + 4)),
                           top + count * CHAT_LINE_PITCH + CHAT_BOX_PAD, 6, 12, 32, 200);
    RCP_SetupDL(&gMasterDisp, SETUPDL_83_OPTIONAL);
    gDPSetTextureFilter(gMasterDisp++, G_TF_POINT);
    CoopExtraFont_SetEnabled(true);
    for (i = 0; i < count; i++) {
        const char* text = lines[i].text;
        size_t length = strlen(text);

        if ((lines[i].speakerBytes > 0) && (lines[i].speakerBytes < length)) {
            char name[COOP_CHAT_SCREEN_TEXT];
            uint8_t r;
            uint8_t g;
            uint8_t b;
            size_t bytes = lines[i].speakerBytes;

            memcpy(name, text, bytes);
            name[bytes] = '\0';
            CoopChat_PlayerColor(lines[i].sender, &r, &g, &b);
            gDPSetPrimColor(gMasterDisp++, 0x00, 0x00, r, g, b, 255);
            Graphics_DisplaySmallText(CHAT_BOX_X, top + i * CHAT_LINE_PITCH, 1.0f, 1.0f, name);
            gDPSetPrimColor(gMasterDisp++, 0x00, 0x00, 255, 235, 150, 255);
            Graphics_DisplaySmallText(CHAT_BOX_X + Graphics_GetSmallTextWidth(name), top + i * CHAT_LINE_PITCH, 1.0f,
                                      1.0f, (char*) (text + bytes));
        } else {
            gDPSetPrimColor(gMasterDisp++, 0x00, 0x00, 255, 235, 150, 255);
            Graphics_DisplaySmallText(CHAT_BOX_X, top + i * CHAT_LINE_PITCH, 1.0f, 1.0f, (char*) text);
        }
    }
    CoopExtraFont_SetEnabled(false);
}

// Quick radio panel (follow-up item 11): hold Q in a level; 1 to 4 sends a quick message. The box sits below
// the chat box and the speaking marker below it.
#define RADIO_BOX_X 8
#define RADIO_BOX_Y 78
#define RADIO_LINE_PITCH 10
#define SPEAK_BOX_Y 122
#define PRIVATE_SPEAK_Y 136
#define PRIVATE_BOX_Y 150
#define MOUSE_AIM_Y 166
#define SELF_MUTE_Y 180

static void ChatGame_DrawBox(int32_t top, int32_t height) {
    Graphics_FillRectangle(&gMasterDisp, OTRGetRectDimensionFromLeftEdge((f32) (RADIO_BOX_X - 4)), top - CHAT_BOX_PAD,
                           OTRGetRectDimensionFromRightEdge((f32) (RADIO_BOX_X + COOP_CHAT_SCREEN_WIDTH + 4)),
                           top + height + CHAT_BOX_PAD, 6, 12, 32, 200);
}

// The small quick radio menu, drawn while Q is held in a level. 5 calls out the locked target (follow-up item 6).
static void ChatGame_DrawRadio(void) {
    char first[96];
    char second[96];
    char third[64];

    snprintf(first, sizeof(first), "QUICK RADIO: 1 %s  2 %s", CoopChat_QuickText(COOP_CHAT_QUICK_HELP),
             CoopChat_QuickText(COOP_CHAT_QUICK_NICE));
    snprintf(second, sizeof(second), "3 %s  4 %s", CoopChat_QuickText(COOP_CHAT_QUICK_THANKS),
             CoopChat_QuickText(COOP_CHAT_QUICK_WATCH_OUT));
    snprintf(third, sizeof(third), "5 %s", "Call target");
    ChatGame_DrawBox(RADIO_BOX_Y, 3 * RADIO_LINE_PITCH);
    RCP_SetupDL(&gMasterDisp, SETUPDL_83_OPTIONAL);
    gDPSetTextureFilter(gMasterDisp++, G_TF_POINT);
    CoopExtraFont_SetEnabled(true);
    gDPSetPrimColor(gMasterDisp++, 0x00, 0x00, 255, 235, 150, 255);
    Graphics_DisplaySmallText(RADIO_BOX_X, RADIO_BOX_Y, 1.0f, 1.0f, first);
    Graphics_DisplaySmallText(RADIO_BOX_X, RADIO_BOX_Y + RADIO_LINE_PITCH, 1.0f, 1.0f, second);
    Graphics_DisplaySmallText(RADIO_BOX_X, RADIO_BOX_Y + 2 * RADIO_LINE_PITCH, 1.0f, 1.0f, third);
    CoopExtraFont_SetEnabled(false);
}

// Speaking markers on the game screen (follow-up item 8): P<n> SPEAKING for each slot whose voice is heard now.
static void ChatGame_DrawSpeaking(void) {
    uint32_t mask = CoopVoice_SpeakingMask();
    char text[96];
    size_t n = 0;
    int32_t i;

    if (mask == 0) {
        return;
    }
    text[0] = '\0';
    for (i = 0; i < COOP_VOICE_PLAYERS; i++) {
        if ((mask & (1u << i)) != 0) {
            int written = snprintf(text + n, sizeof(text) - n, "%sP%d SPEAKING", (n > 0) ? "  " : "", (int) i + 1);

            if ((written < 0) || ((size_t) written >= sizeof(text) - n)) {
                break;
            }
            n += (size_t) written;
        }
    }
    if (n == 0) {
        return;
    }
    ChatGame_DrawBox(SPEAK_BOX_Y, RADIO_LINE_PITCH);
    RCP_SetupDL(&gMasterDisp, SETUPDL_83_OPTIONAL);
    gDPSetTextureFilter(gMasterDisp++, G_TF_POINT);
    CoopExtraFont_SetEnabled(true);
    gDPSetPrimColor(gMasterDisp++, 0x00, 0x00, 120, 255, 150, 255);
    Graphics_DisplaySmallText(RADIO_BOX_X, SPEAK_BOX_Y, 1.0f, 1.0f, text);
    CoopExtraFont_SetEnabled(false);
}

// Private speaking mark on the target's screen: P<n> RADIO -> YOU in a distinct amber color, separate from team
// speaking (green) so private speech is clear.
static void ChatGame_DrawPrivateSpeaking(void) {
    uint32_t mask = CoopVoice_PrivateSpeakingMask();
    char text[96];
    size_t n = 0;
    int32_t i;

    if (mask == 0) {
        return;
    }
    text[0] = '\0';
    for (i = 0; i < COOP_VOICE_PLAYERS; i++) {
        if ((mask & (1u << i)) != 0) {
            int written = snprintf(text + n, sizeof(text) - n, "%sP%d RADIO -> YOU", (n > 0) ? "  " : "", (int) i + 1);

            if ((written < 0) || ((size_t) written >= sizeof(text) - n)) {
                break;
            }
            n += (size_t) written;
        }
    }
    if (n == 0) {
        return;
    }
    ChatGame_DrawBox(PRIVATE_SPEAK_Y, RADIO_LINE_PITCH);
    RCP_SetupDL(&gMasterDisp, SETUPDL_83_OPTIONAL);
    gDPSetTextureFilter(gMasterDisp++, G_TF_POINT);
    CoopExtraFont_SetEnabled(true);
    gDPSetPrimColor(gMasterDisp++, 0x00, 0x00, 255, 150, 70, 255);
    Graphics_DisplaySmallText(RADIO_BOX_X, PRIVATE_SPEAK_Y, 1.0f, 1.0f, text);
    CoopExtraFont_SetEnabled(false);
}

// Private radio line: the selected target's name and the current talk buttons, and RADIO: OFF for a short time after
// a target change.
static void ChatGame_DrawPrivateRadio(void) {
    char text[COOP_CHAT_SCREEN_TEXT];

    if (!CoopVoice_RadioLine(text, sizeof(text))) {
        return;
    }
    ChatGame_DrawBox(PRIVATE_BOX_Y, RADIO_LINE_PITCH);
    RCP_SetupDL(&gMasterDisp, SETUPDL_83_OPTIONAL);
    gDPSetTextureFilter(gMasterDisp++, G_TF_POINT);
    CoopExtraFont_SetEnabled(true);
    gDPSetPrimColor(gMasterDisp++, 0x00, 0x00, 255, 190, 110, 255);
    Graphics_DisplaySmallText(RADIO_BOX_X, PRIVATE_BOX_Y, 1.0f, 1.0f, text);
    CoopExtraFont_SetEnabled(false);
}

// Mouse aim active indicator: shows which local seat the mouse is aiming for and the toggle key, so a player can see
// at a glance that mouse aim is on and how to turn it off.
static void ChatGame_DrawMouseAim(void) {
    char line[96];

    if (!CoopMouseAim_StatusLine(line, sizeof(line))) {
        return;
    }
    ChatGame_DrawBox(MOUSE_AIM_Y, RADIO_LINE_PITCH);
    RCP_SetupDL(&gMasterDisp, SETUPDL_83_OPTIONAL);
    gDPSetTextureFilter(gMasterDisp++, G_TF_POINT);
    CoopExtraFont_SetEnabled(true);
    gDPSetPrimColor(gMasterDisp++, 0x00, 0x00, 120, 210, 255, 255);
    Graphics_DisplaySmallText(RADIO_BOX_X, MOUSE_AIM_Y, 1.0f, 1.0f, line);
    CoopExtraFont_SetEnabled(false);
}

// Quick mute indicator: shows that the local microphone is muted for voice chat and the monitor, with its hotkey.
static void ChatGame_DrawSelfMute(void) {
    char line[96];
    const char* key;

    if (!CoopVoice_SelfMuted()) {
        return;
    }
    key = CVarGetString("gCoopVoiceMuteKey", "M");
    if ((key == NULL) || (key[0] == '\0')) {
        key = "M";
    }
    snprintf(line, sizeof(line), "MIC MUTED  [%s]", key);
    ChatGame_DrawBox(SELF_MUTE_Y, RADIO_LINE_PITCH);
    RCP_SetupDL(&gMasterDisp, SETUPDL_83_OPTIONAL);
    gDPSetTextureFilter(gMasterDisp++, G_TF_POINT);
    CoopExtraFont_SetEnabled(true);
    gDPSetPrimColor(gMasterDisp++, 0x00, 0x00, 255, 120, 90, 255);
    Graphics_DisplaySmallText(RADIO_BOX_X, SELF_MUTE_Y, 1.0f, 1.0f, line);
    CoopExtraFont_SetEnabled(false);
}

// Quick radio keys: hold Q, press 1, 2, 3 or 4 to send a quick message, or 5 to call out the locked target (follow-up
// item 6). Edge detected so one press sends one message.
static void ChatGame_RadioKeys(CoopSession* session) {
    static bool sPrev[COOP_CHAT_QUICK_COUNT];
    static bool sPrevCallout;
    static const SDL_Scancode sKeys[COOP_CHAT_QUICK_COUNT] = { SDL_SCANCODE_1, SDL_SCANCODE_2, SDL_SCANCODE_3,
                                                              SDL_SCANCODE_4 };
    const Uint8* keys = SDL_GetKeyboardState(NULL);
    bool held = (keys != NULL) && (keys[SDL_SCANCODE_Q] != 0);
    bool calloutDown = held && (keys != NULL) && (keys[SDL_SCANCODE_5] != 0);
    int32_t i;

    for (i = 0; i < COOP_CHAT_QUICK_COUNT; i++) {
        bool down = held && (keys != NULL) && (keys[sKeys[i]] != 0);

        if (down && !sPrev[i]) {
            CoopChat_Send(CoopChat_Game(), session, CoopChat_QuickText(i), SDL_GetTicks());
        }
        sPrev[i] = down;
    }
    if (calloutDown && !sPrevCallout) {
        int32_t local = CoopPlayers_LocalIndex();
        int32_t actor = -1;

        for (i = 0; i < (int32_t) ARRAY_COUNT(gActors); i++) {
            if ((gActors[i].obj.status == OBJ_ACTIVE) && (gActors[i].lockOnTimers[local] != 0)) {
                actor = i;
                break;
            }
        }
        if ((actor >= 0) && (actor < COOP_CHAT_CALLOUT_ACTORS)) {
            CoopChat_SendCallout(CoopChat_Game(), session, (uint8_t) actor, SDL_GetTicks());
        }
    }
    sPrevCallout = calloutDown;
}

// One D-pad press in a level sends a quick message: Left Help!, Up Nice shot!, Right Thanks!, Down Watch out!. The
// D-pad does not steer or fire in a level, and the Co-op window blocks the gamepad while it is open, so the press
// cannot also fly.
static const char* ChatGame_PadQuick(uint16_t buttons) {
    if ((buttons & L_JPAD) != 0) {
        return CoopChat_QuickText(COOP_CHAT_QUICK_HELP);
    }
    if ((buttons & U_JPAD) != 0) {
        return CoopChat_QuickText(COOP_CHAT_QUICK_NICE);
    }
    if ((buttons & R_JPAD) != 0) {
        return CoopChat_QuickText(COOP_CHAT_QUICK_THANKS);
    }
    if ((buttons & D_JPAD) != 0) {
        return CoopChat_QuickText(COOP_CHAT_QUICK_WATCH_OUT);
    }
    return NULL;
}

// NORMAL fills the pad slots first (input_game.c): slot of the local player holds its own pad. Only a level frame
// while the window is closed reaches this, as the window's level block zeroes the gamepad. Display only: this sends
// chat and changes nothing in the game state, the state hash or lockstep.
static void ChatGame_OnGamePreUpdate(IEvent* event) {
    const char* text;
    CoopMenu* menu;
    CoopSession* session;

    (void) event;
    if ((gGameState != GSTATE_PLAY) || (gPlayState != PLAY_UPDATE) || (gPlayer == NULL)) {
        return;
    }
    menu = CoopMenuGame_Menu();
    session = (menu != NULL) ? menu->session : NULL;
    if (session == NULL) {
        return;
    }
    CoopChat_TickCallouts(CoopChat_Game(), SDL_GetTicks());
    {
        int32_t local = CoopPlayers_LocalIndex();
        uint16_t hold = gControllerHold[local].button;

        // L3 with a D-pad button is a voice radio control: it must not also send a quick message.
        if ((hold & L_TRIG) == 0) {
            text = ChatGame_PadQuick(gControllerPress[local].button);
            if (text != NULL) {
                CoopChat_Send(CoopChat_Game(), session, text, SDL_GetTicks());
            }
        }
    }
    ChatGame_RadioKeys(session);
}

static void ChatGame_OnGamePostUpdate(IEvent* event) {
    CoopChatScreenLine lines[COOP_CHAT_SCREEN_LINES];
    CoopMenu* menu;
    CoopSession* session;
    int32_t count;

    (void) event;
    if (gGameState != GSTATE_PLAY) {
        return;
    }
    menu = CoopMenuGame_Menu();
    session = (menu != NULL) ? menu->session : NULL;
    if (session == NULL) {
        return;
    }
    count = CoopChat_ScreenLines(CoopChat_Game(), SDL_GetTicks(), lines, COOP_CHAT_SCREEN_LINES);
    if (count > 0) {
        ChatGame_Draw(lines, count);
        ChatGame_Trace(count, lines);
    }
    ChatGame_DrawSpeaking();
    ChatGame_DrawPrivateSpeaking();
    ChatGame_DrawPrivateRadio();
    ChatGame_DrawMouseAim();
    ChatGame_DrawSelfMute();
    {
        const Uint8* keys = SDL_GetKeyboardState(NULL);

        if ((keys != NULL) && (keys[SDL_SCANCODE_Q] != 0)) {
            ChatGame_DrawRadio();
        }
    }
}

void CoopChatGame_Listen(void) {
    static bool sListening = false;

    if (sListening) {
        return;
    }
    sListening = true;
    {
        const char* path = getenv("SF64_COOP_CHAT_TRACE");

        if ((path != NULL) && (path[0] != '\0')) {
            sTrace = fopen(path, "w");
        }
    }
    REGISTER_LISTENER(GamePostUpdateEvent, ChatGame_OnGamePostUpdate, EVENT_PRIORITY_NORMAL);
    // HIGH: after input_game.c routes the pad slots on NORMAL.
    REGISTER_LISTENER(GamePreUpdateEvent, ChatGame_OnGamePreUpdate, EVENT_PRIORITY_HIGH);
}

#endif
