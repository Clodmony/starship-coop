#include "radio_text.h"

#include <stddef.h>

// MsgCharCode values from include/sf64mesg.h, repeated here so the module stays pure (no game or libultraship headers).
#define RADIO_MSG_END 0
#define RADIO_MSG_NWL 1
#define RADIO_MSG_SPC 12
#define RADIO_MSG_CLF 16
#define RADIO_MSG_CDN 19
#define RADIO_MSG_A 24
#define RADIO_MSG_Z 49
#define RADIO_MSG_a 50
#define RADIO_MSG_z 75
#define RADIO_MSG_EXCLAMATION 76
#define RADIO_MSG_QUESTION 77
#define RADIO_MSG_DASH 78
#define RADIO_MSG_COMMA 79
#define RADIO_MSG_PERIOD 80
#define RADIO_MSG_ZERO 81
#define RADIO_MSG_NINE 90
#define RADIO_MSG_APOSTROPHE 91
#define RADIO_MSG_LPAREN 92
#define RADIO_MSG_RPAREN 93
#define RADIO_MSG_COLON 94

// The four names to replace, in the same order as the names array (player character order: Fox, Falco, Slippy, Peppy).
static const char* const kWords[4] = { "FOX", "FALCO", "SLIPPY", "PEPPY" };

static int32_t RadioText_WordLength(const char* word) {
    int32_t length = 0;

    while (word[length] != '\0') {
        length++;
    }
    return length;
}

static bool RadioText_IsLetter(uint16_t code) {
    return ((code >= RADIO_MSG_A) && (code <= RADIO_MSG_Z)) || ((code >= RADIO_MSG_a) && (code <= RADIO_MSG_z));
}

static uint16_t RadioText_Upper(uint16_t code) {
    if ((code >= RADIO_MSG_a) && (code <= RADIO_MSG_z)) {
        return (uint16_t) (code - (RADIO_MSG_a - RADIO_MSG_A));
    }
    return code;
}

static int32_t RadioText_Match(const uint16_t* word, int32_t length) {
    int32_t i;

    for (i = 0; i < 4; i++) {
        const char* name = kWords[i];
        int32_t j;

        if (RadioText_WordLength(name) != length) {
            continue;
        }
        for (j = 0; j < length; j++) {
            if (RadioText_Upper(word[j]) != (uint16_t) (RADIO_MSG_A + (name[j] - 'A'))) {
                break;
            }
        }
        if (j == length) {
            return i;
        }
    }
    return -1;
}

static bool RadioText_EncodeChar(char ch, uint16_t* code) {
    if ((ch >= 'A') && (ch <= 'Z')) {
        *code = (uint16_t) (RADIO_MSG_A + (ch - 'A'));
        return true;
    }
    if ((ch >= 'a') && (ch <= 'z')) {
        *code = (uint16_t) (RADIO_MSG_a + (ch - 'a'));
        return true;
    }
    if ((ch >= '0') && (ch <= '9')) {
        *code = (uint16_t) (RADIO_MSG_ZERO + (ch - '0'));
        return true;
    }
    switch (ch) {
        case ' ':
            *code = RADIO_MSG_SPC;
            return true;
        case '!':
            *code = RADIO_MSG_EXCLAMATION;
            return true;
        case '?':
            *code = RADIO_MSG_QUESTION;
            return true;
        case '-':
            *code = RADIO_MSG_DASH;
            return true;
        case ',':
            *code = RADIO_MSG_COMMA;
            return true;
        case '.':
            *code = RADIO_MSG_PERIOD;
            return true;
        case '\'':
            *code = RADIO_MSG_APOSTROPHE;
            return true;
        case '(':
            *code = RADIO_MSG_LPAREN;
            return true;
        case ')':
            *code = RADIO_MSG_RPAREN;
            return true;
        case ':':
            *code = RADIO_MSG_COLON;
            return true;
        default:
            return false;
    }
}

// Encodes name (already clean of control characters) into out. Returns the count, or -1 if a character cannot be
// shown or the name does not fit.
static int32_t RadioText_EncodeName(const char* name, uint16_t* out, int32_t cap) {
    int32_t count = 0;

    while (*name != '\0') {
        uint16_t code;

        if (!RadioText_EncodeChar(*name, &code) || (count >= cap)) {
            return -1;
        }
        out[count++] = code;
        name++;
    }
    return count;
}

bool CoopRadioText_ReplaceNamesMapped(const uint16_t* msg, const char* const names[4], uint16_t* out, int32_t outCap,
                                      int32_t* prefix, int32_t prefixCap) {
    uint16_t encoded[COOP_RADIO_TEXT_MAX];
    int32_t cap;
    int32_t in = 0;
    int32_t outLength = 0;
    bool changed = false;

    if ((msg == NULL) || (out == NULL) || (outCap <= 0)) {
        return false;
    }
    cap = outCap - 1; // one code for the end marker
    if ((prefix != NULL) && (prefixCap > 0)) {
        prefix[0] = 0;
    }

    while (msg[in] != RADIO_MSG_END) {
        uint16_t code = msg[in];
        int32_t start;
        int32_t wordLength = 0;
        uint16_t word[16];
        int32_t match;
        int32_t base = outLength;
        int32_t shownLength;
        bool copiedOriginal = true;

        if (!RadioText_IsLetter(code)) {
            if (outLength < cap) {
                out[outLength++] = code;
            }
            in++;
            if ((prefix != NULL) && (in < prefixCap)) {
                prefix[in] = outLength;
            }
            continue;
        }

        start = in;
        while (RadioText_IsLetter(msg[in])) {
            if (wordLength < (int32_t) (sizeof(word) / sizeof(word[0]))) {
                word[wordLength] = msg[in];
            }
            wordLength++;
            in++;
        }
        shownLength = wordLength;

        match = (wordLength <= (int32_t) (sizeof(word) / sizeof(word[0]))) ? RadioText_Match(word, wordLength) : -1;
        if ((match >= 0) && (names[match] != NULL) && (names[match][0] != '\0')) {
            int32_t encodedLength = RadioText_EncodeName(names[match], encoded, (int32_t) (sizeof(encoded) / sizeof(encoded[0])));

            if (encodedLength >= 0) {
                bool same = (encodedLength == wordLength);
                int32_t j;

                for (j = 0; same && (j < encodedLength); j++) {
                    if (encoded[j] != msg[start + j]) {
                        same = false;
                    }
                }
                if (!same && ((outLength + encodedLength) <= cap)) {
                    for (j = 0; j < encodedLength; j++) {
                        out[outLength++] = encoded[j];
                    }
                    changed = true;
                    shownLength = encodedLength;
                    copiedOriginal = false;
                }
            }
        }

        if (copiedOriginal) {
            int32_t j;

            for (j = start; j < in; j++) {
                if (outLength < cap) {
                    out[outLength++] = msg[j];
                }
            }
            shownLength = outLength - base;
        }
        if (prefix != NULL) {
            int32_t k;

            for (k = 1; (k <= wordLength) && ((start + k) < prefixCap); k++) {
                // Spread the replaced word's codes over the original word's typed positions.
                int32_t shown = ((k * shownLength) + wordLength - 1) / wordLength;
                int32_t value;

                if (shown > shownLength) {
                    shown = shownLength;
                }
                value = base + shown;
                if (value > outLength) {
                    value = outLength;
                }
                prefix[start + k] = value;
            }
        }
    }

    out[outLength] = RADIO_MSG_END;
    return changed;
}

bool CoopRadioText_ReplaceNames(const uint16_t* msg, const char* const names[4], uint16_t* out, int32_t outCap) {
    return CoopRadioText_ReplaceNamesMapped(msg, names, out, outCap, NULL, 0);
}

int32_t CoopRadioText_MaxLine(const uint16_t* msg) {
    int32_t line = 0;
    int32_t widest = 0;

    if (msg == NULL) {
        return 0;
    }
    while (*msg != RADIO_MSG_END) {
        uint16_t code = *msg++;

        if (code == RADIO_MSG_NWL) {
            if (line > widest) {
                widest = line;
            }
            line = 0;
        } else if ((code >= RADIO_MSG_CLF) && (code <= RADIO_MSG_CDN)) {
            line += 2;
        } else if ((code == RADIO_MSG_SPC) || (code >= 20)) {
            // Message_DisplayText draws every code from 20 up (arrows, letters, signs) at 7 px; 2 to 11, 13 to 15 do
            // not move the pen.
            line += 1;
        }
    }
    return (line > widest) ? line : widest;
}

float CoopRadioText_FitScale(const uint16_t* msg, int32_t columns) {
    int32_t widest = CoopRadioText_MaxLine(msg);

    if ((columns <= 0) || (widest <= columns)) {
        return 1.0f;
    }
    return (float) columns / (float) widest;
}
