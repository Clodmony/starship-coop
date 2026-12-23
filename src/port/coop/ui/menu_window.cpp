// The co-op menu in ImGui, see menu_window.h.

#include "menu_window.h"

#ifdef USE_NETWORKING

#include <atomic>
#include <cctype>
#include <cmath>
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
#include "libultraship/src/controller/controldevice/controller/Controller.h"
#include "libultraship/src/window/Window.h"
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
#include "port/coop/game/rules.h"
#include "port/coop/game/save.h"
#include "port/coop/game/ship_color.h"
#include "port/coop/game/ship_model.h"
#include "port/coop/game/split.h" // COOP: local split screen controls (WP-13)
#include "port/coop/game/webcam.h"
#include "port/coop/net/account.h"
#include "port/coop/net/account_http.h"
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
// Game input block held while the Co-op window takes keyboard navigation or text (not the Input Editor's id).
constexpr int32_t kNavGameInputBlock = 0x434F4F50;
// The Settings tab's answer to Reset controller settings.
constexpr const char* kControlsMessage =
    "Controller settings reset: player 1 and player 2 use the default keyboard, mouse and gamepad controls, and "
    "Menubar Controller Navigation is off.";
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
const char* const kVoiceOutputCvar = "gCoopVoiceOutput";
const char* const kVoiceRadioCvar = "gCoopVoiceRadio";
// Webcam picture (webcam.h): the camera as the player's live picture, kept between sessions.
const char* const kWebcamCvar = "gCoopWebcam";
const char* const kWebcamDeviceCvar = "gCoopWebcamDevice";
const char* const kWebcamFpsCvar = "gCoopWebcamFps";
// Relay server address (host or host:port), kept between sessions.
const char* const kRelayServerCvar = "gCoopRelayServer";
// Open Net server address (host or host:port), kept between sessions.
const char* const kOpenNetServerCvar = "gCoopOpenNetServer";
// Saved Open Net friend names (comma separated, kept in the config) and the last public room search.
const char* const kOpenNetFriendsCvar = "gCoopOpenNetFriends";
// Steam app ID to run as, kept in the config; 0 (the default) lets Steam decide: Steam's own app when Steam starts the
// game, else 480 (Spacewar). A nonzero value runs as that app ID on every launch. See menu_steam.h.
const char* const kSteamAppIdCvar = "gCoopSteamAppId";
// Steam tab privacy: host a friends-only Steam lobby (in no lobby list), and the blocked players (comma separated
// Steam IDs, kept in the config): their public games are hidden and joining them is refused.
const char* const kSteamFriendsOnlyCvar = "gCoopSteamFriendsOnly";
const char* const kSteamBlockedCvar = "gCoopSteamBlocked";
// Last direct host address and port, kept between sessions so a player does not type them again.
const char* const kLastAddressCvar = "gCoopLastAddress";
const char* const kLastPortCvar = "gCoopLastPort";
// Last split screen level and wingman, kept between sessions so a player does not pick them again.
const char* const kSplitLevelCvar = "gCoopSplitLevel";
const char* const kSplitWingmanCvar = "gCoopSplitWingman";
// Saved room presets, one config string each (gCoopRoomPreset1 to gCoopRoomPreset4), and the last host setup.
const char* const kRoomPresetCvar = "gCoopRoomPreset%d";
const char* const kLastRoomCvar = "gCoopLastRoom";
const char* const kRestoreRoomCvar = "gCoopRestoreRoom";
// Remembered ship choice per local seat (colors and model), text of CoopMenu_SeatShipFormat.
const char* const kSeatShipCvar1 = "gCoopShip1";
const char* const kSeatShipCvar2 = "gCoopShip2";
// Saved player profiles (gCoopProfile1 to gCoopProfile4) and the preferred wingman asked for on join.
const char* const kProfileCvar = "gCoopProfile%d";
const char* const kPreferredPickCvar = "gCoopPreferredPick";
// Open Net player accounts (account.h): the account server typed in the Account box, the username and the sign-in
// token of the last good sign-in (kept in the config; cleared on sign-out or when the server no longer takes it).
const char* const kAccountServerCvar = "gCoopAccountServer";
const char* const kAccountUserCvar = "gCoopAccountUser";
const char* const kAccountTokenCvar = "gCoopAccountToken";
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
                                   CoopNetOpenNet_SearchPage,
#ifdef USE_STEAM_RELAY
                                   CoopMenuSteam_FindHost, CoopMenuSteam_Lobbies, CoopMenuSteam_LobbiesWatch
#else
                                   nullptr, nullptr, nullptr
#endif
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
// Host's Steam name (or Steam ID), kept between sessions so a player does not type it again. Never written to the
// config.
char sSteamHostName[COOP_MENU_STEAM_NAME_SIZE];
// Steam's +connect_lobby argument from the command line, "" if none.
char sConnectLobby[COOP_MENU_STEAM_LOBBY_SIZE];
char sName[COOP_NAME_MAX + 1];
char sName2[COOP_NAME_MAX + 1];
char sJoinCode[COOP_SESSION_JOIN_CODE_LEN + 1]; // follow-up item 5: private room join code, "" for open
char sChatInput[COOP_CHAT_TEXT_SIZE];
bool sChatFocusRequested; // Enter opens the window and puts the cursor in the chat field
bool sWindowFocusRequested; // the Co-op window takes keyboard and gamepad navigation when it opens
bool sNavFlagsOverridden; // the window turned keyboard navigation on and must turn it off
bool sNavHadKeyboard;
char sPicturePath[kPicturePathSize];
uint8_t sAvatar[COOP_AVATAR_BYTES];
bool sHasAvatar;
char sPicturePath2[kPicturePathSize];
uint8_t sAvatar2[COOP_AVATAR_BYTES];
bool sHasAvatar2;
char sPictureMessage2[192];
// Profile slots: name, both local seat names and pictures, ship colors, ship models and preferred wingman.
struct SavedProfile {
    bool used;
    char name[COOP_ROOM_PRESET_NAME];
    char playerName[COOP_NAME_MAX + 1];
    char playerName2[COOP_NAME_MAX + 1];
    char picture[kPicturePathSize];
    char picture2[kPicturePathSize];
    uint8_t scheme[2];
    uint8_t accent[2];
    uint8_t model[2];
    uint8_t custom[2][3];
    uint8_t accentCustom[2][3];
    uint8_t preferredPick;
    uint8_t preferredPick2;
};
SavedProfile sProfiles[COOP_ROOM_PRESET_COUNT];
int sProfileIndex;
char sProfileName[COOP_ROOM_PRESET_NAME];
char sProfileMessage[160];
uint8_t sPreferredPick;
// The Account box on the Open Net tab (account.h): the typed server address, username and password fields, the saved
// token to check at start, and the state machine with the one request in flight.
char sAccountServer[COOP_ACCOUNT_URL_MAX + 1];
char sAccountUser[COOP_ACCOUNT_USER_MAX + 1];
char sAccountPassword[COOP_ACCOUNT_PASS_MAX + 1];
char sAccountSavedToken[COOP_ACCOUNT_TOKEN_MAX + 1];
bool sAccountTriedRestore;
CoopAccountState sAccount;
CoopAccountRequest sAccountRequest;
// Shareable ship palette code (full color picker).
char sPaletteCode[COOP_SHIP_PALETTE_CODE_SIZE];
char sPaletteMessage[160];
bool sPaletteShareOpen;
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
bool sControlsReset; // the Settings tab shows the answer to Reset controller settings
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
void PollAccount();
void DrawJoinCodeField();

// Stops all game input while the player moves through the Co-op window with the keys or types in its field. A window
// that is only open stops nothing: in a level the gamepad always drives the game, whether the window is closed, open
// or docked, and on the title screen the lobby's test pad picks still reach the game.
void SetGameInputBlocks(bool navBlocked) {
    if (navBlocked == sNavGameInputBlocked) {
        return;
    }
    std::shared_ptr<Ship::Context> context = Ship::Context::GetInstance();
    std::shared_ptr<Ship::ControlDeck> deck = context ? context->GetControlDeck() : nullptr;

    if (deck == nullptr) {
        return;
    }
    if (navBlocked) {
        deck->BlockGameInput((int32_t) kNavGameInputBlock);
    } else {
        deck->UnblockGameInput((int32_t) kNavGameInputBlock);
    }
    sNavGameInputBlocked = navBlocked;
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
        PollAccount();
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
        // In a level the gamepad always drives the game (the ship, or both players in split screen): the Co-op window
        // and the F1 menu bar (Menubar Controller Navigation) never take the pad or block it there, so a player with
        // the window open, left open or docked, host or client, can fly with the pad. Outside a level the D-pad and A
        // on a pad move through the open Co-op window too, as Tab, Enter and the arrow keys do with it. The Gui owns
        // the gamepad navigation flag (Gui::UpdateGamepadNavigationFlag): the window only says whether it wants it.
        const bool level = (gGameState == GSTATE_PLAY);
        {
            std::shared_ptr<Ship::Context> context = Ship::Context::GetInstance();
            std::shared_ptr<Ship::Gui> gui =
                (context && context->GetWindow()) ? context->GetWindow()->GetGui() : nullptr;

            if (gui != nullptr) {
                gui->SetGamepadMenuNavSuspended(level);
                gui->SetCoopWindowPadNav(shown && !level);
            }
        }
        if (shown) {
            if (!sNavFlagsOverridden) {
                sNavHadKeyboard = (io.ConfigFlags & ImGuiConfigFlags_NavEnableKeyboard) != 0;
                sNavFlagsOverridden = true;
            }
            io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        } else if (sNavFlagsOverridden) {
            if (!sNavHadKeyboard) {
                io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
            }
            sNavFlagsOverridden = false;
        }
        // While the window owns the keyboard navigation, or a text field in it is active, all game input is blocked:
        // Tab and the arrows on the quick messages must not also steer and fire in a level. The gamepad is not
        // blocked there: with a level running it belongs to the game (see above).
        const bool navigating = shown && (io.NavVisible || io.WantTextInput);
        SetGameInputBlocks(navigating);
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

// Same look as Button, with tighter side padding so two buttons fit after a player's row text.
bool ButtonCompact(const char* id, const char* label, bool enabled = true) {
    char text[COOP_MENU_LINE_SIZE + 32];

    snprintf(text, sizeof(text), "%s###%s", label, id);
    ImGui::BeginDisabled(!enabled);
    UIWidgets::PushStyleButton();
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(5.0f, ImGui::GetStyle().FramePadding.y));
    bool pressed = ImGui::Button(text);
    ImGui::PopStyleVar();
    UIWidgets::PopStyleButton();
    ImGui::EndDisabled();
    CoopMenuDriver_Item(id, label, enabled);
    return pressed;
}

float ButtonCompactWidth(const char* label) {
    return ImGui::CalcTextSize(label).x + 10.0f + 2.0f;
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

// A text line in a player's ship color (rgb NULL keeps the window's text color). The driver still records the plain
// text, so menu_test.py reads the same line.
void TextColored(const char* id, const char* text, const uint8_t* rgb) {
    if (rgb != nullptr) {
        ImGui::TextColored(ImVec4((float) rgb[0] / 255.0f, (float) rgb[1] / 255.0f, (float) rgb[2] / 255.0f, 1.0f), "%s",
                           text);
    } else {
        ImGui::TextWrapped("%s", text);
    }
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
        CoopMenu_SetName(&sMenu, clean);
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

// Saved room presets: the host settings plus the game mode and start level. The window keeps them in the config.
struct SavedRoomPreset {
    CoopRoomPreset preset;
    int32_t mode;
    int32_t level;
};
SavedRoomPreset sRoomPresets[COOP_ROOM_PRESET_COUNT];
int sPresetIndex;
char sPresetName[COOP_ROOM_PRESET_NAME];
bool sPresetShareOpen;
char sPresetCode[COOP_ROOM_PRESET_CODE_SIZE];
char sPresetMessage[160];

// A name a player can type: printable, no separator, at most COOP_ROOM_PRESET_NAME - 1 characters. Empty becomes
// "Preset N".
void CleanPresetName(const char* text, int slot, char* out) {
    size_t n = 0;
    const char* at = (text != nullptr) ? text : "";

    while (*at == ' ') {
        at++;
    }
    while ((*at != '\0') && ((unsigned char) *at >= 32) && ((unsigned char) *at < 127) && (*at != '|') &&
           (n + 1 < COOP_ROOM_PRESET_NAME)) {
        out[n++] = *at++;
    }
    while ((n > 0) && (out[n - 1] == ' ')) {
        n--;
    }
    out[n] = '\0';
    if (n == 0) {
        snprintf(out, COOP_ROOM_PRESET_NAME, "Preset %d", slot + 1);
    }
}

// Reads one saved preset from the config. False for an empty or malformed value.
bool LoadRoomPreset(int slot) {
    char cvar[40];
    char value[256];
    char name[COOP_ROOM_PRESET_NAME] = "";
    int balance = 0;
    int shared = 1;
    int friendly = 0;
    int maxPlayers = COOP_SESSION_PLAYERS;
    int late = 1;
    int ready = 1;
    int mode = 0;
    int level = 0;
    int lives = COOP_RULES_LIVES_DEFAULT;
    int fields;

    snprintf(cvar, sizeof(cvar), kRoomPresetCvar, slot + 1);
    snprintf(value, sizeof(value), "%s", CVarGetString(cvar, ""));
    if (value[0] == '\0') {
        return false;
    }
    fields = sscanf(value, "%23[^|]|%d|%d|%d|%d|%d|%d|%d|%d|%d", name, &balance, &shared, &friendly, &maxPlayers, &late,
                    &ready, &mode, &level, &lives);
    if ((fields != 9) && (fields != 10)) {
        return false;
    }
    if ((maxPlayers < COOP_SESSION_MIN_PLAYERS) || (maxPlayers > COOP_SESSION_PLAYERS) || (mode < 0) ||
        (mode >= CoopMenuGame_ModeCount()) || (level < 0) || (level >= CoopMenuGame_StartLevelCount()) ||
        (friendly < COOP_RULES_FRIENDLY_FIRE_OFF) || (friendly > COOP_RULES_FRIENDLY_FIRE_FULL) ||
        (lives < COOP_RULES_LIVES_DEFAULT) || (lives > COOP_RULES_LIVES_MAX)) {
        return false;
    }
    memset(&sRoomPresets[slot], 0, sizeof(sRoomPresets[slot]));
    CleanPresetName(name, slot, sRoomPresets[slot].preset.name);
    sRoomPresets[slot].preset.used = true;
    sRoomPresets[slot].preset.balanceCoop = balance != 0;
    sRoomPresets[slot].preset.sharedLives = shared != 0;
    sRoomPresets[slot].preset.friendlyFire = (uint8_t) friendly;
    sRoomPresets[slot].preset.lives = (uint8_t) ((fields == 10) ? lives : COOP_RULES_LIVES_DEFAULT);
    sRoomPresets[slot].preset.maxPlayers = (uint8_t) maxPlayers;
    sRoomPresets[slot].preset.lateJoin = late != 0;
    sRoomPresets[slot].preset.readyCheck = ready != 0;
    sRoomPresets[slot].mode = mode;
    sRoomPresets[slot].level = level;
    return true;
}

void WriteRoomPresetSlot(int slot) {
    char cvar[40];
    char value[320];
    SavedRoomPreset& saved = sRoomPresets[slot];

    snprintf(value, sizeof(value), "%s|%d|%d|%d|%u|%d|%d|%d|%d|%d", saved.preset.name, saved.preset.balanceCoop ? 1 : 0,
             saved.preset.sharedLives ? 1 : 0, (int) saved.preset.friendlyFire, (unsigned) saved.preset.maxPlayers,
             saved.preset.lateJoin ? 1 : 0, saved.preset.readyCheck ? 1 : 0, (int) saved.mode, (int) saved.level,
             (int) saved.preset.lives);
    snprintf(cvar, sizeof(cvar), kRoomPresetCvar, slot + 1);
    CVarSetString(cvar, value);
    SaveCvars();
}

void SaveRoomPreset(int slot) {
    SavedRoomPreset& saved = sRoomPresets[slot];

    CoopMenu_PresetCapture(&sMenu, &saved.preset);
    CleanPresetName(sPresetName, slot, saved.preset.name);
    saved.preset.used = true;
    saved.mode = CoopMenuGame_Mode();
    saved.level = CoopMenuGame_StartLevelIndex();
    WriteRoomPresetSlot(slot);
    snprintf(sPresetName, sizeof(sPresetName), "%s", saved.preset.name);
    snprintf(sPresetMessage, sizeof(sPresetMessage), "Saved in slot %d.", slot + 1);
}

void ApplySavedRoomPreset(const SavedRoomPreset& saved, bool save) {
    if (!saved.preset.used || !CoopMenu_PresetApply(&sMenu, &saved.preset)) {
        return;
    }
    CoopMenuGame_SetMode(saved.mode);
    CoopMenuGame_SetStartLevel(saved.level);
    CVarSetInteger(kReadyCheckCvar, saved.preset.readyCheck ? 1 : 0);
    if (save) {
        SaveCvars();
    }
    snprintf(sPresetName, sizeof(sPresetName), "%s", saved.preset.name);
}

void LoadRoomPresetIntoMenu(int slot) {
    ApplySavedRoomPreset(sRoomPresets[slot], true);
}

// Keeps the host's current room settings and the next level selection for the option that restores them after a
// restart. Stored as the same readable code a player can copy and paste.
void RememberLastRoom(void) {
    CoopRoomPreset preset;
    char code[COOP_ROOM_PRESET_CODE_SIZE];

    CoopMenu_PresetCapture(&sMenu, &preset);
    preset.used = true;
    snprintf(preset.name, sizeof(preset.name), "Last room");
    if (CoopMenu_PresetFormat(&preset, CoopMenuGame_Mode(), CoopMenuGame_StartLevelIndex(), code, sizeof(code))) {
        CVarSetString(kLastRoomCvar, code);
        SaveCvars();
    }
}

void RestoreLastRoom(void) {
    char value[COOP_ROOM_PRESET_CODE_SIZE];
    char why[128];
    CoopRoomPreset preset;
    int32_t mode = 0;
    int32_t level = 0;
    SavedRoomPreset saved;

    if (CVarGetInteger(kRestoreRoomCvar, 1) == 0) {
        return;
    }
    snprintf(value, sizeof(value), "%s", CVarGetString(kLastRoomCvar, ""));
    if (!CoopMenu_PresetParse(value, &preset, &mode, &level, why, sizeof(why))) {
        return;
    }
    if ((mode < 0) || (mode >= CoopMenuGame_ModeCount()) || (level < 0) || (level >= CoopMenuGame_StartLevelCount())) {
        return;
    }
    memset(&saved, 0, sizeof(saved));
    saved.preset = preset;
    saved.mode = mode;
    saved.level = level;
    ApplySavedRoomPreset(saved, false);
}

void RenameRoomPreset(int slot) {
    SavedRoomPreset& saved = sRoomPresets[slot];

    if (!saved.preset.used) {
        snprintf(sPresetMessage, sizeof(sPresetMessage), "Choose a saved preset first.");
        return;
    }
    CleanPresetName(sPresetName, slot, saved.preset.name);
    snprintf(sPresetName, sizeof(sPresetName), "%s", saved.preset.name);
    WriteRoomPresetSlot(slot);
    snprintf(sPresetMessage, sizeof(sPresetMessage), "Renamed in slot %d.", slot + 1);
}

void DeleteRoomPreset(int slot) {
    char cvar[40];

    memset(&sRoomPresets[slot], 0, sizeof(sRoomPresets[slot]));
    snprintf(cvar, sizeof(cvar), kRoomPresetCvar, slot + 1);
    CVarSetString(cvar, "");
    SaveCvars();
    sPresetName[0] = '\0';
    snprintf(sPresetMessage, sizeof(sPresetMessage), "Deleted slot %d.", slot + 1);
}

void DuplicateRoomPreset(int slot) {
    const SavedRoomPreset& source = sRoomPresets[slot];
    char name[COOP_ROOM_PRESET_NAME];
    int dest = -1;

    if (!source.preset.used) {
        snprintf(sPresetMessage, sizeof(sPresetMessage), "Choose a saved preset first.");
        return;
    }
    for (int i = 0; i < COOP_ROOM_PRESET_COUNT; i++) {
        if (!sRoomPresets[i].preset.used) {
            dest = i;
            break;
        }
    }
    if (dest < 0) {
        snprintf(sPresetMessage, sizeof(sPresetMessage), "No empty preset slot. Delete one first.");
        return;
    }
    sRoomPresets[dest] = source;
    snprintf(name, sizeof(name), "%s copy", source.preset.name);
    CleanPresetName(name, dest, sRoomPresets[dest].preset.name);
    sRoomPresets[dest].preset.used = true;
    sPresetIndex = dest;
    snprintf(sPresetName, sizeof(sPresetName), "%s", sRoomPresets[dest].preset.name);
    WriteRoomPresetSlot(dest);
    snprintf(sPresetMessage, sizeof(sPresetMessage), "Copied to slot %d.", dest + 1);
}

// ---- Remembered ship choices and player profiles (follow-up items 4 and 3) ----

void SeatColor_Defaults(uint8_t scheme[1], uint8_t accent[1], uint8_t custom[3], uint8_t accentCustom[3],
                        uint8_t model[1]) {
    *scheme = COOP_SHIP_SCHEME_DEFAULT;
    *accent = COOP_SHIP_ACCENT_MATCH;
    *model = COOP_SHIP_MODEL_ARWING;
    memcpy(custom, CoopShipColor_DefaultCustomRgb(), 3);
    memcpy(accentCustom, CoopShipColor_DefaultAccentCustomRgb(), 3);
}

void SeatColor_Apply(int local, uint8_t scheme, uint8_t accent, const uint8_t custom[3], const uint8_t accentCustom[3],
                     uint8_t model) {
    CoopMenu_SetSeatShipCustom(&sMenu, local, custom);
    CoopMenu_SetSeatShipAccentCustom(&sMenu, local, accentCustom);
    CoopMenu_SetSeatShip(&sMenu, local, scheme);
    CoopMenu_SetSeatShipAccent(&sMenu, local, accent);
    CoopMenu_SetSeatShipModel(&sMenu, local, model);
}

void LoadSeatColors(void) {
    for (int local = 0; local < 2; local++) {
        const char* cvar = (local == 0) ? kSeatShipCvar1 : kSeatShipCvar2;
        const char* text = CVarGetString(cvar, "");
        uint8_t scheme;
        uint8_t accent;
        uint8_t model;
        uint8_t custom[3];
        uint8_t accentCustom[3];

        SeatColor_Defaults(&scheme, &accent, custom, accentCustom, &model);
        CoopMenu_SeatShipParse(text, &scheme, &accent, custom, accentCustom, &model);
        SeatColor_Apply(local, scheme, accent, custom, accentCustom, model);
    }
}

void SaveShipColorsIfChanged(void) {
    bool changed = false;

    for (int local = 0; local < 2; local++) {
        const char* cvar = (local == 0) ? kSeatShipCvar1 : kSeatShipCvar2;
        char text[64];

        CoopMenu_SeatShipFormat(&sMenu, local, text, sizeof(text));
        if (strcmp(CVarGetString(cvar, ""), text) != 0) {
            CVarSetString(cvar, text);
            changed = true;
        }
    }
    if (changed) {
        SaveCvars();
    }
}

// Applies a picture path to local seat 0 or 1: loads the image, shares it with the session and saves the path.
// Returns false with the reason in err when the file cannot be read.
bool ApplyPicturePath(int local, const char* path, char* err, size_t errCap) {
    char* savedPath = (local == 0) ? sPicturePath : sPicturePath2;
    uint8_t* avatar = (local == 0) ? sAvatar : sAvatar2;
    const char* cvar = (local == 0) ? kPictureCvar : kPicture2Cvar;

    snprintf(savedPath, kPicturePathSize, "%s", (path != NULL) ? path : "");
    if (savedPath[0] == '\0') {
        if (local == 0) {
            sHasAvatar = false;
        } else {
            sHasAvatar2 = false;
        }
        CoopMenu_SetSeatAvatar(&sMenu, local, nullptr);
        CVarSetString(cvar, "");
        SaveCvars();
        return true;
    }
    if (!CoopAvatar_LoadFile(savedPath, avatar, err, errCap)) {
        return false;
    }
    if (local == 0) {
        sHasAvatar = true;
    } else {
        sHasAvatar2 = true;
    }
    CoopMenu_SetSeatAvatar(&sMenu, local, avatar);
    CVarSetString(cvar, savedPath);
    SaveCvars();
    return true;
}

std::vector<std::string> SplitPipe(const char* text) {
    std::vector<std::string> parts;
    const char* at = (text != NULL) ? text : "";

    for (;;) {
        const char* bar = strchr(at, '|');

        if (bar == nullptr) {
            parts.emplace_back(at);
            break;
        }
        parts.emplace_back(at, (size_t) (bar - at));
        at = bar + 1;
    }
    return parts;
}

void Profile_SaveHeader(const SavedProfile& p, char* out, size_t cap) {
    char c1[64];
    char c2[64];
    uint8_t s1 = p.scheme[0], a1 = p.accent[0], s2 = p.scheme[1], a2 = p.accent[1];
    CoopMenu tmp;

    memset(&tmp, 0, sizeof(tmp));
    tmp.shipScheme = s1;
    tmp.shipAccent = a1;
    tmp.shipScheme2 = s2;
    tmp.shipAccent2 = a2;
    tmp.shipModel = p.model[0];
    tmp.shipModel2 = p.model[1];
    memcpy(tmp.shipCustom[0], p.custom[0], 3);
    memcpy(tmp.shipCustom[1], p.custom[1], 3);
    memcpy(tmp.shipAccentCustom[0], p.accentCustom[0], 3);
    memcpy(tmp.shipAccentCustom[1], p.accentCustom[1], 3);
    CoopMenu_SeatShipFormat(&tmp, 0, c1, sizeof(c1));
    CoopMenu_SeatShipFormat(&tmp, 1, c2, sizeof(c2));
    snprintf(out, cap, "%s|%s|%s|%s|%s|%s|%s|%u|%u", p.name, p.playerName, p.playerName2, p.picture, p.picture2, c1, c2,
             (unsigned) p.preferredPick, (unsigned) p.preferredPick2);
}

bool Profile_Parse(int slot, const char* value, SavedProfile* out) {
    std::vector<std::string> parts = SplitPipe(value);
    uint8_t scheme;
    uint8_t accent;
    uint8_t custom[3];
    uint8_t accentCustom[3];

    if (parts.size() != 9) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    CleanPresetName(parts[0].c_str(), slot, out->name);
    CoopSession_CleanName(parts[1].c_str(), out->playerName);
    CoopSession_CleanName(parts[2].c_str(), out->playerName2);
    snprintf(out->picture, sizeof(out->picture), "%s", parts[3].c_str());
    snprintf(out->picture2, sizeof(out->picture2), "%s", parts[4].c_str());
    for (int local = 0; local < 2; local++) {
        const std::string& colorText = (local == 0) ? parts[5] : parts[6];
        uint8_t model;

        SeatColor_Defaults(&scheme, &accent, custom, accentCustom, &model);
        CoopMenu_SeatShipParse(colorText.c_str(), &scheme, &accent, custom, accentCustom, &model);
        out->scheme[local] = scheme;
        out->accent[local] = accent;
        out->model[local] = model;
        memcpy(out->custom[local], custom, 3);
        memcpy(out->accentCustom[local], accentCustom, 3);
    }
    out->preferredPick = (uint8_t) atoi(parts[7].c_str());
    out->preferredPick2 = (uint8_t) atoi(parts[8].c_str());
    if ((out->preferredPick < COOP_CHARACTER_FALCO) || (out->preferredPick > COOP_CHARACTER_PEPPY)) {
        out->preferredPick = 0;
    }
    if ((out->preferredPick2 < COOP_CHARACTER_FALCO) || (out->preferredPick2 > COOP_CHARACTER_PEPPY)) {
        out->preferredPick2 = 0;
    }
    out->used = true;
    return true;
}

void LoadProfiles(void) {
    memset(sProfiles, 0, sizeof(sProfiles));
    for (int i = 0; i < COOP_ROOM_PRESET_COUNT; i++) {
        char cvar[40];
        const char* value;

        snprintf(cvar, sizeof(cvar), kProfileCvar, i + 1);
        value = CVarGetString(cvar, "");
        if ((value[0] != '\0') && !Profile_Parse(i, value, &sProfiles[i])) {
            memset(&sProfiles[i], 0, sizeof(sProfiles[i]));
        }
    }
    sProfileIndex = 0;
    sProfileName[0] = '\0';
    if (sProfiles[0].used) {
        snprintf(sProfileName, sizeof(sProfileName), "%s", sProfiles[0].name);
    }
}

void SaveProfile(int slot, const char* typedName) {
    SavedProfile& p = sProfiles[slot];
    char cvar[40];
    char value[1280];
    char fallback[COOP_ROOM_PRESET_NAME];
    char cleanName[COOP_ROOM_PRESET_NAME];

    snprintf(fallback, sizeof(fallback), "Profile %d", slot + 1);
    CleanPresetName(((typedName != nullptr) && (typedName[0] != '\0')) ? typedName : fallback, slot, cleanName);
    memset(&p, 0, sizeof(p));
    snprintf(p.name, sizeof(p.name), "%s", cleanName);
    CoopSession_CleanName(sName, p.playerName);
    CoopSession_CleanName(sName2, p.playerName2);
    snprintf(p.picture, sizeof(p.picture), "%s", sPicturePath);
    snprintf(p.picture2, sizeof(p.picture2), "%s", sPicturePath2);
    uint8_t custom[2][3];
    uint8_t accentCustom[2][3];

    memcpy(custom[0], sMenu.shipCustom[0], 3);
    memcpy(custom[1], sMenu.shipCustom[1], 3);
    memcpy(accentCustom[0], sMenu.shipAccentCustom[0], 3);
    memcpy(accentCustom[1], sMenu.shipAccentCustom[1], 3);
    p.scheme[0] = sMenu.shipScheme;
    p.scheme[1] = sMenu.shipScheme2;
    p.accent[0] = sMenu.shipAccent;
    p.accent[1] = sMenu.shipAccent2;
    p.model[0] = sMenu.shipModel;
    p.model[1] = sMenu.shipModel2;
    memcpy(p.custom[0], custom[0], 3);
    memcpy(p.custom[1], custom[1], 3);
    memcpy(p.accentCustom[0], accentCustom[0], 3);
    memcpy(p.accentCustom[1], accentCustom[1], 3);
    p.preferredPick = sPreferredPick;
    p.preferredPick2 = 0;
    p.used = true;
    Profile_SaveHeader(p, value, sizeof(value));
    snprintf(cvar, sizeof(cvar), kProfileCvar, slot + 1);
    CVarSetString(cvar, value);
    SaveCvars();
    snprintf(sProfileName, sizeof(sProfileName), "%s", p.name);
    snprintf(sProfileMessage, sizeof(sProfileMessage), "Saved profile in slot %d.", slot + 1);
}

void LoadProfile(int slot) {
    const SavedProfile& p = sProfiles[slot];
    char err[192];
    uint8_t dummy[COOP_AVATAR_BYTES];

    (void) dummy;
    if (!p.used) {
        snprintf(sProfileMessage, sizeof(sProfileMessage), "Choose a saved profile first.");
        return;
    }
    CoopMenu_SetSeatName(&sMenu, 0, p.playerName);
    CoopMenu_SetSeatName(&sMenu, 1, p.playerName2);
    snprintf(sName, sizeof(sName), "%s", p.playerName);
    snprintf(sName2, sizeof(sName2), "%s", p.playerName2);
    CVarSetString(kNameCvar, sName);
    CVarSetString(kName2Cvar, sName2);
    for (int local = 0; local < 2; local++) {
        SeatColor_Apply(local, p.scheme[local], p.accent[local], p.custom[local], p.accentCustom[local],
                        p.model[local]);
    }
    sPreferredPick = p.preferredPick;
    CoopMenu_SetPreferredPick(&sMenu, sPreferredPick);
    CoopMenu_SetPreferredPick2(&sMenu, p.preferredPick2);
    CVarSetInteger(kPreferredPickCvar, sPreferredPick);
    bool ok = true;

    if (strcmp(sPicturePath, p.picture) != 0) {
        ok = ApplyPicturePath(0, p.picture, err, sizeof(err));
    }
    if (ok && (strcmp(sPicturePath2, p.picture2) != 0)) {
        ok = ApplyPicturePath(1, p.picture2, err, sizeof(err));
    }
    SaveShipColorsIfChanged();
    SaveCvars();
    snprintf(sProfileName, sizeof(sProfileName), "%s", p.name);
    if (ok) {
        snprintf(sProfileMessage, sizeof(sProfileMessage), "Loaded profile from slot %d.", slot + 1);
    } else {
        snprintf(sProfileMessage, sizeof(sProfileMessage), "Profile loaded, but its picture could not be read: %s", err);
    }
}

void DeleteProfile(int slot) {
    char cvar[40];

    memset(&sProfiles[slot], 0, sizeof(sProfiles[slot]));
    snprintf(cvar, sizeof(cvar), kProfileCvar, slot + 1);
    CVarSetString(cvar, "");
    SaveCvars();
    if (slot == sProfileIndex) {
        sProfileName[0] = '\0';
    }
    snprintf(sProfileMessage, sizeof(sProfileMessage), "Deleted profile slot %d.", slot + 1);
}

void DrawShipSwatchRgb(const uint8_t rgb[3], float size) {
    if (rgb == nullptr) {
        return;
    }
    ImDrawList* draw = ImGui::GetWindowDrawList();
    ImVec2 at = ImGui::GetCursorScreenPos();

    draw->AddRectFilled(at, ImVec2(at.x + size, at.y + size), IM_COL32(rgb[0], rgb[1], rgb[2], 255));
    ImGui::Dummy(ImVec2(size, size));
}

// A ship color scheme as a small square of its preview color, for the player rows and the picker.
void DrawShipSwatch(uint8_t scheme, float size) {
    DrawShipSwatchRgb(CoopShipColor_Rgb(scheme), size);
}

// Resolve one seat's primary and accent choice from the menu's own custom RGB (not the session's slots).
void ResolveMenuColors(uint8_t scheme, uint8_t accent, const uint8_t custom[3], const uint8_t accentCustom[3],
                       uint8_t primaryOut[3], uint8_t accentOut[3]) {
    uint8_t target[3];

    CoopShipColor_SchemeRgb(scheme, custom, primaryOut);
    if (accent == COOP_SHIP_ACCENT_MATCH) {
        memcpy(accentOut, primaryOut, 3);
    } else if (accent == COOP_SHIP_ACCENT_CUSTOM) {
        CoopShipColor_SchemeRgb(COOP_SHIP_SCHEME_CUSTOM, accentCustom, accentOut);
    } else if ((accent >= 1) && (accent <= COOP_SHIP_SCHEME_PRESETS)) {
        CoopShipColor_SchemeRgb((uint8_t) (accent - 1), custom, accentOut);
    } else {
        CoopShipColor_SchemeRgb(COOP_SHIP_SCHEME_DEFAULT, custom, accentOut);
    }
    (void) target;
}

void DrawShipPreviewColors(const uint8_t primary[3], const uint8_t accentRgb[3], float cell) {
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
            CoopShipPreview_RgbColors(kind, primary, accentRgb, rgb);
            pos = ImVec2(at.x + (x * cell), at.y + (y * cell));
            draw->AddRectFilled(pos, ImVec2(pos.x + cell + 0.5f, pos.y + cell + 0.5f),
                                IM_COL32(rgb[0], rgb[1], rgb[2], 255));
        }
    }
    ImGui::Dummy(ImVec2(COOP_SHIP_PREVIEW_W * cell, COOP_SHIP_PREVIEW_H * cell));
}

// The lobby's tiny front-view Arwing as filled squares, beside the color name in the picker. With an accent choice
// the emblem pixels take the second color.
void DrawShipPreview(uint8_t scheme, uint8_t accent, float cell) {
    uint8_t primary[3];
    uint8_t accentRgb[3];

    ResolveMenuColors(scheme, accent, nullptr, nullptr, primary, accentRgb);
    DrawShipPreviewColors(primary, accentRgb, cell);
}

// A chosen game ship as filled squares from its own 13 x 9 picture (ship_model.c): each ship has its own colors; the
// ship color paints only the Arwing.
void DrawShipModelPreview(uint8_t model, float cell) {
    ImDrawList* draw = ImGui::GetWindowDrawList();
    ImVec2 at = ImGui::GetCursorScreenPos();

    for (int y = 0; y < COOP_SHIP_MODEL_PREVIEW_H; y++) {
        for (int x = 0; x < COOP_SHIP_MODEL_PREVIEW_W; x++) {
            uint8_t rgb[3];
            ImVec2 pos;

            if (!CoopShipModelPreview_Rgb(model, x, y, rgb)) {
                continue;
            }
            pos = ImVec2(at.x + (x * cell), at.y + (y * cell));
            draw->AddRectFilled(pos, ImVec2(pos.x + cell + 0.5f, pos.y + cell + 0.5f),
                                IM_COL32(rgb[0], rgb[1], rgb[2], 255));
        }
    }
    ImGui::Dummy(ImVec2(COOP_SHIP_MODEL_PREVIEW_W * cell, COOP_SHIP_MODEL_PREVIEW_H * cell));
}

// A player's ship for the team preview: the chosen ship model's own picture, or the Arwing in the player's colors.
void DrawPlayerShipPreview(const CoopMenuPlayer& p, float cell) {
    if ((p.model != COOP_SHIP_MODEL_ARWING) && (p.model < COOP_SHIP_MODEL_COUNT)) {
        DrawShipModelPreview(p.model, cell);
    } else {
        uint8_t primary[3];
        uint8_t accent[3];

        ResolveMenuColors(p.ship, p.accent, p.custom, p.accentCustom, primary, accent);
        DrawShipPreviewColors(primary, accent, cell);
    }
}

// A picture in the window without a texture: each of its 48 x 48 pixels as a filled square.
void DrawRgbImage(ImDrawList* draw, const uint8_t* rgb, ImVec2 at, float size) {
    float cell = size / (float) COOP_AVATAR_SIZE;

    for (int y = 0; y < COOP_AVATAR_SIZE; y++) {
        for (int x = 0; x < COOP_AVATAR_SIZE; x++) {
            const uint8_t* p = rgb + (y * COOP_AVATAR_SIZE + x) * 3;

            draw->AddRectFilled(ImVec2(at.x + x * cell, at.y + y * cell),
                                ImVec2(at.x + (x + 1) * cell + 0.5f, at.y + (y + 1) * cell + 0.5f),
                                IM_COL32(p[0], p[1], p[2], 255));
        }
    }
}

void DrawRgbPreview(const uint8_t* rgb, float size) {
    DrawRgbImage(ImGui::GetWindowDrawList(), rgb, ImGui::GetCursorScreenPos(), size);
    ImGui::Dummy(ImVec2(size, size));
}

// Follow-up item 5: a radio-box-style preview at the real 44 x 44 portrait size, on a dark blue panel with the
// player's name in yellow. Uses the typed name, else the character's name (fallback).
void DrawRadioPreview(const uint8_t* rgb, const char* name, const char* fallback) {
    const float portrait = 44.0f;
    const float boxWidth = 214.0f;
    const float boxHeight = 52.0f;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    ImVec2 at = ImGui::GetCursorScreenPos();
    ImVec2 end = ImVec2(at.x + boxWidth, at.y + boxHeight);
    ImVec2 pictureAt = ImVec2(at.x + 4.0f, at.y + 4.0f);
    const char* label = ((name != NULL) && (name[0] != '\0')) ? name : fallback;

    draw->AddRectFilled(at, end, IM_COL32(16, 40, 88, 235), 3.0f);
    draw->AddRect(at, end, IM_COL32(70, 130, 210, 255), 3.0f);
    DrawRgbImage(draw, rgb, pictureAt, portrait);
    draw->AddRect(pictureAt, ImVec2(pictureAt.x + portrait, pictureAt.y + portrait), IM_COL32(255, 255, 255, 160));
    draw->AddText(ImVec2(at.x + 56.0f, at.y + 8.0f), IM_COL32(255, 255, 0, 255), label);
    draw->AddText(ImVec2(at.x + 56.0f, at.y + 27.0f), IM_COL32(170, 200, 240, 255), "Radio box: 44 x 44");
    ImGui::Dummy(ImVec2(boxWidth, boxHeight));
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
        DrawRadioPreview(sAvatar, sName, "FOX");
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
    if (ButtonSized("picture-use", "Use picture", sPicturePath[0] != '\0', ButtonWidth("Use picture"))) {
        LoadPicture();
    }
    ImGui::SameLine();
    if (ButtonSized("picture-clear", "Clear picture", sHasAvatar, ButtonWidth("Clear picture"))) {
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
        DrawRadioPreview(sAvatar2, sName2, "FALCO");
    }
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputText("##picture2", sPicturePath2, sizeof(sPicturePath2), ImGuiInputTextFlags_None);
    CoopMenuDriver_Item("picture2", "2nd local picture", true);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("The path of a PNG, JPG, BMP or GIF for the second local player.");
    }
    if (ButtonSized("picture2-use", "Use picture", sPicturePath2[0] != '\0', ButtonWidth("Use picture"))) {
        LoadPicture2();
    }
    ImGui::SameLine();
    if (ButtonSized("picture2-clear", "Clear picture", sHasAvatar2, ButtonWidth("Clear picture"))) {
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

// Key picker for co-op CVars (private radio, push-to-talk, quick mute, mouse aim toggle). Keys are SDL names,
// matched by SDL_GetScancodeFromName and by the Windows virtual-key table in key_state.c.
const char* const kVoiceKeys[] = { "V", "B", "N", "T", "M", "C", "X", "Z", "G", "Space" };
const char* const kMouseAimKeys[] = { "F6", "F7", "F8", "F9", "F10", "F11", "F12", "V", "B", "N",
                                      "T",  "M",  "C",  "X", "Z",   "G",   "Space" };

void KeyPicker(const char* id, const char* label, const char* cvar, const char* fallback, const char* tooltip,
               const char* const* keys, int keyCount) {
    const char* key = CVarGetString(cvar, fallback);
    char keyName[24];
    char comboId[64];
    bool found = false;
    int chosen = 0;

    snprintf(keyName, sizeof(keyName), "%s", ((key != NULL) && (key[0] != '\0')) ? key : fallback);
    for (int k = 0; k < keyCount; k++) {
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
        for (int k = 0; k < keyCount; k++) {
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

void VoiceRadioKeyPicker(const char* id, const char* label, const char* cvar, const char* fallback,
                         const char* tooltip) {
    KeyPicker(id, label, cvar, fallback, tooltip, kVoiceKeys, (int) (sizeof(kVoiceKeys) / sizeof(kVoiceKeys[0])));
}

// Which local player (seat) the mouse aims for in split screen or a two-seat local session.
void MouseAimSeatPicker() {
    const int32_t seat = (CVarGetInteger("gCoopMouseAimSeat", 0) != 0) ? 1 : 0;
    char current[64];

    snprintf(current, sizeof(current), "%s", (seat == 0) ? "1st local player" : "2nd local player");
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Mouse aim controls");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1.0f);
    const bool open = ImGui::BeginCombo("##mouse-aim-seat", current);
    CoopMenuDriver_Item("mouse-aim-seat", current, true);
    if (open) {
        for (int i = 0; i < 2; i++) {
            const char* label = (i == 0) ? "1st local player" : "2nd local player";
            char itemId[40];

            snprintf(itemId, sizeof(itemId), "mouse-aim-seat-%d", i);
            if (ImGui::Selectable(label, seat == i)) {
                CVarSetInteger("gCoopMouseAimSeat", i);
                SaveCvars();
            }
            CoopMenuDriver_Item(itemId, label, true);
        }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("In split screen or a two-seat local game, which local player the mouse aims for. The mouse "
                          "drives controller port 1 for the 1st local player and port 2 for the 2nd.");
    }
}

// Live mouse aim test in the Settings tab: hold the mouse button in the box and move to see the stick values and the
// aim dot. The mouse is captured only while the button is held, and released on release or when the item loses focus.
void DrawMouseAimTest() {
    static float sTestX = 0.0f;
    static float sTestY = 0.0f;
    static int sTestPressX = 0;
    static int sTestPressY = 0;
    static bool sTestCaptured = false;
    const float width = ImGui::GetContentRegionAvail().x;
    const float height = 96.0f;
    const ImVec2 start = ImGui::GetCursorScreenPos();
    std::shared_ptr<Ship::Context> context = Ship::Context::GetInstance();
    std::shared_ptr<Ship::Window> window = context ? context->GetWindow() : nullptr;

    ImGui::InvisibleButton("##mouse-aim-test", ImVec2((width > 40.0f) ? width : 40.0f, height));
    bool active = ImGui::IsItemActive() && (window != nullptr) && (CVarGetInteger("gCoopMouseAim", 0) != 0);
    CoopMenuDriver_Item("mouse-aim-test", "Mouse aim test area", true);
    if (active) {
        if (!sTestCaptured) {
            window->SetMouseCapture(true);
            window->GetMouseDelta();
            sTestCaptured = true;
            sTestX = 0.0f;
            sTestY = 0.0f;
            sTestPressX = 0;
            sTestPressY = 0;
        }
        {
            Ship::Coords delta = window->GetMouseDelta();
            int8_t outX = 0;
            int8_t outY = 0;
            int32_t pressX;
            int32_t pressY;

            CoopMouseAim_ApplyFull(delta.x, delta.y, (int32_t) CVarGetInteger("gCoopMouseAimSensitivity", 100),
                                   (int32_t) CVarGetInteger("gCoopMouseAimSensitivityY", 100),
                                   CVarGetInteger("gCoopMouseAimInvertY", 0) != 0,
                                   (int32_t) CVarGetInteger("gCoopMouseAimAssist", 0), 0, 0, &outX, &outY);
            pressX = CoopMouseAim_HoldToPress(outX);
            pressY = CoopMouseAim_HoldToPress(outY);
            sTestPressX = (int) pressX;
            sTestPressY = (int) pressY;
            sTestX += (float) pressX * 0.65f;
            sTestY -= (float) pressY * 0.65f;
            if (sTestX < -width * 0.5f + 10.0f) {
                sTestX = -width * 0.5f + 10.0f;
            } else if (sTestX > width * 0.5f - 10.0f) {
                sTestX = width * 0.5f - 10.0f;
            }
            if (sTestY < -height * 0.5f + 22.0f) {
                sTestY = -height * 0.5f + 22.0f;
            } else if (sTestY > height * 0.5f - 10.0f) {
                sTestY = height * 0.5f - 10.0f;
            }
        }
    } else if (sTestCaptured) {
        if (window != nullptr) {
            window->GetMouseDelta();
            window->SetMouseCapture(false);
        }
        sTestCaptured = false;
        sTestX = 0.0f;
        sTestY = 0.0f;
        sTestPressX = 0;
        sTestPressY = 0;
    }
    {
        ImDrawList* draw = ImGui::GetWindowDrawList();
        ImVec2 end = ImVec2(start.x + width, start.y + height);
        ImVec2 center = ImVec2(start.x + width * 0.5f, start.y + height * 0.5f);
        ImVec2 dot = ImVec2(center.x + sTestX, center.y + sTestY);
        char line[64];
        char hint[96];
        ImU32 hintColor = IM_COL32(170, 200, 240, 255);
        ImU32 aimColor = active ? IM_COL32(120, 255, 170, 255) : IM_COL32(100, 170, 230, 255);

        draw->AddRectFilled(start, end, IM_COL32(10, 20, 38, 235));
        draw->AddRect(start, end, IM_COL32(70, 130, 210, 255));
        draw->AddLine(ImVec2(start.x, center.y), ImVec2(end.x, center.y), IM_COL32(35, 60, 95, 255));
        draw->AddLine(ImVec2(center.x, start.y), ImVec2(center.x, end.y), IM_COL32(35, 60, 95, 255));
        if (active) {
            snprintf(hint, sizeof(hint), "Move the mouse. Release to stop.");
            snprintf(line, sizeof(line), "Stick X %+d   Y %+d", sTestPressX, sTestPressY);
        } else {
            snprintf(hint, sizeof(hint), "Mouse aim test: hold the mouse button here and move.");
            snprintf(line, sizeof(line), "Stick X +0   Y +0");
        }
        draw->AddText(ImVec2(start.x + 8.0f, start.y + 5.0f), hintColor, hint);
        draw->AddText(ImVec2(start.x + 8.0f, start.y + 19.0f), hintColor, line);
        draw->AddCircle(dot, 4.0f, aimColor, 12, 2.0f);
        draw->AddLine(ImVec2(dot.x - 9.0f, dot.y), ImVec2(dot.x + 9.0f, dot.y), aimColor, 2.0f);
        draw->AddLine(ImVec2(dot.x, dot.y - 9.0f), ImVec2(dot.x, dot.y + 9.0f), aimColor, 2.0f);
    }
}

// Mouse aim: local input in a co-op level (mouse_aim.h).
void DrawMouseAim() {
    UIWidgets::PaddedSeparator();
    if (VoiceCheckbox("mouse-aim", "Mouse aim", "gCoopMouseAim", false,
                      "Aim with the mouse in a co-op level. The game captures the mouse while you fly. Open a menu or "
                      "press Alt+Enter to get the pointer back.")) {
        UIWidgets::CVarSliderInt("Mouse aim X sensitivity (%)", "gCoopMouseAimSensitivity",
                                 COOP_MOUSE_AIM_SENSITIVITY_MIN, COOP_MOUSE_AIM_SENSITIVITY_MAX,
                                 COOP_MOUSE_AIM_SENSITIVITY_DEFAULT);
        CoopMenuDriver_Item("mouse-aim-sensitivity", "Mouse aim X sensitivity (%)", true);
        UIWidgets::CVarSliderInt("Mouse aim Y sensitivity (%)", "gCoopMouseAimSensitivityY",
                                 COOP_MOUSE_AIM_SENSITIVITY_MIN, COOP_MOUSE_AIM_SENSITIVITY_MAX,
                                 COOP_MOUSE_AIM_SENSITIVITY_DEFAULT);
        CoopMenuDriver_Item("mouse-aim-sensitivity-y", "Mouse aim Y sensitivity (%)", true);
        VoiceCheckbox("mouse-aim-invert-y", "Invert mouse aim Y", "gCoopMouseAimInvertY", false,
                      "Move the mouse down to aim up, as inverted flight controls do.");
        UIWidgets::CVarSliderInt("Mouse aim assist (%)", "gCoopMouseAimAssist", 0, COOP_MOUSE_AIM_ASSIST_MAX,
                                 COOP_MOUSE_AIM_ASSIST_DEFAULT);
        CoopMenuDriver_Item("mouse-aim-assist", "Mouse aim assist (%)", true);
        MouseAimSeatPicker();
        KeyPicker("mouse-aim-toggle-key", "Mouse aim toggle key", "gCoopMouseAimToggleKey",
                  COOP_MOUSE_AIM_TOGGLE_KEY_DEFAULT,
                  "Press this key in a co-op level to turn mouse aim on or off.", kMouseAimKeys,
                  (int) (sizeof(kMouseAimKeys) / sizeof(kMouseAimKeys[0])));
        Text("mouse-aim-hint", "Mouse aim is on in a co-op level. Hold the mouse button in the test box and move to "
                               "try it. Open the Co-op window or a menu to release the mouse. Keyboard and gamepad "
                               "stick still work too. On Windows the captured mouse uses raw input, so pointer "
                               "acceleration is off.");
        DrawMouseAimTest();
    }
}

// Camera picker for the webcam picture: shown while Use webcam is ticked. A new choice is opened on the next update,
// without a restart (webcam.h).
void WebcamDevicePicker() {
    const char* saved = CVarGetString(kWebcamDeviceCvar, "");
    const int32_t count = CoopWebcam_DeviceCount();
    char current[176];
    int32_t selected = 0;
    int32_t i;

    if (saved == nullptr) {
        saved = "";
    }
    for (i = 0; i < count; i++) {
        const char* name = CoopWebcam_DeviceName(i);

        if ((name != nullptr) && (strcmp(saved, name) == 0)) {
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
    ImGui::TextUnformatted("Webcam");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1.0f);
    const bool open = ImGui::BeginCombo("##webcam-device", current);
    CoopMenuDriver_Item("webcam-device", current, true);
    if (open) {
        if (ImGui::Selectable("System default", (selected == 0) && !missing)) {
            CVarSetString(kWebcamDeviceCvar, "");
            SaveCvars();
        }
        CoopMenuDriver_Item("webcam-device-0", "System default", true);
        for (i = 0; i < count; i++) {
            const char* name = CoopWebcam_DeviceName(i);
            char device[256];
            char itemId[64];

            if (name == nullptr) {
                continue;
            }
            snprintf(device, sizeof(device), "%s", name);
            snprintf(itemId, sizeof(itemId), "webcam-device-%d", (int) i + 1);
            if (ImGui::Selectable(device, selected == i + 1)) {
                CVarSetString(kWebcamDeviceCvar, device);
                SaveCvars();
            }
            CoopMenuDriver_Item(itemId, device, true);
        }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("The camera for the webcam picture. System default uses the system's first camera. A new "
                          "choice opens without a restart.");
    }
}

// Webcam picture (webcam.h): while ticked, live camera pictures become this player's picture in place of the
// picture file and are shared with the session like one. Ticking it off puts the picture file back.
void DrawWebcam() {
    static bool sWebcamWasOn;
    const bool on = VoiceCheckbox("webcam", "Use webcam as my picture", kWebcamCvar, false,
                                  "Use your webcam as your picture. The others see your live face above your ship, in "
                                  "the radio box, the team status and the lobby while the camera is on. Turn it off "
                                  "to use your picture file again.");

    if (sWebcamWasOn && !on) {
        CoopMenu_SetAvatar(&sMenu, sHasAvatar ? sAvatar : nullptr);
    }
    sWebcamWasOn = on;
    if (!on) {
        return;
    }
    if (CoopWebcam_DeviceCount() > 0) {
        WebcamDevicePicker();
    }
    UIWidgets::CVarSliderInt("Webcam pictures per second", kWebcamFpsCvar, COOP_WEBCAM_FPS_MIN, COOP_WEBCAM_FPS_MAX,
                             COOP_WEBCAM_FPS_DEFAULT);
    CoopMenuDriver_Item("webcam-fps", "Webcam pictures per second", true);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("How many webcam pictures per second the others get, 1 to 10. Only pictures that changed "
                          "are sent.");
    }
    {
        const uint8_t* preview = CoopWebcam_Preview();

        if (preview != nullptr) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted("Webcam preview");
            ImGui::SameLine();
            DrawRadioPreview(preview, sName, "FOX");
        }
    }
    {
        const char* status = CoopWebcam_Status();

        if (status[0] != '\0') {
            Text("webcam-status", status);
        }
    }
    Text("webcam-hint", "Tick Use webcam off and on, or pick another camera, to try the camera again. The others need "
                         "the same game build.");
}

// Microphone or sound output picker, shared by voice chat and the microphone monitor: shown when either is on
// (voice.h). A device chosen here is opened on the next update, without a restart.
void VoiceDevicePicker(const char* id, const char* label, const char* cvar, bool capture, const char* tooltip) {
    const char* saved = CVarGetString(cvar, "");
    const int32_t count = capture ? CoopVoice_InputCount() : CoopVoice_OutputCount();
    char current[320];
    char comboId[64];
    int32_t selected = 0;
    int32_t i;

    for (i = 0; i < count; i++) {
        const char* name = capture ? CoopVoice_InputName(i) : CoopVoice_OutputName(i);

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
    ImGui::TextUnformatted(label);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1.0f);
    snprintf(comboId, sizeof(comboId), "##%s", id);
    const bool open = ImGui::BeginCombo(comboId, current);
    CoopMenuDriver_Item(id, current, true);
    if (open) {
        char itemId[64];

        snprintf(itemId, sizeof(itemId), "%s-0", id);
        if (ImGui::Selectable("System default", (selected == 0) && !missing)) {
            CVarSetString(cvar, "");
            SaveCvars();
        }
        CoopMenuDriver_Item(itemId, "System default", true);
        for (i = 0; i < count; i++) {
            char device[256];
            const char* name = capture ? CoopVoice_InputName(i) : CoopVoice_OutputName(i);

            if (name == NULL) {
                continue;
            }
            snprintf(device, sizeof(device), "%s", name);
            snprintf(itemId, sizeof(itemId), "%s-%d", id, (int) i + 1);
            if (ImGui::Selectable(device, selected == i + 1)) {
                CVarSetString(cvar, device);
                SaveCvars();
            }
            CoopMenuDriver_Item(itemId, device, true);
        }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("%s", tooltip);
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
        VoiceCheckbox("voice-monitor-radio", "In-game comms filter on monitor", "gCoopVoiceMonitorRadio", false,
                      "Hear your microphone through the same in-game comms filter as voice chat, like Fox talking to "
                      "the team over the radio. Turn it off to hear the microphone without the filter.");
        UIWidgets::CVarSliderInt("Monitor volume", "gCoopVoiceMonitorVolume", 0, 100, 100);
        CoopMenuDriver_Item("voice-monitor-volume", "Monitor volume", true);
        VoiceCheckbox("voice-monitor-talk-only", "Monitor only while talking", "gCoopVoiceMonitorTalkOnly", false,
                      "Play the monitor only while you hold push-to-talk or private radio, or (with an open "
                      "microphone) while the silence gate is open.");
        Text("voice-monitor-feedback", "Warning: speakers can cause feedback. Lower the volume or use headphones.");
        {
            const int32_t testState = CoopVoice_MonitorTestState();
            const bool busy = testState != 0;
            const bool inputAvailable = CoopVoice_InputAvailable();
            const char* recordLabel = (testState == 1) ? "Recording 1 s..."
                                       : ((testState == 2) ? "Playing back..."
                                                           : (inputAvailable ? "Record 1 s and play back"
                                                                             : "No microphone to record"));

            if (Button("voice-test-tone", "Play test tone", monitorOn && !busy)) {
                CoopVoice_TestTone();
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Plays a short tone through the sound output, to check the output device and the "
                                  "monitor volume.");
            }
            if (Button("voice-record-test", recordLabel, monitorOn && !busy && inputAvailable)) {
                CoopVoice_MonitorTestStart();
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip(inputAvailable
                                      ? "Records one second from the microphone and plays it back locally. Nothing is "
                                        "sent."
                                      : "No microphone is available to record. Pick a microphone or check the system "
                                        "input device.");
            }
        }
    }
    const bool voiceOn = VoiceCheckbox("voice", "Voice chat (proximity)", kVoiceCvar, false,
                                       "Hear the others when your ships are close, and talk to them. Uses your "
                                       "microphone in a session. Headphones are best.");

    if (voiceOn || monitorOn) {
        VoiceDevicePicker("voice-input", "Microphone", kVoiceInputCvar, true,
                          "The microphone for voice chat and the microphone monitor. System default uses the "
                          "microphone the system chooses. A new choice is opened without a restart.");
        VoiceDevicePicker("voice-output", "Sound output", kVoiceOutputCvar, false,
                          "The sound output for voice chat and the microphone monitor. System default uses the "
                          "output the system chooses. Choose headphones when the monitor is on to avoid feedback.");
        {
            const float level = CoopVoice_InputLevel();
            const bool clipping = CoopVoice_InputClipping();
            char overlay[32];

            if (clipping) {
                snprintf(overlay, sizeof(overlay), "CLIPPING");
            } else {
                float db = (level > 0.0001f) ? (20.0f * log10f(level)) : -80.0f;

                if (db < -60.0f) {
                    db = -60.0f;
                }
                if (db > 0.0f) {
                    db = 0.0f;
                }
                snprintf(overlay, sizeof(overlay), "%.0f dB", db);
            }
            ImGui::PushStyleColor(ImGuiCol_PlotHistogram,
                                  clipping ? ImVec4(0.90f, 0.22f, 0.20f, 1.0f) : ImVec4(0.20f, 0.68f, 0.92f, 1.0f));
            ImGui::ProgressBar(level, ImVec2(-1.0f, 0.0f), overlay);
            ImGui::PopStyleColor();
            CoopMenuDriver_Item("voice-input-level", "Microphone level", true);
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Live microphone peak level. CLIPPING means the microphone input is at full scale; "
                                  "lower the system microphone level or speak farther from it.");
            }
        }
        {
            char gateLine[64];

            snprintf(gateLine, sizeof(gateLine), "Silence gate: %s", CoopVoice_GateOpenNow() ? "OPEN" : "closed");
            Text("voice-gate-state", gateLine);
        }
        UIWidgets::CVarSliderInt("Silence gate (dB, -80 off)", "gCoopVoiceGate", -80, 0, -50);
        CoopMenuDriver_Item("voice-gate", "Silence gate (dB, -80 off)", true);
        VoiceCheckbox("voice-self-mute", "Mute my microphone", "gCoopVoiceSelfMute", false,
                      "Mute your microphone for voice chat and the local monitor. In a level or the lobby, the quick "
                      "mute key toggles this.");
        KeyPicker("voice-mute-key", "Quick mute key", "gCoopVoiceMuteKey", "M",
                  "In a level or the lobby, press this key to mute or unmute your microphone for voice chat and the "
                  "monitor.", kVoiceKeys, (int) (sizeof(kVoiceKeys) / sizeof(kVoiceKeys[0])));
    }
    {
        const char* monitorStatus = CoopVoice_MonitorStatus();

        if (monitorStatus[0] != '\0') {
            Text("voice-monitor-status", monitorStatus);
        }
    }
    if (voiceOn) {
        VoiceCheckbox("voice-radio", "In-game comms voice filter", kVoiceRadioCvar, true,
                      "Play the others' voices through the in-game comms filter, like Fox talking to the team over "
                      "the radio.");
        UIWidgets::CVarSliderInt("Voice volume", kVoiceVolumeCvar, 0, 100, 100);
        CoopMenuDriver_Item("voice-volume", "Voice volume", true);
        // Follow-up items 5 and 8: private radio switch and separate private volume.
        VoiceCheckbox("voice-private", "Private radio", "gCoopVoicePrivate", true,
                      "Allow private player-to-player radio. Turn it off to refuse incoming private radio and hide the "
                      "private target.");
        UIWidgets::CVarSliderInt("Private radio volume", "gCoopVoicePrivateVolume", 0, 100, 100);
        CoopMenuDriver_Item("voice-private-volume", "Private radio volume", true);
        // Follow-up item 8: push-to-talk with a selectable key, and per-player mute and volume.
        {
            const char* keyCvar = "gCoopVoicePushToTalkKey";
            const char* key = CVarGetString(keyCvar, "V");
            char label[48];
            char keyName[24];

            snprintf(keyName, sizeof(keyName), "%s", ((key != NULL) && (key[0] != '\0')) ? key : "V");
            snprintf(label, sizeof(label), "Push to talk (hold %s)", keyName);
            if (VoiceCheckbox("voice-ptt", label, "gCoopVoicePushToTalk", false,
                              "The microphone is sent only while the push-to-talk key is held, in the lobby and in a "
                              "level.")) {
                KeyPicker("voice-ptt-key", "Push-to-talk key", keyCvar, "V",
                          "The key held to talk while push to talk is on. Voice is sent in the lobby and in a level.",
                          kVoiceKeys, (int) (sizeof(kVoiceKeys) / sizeof(kVoiceKeys[0])));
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
        RememberLastRoom();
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
            RememberLastRoom();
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

// The Steam tab's blocked players: comma separated Steam IDs in the config, loaded once at Setup and saved after
// every Block or Unblock. A bad or extra entry is skipped.
void LoadBlockedPlayers() {
    const char* list = CVarGetString(kSteamBlockedCvar, "");
    const char* p = list;
    char id[COOP_MENU_STEAM_ID_SIZE];

    while ((p != NULL) && (*p != '\0')) {
        const char* comma = strchr(p, ',');
        const char* start = p;
        const char* end = (comma != NULL) ? comma : p + strlen(p);
        size_t n;

        while ((start < end) && ((*start == ' ') || (*start == '\t'))) {
            start++;
        }
        while ((end > start) && ((end[-1] == ' ') || (end[-1] == '\t'))) {
            end--;
        }
        n = (size_t) (end - start);
        if ((n > 0) && (n < sizeof(id))) {
            memcpy(id, start, n);
            id[n] = '\0';
            (void) CoopMenu_BlockSteamId(&sMenu, id);
        }
        if (comma == NULL) {
            break;
        }
        p = comma + 1;
    }
    sMenu.message[0] = '\0'; // loading the config is not something the player did: no message from a skipped entry
}

void SaveBlockedPlayers() {
    char text[COOP_MENU_BLOCKED_MAX * (COOP_MENU_STEAM_ID_SIZE + 1)];
    int32_t count = CoopMenu_BlockedCount(&sMenu);
    size_t used = 0;

    text[0] = '\0';
    for (int32_t i = 0; i < count; i++) {
        const char* id = CoopMenu_BlockedId(&sMenu, i);
        int written;

        if (id[0] == '\0') {
            continue;
        }
        written = snprintf(text + used, sizeof(text) - used, "%s%s", (used > 0) ? "," : "", id);
        if ((written < 0) || ((size_t) written >= sizeof(text) - used)) {
            break;
        }
        used += (size_t) written;
    }
    CVarSetString(kSteamBlockedCvar, text);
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

// ---- Open Net player accounts (account.h, account_http.h, tools/coop/accounts_server.py) ----

// The account server the box uses: the address typed in the Account box when it is a full http:// or https:// address;
// else https:// with the host of the Open Net server field (the same computer or the same name); "" when neither works.
void Account_ServerForRequest(char* out, size_t cap) {
    char text[COOP_MENU_ADDRESS_SIZE + 16];
    char host[COOP_MENU_ADDRESS_SIZE];
    const char* stop;
    size_t n;

    if ((out == nullptr) || (cap == 0)) {
        return;
    }
    if (CoopAccount_CleanServer(sAccountServer, out, cap)) {
        return;
    }
    out[0] = '\0';
    stop = strpbrk(sOpenNetServer, ":/");
    n = (stop != nullptr) ? (size_t) (stop - sOpenNetServer) : strlen(sOpenNetServer);
    if ((n == 0) || (n >= sizeof(host))) {
        return;
    }
    memcpy(host, sOpenNetServer, n);
    host[n] = '\0';
    snprintf(text, sizeof(text), "https://%s", host);
    if (!CoopAccount_CleanServer(text, out, cap)) {
        out[0] = '\0';
    }
}

// The profile the game sends: the lobby name, the 48 x 48 picture if there is one, local seat 0's ship colors and the
// preferred wingman: the same things a player types in the window.
void Account_BuildProfile(CoopAccountProfile* out) {
    CoopAccount_EmptyProfile(out);
    CoopAccount_CleanName(sName, out->name);
    if (sHasAvatar) {
        out->hasPicture = true;
        memcpy(out->picture, sAvatar, COOP_ACCOUNT_PICTURE_BYTES);
    }
    out->scheme = sMenu.shipScheme;
    out->accent = sMenu.shipAccent;
    memcpy(out->custom, sMenu.shipCustom[0], 3);
    memcpy(out->accentCustom, sMenu.shipAccentCustom[0], 3);
    out->wingman = sPreferredPick;
}

// Puts a profile that came from the account into the game: name, picture, local seat 0's ship colors and the preferred
// wingman, and saves them like edits in the window do. A picture from the account replaces a picture file path; no
// picture clears it.
void Account_ApplyProfile(const CoopAccountProfile& profile) {
    char clean[COOP_NAME_MAX + 1];

    CoopSession_CleanName(profile.name, clean);
    if (clean[0] != '\0') {
        snprintf(sName, sizeof(sName), "%s", clean);
        CVarSetString(kNameCvar, sName);
        CoopMenu_SetName(&sMenu, sName);
    }
    sPicturePath[0] = '\0';
    CVarSetString(kPictureCvar, "");
    if (profile.hasPicture) {
        memcpy(sAvatar, profile.picture, COOP_AVATAR_BYTES);
        sHasAvatar = true;
        sPictureMessage[0] = '\0';
    } else {
        memset(sAvatar, 0, sizeof(sAvatar));
        sHasAvatar = false;
    }
    CoopMenu_SetAvatar(&sMenu, sHasAvatar ? sAvatar : nullptr);
    SeatColor_Apply(0, profile.scheme, profile.accent, profile.custom, profile.accentCustom, sMenu.shipModel);
    sPreferredPick = static_cast<uint8_t>((profile.wingman <= COOP_ACCOUNT_WINGMAN_MAX) ? profile.wingman : 0);
    CoopMenu_SetPreferredPick(&sMenu, sPreferredPick);
    CVarSetInteger(kPreferredPickCvar, sPreferredPick);
    SaveShipColorsIfChanged();
    SaveCvars();
}

// Hands the filled request to the HTTP layer and wipes the request's body, which can hold a password.
void Account_Send() {
    bool started = CoopAccountHttp_Start(sAccountRequest.method, sAccountRequest.url, sAccountRequest.token,
                                         sAccountRequest.body);

    memset(sAccountRequest.body, 0, sizeof(sAccountRequest.body));
    if (!started) {
        CoopAccount_Fail(&sAccount, "Could not start the account request.");
    }
}

// The sign-in worked (or the saved sign-in was checked): keep the user and token in the config for the next start.
// The server saved is the one that answered: the typed address, or https:// with the Open Net server's host when the
// field was empty, so the next start can check the token without the player typing it again.
void Account_RememberSignIn() {
    char server[COOP_ACCOUNT_URL_MAX + 1];

    snprintf(sAccountSavedToken, sizeof(sAccountSavedToken), "%s", sAccount.token);
    Account_ServerForRequest(server, sizeof(server));
    CVarSetString(kAccountServerCvar, (server[0] != '\0') ? server : sAccountServer);
    CVarSetString(kAccountUserCvar, sAccount.user);
    CVarSetString(kAccountTokenCvar, sAccount.token);
    SaveCvars();
}

// Signed out, or the server no longer takes the token: forget the saved sign-in.
void Account_ForgetSignIn() {
    sAccountSavedToken[0] = '\0';
    CVarSetString(kAccountUserCvar, "");
    CVarSetString(kAccountTokenCvar, "");
    SaveCvars();
}

void Account_SignIn(bool create) {
    char server[COOP_ACCOUNT_URL_MAX + 1];
    CoopAccountProfile profile;
    bool started;

    Account_ServerForRequest(server, sizeof(server));
    if (create) {
        Account_BuildProfile(&profile);
        started = CoopAccount_BeginRegister(&sAccount, server, sAccountUser, sAccountPassword, &profile, &sAccountRequest);
    } else {
        started = CoopAccount_BeginLogin(&sAccount, server, sAccountUser, sAccountPassword, &sAccountRequest);
    }
    memset(sAccountPassword, 0, sizeof(sAccountPassword)); // typed once, never kept
    if (started) {
        Account_Send();
    }
}

// Sync profile: sends the profile as it is in the window now, after the player changed the name, picture or colors.
void Account_Push() {
    char server[COOP_ACCOUNT_URL_MAX + 1];
    CoopAccountProfile profile;

    Account_ServerForRequest(server, sizeof(server));
    Account_BuildProfile(&profile);
    if (CoopAccount_BeginPush(&sAccount, server, &profile, &sAccountRequest)) {
        Account_Send();
    }
}

void Account_SignOut() {
    char server[COOP_ACCOUNT_URL_MAX + 1];

    Account_ServerForRequest(server, sizeof(server));
    if ((server[0] != '\0') && CoopAccount_BeginLogout(&sAccount, server, &sAccountRequest)) {
        Account_Send();
        return;
    }
    // No usable account server address: sign out on this computer only. The token runs out on the server by itself.
    if (CoopAccount_BeginLogout(&sAccount, "http://127.0.0.1", &sAccountRequest)) {
        memset(sAccountRequest.body, 0, sizeof(sAccountRequest.body));
        if ((CoopAccount_HandleReply(&sAccount, 0, "", "") & COOP_ACCOUNT_APPLY_SIGNED_OUT) != 0) {
            Account_ForgetSignIn();
        }
    }
}

// Called every frame from UpdateElement: on the first frame, checks a saved sign-in (token in the config); then drives
// the one request in flight and does what its reply asks for.
void PollAccount() {
    int status = 0;
    char body[COOP_ACCOUNT_REPLY_MAX];
    char error[160];
    int apply;

    if (!sAccountTriedRestore) {
        char server[COOP_ACCOUNT_URL_MAX + 1];

        sAccountTriedRestore = true;
        Account_ServerForRequest(server, sizeof(server));
        if ((sAccountSavedToken[0] != '\0') && (sAccountUser[0] != '\0') && (server[0] != '\0')) {
            if (CoopAccount_BeginRestore(&sAccount, server, sAccountSavedToken, &sAccountRequest)) {
                Account_Send();
            }
        }
    }
    if (!CoopAccountHttp_Busy() || !CoopAccountHttp_Poll(&status, body, sizeof(body), error, sizeof(error))) {
        return;
    }
    apply = CoopAccount_HandleReply(&sAccount, status, body, error);
    if ((apply & COOP_ACCOUNT_APPLY_PROFILE) != 0) {
        Account_ApplyProfile(sAccount.profile);
        Account_RememberSignIn();
    } else if ((apply & COOP_ACCOUNT_APPLY_SIGNED_OUT) != 0) {
        Account_ForgetSignIn();
    }
}

// The Account box at the top of the Open Net tab. Signed out: server address (empty uses the Open Net server's name
// over https), username, password, Sign in and Create account. Signed in: who, Sync profile to account, Sign out. The
// status line is always shown.
void DrawAccount() {
    if (!sAccount.signedIn) {
        DrawField("account-server", "Account server", sAccountServer, sizeof(sAccountServer), ImGuiInputTextFlags_None);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("An account server address, http://... or https://.... Empty: https:// with the name of "
                              "the Open Net server below.");
        }
        DrawField("account-user", "Username", sAccountUser, sizeof(sAccountUser), ImGuiInputTextFlags_None);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("3 to 20 letters, digits or _.");
        }
        DrawField("account-pass", "Password", sAccountPassword, sizeof(sAccountPassword), ImGuiInputTextFlags_Password);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("8 to 64 characters. The password goes to the account server and is not kept.");
        }
        if (Button("account-sign-in", "Sign in", !sAccount.waiting)) {
            Account_SignIn(false);
        }
        if (Button("account-create", "Create account", !sAccount.waiting)) {
            Account_SignIn(true);
        }
    } else {
        char line[COOP_ACCOUNT_USER_MAX + 32];

        snprintf(line, sizeof(line), "Signed in as %s.", sAccount.user);
        if (strcmp(sAccount.status, line) != 0) {
            Text("account-name", line); // shown when the status line says something else
        }
        if (Button("account-push", "Sync profile to account", !sAccount.waiting)) {
            Account_Push();
        }
        if (Button("account-sign-out", "Sign out", !sAccount.waiting)) {
            Account_SignOut();
        }
    }
    Text("account-status", sAccount.status);
    Text("account-model-note", "Your account keeps your name, picture, ship colors and wingman. It does not keep the ship model.");
    UIWidgets::PaddedSeparator();
}

void DrawOpenNet() {
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float joinWidth = ButtonWidth("Join Open Net");
    const float hostWidth = ButtonWidth("Host on Open Net");
    const float publicWidth = ButtonWidth("Host public room");
    float used = 0.0f;
    const float rowWidth = ImGui::GetContentRegionAvail().x;

    DrawAccount();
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
        RememberLastRoom();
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
        RememberLastRoom();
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

// The Steam tab (WP-26): host or join by Steam name or Steam ID, with no port forwarding and no relay server. Your own
// Steam name shows; when Steam is not ready the line says why. Check Steam and Host on Steam share one row, and Host's
// Steam name and Join with Steam name share another, like the relay controls, so every Steam control stays inside the
// window's default size (420 x 700). Below them the Public games list (open Steam Co-op lobbies and Open Net public
// rooms published on Steam, each with a Join button) and the Steam friends list.
void DrawSteam(const CoopMenuView& view) {
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float rowWidth = ImGui::GetContentRegionAvail().x;
    const float checkWidth = ButtonWidth("Check Steam");
    const float hostWidth = ButtonWidth("Host on Steam");
    const float joinWidth = ButtonWidth("Join with Steam name");
    float used;

    // The Public games list loads when the tab shows with Steam OK, refreshes itself while the tab stays open, and is
    // watched while it is shown.
    CoopMenu_PublicGamesShown(&sMenu, SDL_GetTicks());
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
        RememberLastRoom();
        CoopMenu_HostSteam(&sMenu);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Hosts on Steam. The window then shows your Steam name; other players can join by typing "
                          "it, and Invite friends opens the Steam invite window.");
    }
    CoopMenu_SetSteamFriendsOnly(&sMenu,
                                 VoiceCheckbox("steam-friends-only", "Friends only", kSteamFriendsOnlyCvar, false,
                                               "Host a friends-only Steam lobby: only your Steam friends see it in "
                                               "their friends list or can join from an invite. It is not shown in the "
                                               "Public games list, and other players cannot find it by name."));
    if (view.steamText[0] != '\0') {
        Text("steam-status", view.steamText);
    }
    // The same row layout as the room code above: the label, the field, then the button.
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Host's Steam name");
    ImGui::SameLine();
    {
        const float fieldWidth = ImGui::GetContentRegionAvail().x - joinWidth - spacing;

        ImGui::SetNextItemWidth((fieldWidth > 80.0f) ? fieldWidth : 80.0f);
    }
    ImGui::InputText("##steam-host-name", sSteamHostName, sizeof(sSteamHostName), ImGuiInputTextFlags_AutoSelectAll);
    CoopMenuDriver_Item("steam-host-name", "Host's Steam name", true);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("The Steam name of the player who hosts, as their Co-op window shows it after Host on "
                          "Steam. Capitals do not matter. A 17-digit Steam ID also works. Friends on Steam can also "
                          "join from the Steam friends list below.");
    }
    ImGui::SameLine();
    if (ButtonSized("join-steam", "Join with Steam name", true, joinWidth)) {
        sCopyMessage[0] = '\0';
        CoopMenu_SetName(&sMenu, sName);
        CoopMenu_JoinSteam(&sMenu, sSteamHostName, SDL_GetTicks());
    }
    // Public games: the open Steam Co-op lobbies and the Open Net public rooms published on Steam. One line each with
    // the host's name, player count and version, and Join and Block buttons. CoopMenu_PublicGamesShown loads the list
    // when the tab shows with Steam OK and refreshes it in the background while the tab stays open; Refresh public
    // games asks for it at once.
    if (view.steamLobbies) {
        UIWidgets::PaddedSeparator();
        ImGui::TextUnformatted("Public games");
        if (Button("steam-refresh-games", "Refresh public games", !view.publicGamesLooking)) {
            CoopMenu_RefreshPublicGames(&sMenu);
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Lists the open Steam Co-op games and the Open Net public rooms that are published on "
                              "Steam, with the host's name, player count and version. Full games are left out. The "
                              "list also refreshes itself while this tab stays open.");
        }
        if (view.publicGamesLooking) {
            Text("steam-public-games-result",
                 (view.publicGameCount > 0) ? "Refreshing public games..." : "Looking for public games...");
        } else if (view.publicGamesSearched && (view.publicGamesError[0] != '\0')) {
            Text("steam-public-games-result", view.publicGamesError);
        } else if (view.publicGamesSearched && (view.publicGameCount <= 0)) {
            Text("steam-public-games-result", "No public games are open now.");
        } else if (!view.publicGamesSearched) {
            Text("steam-public-games-none", "Click Refresh public games to see open Steam Co-op lobbies and Open Net "
                                             "rooms.");
        }
        for (int32_t i = 0; i < view.publicGameCount; i++) {
            const CoopMenuPublicGame& g = view.publicGameList[i];
            char line[COOP_MENU_LINE_SIZE];
            char rowId[48];
            char joinId[56];
            char blockId[56];
            const char* host =
                (g.hostName[0] != '\0') ? g.hostName : ((g.hostId[0] != '\0') ? g.hostId : "Unknown host");
            const char* version = (g.version[0] != '\0') ? g.version : "version unknown";
            const char* mismatch = g.nameMismatch ? " - lobby name differs from Steam name" : "";
            const bool canJoin =
                (view.phase == COOP_MENU_IDLE) &&
                (g.openNet ? ((g.openNetServer[0] != '\0') && (g.openNetRoom[0] != '\0')) : (g.hostId[0] != '\0'));

            if (g.openNet) {
                snprintf(line, sizeof(line), "%s - %u/%u players - %s - Open Net room%s", host, (unsigned) g.players,
                         (unsigned) g.maxPlayers, version, mismatch);
            } else {
                snprintf(line, sizeof(line), "%s - %u/%u players - %s%s", host, (unsigned) g.players,
                         (unsigned) g.maxPlayers, version, mismatch);
            }
            snprintf(rowId, sizeof(rowId), "steam-public-game-%d", (int) i);
            Text(rowId, line);
            ImGui::SameLine();
            snprintf(joinId, sizeof(joinId), "steam-public-game-join-%d", (int) i);
            if (ButtonSized(joinId, "Join", canJoin, ButtonWidth("Join"))) {
                sCopyMessage[0] = '\0';
                CoopMenu_SetName(&sMenu, sName);
                CoopMenu_JoinPublicGame(&sMenu, i, SDL_GetTicks());
            }
            ImGui::SameLine();
            snprintf(blockId, sizeof(blockId), "steam-public-game-block-%d", (int) i);
            if (ButtonSized(blockId, "Block", g.hostId[0] != '\0', ButtonWidth("Block"))) {
                if (CoopMenu_BlockSteamId(&sMenu, g.hostId)) {
                    SaveBlockedPlayers();
                }
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Block this host: hides their games from the Public games list and refuses joins to "
                                  "them until you unblock them.");
            }
        }
    }
    if (view.blockedCount > 0) {
        ImGui::TextUnformatted("Blocked players");
        for (int32_t i = 0; i < view.blockedCount; i++) {
            char rowId[48];
            char unblockId[56];

            snprintf(rowId, sizeof(rowId), "steam-blocked-%d", (int) i);
            Text(rowId, view.blockedIds[i]);
            ImGui::SameLine();
            snprintf(unblockId, sizeof(unblockId), "steam-blocked-unblock-%d", (int) i);
            if (ButtonSized(unblockId, "Unblock", true, ButtonWidth("Unblock"))) {
                if (CoopMenu_UnblockSteamId(&sMenu, view.blockedIds[i])) {
                    SaveBlockedPlayers();
                }
            }
        }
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

// Full color picker: three 0 to 255 sliders for the custom primary or accent RGB of one local seat. Each slider is a
// widget for menu_test.py (ship-custom-r/g/b and ship-accent-r/g/b).
void DrawCustomColorSliders(const char* prefix, int local, const uint8_t current[3], bool accentRole) {
    static const char* const sChannelLabels[3] = { "Red", "Green", "Blue" };
    static const char* const sChannelIds[3] = { "r", "g", "b" };
    int values[3] = { current[0], current[1], current[2] };
    bool changed = false;
    {
        float picker[3] = { current[0] / 255.0f, current[1] / 255.0f, current[2] / 255.0f };
        char hidden[48];
        char itemId[48];

        snprintf(hidden, sizeof(hidden), "##%s-picker", prefix);
        snprintf(itemId, sizeof(itemId), "%s-picker", prefix);
        ImGui::SetNextItemWidth(-1.0f);
        if (ImGui::ColorEdit3(hidden, picker,
                              ImGuiColorEditFlags_Uint8 | ImGuiColorEditFlags_DisplayRGB |
                                  ImGuiColorEditFlags_PickerHueWheel)) {
            for (int i = 0; i < 3; i++) {
                int v = (int) (picker[i] * 255.0f + 0.5f);
                values[i] = (v < 0) ? 0 : ((v > 255) ? 255 : v);
            }
            changed = true;
        }
        CoopMenuDriver_Item(itemId, accentRole ? "Accent color picker" : "Custom color picker", true);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Click the color square to open the full picker (hue, saturation, value), or use the RGB "
                              "sliders below.");
        }
    }

    for (int i = 0; i < 3; i++) {
        char hidden[48];
        char itemId[48];
        char label[32];

        snprintf(hidden, sizeof(hidden), "##%s-%s", prefix, sChannelIds[i]);
        snprintf(itemId, sizeof(itemId), "%s-%s", prefix, sChannelIds[i]);
        snprintf(label, sizeof(label), "%s: %s", accentRole ? "Accent" : "Custom", sChannelLabels[i]);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(sChannelLabels[i]);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-1.0f);
        if (ImGui::SliderInt(hidden, &values[i], 0, 255)) {
            changed = true;
        }
        CoopMenuDriver_Item(itemId, label, true);
    }
    if (changed) {
        uint8_t rgb[3] = { (uint8_t) values[0], (uint8_t) values[1], (uint8_t) values[2] };

        if (accentRole) {
            CoopMenu_SetSeatShipAccentCustom(&sMenu, local, rgb);
        } else {
            CoopMenu_SetSeatShipCustom(&sMenu, local, rgb);
        }
    }
}

// One local seat's ship color scheme in the lobby: the presets and Custom in one dropdown, each entry a widget for
// menu_test.py. The preview beside it shows both colors.
void DrawShipCombo(const char* id, const char* label, int local, int32_t current, int32_t accent,
                   const uint8_t custom[3], const uint8_t accentCustom[3]) {
    char hidden[32];
    uint8_t primary[3];
    uint8_t accentRgb[3];

    snprintf(hidden, sizeof(hidden), "##%s", id);
    ResolveMenuColors((uint8_t) current, (uint8_t) accent, custom, accentCustom, primary, accentRgb);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    ImGui::SameLine();
    DrawShipPreviewColors(primary, accentRgb, 2.0f);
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
    if ((current == COOP_SHIP_SCHEME_CUSTOM) || (accent == COOP_SHIP_ACCENT_CUSTOM)) {
        if (current == COOP_SHIP_SCHEME_CUSTOM) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted("Custom color");
            DrawCustomColorSliders((local == 0) ? "ship-custom" : "ship-custom2", local, custom, false);
        }
        if (accent == COOP_SHIP_ACCENT_CUSTOM) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted("Custom accent");
            DrawCustomColorSliders((local == 0) ? "ship-accent" : "ship-accent2", local,
                                   accentCustom, true);
        }
    }
}

// One local seat's ship model in the lobby: the game's own ships in one dropdown, each entry a widget for menu_test.py.
void DrawShipModelCombo(const char* id, const char* label, int local, int32_t current) {
    char hidden[32];

    snprintf(hidden, sizeof(hidden), "##%s", id);
    if ((current < 0) || (current >= COOP_SHIP_MODEL_COUNT)) {
        current = COOP_SHIP_MODEL_ARWING;
    }
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1.0f);
    const bool open = ImGui::BeginCombo(hidden, CoopShipModel_Name((uint8_t) current));
    CoopMenuDriver_Item(id, CoopShipModel_Name((uint8_t) current), true);
    if (open) {
        for (int32_t i = 0; i < COOP_SHIP_MODEL_COUNT; i++) {
            char itemId[48];
            const char* name = CoopShipModel_Name((uint8_t) i);

            if (local == 0) {
                snprintf(itemId, sizeof(itemId), "ship-model-%d", (int) i);
            } else {
                snprintf(itemId, sizeof(itemId), "ship-model2-%d", (int) i);
            }
            if (ImGui::Selectable(name, i == current)) {
                CoopMenu_SetSeatShipModel(&sMenu, local, (uint8_t) i);
            }
            CoopMenuDriver_Item(itemId, name, true);
        }
        ImGui::EndCombo();
    }
}

// Two-color vehicles: the accent dropdown of one local seat. Entry 0 is "Match primary"; 1 to 8 are the presets and 9
// is Custom.
void DrawShipAccentCombo(const char* id, const char* label, int local, int32_t accent) {
    char hidden[32];

    snprintf(hidden, sizeof(hidden), "##%s", id);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1.0f);
    const bool open = ImGui::BeginCombo(hidden, CoopShipAccent_Name((uint8_t) accent));
    CoopMenuDriver_Item(id, CoopShipAccent_Name((uint8_t) accent), true);
    if (open) {
        for (int32_t i = 0; i < COOP_SHIP_ACCENT_COUNT; i++) {
            char itemId[48];
            const char* name = CoopShipAccent_Name((uint8_t) i);

            if (local == 0) {
                snprintf(itemId, sizeof(itemId), "ship-accent-%d", (int) i);
            } else {
                snprintf(itemId, sizeof(itemId), "ship-accent2-%d", (int) i);
            }
            if (ImGui::Selectable(name, i == accent)) {
                CoopMenu_SetSeatShipAccent(&sMenu, local, (uint8_t) i);
            }
            CoopMenuDriver_Item(itemId, name, true);
        }
        ImGui::EndCombo();
    }
}

// Profile controls: slot combo, Load and Save; the Settings tab also shows the profile name field and the preferred
// wingman choice. Shared by the Settings tab and the lobby's ship color section.
void DrawProfileControls(bool full) {
    char current[COOP_ROOM_PRESET_NAME + 16];
    const SavedProfile& saved = sProfiles[sProfileIndex];

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Profile");
    ImGui::SameLine();
    {
        const float spacing = ImGui::GetStyle().ItemSpacing.x;
        const float comboWidth = ImMax(ImGui::GetContentRegionAvail().x - ButtonCompactWidth("Load") -
                                           ButtonCompactWidth("Save") - (spacing * 2.0f), 90.0f);

        if (saved.used) {
            snprintf(current, sizeof(current), "%d: %s", sProfileIndex + 1, saved.name);
        } else {
            snprintf(current, sizeof(current), "%d: (empty)", sProfileIndex + 1);
        }
        ImGui::SetNextItemWidth(comboWidth);
        if (ImGui::BeginCombo("##profile-slot", current)) {
            for (int i = 0; i < COOP_ROOM_PRESET_COUNT; i++) {
                char label[COOP_ROOM_PRESET_NAME + 16];
                char itemId[32];

                if (sProfiles[i].used) {
                    snprintf(label, sizeof(label), "%d: %s", i + 1, sProfiles[i].name);
                } else {
                    snprintf(label, sizeof(label), "%d: (empty)", i + 1);
                }
                snprintf(itemId, sizeof(itemId), "profile-slot-%d", i + 1);
                if (ImGui::Selectable(label, i == sProfileIndex)) {
                    sProfileIndex = i;
                    snprintf(sProfileName, sizeof(sProfileName), "%s", sProfiles[i].name);
                    sProfileMessage[0] = '\0';
                }
                CoopMenuDriver_Item(itemId, label, true);
            }
            ImGui::EndCombo();
        }
        CoopMenuDriver_Item("profile-slot", current, true);
        ImGui::SameLine();
        if (ButtonCompact("profile-load", "Load", saved.used)) {
            LoadProfile(sProfileIndex);
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Loads the profile: both names, pictures, ship colors, ship models and preferred wingman.");
        }
        ImGui::SameLine();
        if (ButtonCompact("profile-save", "Save")) {
            SaveProfile(sProfileIndex, sProfileName);
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(
                "Saves the current names, pictures, ship colors, ship models and preferred wingman into the chosen slot.");
        }
    }
    if (full) {
        const float spacing = ImGui::GetStyle().ItemSpacing.x;
        const float nameWidth = ImMax(ImGui::GetContentRegionAvail().x - ButtonCompactWidth("Delete") - spacing, 90.0f);

        ImGui::SetNextItemWidth(nameWidth);
        ImGui::InputTextWithHint("##profile-name", "Profile name, e.g. Main", sProfileName, sizeof(sProfileName),
                                 ImGuiInputTextFlags_AutoSelectAll);
        CoopMenuDriver_Item("profile-name", "Profile name", true);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("The name saved with the chosen profile slot. Empty uses Profile N.");
        }
        ImGui::SameLine();
        if (ButtonCompact("profile-delete", "Delete", saved.used)) {
            DeleteProfile(sProfileIndex);
        }
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Preferred wingman");
        ImGui::SameLine();
        {
            const char* currentPick = (sPreferredPick == 0) ? "None" : CoopSession_CharacterName(sPreferredPick);

            ImGui::SetNextItemWidth(-1.0f);
            if (ImGui::BeginCombo("##preferred-wingman", currentPick)) {
                const uint8_t picks[4] = { 0, COOP_CHARACTER_FALCO, COOP_CHARACTER_SLIPPY, COOP_CHARACTER_PEPPY };

                for (int i = 0; i < 4; i++) {
                    const char* name = (picks[i] == 0) ? "None" : CoopSession_CharacterName(picks[i]);
                    char itemId[40];

                    snprintf(itemId, sizeof(itemId), "preferred-wingman-%d", (int) picks[i]);
                    if (ImGui::Selectable(name, picks[i] == sPreferredPick)) {
                        sPreferredPick = picks[i];
                        CoopMenu_SetPreferredPick(&sMenu, sPreferredPick);
                        CVarSetInteger(kPreferredPickCvar, sPreferredPick);
                        SaveCvars();
                    }
                    CoopMenuDriver_Item(itemId, name, true);
                }
                ImGui::EndCombo();
            }
            CoopMenuDriver_Item("preferred-wingman", currentPick, true);
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("When this player joins a room, asks the host for this wingman if it is free.");
            }
        }
    }
    if (sProfileMessage[0] != '\0') {
        Text("profile-message", sProfileMessage);
    }
}

// Picks a preset primary color no other present player uses for the local seat `local` (0 or 1).
void AutoPickUnusedColor(const CoopMenuView& view, int local) {
    bool used[COOP_SHIP_SCHEME_PRESETS] = {};
    const int32_t selfSeat = (local == 0) ? (int32_t) view.self : (int32_t) view.self2;

    for (int i = 0; i < COOP_SESSION_PLAYERS; i++) {
        if (!view.players[i].present || (i == selfSeat)) {
            continue;
        }
        if (view.players[i].ship < COOP_SHIP_SCHEME_PRESETS) {
            used[view.players[i].ship] = true;
        }
    }
    int pick = -1;

    for (int i = 1; i < COOP_SHIP_SCHEME_PRESETS; i++) {
        if (!used[i]) {
            pick = i;
            break;
        }
    }
    if (pick < 0) {
        for (int i = 0; i < COOP_SHIP_SCHEME_PRESETS; i++) {
            if (!used[i]) {
                pick = i;
                break;
            }
        }
    }
    if (pick < 0) {
        pick = 1;
    }
    CoopMenu_SetSeatShip(&sMenu, local, (uint8_t) pick);
}

// Full team preview and color-clash helper: every present player's ship preview (the chosen ship model's own picture,
// or the Arwing in the player's colors), name, hero, color and model, with a warning when two players share the same
// primary color.
void DrawTeamPreview(const CoopMenuView& view) {
    int duplicateA = -1;
    int duplicateB = -1;
    uint8_t primary[COOP_SESSION_PLAYERS][3];
    uint8_t accent[COOP_SESSION_PLAYERS][3];

    bool firstPreview = true;
    for (int i = 0; i < COOP_SESSION_PLAYERS; i++) {
        const CoopMenuPlayer& p = view.players[i];
        char base[128];
        char line[160];
        const char* name = (p.name[0] != '\0') ? p.name : "";
        const char* hero = (p.character == COOP_CHARACTER_UNPICKED) ? "no character" : CoopSession_CharacterName(p.character);
        const char* color = CoopShipColor_Name(p.ship);
        const char* accentName = (p.accent == COOP_SHIP_ACCENT_MATCH) ? "" : CoopShipAccent_Name(p.accent);

        if (!p.present) {
            continue;
        }
        ResolveMenuColors(p.ship, p.accent, p.custom, p.accentCustom, primary[i], accent[i]);
        if (firstPreview) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted("Team preview");
            ImGui::SameLine();
            firstPreview = false;
        }
        DrawPlayerShipPreview(p, 2.0f);
        ImGui::SameLine();
        if ((name[0] != '\0') && (accentName[0] != '\0')) {
            snprintf(base, sizeof(base), "P%d %s - %s - %s/%s", i + 1, name, hero, color, accentName);
        } else if (name[0] != '\0') {
            snprintf(base, sizeof(base), "P%d %s - %s - %s", i + 1, name, hero, color);
        } else if (accentName[0] != '\0') {
            snprintf(base, sizeof(base), "P%d %s - %s/%s", i + 1, hero, color, accentName);
        } else {
            snprintf(base, sizeof(base), "P%d %s - %s", i + 1, hero, color);
        }
        // A chosen ship model that is not the Arwing is named at the end: "P2 Sam - Falco - Azure - Wolfen".
        if ((p.model != COOP_SHIP_MODEL_ARWING) && (p.model < COOP_SHIP_MODEL_COUNT)) {
            snprintf(line, sizeof(line), "%s - %s", base, CoopShipModel_Name(p.model));
        } else {
            snprintf(line, sizeof(line), "%s", base);
        }
        {
            char itemId[32];
            snprintf(itemId, sizeof(itemId), "team-preview-%d", i);
            Text(itemId, line);
        }
    }
    for (int i = 0; i < COOP_SESSION_PLAYERS; i++) {
        if (!view.players[i].present) {
            continue;
        }
        for (int j = i + 1; j < COOP_SESSION_PLAYERS; j++) {
            if (!view.players[j].present) {
                continue;
            }
            if ((primary[i][0] == primary[j][0]) && (primary[i][1] == primary[j][1]) &&
                (primary[i][2] == primary[j][2])) {
                duplicateA = i;
                duplicateB = j;
                break;
            }
        }
        if (duplicateA >= 0) {
            break;
        }
    }
    if (duplicateA >= 0) {
        char warning[160];

        snprintf(warning, sizeof(warning), "Color clash: P%d and P%d share the same ship color. Pick an unused color.",
                 duplicateA + 1, duplicateB + 1);
        Text("color-clash", warning);
    }
}

// Follow-up item 11 and 4: this player's ship colors (presets, Custom with RGB sliders and a shareable palette code),
// the second local seat's for a split-screen pair, the team preview and profiles.
void DrawShipScheme(const CoopMenuView& view) {
    const int32_t current = (view.shipScheme < COOP_SHIP_SCHEME_COUNT) ? view.shipScheme : COOP_SHIP_SCHEME_DEFAULT;
    const int32_t accent = (view.shipAccent < COOP_SHIP_ACCENT_COUNT) ? view.shipAccent : COOP_SHIP_ACCENT_MATCH;

    UIWidgets::PaddedSeparator();
    DrawShipModelCombo("ship-model", "Ship model", 0, view.shipModel);
    DrawShipCombo("ship-color", "Ship color", 0, current, accent, view.shipCustom, view.shipAccentCustom);
    DrawShipAccentCombo("ship-accent", "Accent color", 0, accent);
    if (view.showChoices2) {
        const int32_t current2 = (view.shipScheme2 < COOP_SHIP_SCHEME_COUNT) ? view.shipScheme2 : COOP_SHIP_SCHEME_DEFAULT;
        const int32_t accent2 = (view.shipAccent2 < COOP_SHIP_ACCENT_COUNT) ? view.shipAccent2 : COOP_SHIP_ACCENT_MATCH;

        DrawShipModelCombo("ship-model2", "2nd player ship model", 1, view.shipModel2);
        DrawShipCombo("ship-color2", "2nd player ship color", 1, current2, accent2, view.shipCustom2,
                      view.shipAccentCustom2);
        DrawShipAccentCombo("ship-accent2", "2nd player accent color", 1, accent2);
    }
    Text("ship-model-note", "A chosen ship uses its own textures; the ship color paints only the Arwing.");
    Text("ship-mod-note", "A local ship mod (tools/coop/ship_swap.py) changes only the Arwing; a ship chosen here keeps the game's own model.");
    {
        const bool clash = [&view]() {
            for (int i = 0; i < COOP_SESSION_PLAYERS; i++) {
                if (!view.players[i].present) {
                    continue;
                }
                for (int j = i + 1; j < COOP_SESSION_PLAYERS; j++) {
                    if (!view.players[j].present) {
                        continue;
                    }
                    if ((view.players[i].rgb[0] == view.players[j].rgb[0]) &&
                        (view.players[i].rgb[1] == view.players[j].rgb[1]) &&
                        (view.players[i].rgb[2] == view.players[j].rgb[2])) {
                        return true;
                    }
                }
            }
            return false;
        }();

        if (ButtonCompact("auto-color", "Unused color", clash)) {
            AutoPickUnusedColor(view, 0);
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Picks a primary color no other player in the room uses.");
        }
        if (view.showChoices2) {
            ImGui::SameLine();
            if (ButtonCompact("auto-color2", "Unused color 2", clash)) {
                AutoPickUnusedColor(view, 1);
            }
        }
        ImGui::SameLine();
        if (ButtonCompact("palette-share", "Share palette")) {
            sPaletteShareOpen = !sPaletteShareOpen;
            sPaletteMessage[0] = '\0';
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Copy or paste a ship palette as readable text.");
        }
        if (sPaletteShareOpen) {
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputTextWithHint("##palette-code", "Palette code: copy or paste STARSHIP-COLOR-1|...", sPaletteCode,
                                 sizeof(sPaletteCode));
        CoopMenuDriver_Item("palette-code", "Palette code", true);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("A shareable palette code: your ship color and accent color as readable text.");
        }
        if (ButtonCompact("palette-copy", "Copy palette")) {
            char code[COOP_SHIP_PALETTE_CODE_SIZE];

            if (CoopShipColor_FormatPalette((uint8_t) current, (uint8_t) accent, view.shipCustom, view.shipAccentCustom,
                                            code, sizeof(code))) {
                snprintf(sPaletteCode, sizeof(sPaletteCode), "%s", code);
                if (CopyToClipboard(code)) {
                    snprintf(sPaletteMessage, sizeof(sPaletteMessage), "Palette copied.");
                } else {
                    snprintf(sPaletteMessage, sizeof(sPaletteMessage), "Could not copy. Select the code and copy it yourself.");
                }
            }
        }
        ImGui::SameLine();
        if (ButtonCompact("palette-import", "Import palette", sPaletteCode[0] != '\0')) {
            uint8_t scheme = 0;
            uint8_t accentChoice = 0;
            uint8_t primaryRgb[3];
            uint8_t accentRgb[3];
            char why[128];

            if (!CoopShipColor_ParsePalette(sPaletteCode, &scheme, &accentChoice, primaryRgb, accentRgb, why,
                                            sizeof(why))) {
                snprintf(sPaletteMessage, sizeof(sPaletteMessage), "%s", why);
            } else {
                CoopMenu_SetSeatShipCustom(&sMenu, 0, primaryRgb);
                CoopMenu_SetSeatShipAccentCustom(&sMenu, 0, accentRgb);
                CoopMenu_SetSeatShip(&sMenu, 0, scheme);
                CoopMenu_SetSeatShipAccent(&sMenu, 0, accentChoice);
                snprintf(sPaletteMessage, sizeof(sPaletteMessage), "Palette imported.");
            }
        }
        ImGui::SameLine();
        if (ButtonCompact("palette-close", "Close")) {
            sPaletteShareOpen = false;
        }
        }
        if (sPaletteMessage[0] != '\0') {
            Text("palette-message", sPaletteMessage);
        }
    }
    DrawTeamPreview(view);
    UIWidgets::PaddedSeparator();
    DrawProfileControls(false);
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

    // Split-screen layout: the two views stacked or side by side, and which player is in the first view.
    {
        static const char* kLayouts[2] = { "Stacked (top and bottom)", "Side by side (left and right)" };
        const int32_t layout = CoopSplit_Layout();
        bool swap = CoopSplit_Swap() != 0;
        char itemId[48];

        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("View layout");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-1.0f);
        const bool open = ImGui::BeginCombo("##split-layout", kLayouts[layout]);
        CoopMenuDriver_Item("split-layout", kLayouts[layout], true);
        if (open) {
            for (int32_t i = 0; i < 2; i++) {
                snprintf(itemId, sizeof(itemId), "split-layout-%d", (int) i);
                if (ImGui::Selectable(kLayouts[i], layout == i)) {
                    CVarSetInteger("gCoopSplitLayout", i);
                    SaveCvars();
                }
                CoopMenuDriver_Item(itemId, kLayouts[i], true);
            }
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Stacked puts one view above the other. Side by side puts one view left and one right.");
        }
        if (ImGui::Checkbox("Swap the two views###split-swap", &swap)) {
            CVarSetInteger("gCoopSplitSwap", swap ? 1 : 0);
            SaveCvars();
        }
        CoopMenuDriver_Item("split-swap", "Swap the two views", true);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Shows player 2 in the top or left view and player 1 in the bottom or right view.");
        }
    }

    // With one gamepad connected, which player uses it: the other player gets the keyboard and mouse.
    {
        static const char* kPlayers[2] = { "Player 1", "Player 2" };
        const int32_t padPlayer = CoopSplit_SinglePadPlayer();
        char itemId[48];

        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("One gamepad drives");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-1.0f);
        const bool open = ImGui::BeginCombo("##split-pad", kPlayers[padPlayer - 1]);
        CoopMenuDriver_Item("split-pad", kPlayers[padPlayer - 1], true);
        if (open) {
            for (int32_t i = 0; i < 2; i++) {
                snprintf(itemId, sizeof(itemId), "split-pad-%d", (int) i);
                if (ImGui::Selectable(kPlayers[i], padPlayer == (i + 1))) {
                    CVarSetInteger("gCoopSplitPadPlayer", i + 1);
                    SaveCvars();
                }
                CoopMenuDriver_Item(itemId, kPlayers[i], true);
            }
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("In split screen with one gamepad, the player who uses it; the other player uses the "
                              "keyboard and mouse. With two gamepads, player 1 uses gamepad 1 and player 2 gamepad 2. "
                              "With mouse aim on, the mouse aims for the player picked under Mouse aim controls in "
                              "Settings.");
        }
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
        RememberLastRoom();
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
            CoopMenuGame_SyncRules();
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
// Controller: one button for a player whose pad or keys do not work or were changed by mistake. It puts player 1 and
// player 2's controls back to the defaults (keyboard, mouse and gamepad) and turns off Menubar Controller Navigation,
// which stops a gamepad from playing while the F1 menu bar is open.
void ResetControls() {
    std::shared_ptr<Ship::Context> context = Ship::Context::GetInstance();
    std::shared_ptr<Ship::ControlDeck> deck = context ? context->GetControlDeck() : nullptr;
    int port;

    for (port = 0; port < 2; port++) {
        std::shared_ptr<Ship::Controller> controller =
            (deck != nullptr) ? deck->GetControllerByPort((uint8_t) port) : nullptr;

        if (controller == nullptr) {
            continue;
        }
        controller->ClearAllMappings();
        Ship::ControlDeck::AddDefaultMappingsForPort(controller, (uint8_t) port);
    }
    CVarSetInteger("gControlNav", 0);
    if ((context != nullptr) && (context->GetWindow() != nullptr) && (context->GetWindow()->GetGui() != nullptr)) {
        // The F1 menu bar's pad navigation follows the setting at once.
        context->GetWindow()->GetGui()->UpdateGamepadNavigationFlag();
    }
    SaveCvars();
}

void DrawControls() {
    UIWidgets::PaddedSeparator();
    if (Button("controls-reset", "Reset controller settings")) {
        ResetControls();
        sControlsReset = true;
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Puts player 1 and player 2's controls back to the defaults: keyboard, mouse and gamepad "
                          "mappings, and Menubar Controller Navigation off.");
    }
    if (sControlsReset) {
        Text("controls-message", kControlsMessage);
    }
}

void DrawSettings() {
    UIWidgets::PaddedSeparator();
    DrawName();
    UIWidgets::PaddedSeparator();
    DrawPicture();
    UIWidgets::PaddedSeparator();
    DrawWebcam();
    UIWidgets::PaddedSeparator();
    DrawPicture2();
    UIWidgets::PaddedSeparator();
    // Follow-up item 6: keep classic character portraits or names in the radio box and team status, or use only one.
    VoiceCheckbox("player-pictures", "Player pictures in radio box and team status", "gCoopPlayerPictures", true,
                  "Show a player's own picture instead of Fox, Falco, Slippy or Peppy in the radio box and team status. "
                  "Turn off to keep the classic character portraits there.");
    VoiceCheckbox("player-names", "Player names in radio box and team status", "gCoopPlayerNames", true,
                  "Show a player's own name in the radio box, in the names inside radio text, and in team status. Turn "
                  "off to keep the classic character names there.");
    // Talking pictures: the picture flips with a squashed copy while the player's radio line is on screen or voice chat
    // hears them, as Fox's radio portrait moves with his voice (avatar.c, picture_talk.c).
    VoiceCheckbox("picture-talk", "Pictures move when players talk", "gCoopPictureTalk", true,
                  "While a player's radio line is on screen, or voice chat hears that player, their picture flips with "
                  "a slightly moved copy, as Fox's portrait does when he talks. Turn off to keep the pictures still.");
    VoiceCheckbox("team-health", "Team health bars during play", "gCoopTeamHealth", true,
                  "Show Falco, Slippy and Peppy health bars at the right of the screen while you fly. Turn off to see "
                  "them only on the level start, pause and level clear screens.");
    // Display scaling: the co-op overlays' size, 50 to 150 percent (100 keeps the original size).
    UIWidgets::CVarSliderInt("Name tag and shield bar scale (%)", "gCoopTagScale", 50, 150, 100);
    CoopMenuDriver_Item("tag-scale", "Name tag and shield bar scale (%)", true);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Scales the name tags and shield bars over the other ships, 50 to 150 percent.");
    }
    UIWidgets::CVarSliderInt("Team health scale (%)", "gCoopTeamHealthScale", 50, 150, 100);
    CoopMenuDriver_Item("team-health-scale", "Team health scale (%)", true);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Scales the always-on team health bars, 50 to 150 percent.");
    }
    UIWidgets::PaddedSeparator();
    DrawProfileControls(true);
    {
        bool restore = CVarGetInteger(kRestoreRoomCvar, 1) != 0;

        UIWidgets::PushStyleCheckbox();
        if (ImGui::Checkbox("Restore last room setup###restore-room", &restore)) {
            CVarSetInteger(kRestoreRoomCvar, restore ? 1 : 0);
            SaveCvars();
        }
        UIWidgets::PopStyleCheckbox();
        CoopMenuDriver_Item("restore-room", "Restore last room setup", true);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("When the game starts, loads the room settings, game mode and start level you last hosted.");
        }
    }
    DrawMouseAim();
    DrawControls();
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
        const float rowStartX = ImGui::GetCursorPosX();
        DrawShipSwatchRgb(view.players[i].rgb, 22.0f);
        if ((view.players[i].accent > COOP_SHIP_ACCENT_MATCH) && (view.players[i].accent < COOP_SHIP_ACCENT_COUNT)) {
            uint8_t primaryRgb[3];
            uint8_t accentRgb[3];

            ResolveMenuColors(view.players[i].ship, view.players[i].accent, view.players[i].custom,
                              view.players[i].accentCustom, primaryRgb, accentRgb);
            ImGui::SameLine();
            DrawShipSwatchRgb(accentRgb, 22.0f);
        }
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
            TextColored(ids[i], line, view.players[i].rgb);
            const bool showMute = !self;
            const bool showRemove = (view.phase == COOP_MENU_HOSTING) && (i > 0);
            if (showMute || showRemove) {
                const char* muteLabel = muted ? "Unmute" : "Mute";
                const float spacing = ImGui::GetStyle().ItemSpacing.x;
                float need = showMute ? ButtonCompactWidth(muteLabel) : 0.0f;

                if (showRemove) {
                    need += (showMute ? spacing : 0.0f) + ButtonCompactWidth("Remove");
                }
                // Stay on the text line when both buttons fit; a long name moves them to the next line.
                const float contentRight = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
                if (ImGui::GetItemRectMax().x + spacing + need <= contentRight + 1.0f) {
                    ImGui::SameLine();
                } else {
                    ImGui::NewLine();
                    ImGui::SetCursorPosX(rowStartX + 28.0f);
                }
                // Follow-up item 4: a quick mute toggle for each remote player in the player list.
                if (showMute) {
                    char muteId[40];

                    snprintf(muteId, sizeof(muteId), "player-mute-%d", i);
                    if (ButtonCompact(muteId, muteLabel)) {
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
                    if (showRemove) {
                        ImGui::SameLine();
                    }
                }
                // Follow-up item 4: the host can remove a client from the room.
                if (showRemove) {
                    char removeId[40];

                    snprintf(removeId, sizeof(removeId), "player-remove-%d", i);
                    if (ButtonCompact(removeId, "Remove")) {
                        CoopMenu_RemovePlayer(&sMenu, i);
                    }
                    if (ImGui::IsItemHovered()) {
                        ImGui::SetTooltip(
                            "Removes player %d from the room. In a level the level starts again for the others.", i + 1);
                    }
                }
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
    {
        const char* roomLabel = view.roomClosed ? "Open room" : "Close room";

        if (ButtonSized("room-open-toggle", roomLabel, true, ButtonWidth(roomLabel))) {
            CoopMenu_SetRoomClosed(&sMenu, !view.roomClosed);
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("A closed room refuses new players. Players in it stay, and a player who was in it can "
                              "still come back.");
        }
    }
    // Life count: Default keeps the game's own count; 1 to 9 sets the shared pool or each human's lives.
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Lives");
    ImGui::SameLine();
    {
        const uint8_t lives = (view.lives <= COOP_RULES_LIVES_MAX) ? view.lives : COOP_RULES_LIVES_DEFAULT;
        char current[24];

        if (lives == COOP_RULES_LIVES_DEFAULT) {
            snprintf(current, sizeof(current), "Default");
        } else {
            snprintf(current, sizeof(current), "%u", (unsigned) lives);
        }
        ImGui::SetNextItemWidth(72.0f);
        if (ImGui::BeginCombo("##lives", current)) {
            for (int n = COOP_RULES_LIVES_DEFAULT; n <= COOP_RULES_LIVES_MAX; n++) {
                char label[24];
                char id[32];

                if (n == COOP_RULES_LIVES_DEFAULT) {
                    snprintf(label, sizeof(label), "Default");
                } else {
                    snprintf(label, sizeof(label), "%d", n);
                }
                snprintf(id, sizeof(id), "lives-%d", n);
                if (ImGui::Selectable(label, n == (int) lives)) {
                    CoopMenu_SetLives(&sMenu, (uint8_t) n);
                }
                CoopMenuDriver_Item(id, label, true);
            }
            ImGui::EndCombo();
        }
        CoopMenuDriver_Item("lives", current, true);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Default keeps the game's own count: 2 plus one per extra player when shared, 2 each "
                              "when separate. A number sets the shared pool or each player's own lives.");
        }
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
    {
        bool shared = view.sharedLives;

        UIWidgets::PushStyleCheckbox();
        if (ImGui::Checkbox("Shared lives###shared-lives", &shared)) {
            CoopMenu_SetSharedLives(&sMenu, shared);
        }
        UIWidgets::PopStyleCheckbox();
        CoopMenuDriver_Item("shared-lives", "Shared lives", true);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("On: the team shares one pool of lives. Off: every player has two lives of its own.");
        }
    }
    ImGui::SameLine();
    {
        const uint8_t friendly = (view.friendlyFire < COOP_RULES_FRIENDLY_FIRE_COUNT) ? view.friendlyFire
                                                                                     : COOP_RULES_FRIENDLY_FIRE_OFF;
        const float width = 122.0f;

        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Friendly fire");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(width);
        if (ImGui::BeginCombo("##friendly-fire", CoopRules_FriendlyFireName(friendly))) {
            for (int level = COOP_RULES_FRIENDLY_FIRE_OFF; level <= COOP_RULES_FRIENDLY_FIRE_FULL; level++) {
                const char* name = CoopRules_FriendlyFireName(level);
                char id[32];

                snprintf(id, sizeof(id), "friendly-fire-%d", level);
                if (ImGui::Selectable(name, level == (int) friendly)) {
                    CoopMenu_SetFriendlyFire(&sMenu, level);
                }
                CoopMenuDriver_Item(id, name, true);
            }
            ImGui::EndCombo();
        }
        CoopMenuDriver_Item("friendly-fire", CoopRules_FriendlyFireName(friendly), true);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Off: a wingman's fire passes through. Half or Full: human shots and bombs hurt the "
                              "other players for half or all of the damage.");
        }
    }
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Room preset");
    ImGui::SameLine();
    {
        char current[COOP_ROOM_PRESET_NAME + 16];
        const SavedRoomPreset& saved = sRoomPresets[sPresetIndex];
        const float spacing = ImGui::GetStyle().ItemSpacing.x;
        const float presetWidth = ImGui::GetContentRegionAvail().x - ButtonWidth("Save") - ButtonWidth("Load") -
                                  ButtonWidth("Share") - (spacing * 3.0f);

        if (saved.preset.used) {
            snprintf(current, sizeof(current), "%d: %s", sPresetIndex + 1, saved.preset.name);
        } else {
            snprintf(current, sizeof(current), "%d: (empty)", sPresetIndex + 1);
        }
        ImGui::SetNextItemWidth(ImMax(presetWidth, 80.0f));
        if (ImGui::BeginCombo("##room-preset", current)) {
            for (int i = 0; i < COOP_ROOM_PRESET_COUNT; i++) {
                char label[COOP_ROOM_PRESET_NAME + 16];
                char id[32];

                if (sRoomPresets[i].preset.used) {
                    snprintf(label, sizeof(label), "%d: %s", i + 1, sRoomPresets[i].preset.name);
                } else {
                    snprintf(label, sizeof(label), "%d: (empty)", i + 1);
                }
                snprintf(id, sizeof(id), "room-preset-%d", i + 1);
                if (ImGui::Selectable(label, i == sPresetIndex)) {
                    sPresetIndex = i;
                    snprintf(sPresetName, sizeof(sPresetName), "%s", sRoomPresets[i].preset.name);
                    snprintf(sPresetMessage, sizeof(sPresetMessage), "%s", "");
                }
                CoopMenuDriver_Item(id, label, true);
            }
            ImGui::EndCombo();
        }
        CoopMenuDriver_Item("room-preset", current, true);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Saved room setups: balance, shared lives, lives count, friendly fire, player limit, "
                              "late join, ready check, game mode and start level. Pick a slot to load or save.");
        }
        ImGui::SameLine();
        if (ButtonSized("preset-load", "Load", saved.preset.used, ButtonWidth("Load"))) {
            LoadRoomPresetIntoMenu(sPresetIndex);
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Loads the chosen preset into the room settings and the game mode and start level.");
        }
        ImGui::SameLine();
        if (ButtonSized("preset-save", "Save", true, ButtonWidth("Save"))) {
            SaveRoomPreset(sPresetIndex);
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Saves the current room settings into the chosen slot.");
        }
        ImGui::SameLine();
        if (ButtonSized("preset-share", "Share", true, ButtonWidth("Share"))) {
            sPresetShareOpen = !sPresetShareOpen;
            sPresetMessage[0] = '\0';
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Copy or paste a preset as a readable code, to share in chat or keep outside the game.");
        }
    }
    if (sPresetShareOpen) {
    {
        const float spacing = ImGui::GetStyle().ItemSpacing.x;
        const float inputWidth = ImMax(ImGui::GetContentRegionAvail().x - ButtonCompactWidth("Rename") -
                                           ButtonCompactWidth("Delete") - ButtonCompactWidth("Copy") - (spacing * 3.0f),
                                       90.0f);

        ImGui::SetNextItemWidth(inputWidth);
        ImGui::InputTextWithHint("##preset-name", "Preset name, e.g. Boss Rush Night", sPresetName, sizeof(sPresetName),
                                 ImGuiInputTextFlags_AutoSelectAll);
        CoopMenuDriver_Item("preset-name", "Preset name", true);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("The name saved with the chosen slot. Empty uses Preset N.");
        }
        ImGui::SameLine();
        if (ButtonCompact("preset-rename", "Rename")) {
            RenameRoomPreset(sPresetIndex);
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Renames the chosen saved preset to the name in the field.");
        }
        ImGui::SameLine();
        if (ButtonCompact("preset-delete", "Delete", sRoomPresets[sPresetIndex].preset.used)) {
            DeleteRoomPreset(sPresetIndex);
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Deletes the chosen saved preset.");
        }
        ImGui::SameLine();
        if (ButtonCompact("preset-duplicate", "Copy", sRoomPresets[sPresetIndex].preset.used)) {
            DuplicateRoomPreset(sPresetIndex);
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Copies the chosen preset into the first empty slot.");
        }
    }
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputTextWithHint("##preset-code", "Preset code: click Copy code, or paste and Import",
                                 sPresetCode, sizeof(sPresetCode));
        CoopMenuDriver_Item("preset-code", "Preset code", true);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("A readable preset code. Copy code fills it from the chosen slot; paste one and press "
                              "Import.");
        }
        if (ButtonCompact("preset-copy-code", "Copy code", sRoomPresets[sPresetIndex].preset.used)) {
            if (CoopMenu_PresetFormat(&sRoomPresets[sPresetIndex].preset, sRoomPresets[sPresetIndex].mode,
                                      sRoomPresets[sPresetIndex].level, sPresetCode, sizeof(sPresetCode))) {
                if (CopyToClipboard(sPresetCode)) {
                    snprintf(sPresetMessage, sizeof(sPresetMessage), "Preset code copied.");
                } else {
                    snprintf(sPresetMessage, sizeof(sPresetMessage), "Could not copy. Select the code and copy it yourself.");
                }
            }
        }
        ImGui::SameLine();
        if (ButtonCompact("preset-import-code", "Import code")) {
            CoopRoomPreset imported;
            int32_t mode = 0;
            int32_t level = 0;
            char why[128];

            if (!CoopMenu_PresetParse(sPresetCode, &imported, &mode, &level, why, sizeof(why))) {
                snprintf(sPresetMessage, sizeof(sPresetMessage), "%s", why);
            } else if ((mode < 0) || (mode >= CoopMenuGame_ModeCount()) || (level < 0) ||
                       (level >= CoopMenuGame_StartLevelCount())) {
                snprintf(sPresetMessage, sizeof(sPresetMessage), "The preset code has a mode or level this build does not have.");
            } else {
                SavedRoomPreset& saved = sRoomPresets[sPresetIndex];

                memset(&saved, 0, sizeof(saved));
                saved.preset = imported;
                saved.mode = mode;
                saved.level = level;
                WriteRoomPresetSlot(sPresetIndex);
                ApplySavedRoomPreset(saved, true);
                snprintf(sPresetMessage, sizeof(sPresetMessage), "Imported into slot %d.", sPresetIndex + 1);
            }
        }
        ImGui::SameLine();
        if (ButtonCompact("preset-share-close", "Close")) {
            sPresetShareOpen = false;
        }
    }
    if (sPresetMessage[0] != '\0') {
        Text("preset-message", sPresetMessage);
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
            RememberLastRoom();
            // On the title screen the in-game lobby owns the start: its countdown runs, as with Start on the pad or a
            // click on its START row. Elsewhere (a level, the map) the level starts at once.
            if (!CoopLobbyGame_BeginStart()) {
                CoopMenu_Start(&sMenu);
            }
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
        const float spacing = ImGui::GetStyle().ItemSpacing.x;
        const float rowWidth = ImGui::GetContentRegionAvail().x;
        const float codeWidth = ButtonWidth("Copy room code");
        const float inviteWidth = ButtonWidth("Copy invite");
        const float steamWidth = ButtonWidth("Invite Steam friends");
        const bool canSteamInvite =
            view.openNet && view.openNetPublic && view.phase == COOP_MENU_HOSTING && view.steamFriends;
        float used = 0.0f;

        snprintf(line, sizeof(line), "Room code: %s", view.room);
        Text("room", line);
        RowBefore(used, rowWidth, spacing, codeWidth, true);
        if (ButtonSized("copy-room-code", "Copy room code", true, codeWidth)) {
            CopyText(view.room, "Room code");
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Copies the room code to the clipboard.");
        }
        RowBefore(used, rowWidth, spacing, inviteWidth, false);
        if (ButtonSized("copy-invite", "Copy invite", true, inviteWidth)) {
            CopyText(view.invite, "Invite");
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(view.openNet ? "Copies a ready message with the room code and the Open Net server address."
                                           : "Copies a ready message with the room code and the relay server address.");
        }
        if (canSteamInvite) {
            RowBefore(used, rowWidth, spacing, steamWidth, false);
            if (ButtonSized("steam-invite", "Invite Steam friends", true, steamWidth)) {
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
        const float spacing = ImGui::GetStyle().ItemSpacing.x;
        const float rowWidth = ImGui::GetContentRegionAvail().x;
        const float idWidth = ButtonWidth("Copy Steam ID");
        const float inviteWidth = ButtonWidth("Copy invite");
        const float friendsWidth = ButtonWidth("Invite friends");
        float used = 0.0f;

        snprintf(line, sizeof(line), "%s: %s", view.steamName[0] != '\0' ? "Your Steam name" : "Your Steam ID",
                 view.steamName[0] != '\0' ? view.steamName : view.steamId);
        Text("steam-id", line);
        RowBefore(used, rowWidth, spacing, idWidth, true);
        if (ButtonSized("copy-steam-id", "Copy Steam ID", true, idWidth)) {
            CopyText(view.steamId, "Steam ID");
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Copies your Steam ID to the clipboard. The other player can paste it in Host's Steam name if "
                          "they cannot find your name.");
        }
        RowBefore(used, rowWidth, spacing, inviteWidth, false);
        if (ButtonSized("copy-invite", "Copy invite", true, inviteWidth)) {
            CopyText(view.invite, "Invite");
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Copies a ready message with your Steam name and Steam ID.");
        }
        if (view.steamFriends) {
            RowBefore(used, rowWidth, spacing, friendsWidth, false);
            if (ButtonSized("steam-invite", "Invite friends", true, friendsWidth)) {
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
                RememberLastRoom();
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
            Text("lobby-emotes",
                 "Lobby emotes on the title screen: keyboard B sends Hi!, Z sends Good luck!, R sends Ready!. On an "
                 "Xbox-style gamepad: X sends Hi!, LB sends Good luck!, RB sends Ready!.");
        }
        DrawLevelStart(view);
        DrawPicture();
        DrawWebcam();
        DrawVoice();
        DrawChat(view);
        UIWidgets::PaddedSeparator();
        if (Button("leave", view.phase == COOP_MENU_CONNECTING ? "Cancel" : "Leave")) {
            if (view.phase == COOP_MENU_HOSTING) {
                RememberLastRoom();
            }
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
    SaveShipColorsIfChanged();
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
    LoadSeatColors();
    sPreferredPick = (uint8_t) CVarGetInteger(kPreferredPickCvar, 0);
    if ((sPreferredPick < COOP_CHARACTER_FALCO) || (sPreferredPick > COOP_CHARACTER_PEPPY)) {
        sPreferredPick = 0;
    }
    CoopMenu_SetPreferredPick(&sMenu, sPreferredPick);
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
    // Account box: the saved server, username and token; the token is checked once the window ticks (PollAccount).
    CoopAccount_Reset(&sAccount);
    snprintf(sAccountServer, sizeof(sAccountServer), "%s", CVarGetString(kAccountServerCvar, ""));
    CoopAccount_LowerUser(CVarGetString(kAccountUserCvar, ""), sAccountUser, sizeof(sAccountUser));
    if (!CoopAccount_ValidUsername(sAccountUser)) {
        sAccountUser[0] = '\0';
    }
    snprintf(sAccountSavedToken, sizeof(sAccountSavedToken), "%s", CVarGetString(kAccountTokenCvar, ""));
    if (!CoopAccount_ValidToken(sAccountSavedToken)) {
        sAccountSavedToken[0] = '\0';
    }
    sAccountPassword[0] = '\0';
    sAccountTriedRestore = false;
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
    CoopMenu_SetSteamFriendsOnly(&sMenu, CVarGetInteger(kSteamFriendsOnlyCvar, 0) != 0);
    LoadBlockedPlayers();
    memset(sRoomPresets, 0, sizeof(sRoomPresets));
    for (int i = 0; i < COOP_ROOM_PRESET_COUNT; i++) {
        LoadRoomPreset(i);
    }
    sPresetIndex = 0;
    sPresetName[0] = '\0';
    if (sRoomPresets[0].preset.used) {
        snprintf(sPresetName, sizeof(sPresetName), "%s", sRoomPresets[0].preset.name);
    }
    sPresetShareOpen = false;
    sPresetCode[0] = '\0';
    sPresetMessage[0] = '\0';
    LoadProfiles();
    sProfileMessage[0] = '\0';
    sPaletteCode[0] = '\0';
    sPaletteMessage[0] = '\0';
    RestoreLastRoom();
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
    if (sMenu.phase == COOP_MENU_HOSTING) {
        RememberLastRoom();
    }
    SaveShipColorsIfChanged();
    CoopMenu_Leave(&sMenu);
    CoopLobbyRml_Shutdown();
    sUpdateCenter.Shutdown();
    sUpdateModalRequested = false;
    StopRelayCheck();
    sCopyMessage[0] = '\0';
    sUpdateMessage[0] = '\0';
    sChatInput[0] = '\0';
    CoopVoice_Shutdown();
    CoopWebcam_Shutdown();
    CoopAccountHttp_Stop();
    memset(sAccountPassword, 0, sizeof(sAccountPassword));
    memset(sAccountRequest.body, 0, sizeof(sAccountRequest.body));
    CoopAccount_Reset(&sAccount);
    SetGameInputBlocks(false);
    sControlsReset = false;
    {
        std::shared_ptr<Ship::Context> context = Ship::Context::GetInstance();

        if ((context != nullptr) && (context->GetWindow() != nullptr) && (context->GetWindow()->GetGui() != nullptr)) {
            context->GetWindow()->GetGui()->SetCoopWindowPadNav(false);
            context->GetWindow()->GetGui()->SetGamepadMenuNavSuspended(false);
        }
    }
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

extern "C" void CoopUi_SaveShipColors(void) {
    SaveShipColorsIfChanged();
}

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
