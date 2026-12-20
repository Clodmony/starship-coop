// COOP: the pads of local split screen (WP-13): two players on one PC, each on its own port.
//
// Player i reads port i (CoopInput_OnGamePreUpdate skips the co-op routing while split runs). Port 0 is set up by
// libultraship as the one player's controller; port 1 has no mappings by default, so they are added the first time
// split screen starts. Connected SDL gamepads are handed out in the order SDL lists them:
//   - two or more gamepads: the first drives port 0, the second drives port 1; the others are ignored;
//   - one gamepad: it drives port 1, and port 0 keeps the keyboard and mouse;
//   - none: nothing changes.
// libultraship lets a port read every gamepad it does not ignore (ConnectedPhysicalDeviceManager), so each port
// ignores the gamepads that are not its own. Disable puts back the ignores from before split started.

#include "split.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <unordered_set>
#include <vector>

#include "libultraship/src/Context.h"
#include "libultraship/src/controller/controldeck/ControlDeck.h"
#include "libultraship/src/controller/controldevice/controller/Controller.h"
#include "libultraship/src/controller/physicaldevice/ConnectedPhysicalDeviceManager.h"

namespace {

bool sSaved = false;
std::unordered_set<int32_t> sSavedIgnoredPort0;
std::unordered_set<int32_t> sSavedIgnoredPort1;
std::vector<int32_t> sAppliedGamepads; // the gamepads handed to ports the last time
char sStatus[192] = "";

std::shared_ptr<Ship::ControlDeck> CoopSplitDeck() {
    std::shared_ptr<Ship::Context> context = Ship::Context::GetInstance();
    return (context != nullptr) ? context->GetControlDeck() : nullptr;
}

std::vector<int32_t> SplitPads_Connected(Ship::ConnectedPhysicalDeviceManager* devices) {
    std::vector<int32_t> gamepads;

    for (const auto& [instanceId, name] : devices->GetConnectedSDLGamepadNames()) {
        (void) name;
        gamepads.push_back(instanceId);
    }
    std::sort(gamepads.begin(), gamepads.end());
    return gamepads;
}

void SplitPads_StatusText(size_t count) {
    if (std::getenv("SF64_COOP_TEST_PAD") != nullptr) {
        snprintf(sStatus, sizeof(sStatus), "Test pads.");
    } else if (count == 0) {
        snprintf(sStatus, sizeof(sStatus),
                 "No gamepad connected: P1 uses keyboard and mouse; P2 needs a gamepad (plug one in at any time).");
    } else if (count == 1) {
        snprintf(sStatus, sizeof(sStatus),
                 "One gamepad: P1 uses keyboard and mouse; P2 uses the gamepad (plug in a second at any time).");
    } else {
        snprintf(sStatus, sizeof(sStatus), "Two or more gamepads: P1 uses gamepad 1; P2 uses gamepad 2.");
    }
}

// Hands the connected gamepads out to the two local ports; called on Enable and again whenever the set changes.
void SplitPads_Apply(Ship::ControlDeck* deck, Ship::ConnectedPhysicalDeviceManager* devices) {
    std::vector<int32_t> gamepads = SplitPads_Connected(devices);
    size_t i;

    sAppliedGamepads = gamepads;
    SplitPads_StatusText(gamepads.size());
    if (std::getenv("SF64_COOP_TEST_PAD") != nullptr) {
        return; // the test pad writes the ports itself
    }
    if (gamepads.empty()) {
        return;
    }
    if (gamepads.size() == 1) {
        devices->IgnoreInstanceIdForPort(0, gamepads[0]);
        devices->UnignoreInstanceIdForPort(1, gamepads[0]);
        return;
    }
    for (i = 0; i < gamepads.size(); i++) {
        int32_t instanceId = gamepads[i];

        if (i == 0) {
            devices->UnignoreInstanceIdForPort(0, instanceId);
            devices->IgnoreInstanceIdForPort(1, instanceId);
        } else if (i == 1) {
            devices->IgnoreInstanceIdForPort(0, instanceId);
            devices->UnignoreInstanceIdForPort(1, instanceId);
        } else {
            devices->IgnoreInstanceIdForPort(0, instanceId);
            devices->IgnoreInstanceIdForPort(1, instanceId);
        }
    }
}

} // namespace

extern "C" void CoopSplitPads_Enable(void) {
    std::shared_ptr<Ship::ControlDeck> deck = CoopSplitDeck();
    std::shared_ptr<Ship::Controller> port1;
    std::shared_ptr<Ship::ConnectedPhysicalDeviceManager> devices;

    if (deck == nullptr) {
        return;
    }
    devices = deck->GetConnectedPhysicalDeviceManager();
    if (!sSaved) {
        sSavedIgnoredPort0 = devices->GetIgnoredInstanceIdsForPort(0);
        sSavedIgnoredPort1 = devices->GetIgnoredInstanceIdsForPort(1);
        sSaved = true;
    }
    port1 = deck->GetControllerByPort(1);
    if ((port1 != nullptr) && !port1->HasConfig()) {
        port1->AddDefaultMappings(Ship::PhysicalDeviceType::SDLGamepad);
    }
    SplitPads_Apply(deck.get(), devices.get());
}

// Follow-up item 5: hot-plug. A gamepad connected or removed during split screen is handed out again at once.
extern "C" void CoopSplitPads_Refresh(void) {
    std::shared_ptr<Ship::ControlDeck> deck = CoopSplitDeck();
    std::shared_ptr<Ship::ConnectedPhysicalDeviceManager> devices;

    if (!sSaved || (deck == nullptr)) {
        return;
    }
    devices = deck->GetConnectedPhysicalDeviceManager();
    if (SplitPads_Connected(devices.get()) == sAppliedGamepads) {
        return;
    }
    SplitPads_Apply(deck.get(), devices.get());
}

extern "C" const char* CoopSplitPads_Status(void) {
    return sStatus;
}

extern "C" void CoopSplitPads_Disable(void) {
    std::shared_ptr<Ship::ControlDeck> deck = CoopSplitDeck();
    std::shared_ptr<Ship::ConnectedPhysicalDeviceManager> devices;
    std::unordered_set<int32_t> ids;

    if ((deck == nullptr) || !sSaved) {
        return;
    }
    devices = deck->GetConnectedPhysicalDeviceManager();
    for (const auto& [instanceId, name] : devices->GetConnectedSDLGamepadNames()) {
        (void) name;
        ids.insert(instanceId);
    }
    for (int32_t instanceId : sSavedIgnoredPort0) {
        ids.insert(instanceId);
    }
    for (int32_t instanceId : sSavedIgnoredPort1) {
        ids.insert(instanceId);
    }
    for (int32_t instanceId : ids) {
        if (sSavedIgnoredPort0.count(instanceId) != 0) {
            devices->IgnoreInstanceIdForPort(0, instanceId);
        } else {
            devices->UnignoreInstanceIdForPort(0, instanceId);
        }
        if (sSavedIgnoredPort1.count(instanceId) != 0) {
            devices->IgnoreInstanceIdForPort(1, instanceId);
        } else {
            devices->UnignoreInstanceIdForPort(1, instanceId);
        }
    }
    sAppliedGamepads.clear();
    sStatus[0] = '\0';
}
