// Drives the co-op menu for tools/coop/menu_test.py, see menu_driver.h.

#ifdef USE_NETWORKING

#include "menu_driver.h"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>

#include <imgui.h>
#include <imgui_internal.h>

#include "port/coop/test/test_pad.h"

namespace {

struct Item {
    std::string label;
    bool enabled;
    ImVec2 center;
    int frame;
    bool focused;
    bool visible;
    ImVec2 clipMin;
    ImVec2 clipMax;
    bool popup;
};

struct Text {
    std::string text;
    int frame;
};

// One step per frame: ImGui takes a press only on something the mouse already hovers, and typed characters need a
// frame or two to reach the focused field before the next command clicks something.
enum class Step { None, Press, Release, Type, Wait, KeyDown, KeyUp, GamepadUp, Scroll, Verify };

bool sActive;
std::string sCommandFile;
std::string sStateFile;
std::string sStallFile;
// Session ticks: the time of the last one with a session open, the longest gap so far, and the count.
bool sTicking;
uint32_t sLastTickMs;
uint32_t sLongestGapMs;
uint32_t sTicks;
long sCommandOffset;
std::map<std::string, Item> sItems;
std::map<std::string, Text> sTexts;
std::string sLastState;
Step sStep;
int sWaitFrames;
std::string sTyping;
ImVec2 sCursor;
bool sHasCursor;
ImGuiKey sKey;
bool sKeyIsPad;
bool sHasPad;
std::string sGameButton;
std::string sScrollTarget;
std::string sClickTarget;
ImVec2 sLastCenter;
int sScrollFrames;
int sVerifyFrames;

void Append(const std::string& file, const std::string& line) {
    if (FILE* f = fopen(file.c_str(), "a")) {
        fputs(line.c_str(), f);
        fclose(f);
    }
}

void Write_Line(const std::string& line) {
    Append(sStateFile, line);
}

// False if the file holds no whole new line.
bool Read_Command(std::string* out) {
    FILE* f = fopen(sCommandFile.c_str(), "r");
    char line[512];
    bool whole = false;

    if (f == nullptr) {
        return false;
    }
    fseek(f, sCommandOffset, SEEK_SET);
    if (fgets(line, sizeof(line), f) != nullptr) {
        *out = line;
        whole = !out->empty() && out->back() == '\n';
    }
    if (whole) {
        sCommandOffset = ftell(f);
        out->pop_back();
    }
    fclose(f);
    return whole;
}

// The window draws after CoopMenuDriver_Frame and the menu bar before it, so what is on screen dates from this frame or
// the one before.
bool On_Screen(int drawn) {
    return drawn >= ImGui::GetFrameCount() - 1;
}

// A widget is reachable when it is visible, inside its window's clip rect and inside the main viewport, with a small
// margin so a control cut by the clip edge is scrolled fully into view before the click.
bool Item_In_View(const Item& target) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float maxX = vp->Pos.x + vp->Size.x;
    const float maxY = vp->Pos.y + vp->Size.y;
    const float margin = 6.0f;

    // A popup that reaches past the main viewport is moved to a platform window by multi-viewport, where the test
    // mouse does not reach it and the click closes it without choosing. Keep the whole popup inside the viewport.
    if (target.popup && ((target.clipMin.x < vp->Pos.x + margin) || (target.clipMax.x > maxX - margin) ||
                         (target.clipMin.y < vp->Pos.y + margin) || (target.clipMax.y > maxY - margin))) {
        return false;
    }
    return target.visible && target.center.x >= target.clipMin.x + margin &&
           target.center.x <= target.clipMax.x - margin && target.center.y >= target.clipMin.y + margin &&
           target.center.y <= target.clipMax.y - margin && target.center.x >= vp->Pos.x + margin &&
           target.center.x <= maxX - margin && target.center.y >= vp->Pos.y + margin &&
           target.center.y <= maxY - margin;
}

void Start_Click(const std::string& id) {
    auto item = sItems.find(id);

    if (item == sItems.end() || !On_Screen(item->second.frame)) {
        Write_Line("error no widget " + id + " on screen\n");
        sTyping.clear();
        return;
    }
    const Item& target = item->second;

    sClickTarget = id;
    sLastCenter = target.center;
    sCursor = target.center;
    sHasCursor = true;
    sScrollFrames = 0;
    sVerifyFrames = 0;
    if (!Item_In_View(target)) {
        sScrollTarget = id;
        sStep = Step::Scroll;
        return;
    }
    sStep = Step::Verify;
}

bool Key_From_Name(const std::string& name, ImGuiKey* out) {
    static const struct {
        const char* name;
        ImGuiKey key;
    } kKeys[] = {
        { "tab", ImGuiKey_Tab },       { "enter", ImGuiKey_Enter }, { "keypadenter", ImGuiKey_KeypadEnter },
        { "esc", ImGuiKey_Escape },     { "space", ImGuiKey_Space }, { "up", ImGuiKey_UpArrow },
        { "down", ImGuiKey_DownArrow }, { "left", ImGuiKey_LeftArrow }, { "right", ImGuiKey_RightArrow },
    };

    for (const auto& k : kKeys) {
        if (name == k.name) {
            *out = k.key;
            return true;
        }
    }
    return false;
}

bool Pad_From_Name(const std::string& name, ImGuiKey* out) {
    static const struct {
        const char* name;
        ImGuiKey key;
    } kKeys[] = {
        { "a", ImGuiKey_GamepadFaceDown },   { "b", ImGuiKey_GamepadFaceRight }, { "x", ImGuiKey_GamepadFaceLeft },
        { "y", ImGuiKey_GamepadFaceUp },     { "up", ImGuiKey_GamepadDpadUp },   { "down", ImGuiKey_GamepadDpadDown },
        { "left", ImGuiKey_GamepadDpadLeft }, { "right", ImGuiKey_GamepadDpadRight }, { "start", ImGuiKey_GamepadStart },
        { "back", ImGuiKey_GamepadBack },
    };

    for (const auto& k : kKeys) {
        if (name == k.name) {
            *out = k.key;
            return true;
        }
    }
    return false;
}

void Next_Command() {
    std::string command;

    if (!Read_Command(&command)) {
        return;
    }
    size_t verbEnd = command.find(' ');
    std::string verb = command.substr(0, verbEnd);
    std::string rest = verbEnd == std::string::npos ? "" : command.substr(verbEnd + 1);

    if (verb == "click") {
        Start_Click(rest);
    } else if (verb == "type") {
        size_t idEnd = rest.find(' ');

        sTyping = idEnd == std::string::npos ? "" : rest.substr(idEnd + 1);
        Start_Click(rest.substr(0, idEnd));
    } else if ((verb == "key") || (verb == "pad")) {
        sKeyIsPad = (verb == "pad");
        sHasPad = sHasPad || sKeyIsPad;
        if (!(sKeyIsPad ? Pad_From_Name(rest, &sKey) : Key_From_Name(rest, &sKey))) {
            Write_Line("error unknown " + verb + " " + rest + "\n");
            return;
        }
        sStep = Step::KeyDown;
    } else if (verb == "gamepad") {
        // The SDL virtual test pad only: game input, without ImGui. Used to check that gamepad presses are blocked
        // while the Co-op window takes pad navigation.
        if (!CoopTestPad_LivePress(rest.c_str(), true)) {
            Write_Line("error no test pad for gamepad " + rest + "\n");
            return;
        }
        sGameButton = rest;
        sWaitFrames = 6;
        sStep = Step::GamepadUp;
    } else {
        Write_Line("error unknown command " + command + "\n");
    }
}

void Write_State() {
    std::string state;
    std::string focus = "none";

    for (const auto& [id, item] : sItems) {
        if (On_Screen(item.frame)) {
            state += "item " + id + " " + (item.enabled ? "1 " : "0 ") + item.label + "\n";
            if (item.focused) {
                focus = id;
            }
        }
    }
    for (const auto& [id, text] : sTexts) {
        if (On_Screen(text.frame)) {
            state += "text " + id + " " + text.text + "\n";
        }
    }
    state += "focus " + focus + "\n";
    if (state != sLastState) {
        sLastState = state;
        Write_Line("frame " + std::to_string(ImGui::GetFrameCount()) + "\n" + state + "end\n");
    }
}

} // namespace

void CoopMenuDriver_Init(void) {
    const char* folder = getenv("SF64_COOP_TEST_MENU");

    if (folder != nullptr && folder[0] != '\0') {
        sActive = true;
        sCommandFile = std::string(folder) + "/menu-commands.txt";
        sStateFile = std::string(folder) + "/menu-state.txt";
        sStallFile = std::string(folder) + "/menu-stall.txt";
    }
}

void CoopMenuDriver_Tick(uint32_t nowMs, bool inSession) {
    if (!sActive) {
        return;
    }
    sTicks++;
    if (!inSession) {
        sTicking = false;
        return;
    }
    if (sTicking && nowMs - sLastTickMs > sLongestGapMs) {
        sLongestGapMs = nowMs - sLastTickMs;
        Append(sStallFile, "stall " + std::to_string(sLongestGapMs) + " tick " + std::to_string(sTicks) + "\n");
    }
    sTicking = true;
    sLastTickMs = nowMs;
}

void CoopMenuDriver_Frame(void) {
    ImGuiIO* io;

    if (!sActive) {
        return;
    }
    io = &ImGui::GetIO();
    switch (sStep) {
        case Step::None:
            Next_Command();
            break;
        case Step::Press:
            io->AddMouseButtonEvent(ImGuiMouseButton_Left, true);
            sStep = Step::Release;
            break;
        case Step::Release:
            io->AddMouseButtonEvent(ImGuiMouseButton_Left, false);
            sStep = sTyping.empty() ? Step::None : Step::Type;
            break;
        case Step::Type:
            io->AddInputCharactersUTF8(sTyping.c_str());
            sTyping.clear();
            sWaitFrames = 2;
            sStep = Step::Wait;
            break;
        case Step::Wait:
            if (--sWaitFrames <= 0) {
                sStep = Step::None;
            }
            break;
        case Step::KeyDown:
            if (sKeyIsPad) {
                io->BackendFlags |= ImGuiBackendFlags_HasGamepad;
            }
            io->AddKeyEvent(sKey, true);
            sStep = Step::KeyUp;
            break;
        case Step::KeyUp:
            io->AddKeyEvent(sKey, false);
            sStep = Step::None;
            break;
        case Step::GamepadUp:
            if (--sWaitFrames <= 0) {
                CoopTestPad_LivePress(sGameButton.c_str(), false);
                sStep = Step::None;
            }
            break;
        case Step::Scroll: {
            auto item = sItems.find(sScrollTarget);
            bool ready = false;

            if (item != sItems.end() && On_Screen(item->second.frame)) {
                ready = Item_In_View(item->second);
            }
            if (ready) {
                // Wait for the view to stop moving: a clamped scroll or a closing panel can move widgets a frame later.
                sScrollTarget.clear();
                sVerifyFrames = 0;
                sStep = Step::Verify;
            } else if (++sScrollFrames > 120) {
                char detail[256] = "";
                const ImGuiViewport* vp = ImGui::GetMainViewport();

                if (item != sItems.end()) {
                    const Item& t = item->second;
                    snprintf(detail, sizeof(detail),
                             " (visible %d, center %.1f/%.1f, clip %.1f/%.1f..%.1f/%.1f, viewport %.1f/%.1f..%.1f/%.1f, on screen %d)",
                             t.visible ? 1 : 0, t.center.x, t.center.y, t.clipMin.x, t.clipMin.y, t.clipMax.x,
                             t.clipMax.y, vp->Pos.x, vp->Pos.y, vp->Pos.x + vp->Size.x, vp->Pos.y + vp->Size.y,
                             On_Screen(t.frame) ? 1 : 0);
                }
                Write_Line("error could not scroll to widget " + sScrollTarget + detail + "\n");
                sScrollTarget.clear();
                sClickTarget.clear();
                sStep = Step::None;
            }
            break;
        }
        case Step::Verify: {
            auto item = sItems.find(sClickTarget);
            const float dx = (item != sItems.end()) ? item->second.center.x - sLastCenter.x : 0.0f;
            const float dy = (item != sItems.end()) ? item->second.center.y - sLastCenter.y : 0.0f;

            if (++sScrollFrames > 240) {
                Write_Line("error could not settle widget " + sClickTarget + "\n");
                sClickTarget.clear();
                sStep = Step::None;
            } else if (item == sItems.end() || !On_Screen(item->second.frame)) {
                sClickTarget.clear();
                sStep = Step::None;
            } else if (!Item_In_View(item->second)) {
                sScrollTarget = sClickTarget;
                sStep = Step::Scroll;
            } else if ((dx > 0.01f) || (dx < -0.01f) || (dy > 0.01f) || (dy < -0.01f)) {
                sLastCenter = item->second.center;
                sCursor = item->second.center;
                sHasCursor = true;
                sVerifyFrames = 0;
            } else if (++sVerifyFrames >= 2) {
                sCursor = item->second.center;
                sHasCursor = true;
                sClickTarget.clear();
                sStep = Step::Press;
            } else {
                sCursor = item->second.center;
                sHasCursor = true;
            }
            break;
        }
    }
    Write_State();
}

// On Windows the backend puts the real cursor back every frame while the game window has focus. Queue the driver's
// cursor after it, so ImGui reads the driver's position when it starts the frame.
void CoopMenuDriver_PreNewFrame(void) {
    if (!sActive) {
        return;
    }
    if (sHasPad) {
        // The Win32 backend clears this flag each frame when no real XInput pad is connected, so a pad command sets
        // it again after the backend and before ImGui reads navigation input.
        ImGui::GetIO().BackendFlags |= ImGuiBackendFlags_HasGamepad;
    }
    if (sHasCursor) {
        ImGui::GetIO().AddMousePosEvent(sCursor.x, sCursor.y);
    }
}

void CoopMenuDriver_Item(const char* id, const char* label, bool enabled) {
    ImVec2 min;
    ImVec2 max;

    if (!sActive) {
        return;
    }
    min = ImGui::GetItemRectMin();
    max = ImGui::GetItemRectMax();
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    const ImRect clip = window->ClipRect;

    sItems[id] = { label, enabled, ImVec2((min.x + max.x) / 2, (min.y + max.y) / 2), ImGui::GetFrameCount(),
                   ImGui::IsItemFocused() || ImGui::IsItemActive(), ImGui::IsItemVisible(), clip.Min, clip.Max,
                   (window->Flags & ImGuiWindowFlags_Popup) != 0 };
    if (!sScrollTarget.empty() && (sScrollTarget == id)) {
        if ((window->Flags & ImGuiWindowFlags_Popup) && (window->ParentWindow != nullptr)) {
            // A combo popup cannot scroll and keeps its place below the combo: move the window that holds the combo
            // so the popup stays inside the main viewport. With multi-viewport on, ImGui lets popups use the whole
            // monitor, so one near the window's bottom edge opens below it.
            const ImGuiViewport* vp = ImGui::GetMainViewport();
            const float margin = 6.0f;
            const float minY = vp->Pos.y + margin;
            const float maxY = vp->Pos.y + vp->Size.y - margin;
            float delta = 0.0f;

            if (clip.Max.y > maxY) {
                delta = clip.Max.y - maxY;
            } else if (clip.Min.y < minY) {
                delta = clip.Min.y - minY;
            }
            if (delta != 0.0f) {
                ImGui::SetScrollY(window->ParentWindow, window->ParentWindow->Scroll.y + delta);
            }
        }
        ImGui::SetScrollHereY(0.5f);
    }
}

void CoopMenuDriver_Text(const char* id, const char* text) {
    std::string flat;

    if (!sActive) {
        return;
    }
    for (const char* c = text; *c != '\0'; c++) {
        if (*c == '\n') {
            flat += " | ";
        } else {
            flat += *c;
        }
    }
    sTexts[id] = { flat, ImGui::GetFrameCount() };
}

#endif
