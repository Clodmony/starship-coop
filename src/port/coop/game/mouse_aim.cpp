// COOP: mouse aim, the window part: reads the frame mouse delta, applies it to local port 0, and captures the mouse
// while mouse aim is active in a co-op level. The pure stick maths is in mouse_aim.c.

#include "mouse_aim.h"

#include <memory>

#include <libultraship/libultraship.h>
#include "public/bridge/consolevariablebridge.h"
#include "libultraship/src/Context.h"
#include "libultraship/src/window/Window.h"
#include "libultraship/src/window/gui/Gui.h"

extern "C" {
#include "sf64thread.h"
extern GameState gGameState;
extern s32 gPlayState;
#include "port/coop/game/players.h"
#include "port/coop/ui/menu_window.h"
}

namespace {

const char* const kMouseAimCvar = "gCoopMouseAim";
const char* const kMouseAimSensitivityCvar = "gCoopMouseAimSensitivity";
bool sCapturedByAim = false;

std::shared_ptr<Ship::Window> MouseAim_Window() {
    std::shared_ptr<Ship::Context> context = Ship::Context::GetInstance();
    return (context != nullptr) ? context->GetWindow() : nullptr;
}

bool MouseAim_MenuVisible(const std::shared_ptr<Ship::Window>& window) {
    std::shared_ptr<Ship::Gui> gui = (window != nullptr) ? window->GetGui() : nullptr;
    return (gui != nullptr) && gui->GetMenuOrMenubarVisible();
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

extern "C" bool CoopMouseAim_Update(void* holdPtr) {
    std::shared_ptr<Ship::Window> window = MouseAim_Window();
    OSContPad* hold = static_cast<OSContPad*>(holdPtr);
    bool active;
    int32_t dx = 0;
    int32_t dy = 0;
    int8_t outX;
    int8_t outY;

    if (hold == nullptr) {
        MouseAim_SetCapture(window, false);
        return false;
    }
    active = (window != nullptr) && (CVarGetInteger(kMouseAimCvar, 0) != 0) && (gGameState == GSTATE_PLAY) &&
             (gPlayState == PLAY_UPDATE) && (CoopPlayers_IsCoop() != 0) && !CoopUi_WindowOrTyping() &&
             !MouseAim_MenuVisible(window);
    MouseAim_SetCapture(window, active);
    if (!active) {
        return false;
    }
    {
        Ship::Coords delta = window->GetMouseDelta();

        dx = delta.x;
        dy = delta.y;
    }
    CoopMouseAim_Apply(dx, dy, (int32_t) CVarGetInteger(kMouseAimSensitivityCvar, COOP_MOUSE_AIM_SENSITIVITY_DEFAULT),
                       hold->stick_x, hold->stick_y, &outX, &outY);
    hold->stick_x = outX;
    hold->stick_y = outY;
    return true;
}
