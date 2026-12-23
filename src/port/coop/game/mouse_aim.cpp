// COOP: mouse aim, the window part: reads the frame mouse delta, applies it to the chosen local seat's pad, handles
// the toggle hotkey and captures the mouse while mouse aim is active in a co-op level. The pure stick maths is in
// mouse_aim.c.

#include "mouse_aim.h"

#include <memory>
#include <stdio.h>
#include <string.h>

#include <libultraship/libultraship.h>
#include "public/bridge/consolevariablebridge.h"
#include "libultraship/src/Context.h"
#include "libultraship/src/window/Window.h"
#include "libultraship/src/window/gui/Gui.h"

extern "C" {
#include "sf64thread.h"
extern GameState gGameState;
extern s32 gPlayState;
#include "port/coop/game/key_state.h"
#include "port/coop/game/players.h"
#include "port/coop/ui/menu_window.h"
}

namespace {

const char* const kMouseAimCvar = "gCoopMouseAim";
const char* const kMouseAimSensitivityCvar = "gCoopMouseAimSensitivity";     // X, from before separate axes
const char* const kMouseAimSensitivityYCvar = "gCoopMouseAimSensitivityY";   // Y
const char* const kMouseAimInvertYCvar = "gCoopMouseAimInvertY";
const char* const kMouseAimAssistCvar = "gCoopMouseAimAssist";
const char* const kMouseAimSeatCvar = "gCoopMouseAimSeat";
const char* const kMouseAimToggleKeyCvar = "gCoopMouseAimToggleKey";
bool sCapturedByAim = false;
bool sPrevToggleDown = false;

std::shared_ptr<Ship::Window> MouseAim_Window() {
    std::shared_ptr<Ship::Context> context = Ship::Context::GetInstance();
    return (context != nullptr) ? context->GetWindow() : nullptr;
}

bool MouseAim_MenuVisible(const std::shared_ptr<Ship::Window>& window) {
    std::shared_ptr<Ship::Gui> gui = (window != nullptr) ? window->GetGui() : nullptr;
    return (gui != nullptr) && gui->GetMenuOrMenubarVisible();
}

bool MouseAim_GameInput(const std::shared_ptr<Ship::Window>& window) {
    return (window != nullptr) && (gGameState == GSTATE_PLAY) && (gPlayState == PLAY_UPDATE) &&
           (CoopPlayers_IsCoop() != 0) && !CoopUi_WindowOrTyping() && !MouseAim_MenuVisible(window);
}

void MouseAim_SetCapture(const std::shared_ptr<Ship::Window>& window, bool active) {
    if (window == nullptr) {
        sCapturedByAim = false;
        return;
    }
    if (active) {
        if (!sCapturedByAim) {
            window->SetMouseCapture(true);
            window->GetMouseDelta(); // discard motion from before capture, so it is not a first-frame kick
            sCapturedByAim = true;
        }
        return;
    }
    if (!sCapturedByAim) {
        return;
    }
    window->GetMouseDelta(); // drain the raw buffer while still captured, then release
    sCapturedByAim = false;
    if (window->IsFullscreen()) {
        // The normal fullscreen rule (Gui.cpp, lobby_rml.cpp): captured unless a menu is visible or the cursor is
        // forced visible.
        window->SetMouseCapture(!(MouseAim_MenuVisible(window) || window->ShouldForceCursorVisibility()));
    } else {
        window->SetMouseCapture(false);
    }
}

} // namespace

extern "C" int32_t CoopMouseAim_Seat(void) {
    int32_t count = CoopPlayers_LocalCount();
    int32_t seat = (int32_t) CVarGetInteger(kMouseAimSeatCvar, 0);

    if (count < 1) {
        count = 1;
    }
    if (count > 2) {
        count = 2;
    }
    if ((seat < 0) || (seat >= count)) {
        seat = 0;
    }
    return seat;
}

extern "C" bool CoopMouseAim_Update(void* holdPtr) {
    std::shared_ptr<Ship::Window> window = MouseAim_Window();
    OSContPad* hold = static_cast<OSContPad*>(holdPtr);
    bool active;
    bool gameInput;
    bool toggleDown;
    int32_t dx = 0;
    int32_t dy = 0;
    int8_t outX;
    int8_t outY;

    gameInput = MouseAim_GameInput(window);
    toggleDown = gameInput && CoopKey_Down(kMouseAimToggleKeyCvar, COOP_MOUSE_AIM_TOGGLE_KEY_DEFAULT);
    if (toggleDown && !sPrevToggleDown) {
        CVarSetInteger(kMouseAimCvar, (CVarGetInteger(kMouseAimCvar, 0) != 0) ? 0 : 1);
    }
    sPrevToggleDown = toggleDown;

    if (hold == nullptr) {
        MouseAim_SetCapture(window, false);
        return false;
    }
    active = gameInput && (CVarGetInteger(kMouseAimCvar, 0) != 0);
    MouseAim_SetCapture(window, active);
    if (!active) {
        return false;
    }
    {
        Ship::Coords delta = window->GetMouseDelta();

        dx = delta.x;
        dy = delta.y;
    }
    CoopMouseAim_ApplyFull(dx, dy, (int32_t) CVarGetInteger(kMouseAimSensitivityCvar, COOP_MOUSE_AIM_SENSITIVITY_DEFAULT),
                           (int32_t) CVarGetInteger(kMouseAimSensitivityYCvar, COOP_MOUSE_AIM_SENSITIVITY_DEFAULT),
                           CVarGetInteger(kMouseAimInvertYCvar, 0) != 0,
                           (int32_t) CVarGetInteger(kMouseAimAssistCvar, COOP_MOUSE_AIM_ASSIST_DEFAULT), hold->stick_x,
                           hold->stick_y, &outX, &outY);
    hold->stick_x = outX;
    hold->stick_y = outY;
    return true;
}

extern "C" bool CoopMouseAim_StatusLine(char* out, size_t cap) {
    const char* key;
    int32_t seat;

    if ((out == NULL) || (cap == 0)) {
        return false;
    }
    out[0] = '\0';
    if ((CVarGetInteger(kMouseAimCvar, 0) == 0) || (gGameState != GSTATE_PLAY) || (gPlayState != PLAY_UPDATE) ||
        (CoopPlayers_IsCoop() == 0)) {
        return false;
    }
    key = CVarGetString(kMouseAimToggleKeyCvar, COOP_MOUSE_AIM_TOGGLE_KEY_DEFAULT);
    if ((key == NULL) || (key[0] == '\0')) {
        key = COOP_MOUSE_AIM_TOGGLE_KEY_DEFAULT;
    }
    seat = CoopMouseAim_Seat();
    snprintf(out, cap, "MOUSE AIM: LOCAL %d  [%s: OFF]", (int) seat + 1, key);
    return true;
}
