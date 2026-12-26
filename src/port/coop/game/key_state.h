#pragma once

// COOP: keyboard state for co-op controls (mouse aim toggle, quick mute, push-to-talk, private radio). On Windows the
// DirectX backend does not feed SDL's keyboard state, so a key the game's own window holds is read with
// GetAsyncKeyState; other systems and the tests use SDL's keyboard state. Keys are SDL key names, as before.

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// True while the key held in CVar `cvar` (an SDL key name, fallback when it is empty or unknown) is down.
bool CoopKey_Down(const char* cvar, const char* fallback);
// True while the key with this SDL name is down.
bool CoopKey_NameDown(const char* name);
// True while the number key 1 to 4 (`digit` 1 to 4) is down (the private radio's direct target keys).
bool CoopKey_DigitDown(int digit);

#ifdef __cplusplus
}
#endif
