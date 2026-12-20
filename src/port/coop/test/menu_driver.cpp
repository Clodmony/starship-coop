// Drives the co-op menu for tools/coop/menu_test.py, see menu_driver.h.

#ifdef USE_NETWORKING

#include "menu_driver.h"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>

#include <imgui.h>

#include "port/coop/test/test_pad.h"

namespace {

struct Item {
    std::string label;
    bool enabled;
    ImVec2 center;
    int frame;
    bool focused;
};

struct Text {
    std::string text;
    int frame;
};

// One step per frame: ImGui takes a press only on something the mouse already hovers, and typed characters need a
// frame or two to reach the focused field before the next command clicks something.
enum class Step { None, Press, Release, Type, Wait, KeyDown, KeyUp, GamepadUp };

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

void Start_Click(const std::string& id) {
    auto item = sItems.find(id);

    if (item == sItems.end() || !On_Screen(item->second.frame)) {
        Write_Line("error no widget " + id + " on screen\n");
        sTyping.clear();
        return;
    }
    sCursor = item->second.center;
    sHasCursor = true;
    sStep = Step::Press;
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
    sItems[id] = { label, enabled, ImVec2((min.x + max.x) / 2, (min.y + max.y) / 2), ImGui::GetFrameCount(),
                   ImGui::IsItemFocused() || ImGui::IsItemActive() };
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
