#pragma once

// Minimal game globals for voice_entry_test.c. Only the fields voice.c reads are here.

typedef struct Player {
    struct {
        float x;
        float y;
    } pos;
    float trueZpos;
    float zPath;
} Player;

typedef struct {
    uint16_t button;
} OSContPad;

extern int gGameState;
extern Player* gPlayer;
extern int gMainController;
extern OSContPad gControllerHold[4];

#define GSTATE_PLAY 4
#define L_TRIG 0x0020u
#define U_JPAD 0x0800u
#define D_JPAD 0x0400u
#define L_JPAD 0x0200u
#define R_JPAD 0x0100u
