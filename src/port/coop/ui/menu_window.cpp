// The co-op menu in ImGui, see menu_window.h.

#include "menu_window.h"

#ifdef USE_NETWORKING

#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <SDL2/SDL.h>
#include <imgui.h>
#include <libultraship/libultraship.h>
#include "libultraship/src/Context.h"
#include "libultraship/src/controller/controldeck/ControlDeck.h"
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#pragma comment(lib, "shell32.lib")
#endif

extern "C" {
#include "sf64thread.h"
extern GameState gGameState;
}

#include "menu.h"
#include "menu_game.h"
#ifdef USE_STEAM_RELAY
#include "menu_steam.h"
#endif
#include "port/coop/chat/chat.h"
#include "port/coop/chat/chat_font.h"
#include "port/coop/game/avatar.h"
#include "port/coop/game/level_start.h"
#include "port/coop/game/modes.h"
#include "port/coop/game/mouse_aim.h"
#include "port/coop/game/names.h"
#include "port/coop/game/save.h"
#include "port/coop/game/ship_color.h"
#include "port/coop/game/split.h" // COOP: local split screen controls (WP-13)
#include "port/coop/session/identity_game.h"
#include "port/coop/session/session_id.h"
#include "port/coop/test/menu_driver.h"
#include "port/coop/ui/lobby_game.h"
#include "port/coop/ui/lobby_rml.h"
#include "port/coop/ui/version_text.h"
#include "port/coop/update/update.h"
#include "port/coop/voice/voice.h"
#include "port/ui/SpaceTheme.h"
#include "port/ui/UIWidgets.h"
#if !defined(__IOS__) && !defined(__ANDROID__) && !defined(__SWITCH__)
#define COOP_FILE_DIALOG 1
#include "portable-file-dialogs.h"
#else
#define COOP_FILE_DIALOG 0
#endif

namespace {

// Holds a port and the end of the string.
constexpr size_t kPortSize = 6;
// Keeps the button in a menu with nothing else in it from shrinking to its label.
constexpr float kMenuButtonWidth = 200.0f;
// Game input blocks held while the Co-op window takes keyboard or pad navigation or text (not the Input Editor's id).
constexpr int32_t kNavGameInputBlock = 0x434F4F50;
// Gamepad-only block held while the Co-op window is open in a level: the pad must not leak its first press to the ship.
constexpr int32_t kLevelGamepadBlock = 0x434F4F51;
const char* const kWindowCvar = "gCoopMenuWindow";
// The player's name (#258), kept in the co-op settings between sessions: the config of the game that runs.
const char* const kNameCvar = "gCoopName";
// Follow-up item 6: the second local seat's name and picture of a split-screen pair.
const char* const kName2Cvar = "gCoopName2";
// The player's picture: the path of a PNG, JPG, BMP or GIF, kept between sessions. Only a session shares it.
const char* const kPictureCvar = "gCoopPicture";
const char* const kPicture2Cvar = "gCoopPicture2";
// Follow-up item 9: host ready check, on by default in the co-op window.
const char* const kReadyCheckCvar = "gCoopReadyCheck";
// Proximity voice chat, kept between sessions.
const char* const kVoiceCvar = "gCoopVoice";
const char* const kVoiceVolumeCvar = "gCoopVoiceVolume";
const char* const kVoiceInputCvar = "gCoopVoiceInput";
const char* const kVoiceRadioCvar = "gCoopVoiceRadio";
// Relay server address (host or host:port), kept between sessions.
const char* const kRelayServerCvar = "gCoopRelayServer";
// Open Net server address (host or host:port), kept between sessions.
const char* const kOpenNetServerCvar = "gCoopOpenNetServer";
// Saved Open Net friend names (comma separated, kept in the config) and the last public room search.
const char* const kOpenNetFriendsCvar = "gCoopOpenNetFriends";
// Steam app ID to run as, kept in the config; 0 (the default) lets Steam decide: Steam's own app when Steam starts the
// game, else 480 (Spacewar). A nonzero value runs as that app ID on every launch. See menu_steam.h.
const char* const kSteamAppIdCvar = "gCoopSteamAppId";
// Last direct host address and port, kept between sessions so a player does not type them again.
const char* const kLastAddressCvar = "gCoopLastAddress";
const char* const kLastPortCvar = "gCoopLastPort";
// Last split screen level and wingman, kept between sessions so a player does not pick them again.
const char* const kSplitLevelCvar = "gCoopSplitLevel";
const char* const kSplitWingmanCvar = "gCoopSplitWingman";
// Where published Windows and Linux packages, checksums and release notes live (#358).
const char* const kReleasesUrl = "https://github.com/Clodmony/starship-coop/releases";
constexpr size_t kPicturePathSize = 260;
constexpr size_t kRoomCodeSize = 32;

// The session ended, however it went: the Steam backend that hosted it, and its lobby, are closed by now.
void Game_SessionEnded() {
    CoopMenuGame_SessionEnded();
#ifdef USE_STEAM_RELAY
    CoopMenuSteam_Forget();
#endif
}

const CoopMenuBackend kBackend = { CoopNetSdl_Host,           CoopNetSdl_Connect,   CoopNetSdl_Port,
                                   CoopIdentity_FromGame,     CoopMenuGame_Level,   CoopMenuGame_EnterLevel,
                                   Game_SessionEnded,         CoopMenuGame_Message, CoopMenuGame_Waiting,
                                   CoopMenuGame_Handover,     CoopNames_Set,        CoopSessionId_New,
                                   CoopMenuGame_Recover,      CoopMenuGame_ResumeOn, CoopMenuGame_Resume,
                                   CoopNetSdl_HostRelay,      CoopNetSdl_ConnectRelay, CoopNetSdl_RelayReady,
                                   CoopNetSdl_RelayHostState, CoopNetSdl_RelayJoinState,
#ifdef USE_STEAM_RELAY
                                   CoopMenuSteam_Info,        CoopMenuSteam_Host,   CoopMenuSteam_Connect,
                                   CoopMenuSteam_Invite,      CoopMenuSteam_JoinRequest, CoopMenuSteam_JoinLobby,
                                   CoopMenuSteam_Presence,
#else
                                   nullptr,                   nullptr,              nullptr,
                                   nullptr,                   nullptr,              nullptr,
                                   nullptr,
#endif
                                   CoopNetOpenNet_Host,       CoopNetOpenNet_Connect, CoopNetOpenNet_State,
                                   CoopNetOpenNet_Room,
                                   CoopVoice_SpeakingMask,
                                   CoopNetOpenNet_HostPublic, CoopNetOpenNet_ConnectRoom, CoopNetOpenNet_Search,
#ifdef USE_STEAM_RELAY
                                   CoopMenuSteam_Friends,     CoopMenuSteam_InviteFriend, CoopMenuSteam_Handoff,
                                   CoopMenuSteam_OpenNetPresence,
#else
                                   nullptr,                   nullptr,                    nullptr,
                                   nullptr,
#endif
                                   CoopNetOpenNet_SearchPage
};

CoopMenu sMenu;
char sAddress[COOP_MENU_ADDRESS_SIZE];
char sPort[kPortSize];
char sRelayServer[COOP_MENU_ADDRESS_SIZE];
char sRoomCode[kRoomCodeSize];
char sOpenNetServer[COOP_MENU_ADDRESS_SIZE];
char sOpenNetRoom[kRoomCodeSize];
char sOpenNetFriendInput[COOP_MENU_STEAM_NAME_SIZE];
CoopOpenNetRoomList sOpenNetRooms;
bool sOpenNetSearched;
// The public room search blocks in the backend for a few seconds, so it runs on its own thread and the window polls
// for the answer. One search runs at a time; the fields below are the only ones the thread and the window share.
std::mutex sOpenNetSearchMutex;
std::atomic<bool> sOpenNetSearchDone{ false };
bool sOpenNetSearching;
CoopOpenNetRoomList sOpenNetSearchShared;
// Host's Steam ID, kept between sessions so a player does not type it again. Never written to the config.
char sSteamHostId[COOP_MENU_STEAM_ID_SIZE];
// Steam's +connect_lobby argument from the command line, "" if none.
char sConnectLobby[COOP_MENU_STEAM_LOBBY_SIZE];
char sName[COOP_NAME_MAX + 1];
char sName2[COOP_NAME_MAX + 1];
char sJoinCode[COOP_SESSION_JOIN_CODE_LEN + 1]; // follow-up item 5: private room join code, "" for open
char sChatInput[COOP_CHAT_TEXT_SIZE];
bool sChatFocusRequested; // Enter opens the window and puts the cursor in the chat field
bool sWindowFocusRequested; // the Co-op window takes keyboard and gamepad navigation when it opens
bool sNavFlagsOverridden; // the window turned keyboard and gamepad navigation on and must turn them off
bool sNavHadKeyboard;
bool sNavHadGamepad;
char sPicturePath[kPicturePathSize];
uint8_t sAvatar[COOP_AVATAR_BYTES];
bool sHasAvatar;
char sPicturePath2[kPicturePathSize];
uint8_t sAvatar2[COOP_AVATAR_BYTES];
bool sHasAvatar2;
char sPictureMessage2[192];
// Local split screen: player 2's wingman, an index into the split wingman choices below.
int sSplitWingman = 0;
int32_t sSplitMode = COOP_MODE_CAMPAIGN;
bool sSplitSeenActive = false;
char sPictureMessage[192];
char sCopyMessage[128];
char sUpdateMessage[160];
char sUpdateActionError[256];
CoopUpdate::Center sUpdateCenter;
bool sUpdateModalRequested;
bool sWindowWasShown; // the Co-op window was visible last frame
bool sNavGameInputBlocked; // the Co-op window holds kNavGameInputBlock on the ControlDeck
bool sLevelGamepadBlocked; // the Co-op window holds kLevelGamepadBlock on the ControlDeck
CoopRelayProbe* sRelayProbe = nullptr;
char sRelayCheckMessage[256];
char sRelayCheckServer[COOP_RELAY_SERVER_MAX];
uint16_t sRelayCheckPort;
char sRelayCheckRoom[COOP_RELAY_CODE_LEN + 1];
bool sRelayCheckHasRoom;
// The idle window's tab: each way to play and each setting has a tab of its own. Kept while the game runs.
enum class Tab { Play, Steam, Relay, OpenNet, Split, Results, Settings };
Tab sTab = Tab::Play;
#if COOP_FILE_DIALOG
std::unique_ptr<pfd::open_file> sPictureDialog;
void PollPictureDialog();
#endif
void PollRelayCheck();
void PollOpenNetSearch();
void DrawJoinCodeField();

// Stops game input while the player moves through the Co-op window with keys or a pad, or types in its field. In a
// level the open window also stops gamepads only, so the first D-pad or A press reaches the window and not the ship;
// a window that is only open on the title screen stops nothing, so the lobby's test pad picks still reach the game.
void SetGameInputBlocks(bool navBlocked, bool gamepadBlocked) {
    if ((navBlocked == sNavGameInputBlocked) && (gamepadBlocked == sLevelGamepadBlocked)) {
        return;
    }
    std::shared_ptr<Ship::Context> context = Ship::Context::GetInstance();
    std::shared_ptr<Ship::ControlDeck> deck = context ? context->GetControlDeck() : nullptr;

    if (deck == nullptr) {
        return;
    }
    if (navBlocked != sNavGameInputBlocked) {
        if (navBlocked) {
            deck->BlockGameInput((int32_t) kNavGameInputBlock);
        } else {
            deck->UnblockGameInput((int32_t) kNavGameInputBlock);
        }
        sNavGameInputBlocked = navBlocked;
    }
    if (gamepadBlocked != sLevelGamepadBlocked) {
        if (gamepadBlocked) {
            deck->BlockGamepadInput((int32_t) kLevelGamepadBlock);
        } else {
            deck->UnblockGamepadInput((int32_t) kLevelGamepadBlock);
        }
        sLevelGamepadBlocked = gamepadBlocked;
    }
}

class MenuWindow : public Ship::GuiWindow {
  public:
    using Ship::GuiWindow::GuiWindow;

    void Draw() override {
        // The window takes keyboard and gamepad navigation when it opens, so Tab, Enter and the D-pad work at once.
        if (sWindowFocusRequested && IsVisible()) {
            ImGui::SetNextWindowFocus();
            sWindowFocusRequested = false;
        }
        // Round only the Co-op window. The main F1 window must keep square corners for the version label pixel test.
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 6.0f);
        Ship::GuiWindow::Draw();
        ImGui::PopStyleVar();
    }

  protected:
    void InitElement() override {
    }
    void DrawElement() override;
    // Gui::DrawMenu runs this every frame, with the window closed too. The session is not ticked here: see menu_game.h.
    void UpdateElement() override {
        CoopMenuDriver_Frame();
#if COOP_FILE_DIALOG
        PollPictureDialog();
#endif
        PollRelayCheck();
        PollOpenNetSearch();
        bool shown = IsVisible();
        const bool inSession = sMenu.phase != COOP_MENU_IDLE;
        ImGuiIO& io = ImGui::GetIO();

        // Enter, while a session runs, no text field is active and the player is not moving through items with the
        // keyboard or a pad (no visible navigation cursor), opens the Co-op window and puts the cursor in the chat field
        // (or only puts it there when the window is already open). On a focused item Enter activates that item instead.
        if (inSession && !io.WantTextInput && !io.NavVisible && !sUpdateModalRequested &&
            (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false))) {
            if (!shown) {
                Show();
                shown = IsVisible();
            }
            sChatFocusRequested = true;
            sWindowFocusRequested = true;
        }
        // Opening the window asks Steam when the last answer was not OK (and the first time, if no tick ran yet): the
        // tick at launch asked once, and Steam may have been started after the game. Update runs before Draw.
        if (shown && !sWindowWasShown && (sMenu.steamInfo.state != COOP_MENU_STEAM_OK)) {
            CoopMenu_CheckSteam(&sMenu);
        }
        // A friend's "Join game" started the game: the window comes up on the Steam tab, where the join and its reason
        // show.
        if (shown && !sWindowWasShown && (sMenu.steamLobby[0] != '\0')) {
            sTab = Tab::Steam;
        }
        if (shown && !sWindowWasShown) {
            sWindowFocusRequested = true;
        }
        // Tab, Enter and the arrow keys, and the D-pad and A on a pad, move through the Co-op window while it is open.
        if (shown) {
            if (!sNavFlagsOverridden) {
                sNavHadKeyboard = (io.ConfigFlags & ImGuiConfigFlags_NavEnableKeyboard) != 0;
                sNavHadGamepad = (io.ConfigFlags & ImGuiConfigFlags_NavEnableGamepad) != 0;
                sNavFlagsOverridden = true;
            }
            io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
        } else if (sNavFlagsOverridden) {
            if (!sNavHadKeyboard) {
                io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
            }
            if (!sNavHadGamepad) {
                io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableGamepad;
            }
            sNavFlagsOverridden = false;
        }
        // While the window owns the keyboard or pad navigation, or a text field in it is active, all game input is
        // blocked: D-pad and A on the quick messages must not also steer and fire in a level. In a level the open
        // window also blocks the gamepad before the cursor shows, so the first press cannot steer or fire either;
        // the title screen (the lobby's test pad picks) is not blocked unless navigation or a text field takes input.
        const bool navigating = shown && (io.NavVisible || io.WantTextInput);
        const bool openInLevel = shown && (gGameState == GSTATE_PLAY);
        SetGameInputBlocks(navigating, openInLevel);
        sWindowWasShown = shown;
        if (CoopMenu_WantsEyes(&sMenu)) {
            Show();
        }
    }
};

std::shared_ptr<MenuWindow> sWindow;

bool Button(const char* id, const char* label, bool enabled = true) {
    char text[COOP_MENU_LINE_SIZE + 32];

    // The label changes with the state, the widget's ImGui id must not.
    snprintf(text, sizeof(text), "%s###%s", label, id);
    bool pressed = UIWidgets::Button(text, { .disabled = !enabled });

    CoopMenuDriver_Item(id, label, enabled);
    return pressed;
}

// UIWidgets::Button fills the whole row by default, which moved buttons after a SameLine off screen. These buttons have
// the width of their label and a fixed gap.
float ButtonWidth(const char* label) {
    return ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2.0f + 2.0f;
}

bool ButtonSized(const char* id, const char* label, bool enabled, float width) {
    char text[COOP_MENU_LINE_SIZE + 32];

    snprintf(text, sizeof(text), "%s###%s", label, id);
    bool pressed = UIWidgets::Button(text, { .size = ImVec2(width, 0.0f), .disabled = !enabled });
    CoopMenuDriver_Item(id, label, enabled);
    return pressed;
}

// Moves to a new line when the next button does not fit, so no button goes past the window edge.
void RowBefore(float& used, float available, float spacing, float buttonWidth, bool first) {
    if (first) {
        used = buttonWidth;
        return;
    }
    if ((used > 0.0f) && (used + spacing + buttonWidth > available + 1.0f)) {
        ImGui::NewLine();
        used = buttonWidth;
    } else {
        ImGui::SameLine();
        used += spacing + buttonWidth;
    }
}

void Text(const char* id, const char* text) {
    ImGui::TextWrapped("%s", text);
    CoopMenuDriver_Text(id, text);
}

void DrawField(const char* id, const char* label, char* buffer, size_t size, ImGuiInputTextFlags flags) {
    char hidden[32];

    snprintf(hidden, sizeof(hidden), "##%s", id);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputText(hidden, buffer, size, flags | ImGuiInputTextFlags_AutoSelectAll);
    CoopMenuDriver_Item(id, label, true);
}

// Takes only what the game's font can draw (COOP_NAME_CHARS), lower case as upper case.
int NameFilter(ImGuiInputTextCallbackData* data) {
    if (data->EventChar < 128) {
        data->EventChar = (ImWchar) toupper((int) data->EventChar);
    }
    return (data->EventChar >= 128 || data->EventChar == 0 || strchr(COOP_NAME_CHARS, (int) data->EventChar) == nullptr)
               ? 1
               : 0;
}

// Chat takes what the small font and chat_font.c can draw (CoopChat_CharAllowed), in either case, up to the message
// limit in characters and bytes. CallbackCharFilter sees only the typed character, so the length limit runs in
// CallbackAlways, which has the text buffer, and cuts the text at the last character that fits.
int ChatFilter(ImGuiInputTextCallbackData* data) {
    if (data->EventFlag == ImGuiInputTextFlags_CallbackCharFilter) {
        return ((data->EventChar != 0) && CoopChat_CharAllowed((uint32_t) data->EventChar)) ? 0 : 1;
    }
    if (data->EventFlag == ImGuiInputTextFlags_CallbackAlways) {
        int at = 0;
        int chars = 0;

        while (at < data->BufTextLen) {
            const char* start = data->Buf + at;
            const char* next = start;
            uint32_t codepoint = CoopText_Next(&next);
            int bytes = (int) (next - start);

            if ((codepoint == 0) || (bytes <= 0) || (chars >= COOP_CHAT_MAX) ||
                (at + bytes > (int) (COOP_CHAT_TEXT_SIZE - 1))) {
                data->DeleteChars(at, data->BufTextLen - at);
                break;
            }
            chars++;
            at += bytes;
        }
    }
    return 0;
}

// The name the other players see over this player's Arwing and in the hits (#258), saved as it is typed.
void DrawName() {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Your name");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::InputText("##name", sName, sizeof(sName),
                         ImGuiInputTextFlags_CallbackCharFilter | ImGuiInputTextFlags_AutoSelectAll, NameFilter)) {
        char clean[COOP_NAME_MAX + 1];

        CoopSession_CleanName(sName, clean);
        CVarSetString(kNameCvar, clean);
        Ship::Context::GetInstance()->GetWindow()->GetGui()->SaveConsoleVariablesNextFrame();
    }
    CoopMenuDriver_Item("name", "Your name", true); // before the tooltip, which is an item of its own
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Up to %d letters, digits, spaces and - . ! :", COOP_NAME_MAX);
    }
    // Follow-up item 6: the second local player's name when this PC joins as a split-screen pair.
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("2nd local name");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::InputText("##name2", sName2, sizeof(sName2),
                         ImGuiInputTextFlags_CallbackCharFilter | ImGuiInputTextFlags_AutoSelectAll, NameFilter)) {
        char clean[COOP_NAME_MAX + 1];

        CoopSession_CleanName(sName2, clean);
        CVarSetString(kName2Cvar, clean);
        CoopMenu_SetSeatName(&sMenu, 1, clean);
        Ship::Context::GetInstance()->GetWindow()->GetGui()->SaveConsoleVariablesNextFrame();
    }
    CoopMenuDriver_Item("name2", "2nd local name", true);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("The name of the second local player of a split-screen pair. Up to %d letters, digits, "
                          "spaces and - . ! :", COOP_NAME_MAX);
    }
}

void SaveCvars() {
    Ship::Context::GetInstance()->GetWindow()->GetGui()->SaveConsoleVariablesNextFrame();
}

bool ParseSavedPort(const char* text, uint16_t* port) {
    char* end = nullptr;
    long value;

    if (text == nullptr || *text == '\0') {
        return false;
    }
    value = strtol(text, &end, 10);
    if (end == text || *end != '\0' || value < 1 || value > 65535) {
        return false;
    }
    *port = (uint16_t) value;
    return true;
}

// Saves the direct host or join address and port in the config of the game that runs.
void RememberServer(const char* address, uint16_t port) {
    char text[6];

    if (address != nullptr) {
        CVarSetString(kLastAddressCvar, address);
    }
    snprintf(text, sizeof(text), "%u", (unsigned) port);
    CVarSetString(kLastPortCvar, text);
    SaveCvars();
}

// A ship color scheme as a small square of its preview color, for the player rows and the picker.
void DrawShipSwatch(uint8_t scheme, float size) {
    const uint8_t* rgb = CoopShipColor_Rgb(scheme);

    if (rgb == nullptr) {
        return;
    }
    ImDrawList* draw = ImGui::GetWindowDrawList();
    ImVec2 at = ImGui::GetCursorScreenPos();

    draw->AddRectFilled(at, ImVec2(at.x + size, at.y + size), IM_COL32(rgb[0], rgb[1], rgb[2], 255));
    ImGui::Dummy(ImVec2(size, size));
}

// The lobby's tiny front-view Arwing as filled squares, beside the color name in the picker.
void DrawShipPreview(uint8_t scheme, float cell) {
    ImDrawList* draw = ImGui::GetWindowDrawList();
    ImVec2 at = ImGui::GetCursorScreenPos();

    for (int y = 0; y < COOP_SHIP_PREVIEW_H; y++) {
        for (int x = 0; x < COOP_SHIP_PREVIEW_W; x++) {
            const CoopShipPx kind = CoopShipPreview_At(x, y);
            uint8_t rgb[3];
            ImVec2 pos;

            if (kind == COOP_SHIP_PX_EMPTY) {
                continue;
            }
            CoopShipPreview_Rgb(kind, scheme, rgb);
            pos = ImVec2(at.x + (x * cell), at.y + (y * cell));
            draw->AddRectFilled(pos, ImVec2(pos.x + cell + 0.5f, pos.y + cell + 0.5f),
                                IM_COL32(rgb[0], rgb[1], rgb[2], 255));
        }
    }
    ImGui::Dummy(ImVec2(COOP_SHIP_PREVIEW_W * cell, COOP_SHIP_PREVIEW_H * cell));
}

// A picture in the window without a texture: each of its 48 x 48 pixels as a filled square.
void DrawRgbPreview(const uint8_t* rgb, float size) {
    ImDrawList* draw = ImGui::GetWindowDrawList();
    ImVec2 at = ImGui::GetCursorScreenPos();
    float cell = size / (float) COOP_AVATAR_SIZE;

    for (int y = 0; y < COOP_AVATAR_SIZE; y++) {
        for (int x = 0; x < COOP_AVATAR_SIZE; x++) {
            const uint8_t* p = rgb + (y * COOP_AVATAR_SIZE + x) * 3;

            draw->AddRectFilled(ImVec2(at.x + x * cell, at.y + y * cell),
                                ImVec2(at.x + (x + 1) * cell + 0.5f, at.y + (y + 1) * cell + 0.5f),
                                IM_COL32(p[0], p[1], p[2], 255));
        }
    }
    ImGui::Dummy(ImVec2(size, size));
}

// Loads the path in sPicturePath as the player's picture and shares it with the session.
void LoadPicture() {
    char err[192];

    if (CoopAvatar_LoadFile(sPicturePath, sAvatar, err, sizeof(err))) {
        sHasAvatar = true;
        snprintf(sPictureMessage, sizeof(sPictureMessage), "Picture loaded.");
        CVarSetString(kPictureCvar, sPicturePath);
        SaveCvars();
        CoopMenu_SetAvatar(&sMenu, sAvatar);
    } else {
        snprintf(sPictureMessage, sizeof(sPictureMessage), "%s", err);
    }
}

#if COOP_FILE_DIALOG
// Opens a file dialog for a picture. The dialog runs on its own thread, so the game keeps running while it is open.
// PollPictureDialog takes the chosen path, puts it into the field and loads it.
void BrowsePicture() {
    if (sPictureDialog != nullptr) {
        return;
    }
    if (!pfd::settings::available()) {
        snprintf(sPictureMessage, sizeof(sPictureMessage), "No file dialog is available. Type the path.");
        return;
    }
    const std::string start = (sPicturePath[0] != '\0') ? sPicturePath : ".";
    sPictureDialog = std::make_unique<pfd::open_file>(
        "Choose your picture", start,
        std::vector<std::string>{ "Pictures (PNG, JPG, BMP, GIF)", "*.png *.jpg *.jpeg *.bmp *.gif" });
}

void PollPictureDialog() {
    std::vector<std::string> selection;

    if ((sPictureDialog == nullptr) || !sPictureDialog->ready(0)) {
        return;
    }
    selection = sPictureDialog->result();
    sPictureDialog.reset();
    if (selection.empty()) {
        return;
    }
    if (selection[0].size() >= sizeof(sPicturePath)) {
        snprintf(sPictureMessage, sizeof(sPictureMessage), "That path is too long.");
        return;
    }
    snprintf(sPicturePath, sizeof(sPicturePath), "%s", selection[0].c_str());
    LoadPicture();
}
#endif

// The player's own picture: shown over the ship and in the hits instead of the Star Fox face.
void DrawPicture() {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Your picture");
    if (sHasAvatar) {
        ImGui::SameLine();
        DrawRgbPreview(sAvatar, 32.0f);
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Shown above your name over your ship, and in the hits.");
    }
#if COOP_FILE_DIALOG
    {
        const float browseWidth = ImGui::CalcTextSize("Browse...").x + ImGui::GetStyle().FramePadding.x * 2.0f;
        const float pathWidth = ImGui::GetContentRegionAvail().x - browseWidth - ImGui::GetStyle().ItemSpacing.x;

        ImGui::SetNextItemWidth((pathWidth > 80.0f) ? pathWidth : 80.0f);
    }
#else
    ImGui::SetNextItemWidth(-1.0f);
#endif
    ImGui::InputText("##picture", sPicturePath, sizeof(sPicturePath), ImGuiInputTextFlags_None);
    CoopMenuDriver_Item("picture", "Your picture", true);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("The path of a PNG, JPG, BMP or GIF. A square picture around 128 x 128 looks best.");
    }
#if COOP_FILE_DIALOG
    ImGui::SameLine();
    if (Button("picture-browse", "Browse...")) {
        BrowsePicture();
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Pick a PNG, JPG, BMP or GIF file.");
    }
#endif
    if (Button("picture-use", "Use picture", sPicturePath[0] != '\0')) {
        LoadPicture();
    }
    ImGui::SameLine();
    if (Button("picture-clear", "Clear picture", sHasAvatar)) {
        sHasAvatar = false;
        memset(sAvatar, 0, sizeof(sAvatar));
        sPicturePath[0] = '\0';
        snprintf(sPictureMessage, sizeof(sPictureMessage), "Picture cleared.");
        CVarSetString(kPictureCvar, "");
        SaveCvars();
        CoopMenu_SetAvatar(&sMenu, nullptr);
    }
    if (sPictureMessage[0] != '\0') {
        Text("picture-message", sPictureMessage);
    }
}

// Follow-up item 6: the second local player's picture of a split-screen pair.
void LoadPicture2() {
    char err[192];

    if (CoopAvatar_LoadFile(sPicturePath2, sAvatar2, err, sizeof(err))) {
        sHasAvatar2 = true;
        snprintf(sPictureMessage2, sizeof(sPictureMessage2), "Picture loaded.");
        CVarSetString(kPicture2Cvar, sPicturePath2);
        SaveCvars();
        CoopMenu_SetSeatAvatar(&sMenu, 1, sAvatar2);
    } else {
        snprintf(sPictureMessage2, sizeof(sPictureMessage2), "%s", err);
    }
}

void DrawPicture2() {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("2nd local picture");
    if (sHasAvatar2) {
        ImGui::SameLine();
        DrawRgbPreview(sAvatar2, 32.0f);
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Shown for the second local player of a split-screen pair.");
    }
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputText("##picture2", sPicturePath2, sizeof(sPicturePath2), ImGuiInputTextFlags_None);
    CoopMenuDriver_Item("picture2", "2nd local picture", true);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("The path of a PNG, JPG, BMP or GIF for the second local player.");
    }
    if (Button("picture2-use", "Use picture", sPicturePath2[0] != '\0')) {
        LoadPicture2();
    }
    ImGui::SameLine();
    if (Button("picture2-clear", "Clear picture", sHasAvatar2)) {
        sHasAvatar2 = false;
        memset(sAvatar2, 0, sizeof(sAvatar2));
        sPicturePath2[0] = '\0';
        snprintf(sPictureMessage2, sizeof(sPictureMessage2), "Picture cleared.");
        CVarSetString(kPicture2Cvar, "");
        SaveCvars();
        CoopMenu_SetSeatAvatar(&sMenu, 1, nullptr);
    }
    if (sPictureMessage2[0] != '\0') {
        Text("picture-message2", sPictureMessage2);
    }
}

void StopRelayCheck() {
    if (sRelayProbe != nullptr) {
        CoopRelayProbe_Destroy(sRelayProbe);
        sRelayProbe = nullptr;
    }
}

void StartRelayCheck() {
    char server[COOP_RELAY_SERVER_MAX];
    char room[COOP_RELAY_CODE_LEN + 1];
    uint16_t port;
    const char* p = sRoomCode;
    bool hasRoom = false;

    StopRelayCheck();
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    if (!CoopRelay_ParseServer(sRelayServer, server, sizeof(server), &port)) {
        snprintf(sRelayCheckMessage, sizeof(sRelayCheckMessage),
                 "Enter the relay server address, such as relay.example.com:46464.");
        return;
    }
    if (*p != '\0') {
        if (!CoopRelay_NormalizeCode(sRoomCode, room)) {
            snprintf(sRelayCheckMessage, sizeof(sRelayCheckMessage),
                     "The room code has to be 8 letters or digits. Clear it to check only the relay server.");
            return;
        }
        hasRoom = true;
    }
    sRelayProbe = CoopRelayProbe_Create();
    if (sRelayProbe == nullptr || !CoopRelayProbe_Start(sRelayProbe, server, port, hasRoom ? room : nullptr)) {
        StopRelayCheck();
        snprintf(sRelayCheckMessage, sizeof(sRelayCheckMessage), "Could not check relay %s:%u. Check the address.",
                 server, (unsigned) port);
        return;
    }
    snprintf(sRelayCheckServer, sizeof(sRelayCheckServer), "%s", server);
    sRelayCheckPort = port;
    sRelayCheckHasRoom = hasRoom;
    if (hasRoom) {
        snprintf(sRelayCheckRoom, sizeof(sRelayCheckRoom), "%s", room);
    } else {
        sRelayCheckRoom[0] = '\0';
    }
    snprintf(sRelayCheckMessage, sizeof(sRelayCheckMessage), "Checking relay %s:%u...", server, (unsigned) port);
}

void PollRelayCheck() {
    int result;
    int clients;
    char roomText[COOP_RELAY_CODE_TEXT_SIZE] = "";

    if (sRelayProbe == nullptr) {
        return;
    }
    CoopRelayProbe_Tick(sRelayProbe, SDL_GetTicks());
    result = CoopRelayProbe_Result(sRelayProbe);
    if (result == COOP_RELAY_CHECK_RUNNING) {
        return;
    }
    clients = CoopRelayProbe_Clients(sRelayProbe);
    if (sRelayCheckHasRoom) {
        CoopRelay_FormatCode(sRelayCheckRoom, roomText);
    }
    switch (result) {
        case COOP_RELAY_CHECK_SERVER_UP:
            snprintf(sRelayCheckMessage, sizeof(sRelayCheckMessage), "Relay %s:%u is up.", sRelayCheckServer,
                     (unsigned) sRelayCheckPort);
            break;
        case COOP_RELAY_CHECK_ROOM_OPEN:
            snprintf(sRelayCheckMessage, sizeof(sRelayCheckMessage),
                     "Relay %s:%u is up. Room %s is open (%d %s).", sRelayCheckServer,
                     (unsigned) sRelayCheckPort, roomText, clients, clients == 1 ? "player" : "players");
            break;
        case COOP_RELAY_CHECK_ROOM_NOT_FOUND:
            snprintf(sRelayCheckMessage, sizeof(sRelayCheckMessage),
                     "Relay %s:%u is up. Room %s was not found. Check the code, or ask the host to open the room.",
                     sRelayCheckServer, (unsigned) sRelayCheckPort, roomText);
            break;
        case COOP_RELAY_CHECK_ROOM_FULL:
            snprintf(sRelayCheckMessage, sizeof(sRelayCheckMessage),
                     "Relay %s:%u is up. Room %s is full. Try again when a player leaves.", sRelayCheckServer,
                     (unsigned) sRelayCheckPort, roomText);
            break;
        default:
            snprintf(sRelayCheckMessage, sizeof(sRelayCheckMessage),
                     "No answer from relay %s:%u. Check the address, the port and the firewall.", sRelayCheckServer,
                     (unsigned) sRelayCheckPort);
            break;
    }
    StopRelayCheck();
}

// Puts text on the system clipboard. The Windows build uses the DirectX backend, which does not initialize SDL's video
// subsystem, so SDL_SetClipboardText fails there; the Win32 clipboard API needs no SDL video.
bool CopyToClipboard(const char* text) {
#if defined(_WIN32)
    int len = MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0);
    HGLOBAL memory;
    wchar_t* wide;
    bool ok = false;
    int tries;

    if (len <= 0) {
        return false;
    }
    memory = GlobalAlloc(GMEM_MOVEABLE, (SIZE_T) len * sizeof(wchar_t));
    if (memory == nullptr) {
        return false;
    }
    wide = (wchar_t*) GlobalLock(memory);
    if (wide == nullptr) {
        GlobalFree(memory);
        return false;
    }
    MultiByteToWideChar(CP_UTF8, 0, text, -1, wide, len);
    GlobalUnlock(memory);
    for (tries = 0; tries < 5 && !OpenClipboard(nullptr); tries++) {
        Sleep(2);
    }
    if (tries >= 5) {
        GlobalFree(memory);
        return false;
    }
    EmptyClipboard();
    ok = SetClipboardData(CF_UNICODETEXT, memory) != nullptr;
    CloseClipboard();
    if (!ok) {
        GlobalFree(memory);
    }
    return ok;
#else
    return SDL_SetClipboardText(text) == 0;
#endif
}

void CopyText(const char* text, const char* what) {
    if (CopyToClipboard(text)) {
        snprintf(sCopyMessage, sizeof(sCopyMessage), "%s copied.", what);
    } else {
        snprintf(sCopyMessage, sizeof(sCopyMessage), "Could not copy. Select the text and copy it yourself.");
    }
}

// Opens a web address in the player's browser. Windows uses ShellExecute because the DirectX backend does not start SDL
// video; other systems use SDL's own URL opener.
bool OpenUrl(const char* url) {
#if defined(_WIN32)
    int length = MultiByteToWideChar(CP_UTF8, 0, url, -1, nullptr, 0);
    if (length <= 0) {
        return false;
    }
    std::vector<wchar_t> wide((size_t) length);
    if (MultiByteToWideChar(CP_UTF8, 0, url, -1, wide.data(), length) <= 0) {
        return false;
    }
    return (INT_PTR) ShellExecuteW(nullptr, L"open", wide.data(), nullptr, nullptr, SW_SHOWNORMAL) > 32;
#elif SDL_VERSION_ATLEAST(2, 0, 14)
    return SDL_OpenURL(url) == 0;
#else
    (void) url;
    return false;
#endif
}

void CopyUpdateText(const char* text, const char* what) {
    if (CopyToClipboard(text)) {
        snprintf(sUpdateMessage, sizeof(sUpdateMessage), "%s copied.", what);
    } else {
        snprintf(sUpdateMessage, sizeof(sUpdateMessage), "Could not copy. Copy this address yourself: %s", kReleasesUrl);
    }
}

void DrawVersionLine() {
    char line[192];

    CoopUi_VersionLine(CoopIdentity_BuildId(), CoopIdentity_ReleaseTag(), line, sizeof(line));
    Text("version", line);
}

// Release notes, packages and the updater live on the project's Releases page. Copying the link works offline; opening
// the page uses the operating system's browser. The game can also check, download and install a newer package itself.
// One compact row, so the Host and Join controls below stay in view at the default window height.
void DrawUpdates() {
    const CoopUpdate::Status status = sUpdateCenter.GetStatus();
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float contentWidth = ImGui::GetContentRegionAvail().x;
    const bool checking = status.state == CoopUpdate::State::Checking;
    const bool busy = checking || status.state == CoopUpdate::State::Downloading ||
                      status.state == CoopUpdate::State::Verifying || status.state == CoopUpdate::State::Extracting;
    const bool showUpdate = status.state == CoopUpdate::State::UpdateAvailable ||
                            status.state == CoopUpdate::State::ReadyToInstall ||
                            (busy && !checking) ||
                            (status.state == CoopUpdate::State::Error && !status.assetUrl.empty());
    const char* checkLabel = checking ? "Checking..."
                                      : (showUpdate ? "Show update"
                                                    : (status.state == CoopUpdate::State::Error ? "Try again" : "Check for updates"));
    const bool checkEnabled = !checking && status.state != CoopUpdate::State::Unsupported;
    const float checkWidth = ButtonWidth("Check for updates");
    const float copyWidth = ButtonWidth("Copy link");
    const float openWidth = ButtonWidth("Open releases");
    float used = ImGui::CalcTextSize("Updates").x;

    ImGui::TextUnformatted("Updates");
    RowBefore(used, contentWidth, spacing, checkWidth, false);
    if (ButtonSized("check-updates", checkLabel, checkEnabled, checkWidth)) {
        sUpdateMessage[0] = '\0';
        sUpdateActionError[0] = '\0';
        if (showUpdate) {
            sUpdateModalRequested = true;
        } else {
            sUpdateCenter.CheckAsync();
        }
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Checks the project's Releases page for a newer package for this system, then shows its release\n"
                          "notes and offers to download and install it. It keeps sf64.o2r, your settings and your saves.");
    }
    RowBefore(used, contentWidth, spacing, copyWidth, false);
    if (ButtonSized("copy-releases-link", "Copy link", true, copyWidth)) {
        CopyUpdateText(kReleasesUrl, "Releases link");
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Copies the project's Releases page address, where Windows and Linux packages, their SHA256\n"
                          "checksums and the release notes are published.");
    }
    RowBefore(used, contentWidth, spacing, openWidth, false);
    if (ButtonSized("open-releases", "Open releases", true, openWidth)) {
        if (OpenUrl(kReleasesUrl)) {
            snprintf(sUpdateMessage, sizeof(sUpdateMessage), "Opened the releases page in your browser.");
        } else {
            snprintf(sUpdateMessage, sizeof(sUpdateMessage), "Could not open the browser. Copy the releases link instead.");
        }
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Opens the Releases page in your browser. You can also update here with Check for updates.\n"
                          "All players need the same build.");
    }
    std::string statusLine;
    if (sUpdateMessage[0] != '\0') {
        statusLine = sUpdateMessage;
    } else if (status.state == CoopUpdate::State::Error && !status.error.empty()) {
        statusLine = status.error;
    } else if (!status.message.empty()) {
        statusLine = status.message;
    } else {
        statusLine = "Check for updates to get the newest release and its notes.";
    }
    Text("update-status", statusLine.c_str());
}

// The update dialog: release notes, download progress, cancel, retry and the install button. A modal popup keeps the
// rest of the Co-op window still while the update is in progress.
void DrawUpdateModal(bool inSession) {
    const char* const popup = "Update##coop-update";

    if (sUpdateCenter.ConsumeOpenNotes() && !inSession) {
        sUpdateModalRequested = true;
    }
    if (sUpdateModalRequested) {
        sUpdateModalRequested = false;
        if (!inSession) {
            ImGui::OpenPopup(popup);
        }
    }
    ImGui::SetNextWindowSize(ImVec2(560.0f, 480.0f), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal(popup, nullptr, ImGuiWindowFlags_NoResize)) {
        return;
    }

    const CoopUpdate::Status status = sUpdateCenter.GetStatus();
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float rowWidth = ImGui::GetContentRegionAvail().x;
    const bool busy = status.state == CoopUpdate::State::Checking ||
                      status.state == CoopUpdate::State::Downloading || status.state == CoopUpdate::State::Verifying ||
                      status.state == CoopUpdate::State::Extracting;
    float used = 0.0f;

    ImGui::TextUnformatted("Starship Co-op update");
    CoopMenuDriver_Text("update-title", "Starship Co-op update");
    if (inSession) {
        Text("update-session-hint", "Leave the Co-op session before you update.");
    }
    Text("update-current", ("Current: " + (status.currentLabel.empty() ? std::string("unknown build") : status.currentLabel)).c_str());
    if (!status.latestTag.empty()) {
        Text("update-latest", ("Newest release: " + status.latestTag).c_str());
    }
    if (!status.latestTag.empty()) {
        const std::string notes = status.releaseNotes.empty() ? "No release notes." : status.releaseNotes;

        ImGui::TextUnformatted("Release notes");
        ImGui::BeginChild("##update-release-notes", ImVec2(0.0f, 190.0f), true);
        ImGui::TextWrapped("%s", notes.c_str());
        CoopMenuDriver_Text("update-notes", notes.c_str());
        ImGui::EndChild();
    }
    std::string detail;
    if (sUpdateActionError[0] != '\0') {
        detail = sUpdateActionError;
    } else if (status.state == CoopUpdate::State::Error && !status.error.empty()) {
        detail = status.error;
    } else if (!status.message.empty()) {
        detail = status.message;
    }
    if (!detail.empty()) {
        Text("update-detail", detail.c_str());
    }
    if (status.state == CoopUpdate::State::ReadyToInstall) {
        Text("update-install-hint", "The game closes, installs the update and starts again. sf64.o2r, your settings and "
                                    "your saves stay.");
    }
    if (status.state == CoopUpdate::State::Downloading || status.state == CoopUpdate::State::Verifying ||
        status.state == CoopUpdate::State::Extracting) {
        if (status.progressKnown) {
            ImGui::ProgressBar(static_cast<float>(status.progress), ImVec2(-1.0f, 0.0f), nullptr);
        }
    }

    const auto openReleases = [&]() {
        const std::string url = status.releasePageUrl.empty() ? std::string(kReleasesUrl) : status.releasePageUrl;
        if (OpenUrl(url.c_str())) {
            snprintf(sUpdateMessage, sizeof(sUpdateMessage), "Opened the releases page in your browser.");
        } else {
            snprintf(sUpdateMessage, sizeof(sUpdateMessage), "Could not open the browser. Copy the releases link instead.");
        }
    };
    const auto closeDialog = [&]() {
        sUpdateActionError[0] = '\0';
        sUpdateCenter.ClearOpenNotes();
        ImGui::CloseCurrentPopup();
    };
    const auto place = [&](const char* label) {
        const float width = ButtonWidth(label);
        RowBefore(used, rowWidth, spacing, width, used <= 0.0f);
        return width;
    };
    const bool allowed = !inSession;
    if (status.state == CoopUpdate::State::UpdateAvailable) {
        float width = place("Download and install");
        if (ButtonSized("update-download", "Download and install", allowed, width)) {
            sUpdateActionError[0] = '\0';
            sUpdateMessage[0] = '\0';
            sUpdateCenter.DownloadAsync();
        }
        width = place("Open releases");
        if (ButtonSized("update-open-releases", "Open releases", true, width)) {
            openReleases();
        }
        width = place("Close");
        if (ButtonSized("update-close", "Close", true, width)) {
            closeDialog();
        }
    } else if (busy) {
        float width = place("Cancel");
        if (ButtonSized("update-cancel", "Cancel", true, width)) {
            sUpdateActionError[0] = '\0';
            sUpdateCenter.Cancel();
        }
    } else if (status.state == CoopUpdate::State::ReadyToInstall) {
        float width = place("Restart and install");
        if (ButtonSized("update-install", "Restart and install", allowed, width)) {
            const char* noRestart = std::getenv("SF64_COOP_UPDATE_NO_RESTART");
            const bool restart = !(noRestart != nullptr && std::strcmp(noRestart, "1") == 0);
            std::string error;

            sUpdateActionError[0] = '\0';
            if (sUpdateCenter.SpawnInstaller(restart, &error)) {
                snprintf(sUpdateMessage, sizeof(sUpdateMessage), "Installing update... The game closes now.");
                closeDialog();
                Ship::Context::GetInstance()->GetWindow()->Close();
            } else {
                snprintf(sUpdateActionError, sizeof(sUpdateActionError), "%s", error.c_str());
            }
        }
        width = place("Cancel");
        if (ButtonSized("update-cancel", "Cancel", true, width)) {
            sUpdateCenter.DiscardStaged();
            snprintf(sUpdateMessage, sizeof(sUpdateMessage), "Update cancelled.");
            closeDialog();
        }
    } else if (status.state == CoopUpdate::State::Error) {
        float width = place("Try again");
        if (ButtonSized("update-retry", "Try again", allowed, width)) {
            sUpdateActionError[0] = '\0';
            sUpdateMessage[0] = '\0';
            if (!status.assetUrl.empty()) {
                sUpdateCenter.DownloadAsync();
            } else {
                sUpdateCenter.CheckAsync();
            }
        }
        width = place("Open releases");
        if (ButtonSized("update-open-releases", "Open releases", true, width)) {
            openReleases();
        }
        width = place("Close");
        if (ButtonSized("update-close", "Close", true, width)) {
            closeDialog();
        }
    } else {
        float width = place("Open releases");
        if (ButtonSized("update-open-releases", "Open releases", true, width)) {
            openReleases();
        }
        width = place("Close");
        if (ButtonSized("update-close", "Close", true, width)) {
            closeDialog();
        }
    }
    ImGui::EndPopup();
}

// Text chat: a row of input, a row of quick messages and the last messages. The lines show here and on the game's
// screen while a level runs (chat.h, chat_game.c). Enter opens the window and focuses the input while a session runs;
// the quick messages give a gamepad one-button lines. Each line has its time, and the speaker's name has the speaker's
// color (CoopChat_PlayerColor), the same on the game's screen.
void DrawChat(const CoopMenuView& view) {
    // The texts come from chat.h: the same quick messages the gamepad D-pad sends in a level.
    static const char* const kQuickIds[] = {
        "chat-quick-help",
        "chat-quick-nice",
        "chat-quick-thanks",
        "chat-quick-watch-out",
    };
    static_assert(sizeof(kQuickIds) / sizeof(kQuickIds[0]) == COOP_CHAT_QUICK_COUNT, "one id per quick message");
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float sendWidth = ButtonWidth("Send");
    const bool canChat = (sMenu.session != NULL) && (view.phase != COOP_MENU_CONNECTING);
    bool hasText = false;
    bool submit = false;

    UIWidgets::PaddedSeparator();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Text chat");
    ImGui::SameLine();
    {
        const float fieldWidth = ImGui::GetContentRegionAvail().x - sendWidth - spacing;

        ImGui::SetNextItemWidth((fieldWidth > 80.0f) ? fieldWidth : 80.0f);
    }
    if (sChatFocusRequested) {
        ImGui::SetKeyboardFocusHere();
        sChatFocusRequested = false;
    }
    if (ImGui::InputTextWithHint("##chat-input", "Message", sChatInput, sizeof(sChatInput),
                                 ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackCharFilter |
                                     ImGuiInputTextFlags_CallbackAlways,
                                 ChatFilter)) {
        submit = true;
    }
    CoopMenuDriver_Item("chat-input", "Text chat", true);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Up to %d letters, digits, spaces and signs, in either case and with accents. Press Enter to open "
                          "this window and type. Shown here and on the game screen.",
                          COOP_CHAT_MAX);
    }
    ImGui::SameLine();
    for (const char* p = sChatInput; *p != '\0'; p++) {
        if (*p != ' ') {
            hasText = true;
            break;
        }
    }
    if (ButtonSized("chat-send", "Send", canChat && hasText, sendWidth)) {
        submit = true;
    }
    if (submit && canChat && CoopChat_Send(CoopChat_Game(), sMenu.session, sChatInput, SDL_GetTicks())) {
        sChatInput[0] = '\0';
    }
    for (int i = 0; i < COOP_CHAT_QUICK_COUNT; i++) {
        const char* label = CoopChat_QuickText(i);

        if (i > 0) {
            ImGui::SameLine();
        }
        if (ButtonSized(kQuickIds[i], label, canChat, ButtonWidth(label))) {
            CoopChat_Send(CoopChat_Game(), sMenu.session, label, SDL_GetTicks());
        }
    }
    {
        const CoopChat* chat = CoopChat_Game();
        const int32_t count = CoopChat_Count(chat);
        const int32_t first = (count > 3) ? (count - 3) : 0;

        if (count > first) {
            char log[3 * (COOP_NAME_MAX + COOP_CHAT_TEXT_SIZE + 16)];
            size_t n = 0;
            int32_t i;

            log[0] = '\0';
            for (i = first; i < count; i++) {
                const CoopChatLine* line = CoopChat_At(chat, i);
                char stamp[8];
                uint8_t r;
                uint8_t g;
                uint8_t b;
                int written;

                if (line == NULL) {
                    continue;
                }
                CoopChat_TimeText(line, stamp, sizeof(stamp));
                CoopChat_PlayerColor(line->sender, &r, &g, &b);
                written = snprintf(log + n, sizeof(log) - n, "%s%s %s: %s", (i > first) ? "\n" : "", stamp,
                                   line->speaker, line->text);
                if ((written < 0) || ((size_t) written >= sizeof(log) - n)) {
                    break;
                }
                n += (size_t) written;
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.60f, 0.68f, 0.80f, 1.0f));
                ImGui::TextUnformatted(stamp);
                ImGui::PopStyleColor();
                ImGui::SameLine(0.0f, 5.0f);
                ImGui::PushStyleColor(ImGuiCol_Text,
                                      ImVec4((float) r / 255.0f, (float) g / 255.0f, (float) b / 255.0f, 1.0f));
                ImGui::TextUnformatted(line->speaker);
                ImGui::PopStyleColor();
                ImGui::SameLine(0.0f, 0.0f);
                ImGui::TextUnformatted(":");
                ImGui::SameLine(0.0f, 5.0f);
                ImGui::PushTextWrapPos(0.0f);
                ImGui::TextWrapped("%s", line->text);
                ImGui::PopTextWrapPos();
            }
            if (log[0] != '\0') {
                CoopMenuDriver_Text("chat-log", log);
            }
        }
    }
}

// A checkbox whose label is part of the ImGui item, so a click on the words toggles it too; UIWidgets::Checkbox draws
// the label as a separate text item after the square. Kept in the UIWidgets look and saved like UIWidgets::CVarCheckbox.
bool VoiceCheckbox(const char* id, const char* label, const char* cvar, bool defaultValue, const char* tooltip) {
    char text[COOP_MENU_LINE_SIZE + 32];
    bool value = CVarGetInteger(cvar, defaultValue ? 1 : 0) != 0;

    snprintf(text, sizeof(text), "%s###%s", label, id);
    UIWidgets::PushStyleCheckbox();
    const bool changed = ImGui::Checkbox(text, &value);
    UIWidgets::PopStyleCheckbox();
    if (changed) {
        CVarSetInteger(cvar, value ? 1 : 0);
        SaveCvars();
    }
    CoopMenuDriver_Item(id, label, true); // before the tooltip, which is an item of its own
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("%s", tooltip);
    }
    return value;
}

// Key picker for the private radio CVars. Keys are SDL names read with SDL_GetScancodeFromName, like the
// push-to-talk key.
void VoiceRadioKeyPicker(const char* id, const char* label, const char* cvar, const char* fallback,
                         const char* tooltip) {
    static const char* const keys[] = { "V", "B", "N", "T", "M", "C", "X", "Z", "G", "Space" };
    const char* key = CVarGetString(cvar, fallback);
    char keyName[24];
    char comboId[64];
    bool found = false;
    int chosen = 0;

    snprintf(keyName, sizeof(keyName), "%s", ((key != NULL) && (key[0] != '\0')) ? key : fallback);
    for (int k = 0; k < (int) (sizeof(keys) / sizeof(keys[0])); k++) {
        if (strcmp(keys[k], keyName) == 0) {
            found = true;
            chosen = k;
            break;
        }
    }
    if (!found) {
        snprintf(keyName, sizeof(keyName), "%s", fallback);
    }
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1.0f);
    snprintf(comboId, sizeof(comboId), "##%s", id);
    if (ImGui::BeginCombo(comboId, keyName)) {
        for (int k = 0; k < (int) (sizeof(keys) / sizeof(keys[0])); k++) {
            char itemId[64];
            char itemLabel[24];

            snprintf(itemId, sizeof(itemId), "%s-%d", id, k);
            snprintf(itemLabel, sizeof(itemLabel), "%s", keys[k]);
            if (ImGui::Selectable(itemLabel, found && (chosen == k))) {
                CVarSetString(cvar, keys[k]);
                SaveCvars();
            }
            CoopMenuDriver_Item(itemId, itemLabel, true);
        }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("%s", tooltip);
    }
}

// Mouse aim: local input in a co-op level (mouse_aim.h).
void DrawMouseAim() {
    UIWidgets::PaddedSeparator();
    if (VoiceCheckbox("mouse-aim", "Mouse aim", "gCoopMouseAim", false,
                      "Aim with the mouse in a co-op level. The game captures the mouse while you fly. Open a menu or "
                      "press Alt+Enter to get the pointer back.")) {
        UIWidgets::CVarSliderInt("Mouse aim sensitivity (%)", "gCoopMouseAimSensitivity",
                                 COOP_MOUSE_AIM_SENSITIVITY_MIN, COOP_MOUSE_AIM_SENSITIVITY_MAX,
                                 COOP_MOUSE_AIM_SENSITIVITY_DEFAULT);
        CoopMenuDriver_Item("mouse-aim-sensitivity", "Mouse aim sensitivity (%)", true);
        Text("mouse-aim-hint", "Mouse aim is on in a co-op level. Open the Co-op window or a menu to release the "
                               "mouse. Keyboard and gamepad stick still work too.");
    }
}

// Microphone picker shared by voice chat and the microphone monitor: shown when either is on (voice.h).
void VoiceMicrophonePicker() {
    const char* saved = CVarGetString(kVoiceInputCvar, "");
    const int32_t count = CoopVoice_InputCount();
    char current[320];
    int32_t selected = 0;
    int32_t i;

    for (i = 0; i < count; i++) {
        const char* name = CoopVoice_InputName(i);

        if ((name != NULL) && (strcmp(saved, name) == 0)) {
            selected = i + 1;
            break;
        }
    }
    const bool missing = (saved[0] != '\0') && (selected == 0);

    if (saved[0] == '\0') {
        snprintf(current, sizeof(current), "System default");
    } else if (selected > 0) {
        snprintf(current, sizeof(current), "%s", saved);
    } else {
        snprintf(current, sizeof(current), "%s (not found)", saved);
    }
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Microphone");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1.0f);
    const bool open = ImGui::BeginCombo("##voice-input", current);
    CoopMenuDriver_Item("voice-input", current, true);
    if (open) {
        if (ImGui::Selectable("System default", (selected == 0) && !missing)) {
            CVarSetString(kVoiceInputCvar, "");
            SaveCvars();
        }
        CoopMenuDriver_Item("voice-input-0", "System default", true);
        for (i = 0; i < count; i++) {
            char itemId[40];
            char device[256];
            const char* name = CoopVoice_InputName(i);

            if (name == NULL) {
                continue;
            }
            snprintf(device, sizeof(device), "%s", name);
            snprintf(itemId, sizeof(itemId), "voice-input-%d", (int) i + 1);
            if (ImGui::Selectable(device, selected == i + 1)) {
                CVarSetString(kVoiceInputCvar, device);
                SaveCvars();
            }
            CoopMenuDriver_Item(itemId, device, true);
        }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("The microphone for voice chat and the microphone monitor. System default uses the microphone "
                          "the system chooses.");
    }
}

// Proximity voice chat: off until ticked here. The microphone is then used in a session only (voice.h).
void DrawVoice() {
    UIWidgets::PaddedSeparator();
    // Microphone monitor: works in this window, with or without voice chat and a session (voice.h).
    const bool monitorOn = VoiceCheckbox("voice-monitor", "Monitor microphone", "gCoopVoiceMonitor", false,
                                         "Hear your own microphone through the sound output to test it. Works in this "
                                         "window, with or without voice chat, and without a session. Use headphones to "
                                         "avoid echo.");

    if (monitorOn) {
        VoiceCheckbox("voice-monitor-radio", "Radio filter on monitor", "gCoopVoiceMonitorRadio", false,
                      "Hear your microphone through the same radio filter that voice chat uses. Turn it off to hear "
                      "the microphone without the filter.");
        UIWidgets::CVarSliderInt("Monitor volume", "gCoopVoiceMonitorVolume", 0, 100, 100);
        CoopMenuDriver_Item("voice-monitor-volume", "Monitor volume", true);
    }
    const bool voiceOn = VoiceCheckbox("voice", "Voice chat (proximity)", kVoiceCvar, false,
                                       "Hear the others when your ships are close, and talk to them. Uses your "
                                       "microphone in a session. Headphones are best.");

    if (voiceOn || monitorOn) {
        VoiceMicrophonePicker();
    }
    {
        const char* monitorStatus = CoopVoice_MonitorStatus();

        if (monitorStatus[0] != '\0') {
            Text("voice-monitor-status", monitorStatus);
        }
    }
    if (voiceOn) {
        VoiceCheckbox("voice-radio", "Radio voice filter", kVoiceRadioCvar, true,
                      "Play the others' voices through a radio filter, like the radio in the game.");
        UIWidgets::CVarSliderInt("Voice volume", kVoiceVolumeCvar, 0, 100, 100);
        CoopMenuDriver_Item("voice-volume", "Voice volume", true);
        // Follow-up items 5 and 8: silence gate, private radio switch and separate private volume.
        UIWidgets::CVarSliderInt("Silence gate (dB, -80 off)", "gCoopVoiceGate", -80, 0, -50);
        CoopMenuDriver_Item("voice-gate", "Silence gate (dB, -80 off)", true);
        VoiceCheckbox("voice-private", "Private radio", "gCoopVoicePrivate", true,
                      "Allow private player-to-player radio. Turn it off to refuse incoming private radio and hide the "
                      "private target.");
        UIWidgets::CVarSliderInt("Private radio volume", "gCoopVoicePrivateVolume", 0, 100, 100);
        CoopMenuDriver_Item("voice-private-volume", "Private radio volume", true);
        // Follow-up item 8: push-to-talk with a selectable key, and per-player mute and volume.
        {
            const char* keyCvar = "gCoopVoicePushToTalkKey";
            static const char* const keys[] = { "V", "B", "N", "T", "M", "C", "X", "Z", "G", "Space" };
            const char* key = CVarGetString(keyCvar, "V");
            char label[48];
            char keyName[24];

            snprintf(keyName, sizeof(keyName), "%s", ((key != NULL) && (key[0] != '\0')) ? key : "V");
            snprintf(label, sizeof(label), "Push to talk (hold %s)", keyName);
            if (VoiceCheckbox("voice-ptt", label, "gCoopVoicePushToTalk", false,
                              "The microphone is sent only while the push-to-talk key is held, in the lobby and in a "
                              "level.")) {
                bool found = false;
                int chosen = 0;

                for (int k = 0; k < (int) (sizeof(keys) / sizeof(keys[0])); k++) {
                    if (strcmp(keys[k], keyName) == 0) {
                        found = true;
                        chosen = k;
                        break;
                    }
                }
                if (!found) {
                    snprintf(keyName, sizeof(keyName), "%s", "V");
                }
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted("Push-to-talk key");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(-1.0f);
                if (ImGui::BeginCombo("##voice-ptt-key", keyName)) {
                    for (int k = 0; k < (int) (sizeof(keys) / sizeof(keys[0])); k++) {
                        char itemId[40];
                        char itemLabel[24];

                        snprintf(itemId, sizeof(itemId), "voice-ptt-key-%d", k);
                        snprintf(itemLabel, sizeof(itemLabel), "%s", keys[k]);
                        if (ImGui::Selectable(itemLabel, found && (chosen == k))) {
                            CVarSetString(keyCvar, keys[k]);
                            SaveCvars();
                        }
                        CoopMenuDriver_Item(itemId, itemLabel, true);
                    }
                    ImGui::EndCombo();
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("The key held to talk while push to talk is on. Voice is sent in the lobby and in a "
                                      "level.");
                }
            }
        }
        // Private radio: cycle the target in a level or the lobby, select directly with 1 to 4 while the target key is
        // held, and hold the private key to talk only to that player.
        VoiceRadioKeyPicker("voice-radio-target-key", "Private radio target", "gCoopVoiceRadioTargetKey", "T",
                            "In a level or the lobby, press this key to cycle the private radio target through the other "
                            "players and OFF. Hold it and press 1 to 4 to pick a player directly. Gamepad: hold L3 and "
                            "press D-pad left or right.");
        VoiceRadioKeyPicker("voice-radio-key", "Private radio key", "gCoopVoiceRadioKey", "G",
                            "In a level or the lobby, hold this key to talk only to the selected player. While held, "
                            "your voice is not sent to the team. Gamepad: hold L3 and D-pad up.");
        Text("voice-pad-hint", "Gamepad voice: hold L3 (left stick click) for team talk. With L3 held, D-pad left/right "
                               "selects a private target, D-pad up talks privately, and D-pad down turns private radio "
                               "off. If L-to-charge uses L, holding L3 also charges; use another control for voice.");
        {
            const char* muteCvar = "gCoopVoiceMute";
            int32_t muteMask = (int32_t) CVarGetInteger(muteCvar, 0);
            char ids[4][24];
            char labels[4][24];

            for (int32_t i = 0; i < 4; i++) {
                char text[32];
                char volumeCvar[32];
                char volumeId[32];
                char volumeLabel[32];
                bool muted = (muteMask & (1 << i)) != 0;

                snprintf(labels[i], sizeof(labels[i]), "Mute P%d", (int) i + 1);
                snprintf(ids[i], sizeof(ids[i]), "voice-mute-%d", (int) i + 1);
                snprintf(text, sizeof(text), "%s###%s", labels[i], ids[i]);
                UIWidgets::PushStyleCheckbox();
                if (ImGui::Checkbox(text, &muted)) {
                    if (muted) {
                        muteMask |= (1 << i);
                    } else {
                        muteMask &= ~(1 << i);
                    }
                    CVarSetInteger(muteCvar, muteMask);
                    SaveCvars();
                }
                UIWidgets::PopStyleCheckbox();
                CoopMenuDriver_Item(ids[i], labels[i], true);
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("Mute or unmute player %d.", (int) i + 1);
                }
                snprintf(volumeCvar, sizeof(volumeCvar), "gCoopVoiceVolumeP%d", (int) i + 1);
                snprintf(volumeId, sizeof(volumeId), "voice-player-volume-%d", (int) i + 1);
                snprintf(volumeLabel, sizeof(volumeLabel), "P%d volume", (int) i + 1);
                UIWidgets::CVarSliderInt(volumeLabel, volumeCvar, 0, 100, 100);
                CoopMenuDriver_Item(volumeId, volumeLabel, true);
            }
        }
        const char* status = CoopVoice_Status();

        if (status[0] != '\0') {
            Text("voice-status", status);
        }
    }
}

// A new room code for a host that uses a relay: 8 letters or digits, without letters or digits that look alike.
void GenerateRoomCode(char* out, size_t outSize) {
    static const char alphabet[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
    char code[COOP_RELAY_CODE_LEN + 1];
    char formatted[COOP_RELAY_CODE_TEXT_SIZE];
    uint64_t bits = CoopSessionId_New();

    for (size_t i = 0; i < COOP_RELAY_CODE_LEN; i++) {
        code[i] = alphabet[bits & 31u];
        bits >>= 5;
    }
    code[COOP_RELAY_CODE_LEN] = '\0';
    CoopRelay_FormatCode(code, formatted);
    snprintf(out, outSize, "%s", formatted);
}

// The three relay buttons share one row and the room code shares its row with Host this room, so the whole section fits
// in the window's default size (420 x 700), above the picture and voice sections: a button below the bottom edge is
// out of reach of the mouse.
void DrawRelay() {
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float rowWidth = ImGui::GetContentRegionAvail().x;
    const float checkWidth = ButtonWidth("Check relay");
    const float hostWidth = ButtonWidth("Host with relay");
    const float joinWidth = ButtonWidth("Join with relay");
    const float roomWidth = ButtonWidth("Host this room");
    float used = 0.0f;

    UIWidgets::PaddedSeparator();
    DrawField("relay-server", "Relay server", sRelayServer, sizeof(sRelayServer), ImGuiInputTextFlags_None);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("A relay server lets friends join without router port forwarding. One player must run "
                          "relay-server.py (in the game's folder) on a computer others can reach. Host or host:port, "
                          "default port %d, for example relay.example.com or 198.51.100.10:46464.",
                          COOP_RELAY_DEFAULT_PORT);
    }
    RowBefore(used, rowWidth, spacing, checkWidth, true);
    if (ButtonSized("relay-check", "Check relay", true, checkWidth)) {
        StartRelayCheck();
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Asks the relay server whether it is up. If a room code is filled in, also says whether the "
                          "room is open, full or not there.");
    }
    RowBefore(used, rowWidth, spacing, hostWidth, false);
    if (ButtonSized("host-relay", "Host with relay", true, hostWidth)) {
        StopRelayCheck();
        sRelayCheckMessage[0] = '\0';
        sCopyMessage[0] = '\0';
        GenerateRoomCode(sRoomCode, sizeof(sRoomCode));
        CoopMenu_SetName(&sMenu, sName);
        if (CoopMenu_HostRelay(&sMenu, sRelayServer, sRoomCode)) {
            CVarSetString(kRelayServerCvar, sRelayServer);
            SaveCvars();
        }
    }
    RowBefore(used, rowWidth, spacing, joinWidth, false);
    if (ButtonSized("join-relay", "Join with relay", true, joinWidth)) {
        StopRelayCheck();
        sRelayCheckMessage[0] = '\0';
        sCopyMessage[0] = '\0';
        CoopMenu_SetName(&sMenu, sName);
        if (CoopMenu_JoinRelay(&sMenu, sRelayServer, sRoomCode, SDL_GetTicks())) {
            CVarSetString(kRelayServerCvar, sRelayServer);
            SaveCvars();
        }
    }
    if (sRelayCheckMessage[0] != '\0') {
        Text("relay-check-result", sRelayCheckMessage);
    }
    {
        char normalized[COOP_RELAY_CODE_LEN + 1];
        bool roomValid = CoopRelay_NormalizeCode(sRoomCode, normalized);
        float fieldWidth;

        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Room code");
        ImGui::SameLine();
        fieldWidth = ImGui::GetContentRegionAvail().x - roomWidth - spacing;
        ImGui::SetNextItemWidth((fieldWidth > 80.0f) ? fieldWidth : 80.0f);
        ImGui::InputText("##room-code", sRoomCode, sizeof(sRoomCode), ImGuiInputTextFlags_AutoSelectAll);
        CoopMenuDriver_Item("room-code", "Room code", true);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("8 letters or digits; dashes and spaces are ignored. The host's window shows the code.");
        }
        ImGui::SameLine();
        if (ButtonSized("host-room", "Host this room", roomValid, roomWidth)) {
            StopRelayCheck();
            sRelayCheckMessage[0] = '\0';
            sCopyMessage[0] = '\0';
            CoopMenu_SetName(&sMenu, sName);
            if (CoopMenu_HostRelay(&sMenu, sRelayServer, sRoomCode)) {
                CVarSetString(kRelayServerCvar, sRelayServer);
                SaveCvars();
            }
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Opens the room code above as host. Use this to take over the room when its host left.");
        }
    }
    DrawJoinCodeField();
}

// The Open Net tab: host an invite-only room on an open-net server with the room kit, or join one by its 8-character room
// code. The server can be host or host:port (COOP_OPENNET_DEFAULT_PORT when no port is given). Relay stays the default
// relay tab and method; Open Net is another way to play beside it and Steam.
bool OpenNet_IsSavedFriend(const char* name) {
    const char* list = CVarGetString(kOpenNetFriendsCvar, "");
    size_t length = strlen(name);
    const char* p = list;

    if ((name == NULL) || (name[0] == '\0') || (list == NULL)) {
        return false;
    }
    while (*p != '\0') {
        const char* comma = strchr(p, ',');
        const char* start = p;
        const char* end = (comma != NULL) ? comma : p + strlen(p);

        while ((start < end) && (*start == ' ' || *start == '	')) {
            start++;
        }
        while ((end > start) && ((end[-1] == ' ') || (end[-1] == '	'))) {
            end--;
        }
        if (((size_t) (end - start) == length) && (SDL_strncasecmp(start, name, length) == 0)) {
            return true;
        }
        if (comma == NULL) {
            break;
        }
        p = comma + 1;
    }
    return false;
}

void OpenNet_AddFriend(const char* name) {
    char saved[512];
    const char* list = CVarGetString(kOpenNetFriendsCvar, "");
    char clean[COOP_MENU_STEAM_NAME_SIZE];
    size_t n = 0;

    while ((name != NULL) && (*name == ' ' || *name == '	')) {
        name++;
    }
    if (name != NULL) {
        snprintf(clean, sizeof(clean), "%s", name);
        n = strlen(clean);
        while ((n > 0) && ((clean[n - 1] == ' ') || (clean[n - 1] == '	') || (clean[n - 1] == ','))) {
            clean[--n] = '\0';
        }
    } else {
        clean[0] = '\0';
    }
    if (clean[0] == '\0') {
        return;
    }
    if (OpenNet_IsSavedFriend(clean)) {
        return;
    }
    if ((list != NULL) && (list[0] != '\0')) {
        snprintf(saved, sizeof(saved), "%s,%s", list, clean);
    } else {
        snprintf(saved, sizeof(saved), "%s", clean);
    }
    CVarSetString(kOpenNetFriendsCvar, saved);
    SaveCvars();
}

// Starts a public room search on a worker thread. From 0 it is the first page; otherwise start is an index into the
// server's list. Bad server text fails at once, with the line the browser shows.
void StartOpenNetSearch(const char* serverText, uint16_t start) {
    char host[COOP_OPENNET_SERVER_MAX];
    uint16_t port;
    const CoopMenuBackend* backend = sMenu.backend;
    std::string server;
    std::string name;

    if (sOpenNetSearching) {
        return;
    }
    sOpenNetSearched = true;
    if (!CoopOpenNet_ParseServer(serverText, host, sizeof(host), &port)) {
        memset(&sOpenNetRooms, 0, sizeof(sOpenNetRooms));
        snprintf(sOpenNetRooms.error, sizeof(sOpenNetRooms.error), "enter the Open Net server address first");
        return;
    }
    server = host;
    name = sName;
    {
        std::lock_guard<std::mutex> lock(sOpenNetSearchMutex);
        memset(&sOpenNetSearchShared, 0, sizeof(sOpenNetSearchShared));
    }
    sOpenNetSearchDone.store(false);
    sOpenNetSearching = true;
    std::thread([backend, server, name, port, start]() {
        CoopOpenNetRoomList result;

        memset(&result, 0, sizeof(result));
        result.start = start;
        if (backend->searchOpenNetPage != nullptr) {
            backend->searchOpenNetPage(server.c_str(), port, name.c_str(), start, &result);
        } else if ((start == 0) && (backend->searchOpenNet != nullptr)) {
            backend->searchOpenNet(server.c_str(), port, name.c_str(), &result);
            result.start = 0;
            result.total = (uint16_t) result.count;
            result.fetched = (uint16_t) result.count;
            result.more = false;
        } else {
            result.ok = false;
            snprintf(result.error, sizeof(result.error), "this build cannot show another page of rooms");
        }
        {
            std::lock_guard<std::mutex> lock(sOpenNetSearchMutex);
            sOpenNetSearchShared = result;
        }
        sOpenNetSearchDone.store(true);
    }).detach();
}

// Moves a finished search into the browser's list. Called every frame.
void PollOpenNetSearch() {
    CoopOpenNetRoomList result;

    if (!sOpenNetSearching || !sOpenNetSearchDone.load()) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(sOpenNetSearchMutex);
        result = sOpenNetSearchShared;
    }
    sOpenNetRooms = result;
    sOpenNetSearching = false;
    sOpenNetSearchDone.store(false);
}

void DrawOpenNet() {
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float joinWidth = ButtonWidth("Join Open Net");
    const float hostWidth = ButtonWidth("Host on Open Net");
    const float publicWidth = ButtonWidth("Host public room");
    float used = 0.0f;
    const float rowWidth = ImGui::GetContentRegionAvail().x;

    UIWidgets::PaddedSeparator();
    DrawField("open-net-server", "Open Net server", sOpenNetServer, sizeof(sOpenNetServer), ImGuiInputTextFlags_None);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("An open-net server with the room kit lets friends join by room code, or join a public room "
                          "from the room list. Host or host:port, default port %d, for example open.example.com or "
                          "198.51.100.10:36100. Start the server with -relay.",
                          COOP_OPENNET_DEFAULT_PORT);
    }
    RowBefore(used, rowWidth, spacing, hostWidth, true);
    if (ButtonSized("host-open-net", "Host on Open Net", true, hostWidth)) {
        sCopyMessage[0] = '\0';
        sRelayCheckMessage[0] = '\0';
        CoopMenu_SetName(&sMenu, sName);
        if (CoopMenu_HostOpenNet(&sMenu, sOpenNetServer)) {
            CVarSetString(kOpenNetServerCvar, sOpenNetServer);
            SaveCvars();
        }
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Creates an invite-only Open Net room. The server gives a room code, shown above the tabs "
                          "for the others to join with.");
    }
    RowBefore(used, rowWidth, spacing, publicWidth, false);
    if (ButtonSized("host-open-net-public", "Host public room", true, publicWidth)) {
        sCopyMessage[0] = '\0';
        sRelayCheckMessage[0] = '\0';
        CoopMenu_SetName(&sMenu, sName);
        if (CoopMenu_HostOpenNetPublic(&sMenu, sOpenNetServer)) {
            CVarSetString(kOpenNetServerCvar, sOpenNetServer);
            SaveCvars();
        }
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Creates a public Open Net room with no password. It is listed in the room browser and "
                          "players join it with one click or by its room ID.");
    }
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Room code or ID");
    ImGui::SameLine();
    {
        const float fieldWidth = ImGui::GetContentRegionAvail().x - joinWidth - spacing;

        ImGui::SetNextItemWidth((fieldWidth > 80.0f) ? fieldWidth : 80.0f);
    }
    ImGui::InputText("##open-net-room", sOpenNetRoom, sizeof(sOpenNetRoom), ImGuiInputTextFlags_AutoSelectAll);
    CoopMenuDriver_Item("open-net-room", "Room code or ID", true);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("The 8-character room code from an invite-only host, or the room ID of a public room. "
                          "Dashes and spaces are ignored in a code; O reads as 0, and I or L as 1.");
    }
    ImGui::SameLine();
    if (ButtonSized("join-open-net", "Join Open Net", true, joinWidth)) {
        sCopyMessage[0] = '\0';
        sRelayCheckMessage[0] = '\0';
        CoopMenu_SetName(&sMenu, sName);
        if (CoopMenu_JoinOpenNetAny(&sMenu, sOpenNetServer, sOpenNetRoom, SDL_GetTicks())) {
            CVarSetString(kOpenNetServerCvar, sOpenNetServer);
            SaveCvars();
        }
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Joins the Open Net room with the invite code or public room ID above. An 8-symbol code "
                          "joins an invite-only room; other digits join a public room by its room ID.");
    }
    DrawJoinCodeField();
    // Saved Open Net friends (follow-up item 6): names kept in the config, marked in the room browser.
    UIWidgets::PaddedSeparator();
    {
        const float addWidth = ButtonWidth("Add friend");
        const char* saved = CVarGetString(kOpenNetFriendsCvar, "");

        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Friend name");
        ImGui::SameLine();
        {
            const float fieldWidth = ImGui::GetContentRegionAvail().x - addWidth - spacing;

            ImGui::SetNextItemWidth((fieldWidth > 80.0f) ? fieldWidth : 80.0f);
        }
        ImGui::InputTextWithHint("##open-net-friend", "Open Net name", sOpenNetFriendInput, sizeof(sOpenNetFriendInput),
                                 ImGuiInputTextFlags_None);
        CoopMenuDriver_Item("open-net-friend", "Friend name", true);
        ImGui::SameLine();
        if (ButtonSized("open-net-add-friend", "Add friend", true, addWidth)) {
            OpenNet_AddFriend(sOpenNetFriendInput);
            sOpenNetFriendInput[0] = '\0';
        }
        if ((saved != NULL) && (saved[0] != '\0')) {
            char line[512];

            snprintf(line, sizeof(line), "Saved friends: %s", saved);
            Text("open-net-friends", line);
        }
    }
    // Public room browser (follow-up item 6): Refresh lists public rooms, Join joins with one click. Full rooms are
    // left out, the search runs off the draw thread, and pages of 16 rooms can be stepped through.
    UIWidgets::PaddedSeparator();
    if (Button("open-net-search", "Refresh public rooms", !sOpenNetSearching)) {
        sCopyMessage[0] = '\0';
        StartOpenNetSearch(sOpenNetServer, 0);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Lists the public Open Net rooms on this server that have a free place. Saved friends' rooms "
                          "are marked.");
    }
    if (sOpenNetSearched) {
        if (sOpenNetSearching) {
            Text("open-net-search-result", "Searching public rooms...");
        } else if (!sOpenNetRooms.ok) {
            char line[128];

            snprintf(line, sizeof(line), "Room list not available: %s.", sOpenNetRooms.error);
            Text("open-net-search-result", line);
        } else if ((sOpenNetRooms.total == 0) && (sOpenNetRooms.count == 0)) {
            Text("open-net-search-result", "No public rooms on this server now.");
        } else {
            if (sOpenNetRooms.count == 0) {
                Text("open-net-search-result", "No joinable rooms on this page.");
            }
            for (int32_t i = 0; i < sOpenNetRooms.count; i++) {
                const CoopOpenNetRoom* room = &sOpenNetRooms.rooms[i];
                const bool friendRoom = OpenNet_IsSavedFriend(room->owner);
                char line[160];
                char rowId[40];
                char joinId[48];

                if ((room->max != 0) && (room->cur >= room->max)) {
                    continue; // full: not joinable
                }
                snprintf(line, sizeof(line), "%s%s - room %s - %u/%u players%s", room->owner,
                         friendRoom ? " [FRIEND]" : "", room->id, (unsigned) room->cur, (unsigned) room->max,
                         friendRoom ? " - saved friend" : "");
                snprintf(rowId, sizeof(rowId), "open-net-room-%d", (int) i);
                Text(rowId, line);
                snprintf(joinId, sizeof(joinId), "open-net-room-join-%d", (int) i);
                ImGui::SameLine();
                if (Button(joinId, "Join", true)) {
                    sCopyMessage[0] = '\0';
                    sRelayCheckMessage[0] = '\0';
                    CoopMenu_SetName(&sMenu, sName);
                    if (CoopMenu_JoinOpenNetRoom(&sMenu, sOpenNetServer, room->id, SDL_GetTicks())) {
                        CVarSetString(kOpenNetServerCvar, sOpenNetServer);
                        SaveCvars();
                    }
                }
            }
            if (sOpenNetRooms.total > 0) {
                char page[96];
                unsigned first = (unsigned) sOpenNetRooms.start + 1;
                unsigned last = (unsigned) sOpenNetRooms.start + (unsigned) sOpenNetRooms.fetched;

                snprintf(page, sizeof(page), "Rooms %u to %u of %u", first, last, (unsigned) sOpenNetRooms.total);
                Text("open-net-page", page);
                if (sOpenNetRooms.start > 0) {
                    uint16_t previous = (sOpenNetRooms.start > COOP_OPENNET_ROOMS_MAX)
                                            ? (uint16_t) (sOpenNetRooms.start - COOP_OPENNET_ROOMS_MAX)
                                            : 0;

                    if (Button("open-net-prev", "Previous rooms", !sOpenNetSearching)) {
                        StartOpenNetSearch(sOpenNetServer, previous);
                    }
                }
                if (sOpenNetRooms.more) {
                    uint16_t next = (uint16_t) (sOpenNetRooms.start +
                                                ((sOpenNetRooms.fetched > 0) ? sOpenNetRooms.fetched
                                                                             : COOP_OPENNET_ROOMS_MAX));

                    if (sOpenNetRooms.start > 0) {
                        ImGui::SameLine();
                    }
                    if (Button("open-net-next", "Next rooms", !sOpenNetSearching)) {
                        StartOpenNetSearch(sOpenNetServer, next);
                    }
                }
            }
        }
    }
    Text("open-net-hint", "Needs an open-net server with the room kit, started with -relay. The game's own handshake "
                          "and checks still apply. Public rooms have no password.");
}

// The Steam tab (WP-26): host or join by Steam ID, with no port forwarding and no relay server. Your own Steam name
// shows; when Steam is not ready the line says why. Check Steam and Host on Steam share one row, and Host's Steam ID
// and Join with Steam ID share another, like the relay controls, so every Steam control stays inside the window's
// default size (420 x 700).
void DrawSteam(const CoopMenuView& view) {
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float rowWidth = ImGui::GetContentRegionAvail().x;
    const float checkWidth = ButtonWidth("Check Steam");
    const float hostWidth = ButtonWidth("Host on Steam");
    const float joinWidth = ButtonWidth("Join with Steam ID");
    float used;

    UIWidgets::PaddedSeparator();
    used = 0.0f;
    RowBefore(used, rowWidth, spacing, checkWidth, true);
    if (ButtonSized("steam-check", "Check Steam", view.steamSupport, checkWidth)) {
        CoopMenu_CheckSteam(&sMenu);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Asks Steam whether it is running and logged in, and shows your Steam name. Steam is needed "
                          "to host or join over Steam.");
    }
    if (!view.steamSupport) {
        Text("steam-status", view.steamText);
        return;
    }
    RowBefore(used, rowWidth, spacing, hostWidth, false);
    if (ButtonSized("host-steam", "Host on Steam", true, hostWidth)) {
        sCopyMessage[0] = '\0';
        CoopMenu_SetName(&sMenu, sName);
        CoopMenu_HostSteam(&sMenu);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Hosts on Steam. The window then shows your Steam name, and Invite friends opens the Steam "
                          "invite window.");
    }
    if (view.steamText[0] != '\0') {
        Text("steam-status", view.steamText);
    }
    // The same row layout as the room code above: the label, the field, then the button.
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Host's Steam ID");
    ImGui::SameLine();
    {
        const float fieldWidth = ImGui::GetContentRegionAvail().x - joinWidth - spacing;

        ImGui::SetNextItemWidth((fieldWidth > 80.0f) ? fieldWidth : 80.0f);
    }
    ImGui::InputText("##steam-host-id", sSteamHostId, sizeof(sSteamHostId),
                     ImGuiInputTextFlags_CharsDecimal | ImGuiInputTextFlags_AutoSelectAll);
    CoopMenuDriver_Item("steam-host-id", "Host's Steam ID", true);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("The 17-digit Steam ID of the player who hosts. They can copy it with Copy Steam ID in their "
                          "Co-op window after Host on Steam. Friends on Steam can also join from their friends list.");
    }
    ImGui::SameLine();
    if (ButtonSized("join-steam", "Join with Steam ID", true, joinWidth)) {
        sCopyMessage[0] = '\0';
        CoopMenu_SetName(&sMenu, sName);
        CoopMenu_JoinSteam(&sMenu, sSteamHostId, SDL_GetTicks());
    }
    // Steam friends list (follow-up item 2): online state, Invite and Join.
    if (view.serverMode) {
        UIWidgets::PaddedSeparator();
        ImGui::TextUnformatted("Steam friends");
        if (Button("steam-refresh-friends", "Refresh friends")) {
            CoopMenu_RefreshSteamFriends(&sMenu);
        }
        if (view.steamFriendCount <= 0) {
            Text("steam-friends-none", "No Steam friends are shown now. Check Steam first, or open Steam to load the "
                                       "friends list.");
        }
        for (int32_t i = 0; i < view.steamFriendCount; i++) {
            const CoopMenuSteamFriend& f = view.steamFriendList[i];
            char line[192];
            char rowId[40];
            char inviteId[48];
            char joinId[48];
            const bool canInvite = (view.phase == COOP_MENU_HOSTING) &&
                                   (view.steam || (view.openNet && view.openNetPublic));
            const bool canJoin = f.online && f.hosting && (view.phase == COOP_MENU_IDLE);

            snprintf(line, sizeof(line), "%s - %s", f.name[0] != '\0' ? f.name : f.id,
                     !f.online ? "offline"
                               : f.hostingOpenNet ? "hosting an Open Net room"
                                                  : f.hosting ? "hosting a game"
                                                              : "online");
            snprintf(rowId, sizeof(rowId), "steam-friend-%d", (int) i);
            Text(rowId, line);
            ImGui::SameLine();
            snprintf(inviteId, sizeof(inviteId), "steam-friend-invite-%d", (int) i);
            if (ButtonSized(inviteId, "Invite", canInvite, ButtonWidth("Invite"))) {
                CoopMenu_InviteSteamFriend(&sMenu, i);
            }
            ImGui::SameLine();
            snprintf(joinId, sizeof(joinId), "steam-friend-join-%d", (int) i);
            if (ButtonSized(joinId, "Join", canJoin, ButtonWidth("Join"))) {
                sCopyMessage[0] = '\0';
                CoopMenu_SetName(&sMenu, sName);
                CoopMenu_JoinSteamFriend(&sMenu, i, SDL_GetTicks());
            }
        }
    }
}

// The mode choices of the host's lobby and the split screen section (modes.h). Each entry is a widget of its own for
// menu_test.py, which clicks with the mouse.
int32_t DrawModeCombo(const char* id, int32_t current, float width) {
    char hidden[48];
    int32_t picked = current;

    snprintf(hidden, sizeof(hidden), "##%s", id);
    ImGui::SetNextItemWidth(width);
    const bool open = ImGui::BeginCombo(hidden, CoopMenuGame_ModeName(current));
    CoopMenuDriver_Item(id, CoopMenuGame_ModeName(current), true);
    if (open) {
        for (int32_t i = 0; i < CoopMenuGame_ModeCount(); i++) {
            char itemId[48];

            snprintf(itemId, sizeof(itemId), "%s-%d", id, (int) i);
            if (ImGui::Selectable(CoopMenuGame_ModeName(i), i == current)) {
                picked = i;
            }
            CoopMenuDriver_Item(itemId, CoopMenuGame_ModeName(i), true);
        }
        ImGui::EndCombo();
    }
    return picked;
}

// The level choices of the host's start dropdown (#211) and the split screen section (WP-13). Each entry is a widget of
// its own for menu_test.py, which clicks with the mouse.
void DrawStartLevelCombo(float width) {
    const int32_t current = CoopMenuGame_StartLevelIndex();

    ImGui::SetNextItemWidth(width);
    const bool open = ImGui::BeginCombo("##start-level", CoopMenuGame_StartLevelName(current));
    CoopMenuDriver_Item("start-level", CoopMenuGame_StartLevelName(current), true);
    if (open) {
        for (int32_t i = 0; i < CoopMenuGame_StartLevelCount(); i++) {
            char id[32];

            snprintf(id, sizeof(id), "start-level-%d", (int) i);
            if (ImGui::Selectable(CoopMenuGame_StartLevelName(i), i == current)) {
                CoopMenuGame_SetStartLevel(i);
                CVarSetInteger(kSplitLevelCvar, i);
                SaveCvars();
            }
            CoopMenuDriver_Item(id, CoopMenuGame_StartLevelName(i), true);
        }
        ImGui::EndCombo();
    }
}

// Local split screen (WP-13): player 2's wingman; player 1 is Fox. Each entry is a widget for menu_test.py.
const char* const sSplitWingmanNames[] = { "Falco", "Slippy", "Peppy" };
const uint8_t sSplitWingmanCharacters[] = { COOP_CHARACTER_FALCO, COOP_CHARACTER_SLIPPY, COOP_CHARACTER_PEPPY };

void DrawSplitWingmanCombo(float width) {
    const char* const current = sSplitWingmanNames[sSplitWingman];

    ImGui::SetNextItemWidth(width);
    const bool open = ImGui::BeginCombo("##split-wingman", current);
    CoopMenuDriver_Item("split-wingman", current, true);
    if (open) {
        for (int i = 0; i < (int) (sizeof(sSplitWingmanNames) / sizeof(sSplitWingmanNames[0])); i++) {
            char id[32];

            snprintf(id, sizeof(id), "split-wingman-%d", i);
            if (ImGui::Selectable(sSplitWingmanNames[i], i == sSplitWingman)) {
                sSplitWingman = i;
                CVarSetInteger(kSplitWingmanCvar, i);
                SaveCvars();
            }
            CoopMenuDriver_Item(id, sSplitWingmanNames[i], true);
        }
        ImGui::EndCombo();
    }
}

// Follow-up item 5: optional private room join code, shown on the host and join tabs.
void DrawJoinCodeField() {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Join code");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::InputTextWithHint("##join-code", "Optional private code", sJoinCode, sizeof(sJoinCode),
                                 ImGuiInputTextFlags_AutoSelectAll | ImGuiInputTextFlags_CharsUppercase)) {
        CoopMenu_SetJoinCode(&sMenu, sJoinCode);
    }
    CoopMenuDriver_Item("join-code", "Join code", true);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Optional private room code, 1 to 8 letters or digits. The host sets it before hosting; a "
                          "joining player types the same code. Leave it empty for an open room.");
    }
}

// One local seat's ship color scheme in the lobby: the presets in one dropdown, each entry a widget for menu_test.py.
void DrawShipCombo(const char* id, const char* label, int local, int32_t current) {
    char hidden[32];

    snprintf(hidden, sizeof(hidden), "##%s", id);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    ImGui::SameLine();
    DrawShipPreview((uint8_t) current, 2.0f);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1.0f);
    const bool open = ImGui::BeginCombo(hidden, CoopShipColor_Name((uint8_t) current));
    CoopMenuDriver_Item(id, CoopShipColor_Name((uint8_t) current), true);
    if (open) {
        for (int32_t i = 0; i < COOP_SHIP_SCHEME_COUNT; i++) {
            char itemId[48];
            const char* name = CoopShipColor_Name((uint8_t) i);

            if (local == 0) {
                snprintf(itemId, sizeof(itemId), "ship-color-%d", (int) i);
            } else {
                snprintf(itemId, sizeof(itemId), "ship-color2-%d", (int) i);
            }
            if (ImGui::Selectable(name, i == current)) {
                CoopMenu_SetSeatShip(&sMenu, local, (uint8_t) i);
            }
            CoopMenuDriver_Item(itemId, name, true);
        }
        ImGui::EndCombo();
    }
}

// Follow-up item 11: this player's ship color scheme, and the second local seat's for a split-screen pair.
void DrawShipScheme(const CoopMenuView& view) {
    const int32_t current = (view.shipScheme < COOP_SHIP_SCHEME_COUNT) ? view.shipScheme : COOP_SHIP_SCHEME_DEFAULT;

    UIWidgets::PaddedSeparator();
    DrawShipCombo("ship-color", "Ship color", 0, current);
    if (view.showChoices2) {
        const int32_t current2 = (view.shipScheme2 < COOP_SHIP_SCHEME_COUNT) ? view.shipScheme2 : COOP_SHIP_SCHEME_DEFAULT;

        DrawShipCombo("ship-color2", "2nd player ship color", 1, current2);
    }
}

// The choices of the split section: the mode, then the level (Campaign only) and wingman on one row so the section fits
// the window without scrolling.
void DrawSplitControls() {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Mode");
    ImGui::SameLine();
    const int32_t picked = DrawModeCombo("split-mode", sSplitMode, -1.0f);

    if (picked != sSplitMode) {
        sSplitMode = picked;
    }
    if (sSplitMode == COOP_MODE_CAMPAIGN) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Start at");
        ImGui::SameLine();
        DrawStartLevelCombo(140.0f);
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Wingman");
        ImGui::SameLine();
        DrawSplitWingmanCombo(-1.0f);
    } else {
        Text("split-mode-note", CoopMenuGame_ModeDescription(sSplitMode));
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Wingman");
        ImGui::SameLine();
        DrawSplitWingmanCombo(-1.0f);
    }
}

// The idle Co-op window is a row of tabs, so each way to play and each setting has room. The status and version lines
// above the tabs and the message below them stay on screen on every tab. Each tab button is a widget of its own for
// menu_test.py.
void DrawTabs() {
    static const struct {
        Tab tab;
        const char* id;
        const char* label;
    } kTabs[] = {
        { Tab::Play, "tab-play", "Play" },
        { Tab::Steam, "tab-steam", "Steam" },
        { Tab::Relay, "tab-relay", "Relay" },
        { Tab::OpenNet, "tab-open-net", "Open Net" },
        { Tab::Split, "tab-split", "Split" },
        { Tab::Results, "tab-results", "Results" },
        { Tab::Settings, "tab-settings", "Settings" },
    };
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float rowWidth = ImGui::GetContentRegionAvail().x;
    const int count = (int) (sizeof(kTabs) / sizeof(kTabs[0]));
    const float available = rowWidth - spacing * (count - 1);
    float widths[8];
    float total = 0.0f;

    // Each tab fits its label; what is left over is shared, so a long word is never clipped.
    for (int i = 0; i < count; i++) {
        widths[i] = ImGui::CalcTextSize(kTabs[i].label).x + ImGui::GetStyle().FramePadding.x * 2.0f;
        total += widths[i];
    }
    for (int i = 0; i < count; i++) {
        widths[i] = (available < total) ? widths[i] * available / total : widths[i] + (available - total) / count;
    }
    for (int i = 0; i < count; i++) {
        char text[64];

        if (i > 0) {
            ImGui::SameLine();
        }
        snprintf(text, sizeof(text), "%s###%s", kTabs[i].label, kTabs[i].id);
        if (UIWidgets::Button(text,
                              { .color = (sTab == kTabs[i].tab) ? SpaceTheme::ArwingBlueBright : SpaceTheme::PanelNavyLight,
                                .size = ImVec2(widths[i], 0.0f) })) {
            sTab = kTabs[i].tab;
        }
        CoopMenuDriver_Item(kTabs[i].id, kTabs[i].label, true);
    }
}

// The default tab: host or join a game by address and port.
void DrawPlay(const CoopMenuView& view) {
    UIWidgets::PaddedSeparator();
    DrawJoinCodeField();
    UIWidgets::PaddedSeparator();
    ImGui::TextUnformatted("Host a game");
    DrawField("port", "Port", sPort, sizeof(sPort), ImGuiInputTextFlags_CharsDecimal);
    if (Button("host", "Host a game")) {
        CoopMenu_SetName(&sMenu, sName);
        if (CoopMenu_Host(&sMenu, sPort)) {
            RememberServer(nullptr, sMenu.port);
        }
    }
    UIWidgets::PaddedSeparator();
    ImGui::TextUnformatted("Join a game");
    DrawField("address", "Host's address", sAddress, sizeof(sAddress), ImGuiInputTextFlags_None);
    {
        bool split = view.splitJoin;

        UIWidgets::PushStyleCheckbox();
        if (ImGui::Checkbox("Join as a local split-screen pair###split-join", &split)) {
            CoopMenu_SetSplitJoin(&sMenu, split);
        }
        UIWidgets::PopStyleCheckbox();
        CoopMenuDriver_Item("split-join", "Join as a local split-screen pair", true);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Two players on this PC join as one client and take two player slots and two wingmen.");
        }
    }
    {
        bool spectator = view.spectatorJoin;

        UIWidgets::PushStyleCheckbox();
        if (ImGui::Checkbox("Join as spectator###spectator-join", &spectator)) {
            CoopMenu_SetSpectatorJoin(&sMenu, spectator);
        }
        UIWidgets::PopStyleCheckbox();
        CoopMenuDriver_Item("spectator-join", "Join as spectator", true);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Watch the session live without taking a player slot. You receive the host's game but send no "
                              "input. You can join after the level has started.");
        }
    }
    if (Button("join", "Join a game")) {
        CoopMenu_SetName(&sMenu, sName);
        if (CoopMenu_Join(&sMenu, sAddress, sPort, SDL_GetTicks())) {
            RememberServer(sMenu.address, sMenu.port);
        }
    }
    Text("play-hint", "Your name, picture and voice chat are in the Settings tab.");
}

// Local split screen (WP-13): two players on one PC. The heading and its button share a row.
void DrawSplit() {
    const float spacing = ImGui::GetStyle().ItemSpacing.x;

    if (CoopSplit_Online()) {
        UIWidgets::PaddedSeparator();
        ImGui::TextUnformatted("Local split screen (2 players)");
        Text("split-online", "This split-screen pair is in an online session.");
        if (CoopSplitPads_Status()[0] != '\0') {
            Text("split-pads", CoopSplitPads_Status());
        }
        DrawSplitControls();
        return;
    }
    const float rowWidth = ImGui::GetContentRegionAvail().x;
    const char* splitLabel = CoopSplit_Active() ? "Stop split screen" : "Start split screen";

    if (!CoopSplit_Active() && sSplitSeenActive) {
        sSplitMode = COOP_MODE_CAMPAIGN; // a split run that ended goes back to Campaign
    }
    sSplitSeenActive = CoopSplit_Active();
    // The wider label sizes the button, so neither label is cut off.
    const float splitWidth = ImMax(ButtonWidth("Start split screen"), ButtonWidth("Stop split screen"));
    float used = ImGui::CalcTextSize("Local split screen (2 players)").x;

    UIWidgets::PaddedSeparator();
    ImGui::TextUnformatted("Local split screen (2 players)");
    RowBefore(used, rowWidth, spacing, splitWidth, false);
    if (ButtonSized("split-toggle", splitLabel, true, splitWidth)) {
        if (CoopSplit_Active()) {
            CoopSplit_Stop();
            sSplitMode = COOP_MODE_CAMPAIGN;
        } else {
            CVarSetInteger(kSplitLevelCvar, CoopMenuGame_StartLevelIndex());
            CVarSetInteger(kSplitWingmanCvar, sSplitWingman);
            SaveCvars();
            CoopSplit_Start(sSplitMode, CoopMenuGame_StartLevelId(), sSplitWingmanCharacters[sSplitWingman]);
        }
    }
    Text("split-note", "One PC, two pads. Player 1 is Fox. Gamepads can be plugged in at any time.");
    if (CoopSplitPads_Status()[0] != '\0') {
        Text("split-pads", CoopSplitPads_Status());
    }
    DrawSplitControls();
}

// Follow-up item 6: the co-op results and ranking screen, from the separate co-op ranking file (save.h).
void DrawResults() {
    uint8_t rows[COOP_SAVE_RANKS][COOP_SAVE_RANK_ROW_SIZE];
    const int32_t count = CoopSave_CoopRanks(rows);

    UIWidgets::PaddedSeparator();
    Text("results-title", "Co-op rankings");
    if (count <= 0) {
        Text("results-empty", "No co-op records yet. Finish a level in a session and the record shows here.");
        return;
    }
    for (int32_t i = 0; i < count; i++) {
        char line[COOP_MENU_LINE_SIZE];
        char text[COOP_MENU_LINE_SIZE + 16];
        char id[24];

        if (!CoopMenu_RankLine(rows[i], line, sizeof(line))) {
            continue;
        }
        snprintf(id, sizeof(id), "result-%d", (int) i + 1);
        snprintf(text, sizeof(text), "%d. %s", (int) i + 1, line);
        Text(id, text);
    }
}

// Your name, picture, voice chat and the game's updates.
void DrawSettings() {
    UIWidgets::PaddedSeparator();
    DrawName();
    UIWidgets::PaddedSeparator();
    DrawPicture();
    UIWidgets::PaddedSeparator();
    DrawPicture2();
    DrawMouseAim();
    DrawVoice();
    UIWidgets::PaddedSeparator();
    DrawUpdates();
}

void DrawPlayers(const CoopMenuView& view) {
    static const char* const ids[COOP_SESSION_PLAYERS] = { "player1", "player2", "player3", "player4" };
    const CoopSessionAvatars* avatars = (sMenu.session != NULL) ? CoopSession_Avatars(sMenu.session) : nullptr;

    for (int i = 0; i < COOP_SESSION_PLAYERS; i++) {
        if (!view.players[i].present) {
            continue;
        }
        DrawShipSwatch(view.players[i].ship, 22.0f);
        ImGui::SameLine();
        if ((avatars != nullptr) && avatars->present[i]) {
            DrawRgbPreview(avatars->rgb[i], 22.0f);
            ImGui::SameLine();
        }
        {
            const bool self = (i == (int) view.self) ||
                              ((view.self2 < COOP_SESSION_PLAYERS) && (i == (int) view.self2));
            int32_t muteMask = (int32_t) CVarGetInteger("gCoopVoiceMute", 0);
            const bool muted = !self && ((muteMask & (1 << i)) != 0);
            char line[COOP_MENU_LINE_SIZE + 32];

            if (view.players[i].speaking) {
                snprintf(line, sizeof(line), "%s [SPEAKING]%s", view.players[i].text, muted ? " [MUTED]" : "");
            } else if (muted) {
                snprintf(line, sizeof(line), "%s [MUTED]", view.players[i].text);
            } else {
                snprintf(line, sizeof(line), "%s", view.players[i].text);
            }
            Text(ids[i], line);
            // Follow-up item 4: a quick mute toggle for each remote player in the player list.
            if (!self) {
                char muteId[40];

                snprintf(muteId, sizeof(muteId), "player-mute-%d", i);
                ImGui::SameLine();
                if (Button(muteId, muted ? "Unmute" : "Mute")) {
                    if (muted) {
                        muteMask &= ~(1 << i);
                    } else {
                        muteMask |= (1 << i);
                    }
                    CVarSetInteger("gCoopVoiceMute", muteMask);
                    SaveCvars();
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("Mute or unmute player %d in voice chat.", i + 1);
                }
            }
        }
        // Follow-up item 4: the host can remove a client from the room.
        if ((view.phase == COOP_MENU_HOSTING) && (i > 0)) {
            char removeId[40];

            snprintf(removeId, sizeof(removeId), "player-remove-%d", i);
            ImGui::SameLine();
            if (Button(removeId, "Remove")) {
                CoopMenu_RemovePlayer(&sMenu, i);
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Removes player %d from the room. In a level the level starts again for the others.",
                                  i + 1);
            }
        }
    }
}

// Host room controls (follow-up item 4): player limit, close/open the room, and late join (follow-up item 2).
void DrawHostRoom(const CoopMenuView& view) {
    uint8_t maxPlayers = ((view.maxPlayers >= COOP_SESSION_MIN_PLAYERS) &&
                          (view.maxPlayers <= COOP_SESSION_PLAYERS))
                             ? view.maxPlayers
                             : (uint8_t) COOP_SESSION_PLAYERS;
    char countLabel[32];

    UIWidgets::PaddedSeparator();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Room");
    ImGui::SameLine();
    snprintf(countLabel, sizeof(countLabel), "%u players", (unsigned) maxPlayers);
    ImGui::SetNextItemWidth(110.0f);
    if (ImGui::BeginCombo("##max-players", countLabel)) {
        for (int p = COOP_SESSION_MIN_PLAYERS; p <= COOP_SESSION_PLAYERS; p++) {
            char label[32];
            char id[32];

            snprintf(label, sizeof(label), "%d players", p);
            snprintf(id, sizeof(id), "max-players-%d", p);
            if (ImGui::Selectable(label, p == (int) maxPlayers)) {
                CoopMenu_SetMaxPlayers(&sMenu, (uint8_t) p);
            }
            CoopMenuDriver_Item(id, label, true);
        }
        ImGui::EndCombo();
    }
    CoopMenuDriver_Item("max-players", countLabel, true);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("How many players can be in this room, you included. New players are refused when it is full.");
    }
    ImGui::SameLine();
    if (Button("room-open-toggle", view.roomClosed ? "Open room" : "Close room")) {
        CoopMenu_SetRoomClosed(&sMenu, !view.roomClosed);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("A closed room refuses new players. Players in it stay, and a player who was in it can still "
                          "come back.");
    }
    {
        bool late = view.lateJoin;

        UIWidgets::PushStyleCheckbox();
        if (ImGui::Checkbox("Allow late join###late-join", &late)) {
            CoopMenu_SetLateJoin(&sMenu, late);
        }
        UIWidgets::PopStyleCheckbox();
        CoopMenuDriver_Item("late-join", "Allow late join", true);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("A new player can join after the level has started. The level then starts again for "
                              "everyone.");
        }
    }
    {
        bool readyCheck = view.readyCheck;

        UIWidgets::PushStyleCheckbox();
        if (ImGui::Checkbox("Require ready check###ready-check", &readyCheck)) {
            CoopMenu_SetReadyCheck(&sMenu, readyCheck);
            CVarSetInteger(kReadyCheckCvar, readyCheck ? 1 : 0);
            SaveCvars();
        }
        UIWidgets::PopStyleCheckbox();
        CoopMenuDriver_Item("ready-check", "Require ready check", true);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Every player has to mark Ready before the host can start the level.");
        }
    }
}

void DrawChoices(const CoopMenuView& view) {
    static const char* const ids[COOP_MENU_CHOICES] = { "pick-falco", "pick-slippy", "pick-peppy" };
    static const char* const ids2[COOP_MENU_CHOICES] = { "pick2-falco", "pick2-slippy", "pick2-peppy" };

    UIWidgets::PaddedSeparator();
    ImGui::TextUnformatted(view.showChoices2 ? "First local player's character" : "Your character");
    for (int i = 0; i < COOP_MENU_CHOICES; i++) {
        if (Button(ids[i], view.choices[i].label, view.choices[i].enabled)) {
            CoopMenu_PickSeat(&sMenu, 0, view.choices[i].character);
        }
    }
    if (view.showChoices2) {
        UIWidgets::PaddedSeparator();
        ImGui::TextUnformatted("Second local player's character");
        for (int i = 0; i < COOP_MENU_CHOICES; i++) {
            if (Button(ids2[i], view.choices2[i].label, view.choices2[i].enabled)) {
                CoopMenu_PickSeat(&sMenu, 1, view.choices2[i].character);
            }
        }
    }
    if (Button("random-pick", "Random pick", view.canRandomPick)) {
        CoopMenu_RandomPick(&sMenu);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Chooses a random free wingman for every local player who has not chosen yet.");
    }
    {
        bool ready = view.selfReady;

        UIWidgets::PushStyleCheckbox();
        if (ImGui::Checkbox("Ready###ready", &ready)) {
            CoopMenu_SetReady(&sMenu, ready);
        }
        UIWidgets::PopStyleCheckbox();
        CoopMenuDriver_Item("ready", "Ready", true);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Tells the host this game is ready. Both seats of a split-screen pair are ready together.");
        }
    }
}

// The host's dropdown (#211).
void DrawStartLevel() {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Start at");
    ImGui::SameLine();
    DrawStartLevelCombo(-1.0f);
}

// Below the players and the characters, above Leave.
void DrawLevelStart(const CoopMenuView& view) {
    if (view.showStart) {
        UIWidgets::PaddedSeparator();
        if (view.canRandomPick) {
            if (Button("random-pick-host", "Random pick for unpicked players", true)) {
                CoopMenu_RandomPick(&sMenu);
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Chooses a random free wingman for every client that has not chosen yet.");
            }
        }
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Mode");
        ImGui::SameLine();
        const int32_t picked = DrawModeCombo("mode", CoopMenuGame_Mode(), -1.0f);

        if (picked != CoopMenuGame_Mode()) {
            CoopMenuGame_SetMode(picked);
        }
        if (CoopMenuGame_Mode() == COOP_MODE_CAMPAIGN) {
            DrawStartLevel();
        } else {
            Text("mode-note", CoopMenuGame_ModeDescription(CoopMenuGame_Mode()));
        }
        // Follow-up item 10: the host picks the original balance or co-op balance for the level.
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Balance");
        ImGui::SameLine();
        {
            const bool coop = view.balanceCoop;
            const bool open = ImGui::BeginCombo("##balance", coop ? "Co-op balance" : "Original");

            CoopMenuDriver_Item("balance", coop ? "Co-op balance" : "Original", true);
            if (open) {
                if (ImGui::Selectable("Original", !coop)) {
                    CoopMenu_SetBalance(&sMenu, false);
                }
                CoopMenuDriver_Item("balance-0", "Original", true);
                if (ImGui::Selectable("Co-op balance", coop)) {
                    CoopMenu_SetBalance(&sMenu, true);
                }
                CoopMenuDriver_Item("balance-1", "Co-op balance", true);
                ImGui::EndCombo();
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Original keeps the game's own enemy health and medal targets. Co-op balance scales "
                                  "enemy and boss health and medal hit targets with the players: 2 players 1.5x, "
                                  "3 players 2x, 4 players 2.5x.");
            }
        }
        if (Button("start", view.startLabel, view.canStart)) {
            CoopMenu_Start(&sMenu);
        }
    }
    if (view.level[0] != '\0') {
        UIWidgets::PaddedSeparator();
        Text("level", view.level);
    }
}

void MenuWindow::DrawElement() {
    // Space backdrop behind the controls: stars, nebula, a planet arc and a faint Arwing mark. It does not move widgets.
    const ImVec2 windowPos = ImGui::GetWindowPos();
    const ImVec2 windowSize = ImGui::GetWindowSize();
    const float titleHeight = ImGui::GetFrameHeight();
    SpaceTheme::DrawWindowBackdrop(ImGui::GetWindowDrawList(), ImVec2(windowPos.x + 1.0f, windowPos.y + titleHeight),
                                   ImVec2(windowPos.x + windowSize.x - 1.0f, windowPos.y + windowSize.y - 1.0f),
                                   static_cast<float>(ImGui::GetTime()));

    CoopMenuView view;

    CoopMenu_View(&sMenu, &view);
    const bool inSession = view.phase != COOP_MENU_IDLE;

    if (!inSession) {
        sChatInput[0] = '\0';
    }

    sUpdateCenter.SetSessionActive(inSession);
    Text("status", view.status);
    DrawVersionLine();
    if (inSession) {
        const CoopUpdate::Status update = sUpdateCenter.GetStatus();
        const bool updateBlocked = update.state == CoopUpdate::State::UpdateAvailable ||
                                   update.state == CoopUpdate::State::ReadyToInstall ||
                                   update.state == CoopUpdate::State::Checking ||
                                   update.state == CoopUpdate::State::Downloading ||
                                   update.state == CoopUpdate::State::Verifying ||
                                   update.state == CoopUpdate::State::Extracting ||
                                   (update.state == CoopUpdate::State::Error && !update.latestTag.empty());
        if (updateBlocked) {
            Text("update-session-note", "Updates are off while in a Co-op session. Leave the session first.");
        }
    }
    if (view.joinCode[0] != '\0') {
        char codeLine[48];

        snprintf(codeLine, sizeof(codeLine), "Join code: %s", view.joinCode);
        Text("join-code-active", codeLine);
    }
    if ((view.relay || view.openNet) && view.room[0] != '\0') {
        char line[64];

        snprintf(line, sizeof(line), "Room code: %s", view.room);
        Text("room", line);
        if (Button("copy-room-code", "Copy room code")) {
            CopyText(view.room, "Room code");
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Copies the room code to the clipboard.");
        }
        if (Button("copy-invite", "Copy invite")) {
            CopyText(view.invite, "Invite");
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(view.openNet ? "Copies a ready message with the room code and the Open Net server address."
                                           : "Copies a ready message with the room code and the relay server address.");
        }
        if (view.openNet && view.openNetPublic && view.phase == COOP_MENU_HOSTING && view.steamFriends) {
            ImGui::SameLine();
            if (Button("steam-invite", "Invite Steam friends")) {
                CoopMenu_InviteSteam(&sMenu);
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Opens Steam's invite window. A friend who accepts joins this public Open Net room "
                                  "through Steam.");
            }
        }
        if (sCopyMessage[0] != '\0') {
            Text("copy-message", sCopyMessage);
        }
    } else if (view.steam && view.phase == COOP_MENU_HOSTING && view.steamId[0] != '\0') {
        char line[COOP_MENU_STEAM_NAME_SIZE + 32];

        snprintf(line, sizeof(line), "%s: %s", view.steamName[0] != '\0' ? "Your Steam name" : "Your Steam ID",
                 view.steamName[0] != '\0' ? view.steamName : view.steamId);
        Text("steam-id", line);
        if (Button("copy-steam-id", "Copy Steam ID")) {
            CopyText(view.steamId, "Steam ID");
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Copies your Steam ID to the clipboard. The other player types it as Host's Steam ID.");
        }
        ImGui::SameLine();
        if (Button("copy-invite", "Copy invite")) {
            CopyText(view.invite, "Invite");
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Copies a ready message with your Steam ID.");
        }
        if (view.steamFriends) {
            ImGui::SameLine();
            if (Button("steam-invite", "Invite friends")) {
                CoopMenu_InviteSteam(&sMenu);
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Opens the Steam invite window for this game. Friends who play see Join game in their "
                                  "friends list.");
            }
        }
        if (sCopyMessage[0] != '\0') {
            Text("copy-message", sCopyMessage);
        }
    } else if (sCopyMessage[0] != '\0') {
        sCopyMessage[0] = '\0';
    }
    if (!inSession) {
        if (view.canRehost) {
            char label[64];

            snprintf(label, sizeof(label), "Host room %s again", view.rehostRoom);
            if (Button("takeover-host", label)) {
                CoopMenu_TakeOverHost(&sMenu);
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Host migration: opens the last relay room on the same server so the players can join "
                                  "again. The host starts the level from its own save; the old session is not carried over.");
            }
        }
        DrawTabs();
        switch (sTab) {
            case Tab::Play:
                DrawPlay(view);
                break;
            case Tab::Steam:
                DrawSteam(view);
                break;
            case Tab::Relay:
                DrawRelay();
                break;
            case Tab::OpenNet:
                DrawOpenNet();
                break;
            case Tab::Split:
                DrawSplit();
                break;
            case Tab::Results:
                DrawResults();
                break;
            case Tab::Settings:
                DrawSettings();
                break;
        }
    } else {
        DrawPlayers(view);
        if (view.phase == COOP_MENU_HOSTING) {
            DrawHostRoom(view);
        }
        if (view.showChoices) {
            DrawChoices(view);
        }
        if (view.inLobby) {
            DrawShipScheme(view);
        }
        DrawLevelStart(view);
        DrawPicture();
        DrawVoice();
        DrawChat(view);
        UIWidgets::PaddedSeparator();
        if (Button("leave", view.phase == COOP_MENU_CONNECTING ? "Cancel" : "Leave")) {
            CoopMenu_Leave(&sMenu);
        }
    }
    if (view.message[0] != '\0') {
        UIWidgets::PaddedSeparator();
        Text("message", view.message);
    }
    // What the last session added to this game's own save (decision 0017), until the next session's level start.
    if ((view.phase == COOP_MENU_IDLE) && (CoopSave_KeptLine()[0] != '\0')) {
        UIWidgets::PaddedSeparator();
        Text("kept", CoopSave_KeptLine());
    }
    DrawUpdateModal(inSession);
}

} // namespace

namespace CoopUi {

void SetConnectLobby(const char* lobbyId) {
    snprintf(sConnectLobby, sizeof(sConnectLobby), "%s", lobbyId != nullptr ? lobbyId : "");
}

bool WindowVisible() {
    return (sWindow != nullptr) && sWindow->IsVisible();
}

void Setup() {
    CoopMenuDriver_Init();
    CoopLobbyRml_Setup();
    CoopLobbyRml_SetAction(CoopLobbyGame_ChooseRow);
    sUpdateModalRequested = false;
    sUpdateActionError[0] = '\0';
    sUpdateMessage[0] = '\0';
    sUpdateCenter.Init(CoopUpdate::InstallDir(), CoopIdentity_BuildId(), CoopIdentity_ReleaseTag());
    Ship::SetGuiPreNewFrameCallback(CoopMenuDriver_PreNewFrame);
    CoopMenu_Init(&sMenu, &kBackend);
#ifdef USE_STEAM_RELAY
    {
        int appId = CVarGetInteger(kSteamAppIdCvar, 0);

        CoopMenuSteam_SetAppId(appId > 0 ? (uint32_t) appId : 0);
    }
#endif
    if (sConnectLobby[0] != '\0') {
        CoopMenu_JoinSteamLobby(&sMenu, sConnectLobby);
    }
    snprintf(sPort, sizeof(sPort), "%d", COOP_MENU_DEFAULT_PORT);
    {
        uint16_t savedPort = 0;

        if (ParseSavedPort(CVarGetString(kLastPortCvar, ""), &savedPort)) {
            snprintf(sPort, sizeof(sPort), "%u", (unsigned) savedPort);
        }
        snprintf(sAddress, sizeof(sAddress), "%s", CVarGetString(kLastAddressCvar, ""));
    }
    snprintf(sRelayServer, sizeof(sRelayServer), "%s", CVarGetString(kRelayServerCvar, ""));
    snprintf(sOpenNetServer, sizeof(sOpenNetServer), "%s", CVarGetString(kOpenNetServerCvar, ""));
    sOpenNetRoom[0] = '\0';
    sOpenNetFriendInput[0] = '\0';
    sOpenNetSearched = false;
    {
        int level = CVarGetInteger(kSplitLevelCvar, 0);
        int wingman = CVarGetInteger(kSplitWingmanCvar, 0);

        CoopMenuGame_SetStartLevel(level);
        if ((wingman >= 0) && (wingman < (int) (sizeof(sSplitWingmanNames) / sizeof(sSplitWingmanNames[0])))) {
            sSplitWingman = wingman;
        }
    }
    sRoomCode[0] = '\0';
    sJoinCode[0] = '\0';
    CoopSession_CleanName(CVarGetString(kNameCvar, ""), sName);
    CoopSession_CleanName(CVarGetString(kName2Cvar, ""), sName2);
    CoopMenu_SetName(&sMenu, sName);
    CoopMenu_SetSeatName(&sMenu, 1, sName2);
    CoopMenu_SetReadyCheck(&sMenu, CVarGetInteger(kReadyCheckCvar, 1) != 0);
    CoopMenu_SetShip(&sMenu, COOP_SHIP_SCHEME_DEFAULT);
    CoopMenu_SetSeatShip(&sMenu, 1, COOP_SHIP_SCHEME_DEFAULT);
    snprintf(sPicturePath, sizeof(sPicturePath), "%s", CVarGetString(kPictureCvar, ""));
    if (sPicturePath[0] != '\0') {
        char err[192];

        if (CoopAvatar_LoadFile(sPicturePath, sAvatar, err, sizeof(err))) {
            sHasAvatar = true;
            CoopMenu_SetAvatar(&sMenu, sAvatar);
        } else {
            snprintf(sPictureMessage, sizeof(sPictureMessage), "%s", err);
        }
    }
    snprintf(sPicturePath2, sizeof(sPicturePath2), "%s", CVarGetString(kPicture2Cvar, ""));
    if (sPicturePath2[0] != '\0') {
        char err[192];

        if (CoopAvatar_LoadFile(sPicturePath2, sAvatar2, err, sizeof(err))) {
            sHasAvatar2 = true;
            CoopMenu_SetSeatAvatar(&sMenu, 1, sAvatar2);
        } else {
            snprintf(sPictureMessage2, sizeof(sPictureMessage2), "%s", err);
        }
    }
    sWindow = std::make_shared<MenuWindow>(kWindowCvar, "Co-op", ImVec2(420.0f, 700.0f));
    Ship::Context::GetInstance()->GetWindow()->GetGui()->AddGuiWindow(sWindow);
}

void Listen() {
    CoopMenuGame_Listen(&sMenu);
}

void DrawMenuEntry() {
    bool open = UIWidgets::BeginMenu("Co-op");

    CoopMenuDriver_Item("menu", "Co-op", true);
    if (open) {
        // An open popup blocks the mouse in every other window, so the new window's first click would be lost.
        if (UIWidgets::WindowButton("Co-op window", kWindowCvar, sWindow,
                                    { .size = ImVec2(kMenuButtonWidth, 0.0f),
                                      .tooltip = "Host a game, join one and choose your character" })) {
            ImGui::CloseCurrentPopup();
        }
        CoopMenuDriver_Item("open", "Co-op window", true);
        ImGui::EndMenu();
    }
}

void Destroy() {
    CoopMenu_Leave(&sMenu);
    CoopLobbyRml_Shutdown();
    sUpdateCenter.Shutdown();
    sUpdateModalRequested = false;
    StopRelayCheck();
    sCopyMessage[0] = '\0';
    sUpdateMessage[0] = '\0';
    sChatInput[0] = '\0';
    CoopVoice_Shutdown();
    SetGameInputBlocks(false, false);
#if COOP_FILE_DIALOG
    if (sPictureDialog != nullptr) {
        sPictureDialog->kill();
        sPictureDialog.reset();
    }
#endif
    Ship::SetGuiPreNewFrameCallback(nullptr);
    sWindow = nullptr;
}

} // namespace CoopUi

extern "C" bool CoopUi_WindowOrTyping(void) {
    if (CoopUi::WindowVisible()) {
        return true;
    }
    return (ImGui::GetCurrentContext() != nullptr) && ImGui::GetIO().WantTextInput;
}

#else

namespace CoopUi {

void SetConnectLobby(const char* lobbyId) {
    (void) lobbyId;
}

void Setup() {
}

void Listen() {
}

void DrawMenuEntry() {
}

bool WindowVisible() {
    return false;
}

void Destroy() {
}

} // namespace CoopUi

extern "C" bool CoopUi_WindowOrTyping(void) {
    return false;
}

#endif
