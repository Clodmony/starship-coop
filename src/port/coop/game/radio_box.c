#include "radio_box.h"

#include <stddef.h> // NULL

#define COOP_RADIO_LABEL_MAX 16

static int32_t sPortrait = -1;
static char sLabel[COOP_RADIO_LABEL_MAX];
static bool sTextChanged = false;

void CoopRadio_BeginFrame(void) {
    sPortrait = -1;
    sLabel[0] = '\0';
}

void CoopRadio_NotePortrait(int32_t player) {
    sPortrait = player;
}

void CoopRadio_NoteLabel(const char* label) {
    int32_t i = 0;

    if (label == NULL) {
        sLabel[0] = '\0';
        return;
    }
    for (; (label[i] != '\0') && (i < (COOP_RADIO_LABEL_MAX - 1)); i++) {
        sLabel[i] = label[i];
    }
    sLabel[i] = '\0';
}

void CoopRadio_NoteText(bool changed) {
    sTextChanged = changed;
}

int32_t CoopRadio_DrawnPortrait(void) {
    return sPortrait;
}

const char* CoopRadio_DrawnLabel(void) {
    return sLabel;
}

bool CoopRadio_TextChanged(void) {
    return sTextChanged;
}
