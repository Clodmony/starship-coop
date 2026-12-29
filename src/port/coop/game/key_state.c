// COOP: keyboard state for co-op controls, see key_state.h.

#include "key_state.h"

#include <SDL2/SDL.h>
#include <string.h>

#include "public/bridge/consolevariablebridge.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

// The key names used by the co-op window, as virtual-key codes. Returns 0 for a name it does not map.
static int Key_WinVk(const char* name) {
    size_t len;

    if ((name == NULL) || (name[0] == '\0')) {
        return 0;
    }
    len = strlen(name);
    if (len == 1) {
        char c = name[0];

        if ((c >= 'a') && (c <= 'z')) {
            c = (char) (c - 'a' + 'A');
        }
        if (((c >= 'A') && (c <= 'Z')) || ((c >= '0') && (c <= '9'))) {
            return (int) c;
        }
        return 0;
    }
    if (strcmp(name, "Space") == 0) {
        return VK_SPACE;
    }
    if (strcmp(name, "Enter") == 0) {
        return VK_RETURN;
    }
    if (strcmp(name, "Escape") == 0) {
        return VK_ESCAPE;
    }
    if (strcmp(name, "Tab") == 0) {
        return VK_TAB;
    }
    if (strcmp(name, "Backspace") == 0) {
        return VK_BACK;
    }
    if (strcmp(name, "Left Shift") == 0 || strcmp(name, "Right Shift") == 0) {
        return VK_SHIFT;
    }
    if (strcmp(name, "Left Ctrl") == 0 || strcmp(name, "Right Ctrl") == 0) {
        return VK_CONTROL;
    }
    if (strcmp(name, "Left Alt") == 0 || strcmp(name, "Right Alt") == 0) {
        return VK_MENU;
    }
    if ((name[0] == 'F') && (len >= 2) && (len <= 3)) {
        int n = 0;
        size_t i;

        for (i = 1; i < len; i++) {
            if ((name[i] < '0') || (name[i] > '9')) {
                return 0;
            }
            n = n * 10 + (name[i] - '0');
        }
        if ((n >= 1) && (n <= 24)) {
            return VK_F1 + n - 1;
        }
    }
    return 0;
}

// True when this process owns the foreground window. GetAsyncKeyState reads the whole desktop, so a key held in
// another application must not toggle or talk here.
static bool Key_OurWindowActive(void) {
    HWND foreground = GetForegroundWindow();
    DWORD pid = 0;

    if (foreground == NULL) {
        return false;
    }
    GetWindowThreadProcessId(foreground, &pid);
    return pid == GetCurrentProcessId();
}

static bool Key_WinDown(int vk) {
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}
#endif

static bool Key_SdlNameDown(const char* name) {
    SDL_Scancode code;
    const Uint8* keys;

    if ((name == NULL) || (name[0] == '\0')) {
        return false;
    }
    if (SDL_WasInit(SDL_INIT_EVENTS | SDL_INIT_VIDEO) == 0) {
        return false;
    }
    code = SDL_GetScancodeFromName(name);
    if (code == SDL_SCANCODE_UNKNOWN) {
        return false;
    }
    keys = SDL_GetKeyboardState(NULL);
    return (keys != NULL) && (keys[code] != 0);
}

bool CoopKey_NameDown(const char* name) {
    if ((name == NULL) || (name[0] == '\0')) {
        return false;
    }
#ifdef _WIN32
    {
        int vk = Key_WinVk(name);

        if ((vk != 0) && Key_OurWindowActive()) {
            return Key_WinDown(vk);
        }
    }
#endif
    return Key_SdlNameDown(name);
}

bool CoopKey_Down(const char* cvar, const char* fallback) {
    const char* name = (cvar != NULL) ? CVarGetString(cvar, fallback) : fallback;

    if ((name == NULL) || (name[0] == '\0')) {
        name = fallback;
    }
    if ((name == NULL) || (name[0] == '\0')) {
        return false;
    }
    if (CoopKey_NameDown(name)) {
        return true;
    }
    if ((fallback != NULL) && (fallback[0] != '\0') && (strcmp(name, fallback) != 0)) {
        return CoopKey_NameDown(fallback);
    }
    return false;
}

bool CoopKey_DigitDown(int digit) {
    char name[2];
    SDL_Scancode code;
    const Uint8* keys;

    if ((digit < 1) || (digit > 9)) {
        return false;
    }
    name[0] = (char) ('0' + digit);
    name[1] = '\0';
#ifdef _WIN32
    if (Key_OurWindowActive()) {
        return Key_WinDown((int) name[0]);
    }
#endif
    if (SDL_WasInit(SDL_INIT_EVENTS | SDL_INIT_VIDEO) == 0) {
        return false;
    }
    code = (SDL_Scancode) (SDL_SCANCODE_1 + digit - 1);
    keys = SDL_GetKeyboardState(NULL);
    return (keys != NULL) && (keys[code] != 0);
}
