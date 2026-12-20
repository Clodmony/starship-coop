// Unit check of mouse aim (pure part, src/port/coop/game/mouse_aim.c). No game, window or ROM: mouse delta to raw
// stick, with the same dead zone as Controller_AddDeadZone. tools/coop/mouse_aim_test.py compiles and runs this.

#include <stdio.h>
#include <string.h>

#include "port/coop/game/mouse_aim.h"

static int sChecks = 0;
static int sFailed = 0;

static void Check(int ok, const char* what) {
    sChecks++;
    if (!ok) {
        sFailed++;
        printf("FAIL %s\n", what);
    }
}

// Copy of Controller_AddDeadZone's stick curve from src/sys/sys_joybus.c.
static int DeadZone(int hold) {
    int out;

    if ((hold >= -16) && (hold <= 16)) {
        out = 0;
    } else if (hold > 16) {
        out = hold - 16;
    } else {
        out = hold + 16;
    }
    if (out > 60) {
        out = 60;
    }
    if (out < -60) {
        out = -60;
    }
    return out;
}

static void Apply(int dx, int dy, int sensitivity, int baseX, int baseY, int* pressX, int* pressY, int* holdX,
                  int* holdY) {
    int8_t outX = 0;
    int8_t outY = 0;

    CoopMouseAim_Apply(dx, dy, sensitivity, (int8_t) baseX, (int8_t) baseY, &outX, &outY);
    if (holdX != NULL) {
        *holdX = outX;
    }
    if (holdY != NULL) {
        *holdY = outY;
    }
    *pressX = DeadZone(outX);
    *pressY = DeadZone(outY);
}

int main(void) {
    int px;
    int py;
    int hx;
    int hy;

    // No movement: base press stick is kept and the encoded hold gives the same press after the dead zone.
    Apply(0, 0, 100, 0, 0, &px, &py, &hx, &hy);
    Check((px == 0) && (py == 0) && (hx == 0) && (hy == 0), "zero delta gives zero stick");
    Apply(0, 0, 100, 40, -80, &px, &py, &hx, &hy);
    Check((px == 24) && (py == -60) && (DeadZone(hx) == 24) && (DeadZone(hy) == -60),
          "zero delta keeps keyboard or pad base stick");

    // Sign: mouse right is stick x right; screen y down is stick y up.
    Apply(40, 0, 100, 0, 0, &px, &py, &hx, &hy);
    Check((px == 20) && (py == 0), "mouse right gives positive stick x");
    Apply(-40, 0, 100, 0, 0, &px, &py, &hx, &hy);
    Check((px == -20) && (py == 0), "mouse left gives negative stick x");
    Apply(0, -40, 100, 0, 0, &px, &py, &hx, &hy);
    Check((px == 0) && (py == 20), "mouse up gives positive stick y");
    Apply(0, 40, 100, 0, 0, &px, &py, &hx, &hy);
    Check((px == 0) && (py == -20), "mouse down gives negative stick y");

    // Small moves are not eaten by the dead zone: one press unit stays one press unit through the encoded hold.
    Apply(2, -2, 100, 0, 0, &px, &py, &hx, &hy);
    Check((px == 1) && (py == 1) && (hx == 17) && (hy == 17), "small mouse move gives one press unit");
    Apply(-2, 2, 100, 0, 0, &px, &py, &hx, &hy);
    Check((px == -1) && (py == -1) && (hx == -17) && (hy == -17), "small negative mouse move gives minus one");

    // Sensitivity scales the stick and is clamped to 10..300.
    Apply(40, 0, 50, 0, 0, &px, &py, &hx, &hy);
    Check(px == 10, "50 percent sensitivity halves stick");
    Apply(40, 0, 200, 0, 0, &px, &py, &hx, &hy);
    Check(px == 40, "200 percent sensitivity doubles stick");
    Apply(40, 0, 1, 0, 0, &px, &py, &hx, &hy);
    Check(px == 2, "sensitivity clamps to minimum 10 percent");
    Check((CoopMouseAim_ClampSensitivity(0) == 10) && (CoopMouseAim_ClampSensitivity(999) == 300),
          "sensitivity clamp function bounds");

    // Saturation at the press limit and hold within int8; large deltas do not overflow.
    Apply(100000, -100000, 300, 0, 0, &px, &py, &hx, &hy);
    Check((px == 60) && (py == 60) && (hx == 76) && (hy == 76), "large delta saturates to full stick");
    Apply(-100000, 100000, 300, 0, 0, &px, &py, &hx, &hy);
    Check((px == -60) && (py == -60) && (hx == -76) && (hy == -76), "large negative delta saturates to full stick");

    // Base stick and mouse add, then clamp together.
    Apply(40, 0, 100, 40, 0, &px, &py, &hx, &hy);
    Check(px == 44, "mouse adds to base stick");
    Apply(400, 0, 100, 40, 0, &px, &py, &hx, &hy);
    Check(px == 60, "base plus mouse clamps to full stick");
    Apply(-400, 0, 100, -40, 0, &px, &py, &hx, &hy);
    Check(px == -60, "negative base plus mouse clamps to full stick");

    // A NULL output is ignored without crashing.
    {
        int8_t tmp = 0;

        CoopMouseAim_Apply(40, 40, 100, 0, 0, NULL, &tmp);
        CoopMouseAim_Apply(40, 40, 100, 0, 0, &tmp, NULL);
    }
    Check(1, "null outputs are ignored");

    printf("%s %d checks, %d failed\n", (sFailed == 0) ? "PASS" : "FAIL", sChecks, sFailed);
    return (sFailed == 0) ? 0 : 1;
}
