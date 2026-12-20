// COOP: mouse aim, the pure part: mouse delta to N64 stick. No SDL, window or game state here.

#include "mouse_aim.h"

static int32_t Mouse_Clamp(int32_t value, int32_t low, int32_t high) {
    if (value < low) {
        return low;
    }
    if (value > high) {
        return high;
    }
    return value;
}

// The same curve as Controller_AddDeadZone (src/sys/sys_joybus.c): +/-16 or less is zero, then shift, then +/-60.
static int32_t Mouse_DeadZone(int32_t hold) {
    int32_t press;

    if ((hold >= -COOP_MOUSE_AIM_DEADZONE) && (hold <= COOP_MOUSE_AIM_DEADZONE)) {
        press = 0;
    } else if (hold > COOP_MOUSE_AIM_DEADZONE) {
        press = hold - COOP_MOUSE_AIM_DEADZONE;
    } else {
        press = hold + COOP_MOUSE_AIM_DEADZONE;
    }
    return Mouse_Clamp(press, -COOP_MOUSE_AIM_PRESS_LIMIT, COOP_MOUSE_AIM_PRESS_LIMIT);
}

// The inverse of Mouse_DeadZone for a press stick in -60..60: a hold value that Controller_AddDeadZone turns back
// into the same press. Zero stays zero; other values sit just past the dead zone so small mouse moves still aim.
static int32_t Mouse_EncodeHold(int32_t press) {
    press = Mouse_Clamp(press, -COOP_MOUSE_AIM_PRESS_LIMIT, COOP_MOUSE_AIM_PRESS_LIMIT);
    if (press > 0) {
        return press + COOP_MOUSE_AIM_DEADZONE;
    }
    if (press < 0) {
        return press - COOP_MOUSE_AIM_DEADZONE;
    }
    return 0;
}

int32_t CoopMouseAim_ClampSensitivity(int32_t sensitivityPercent) {
    return Mouse_Clamp(sensitivityPercent, COOP_MOUSE_AIM_SENSITIVITY_MIN, COOP_MOUSE_AIM_SENSITIVITY_MAX);
}

// Mouse movement to press stick: delta * sensitivity / 200, rounded away from zero. 100% is 0.5 press per count.
static int32_t Mouse_Press(int32_t delta, int32_t sensitivityPercent) {
    int64_t value;

    if (delta == 0) {
        return 0;
    }
    sensitivityPercent = CoopMouseAim_ClampSensitivity(sensitivityPercent);
    value = (int64_t) delta * (int64_t) sensitivityPercent;
    if (value > 0) {
        value = (value + 100) / 200;
    } else {
        value = -((-value + 100) / 200);
    }
    return (int32_t) Mouse_Clamp((int32_t) value, -COOP_MOUSE_AIM_PRESS_LIMIT, COOP_MOUSE_AIM_PRESS_LIMIT);
}

void CoopMouseAim_Apply(int32_t dx, int32_t dy, int32_t sensitivityPercent, int8_t baseX, int8_t baseY, int8_t* outX,
                        int8_t* outY) {
    int32_t pressX;
    int32_t pressY;

    if ((outX == NULL) || (outY == NULL)) {
        return;
    }
    pressX = Mouse_DeadZone(baseX) + Mouse_Press(dx, sensitivityPercent);
    pressY = Mouse_DeadZone(baseY) + Mouse_Press(-dy, sensitivityPercent); // screen y down, N64 stick y up
    *outX = (int8_t) Mouse_EncodeHold(pressX);
    *outY = (int8_t) Mouse_EncodeHold(pressY);
}
