/* Tests radio text name replacement without a game or window (src/port/coop/game/radio_text.c).
 * Build and run through tools/coop/radio_text_test.py. */

#include <stdio.h>
#include <string.h>
#include <math.h>

#include "port/coop/game/radio_text.h"

#define MSG_END 0
#define MSG_NWL 1
#define MSG_SPC 12
#define MSG_NXT 15
#define MSG_CLF 16
#define MSG_A 24
#define MSG_a 50
#define MSG_EXCL 76
#define MSG_QUEST 77
#define MSG_COMMA 79
#define MSG_PERIOD 80
#define MSG_NINE 90
#define MSG_COLON 94

static int sChecks = 0;
static int sFailed = 0;

#define CHECK(cond, what)                                                                                         \
    do {                                                                                                          \
        sChecks++;                                                                                                \
        if (!(cond)) {                                                                                            \
            sFailed++;                                                                                            \
            printf("FAIL line %d: %s\n", __LINE__, what);                                                        \
        }                                                                                                         \
    } while (0)

// Text in ASCII to message codes, for readable test inputs. Supports A-Z, 0-9 and the punctuation used here.
static int32_t Encode(const char* text, uint16_t* out, int32_t cap) {
    int32_t n = 0;

    while ((*text != '\0') && (n < cap - 1)) {
        char c = *text++;
        uint16_t code;

        if ((c >= 'A') && (c <= 'Z')) {
            code = (uint16_t) (MSG_A + (c - 'A'));
        } else if ((c >= 'a') && (c <= 'z')) {
            code = (uint16_t) (MSG_a + (c - 'a'));
        } else if ((c >= '0') && (c <= '9')) {
            code = (uint16_t) (81 + (c - '0'));
        } else if (c == ' ') {
            code = MSG_SPC;
        } else if (c == '!') {
            code = MSG_EXCL;
        } else if (c == '?') {
            code = MSG_QUEST;
        } else if (c == ',') {
            code = MSG_COMMA;
        } else if (c == '.') {
            code = MSG_PERIOD;
        } else if (c == ':') {
            code = MSG_COLON;
        } else if (c == '\n') {
            code = MSG_NWL;
        } else {
            code = MSG_SPC;
        }
        out[n++] = code;
    }
    out[n] = MSG_END;
    return n;
}

static void Decode(const uint16_t* msg, char* out, int32_t cap) {
    int32_t n = 0;

    while ((*msg != MSG_END) && (*msg != MSG_NXT) && (n < cap - 1)) {
        uint16_t c = *msg++;

        if ((c >= MSG_A) && (c <= MSG_A + 25)) {
            out[n++] = (char) ('A' + (c - MSG_A));
        } else if ((c >= MSG_a) && (c <= MSG_a + 25)) {
            out[n++] = (char) ('a' + (c - MSG_a));
        } else if ((c >= 81) && (c <= MSG_NINE)) {
            out[n++] = (char) ('0' + (c - 81));
        } else if (c == MSG_SPC) {
            out[n++] = ' ';
        } else if (c == MSG_EXCL) {
            out[n++] = '!';
        } else if (c == MSG_QUEST) {
            out[n++] = '?';
        } else if (c == MSG_COMMA) {
            out[n++] = ',';
        } else if (c == MSG_PERIOD) {
            out[n++] = '.';
        } else if (c == MSG_COLON) {
            out[n++] = ':';
        } else if (c == MSG_NWL) {
            out[n++] = '\n';
        } else {
            out[n++] = '?';
        }
    }
    out[n] = '\0';
}

static int Replace(const char* input, const char* n0, const char* n1, const char* n2, const char* n3, char* outText) {
    const char* names[4] = { n0, n1, n2, n3 };
    uint16_t in[COOP_RADIO_TEXT_MAX];
    uint16_t out[COOP_RADIO_TEXT_MAX];
    bool changed;

    Encode(input, in, COOP_RADIO_TEXT_MAX);
    memset(out, 0x5A, sizeof(out));
    changed = CoopRadioText_ReplaceNames(in, names, out, COOP_RADIO_TEXT_MAX);
    Decode(out, outText, COOP_RADIO_TEXT_MAX);
    return changed ? 1 : 0;
}

int main(void) {
    char out[COOP_RADIO_TEXT_MAX];
    const char* none[4] = { NULL, NULL, NULL, NULL };
    uint16_t in[COOP_RADIO_TEXT_MAX];
    uint16_t small[8];
    int changed;

    // A whole word is replaced for the human who flies that character; other words stay.
    changed = Replace("Fox, look out! Falco has the wing.", "CAPTAIN", NULL, NULL, NULL, out);
    CHECK(changed == 1, "Fox in a sentence changes");
    CHECK(strcmp(out, "CAPTAIN, look out! Falco has the wing.") == 0, "only Fox changes, punctuation stays");

    changed = Replace("FALCO, SLIPPY and PEPPY, go now.", "CAPTAIN", "WING", "SLIP", "HAT", out);
    CHECK(changed == 1, "all four names can change");
    CHECK(strcmp(out, "WING, SLIP and HAT, go now.") == 0, "each name gets its own player name");

    // No typed name keeps the character word; CPU wingmen keep their names.
    changed = Replace("Fox, look out!", NULL, NULL, NULL, NULL, out);
    CHECK(changed == 0, "no names leaves the text unchanged");
    CHECK(strcmp(out, "Fox, look out!") == 0, "original text is kept");

    changed = Replace("Falco, Fox is hit!", "CAPTAIN", "", NULL, NULL, out);
    CHECK(changed == 1, "empty typed name keeps Falco");
    CHECK(strcmp(out, "Falco, CAPTAIN is hit!") == 0, "only the human with a name changes");

    // Whole words only: part of a longer word is not replaced.
    changed = Replace("FOXHOLE and FOXY and MYFOX stay, FOX goes.", "CAPTAIN", NULL, NULL, NULL, out);
    CHECK(changed == 1, "a whole FOX changes");
    CHECK(strcmp(out, "FOXHOLE and FOXY and MYFOX stay, CAPTAIN goes.") == 0, "parts of longer words stay");

    // Case-insensitive match, mixed case in the message.
    changed = Replace("fox! Fox? fOx.", "CAPTAIN", NULL, NULL, NULL, out);
    CHECK(changed == 1, "lower and mixed case match");
    CHECK(strcmp(out, "CAPTAIN! CAPTAIN? CAPTAIN.") == 0, "all cases replace");

    // A typed name equal to the character name is not a change; other case writes the name as typed.
    changed = Replace("FOX, look out!", "FOX", NULL, NULL, NULL, out);
    CHECK(changed == 0, "same name is not a change");
    CHECK(strcmp(out, "FOX, look out!") == 0, "same name keeps the text");
    changed = Replace("Fox, look out!", "FOX", NULL, NULL, NULL, out);
    CHECK(changed == 1, "other case writes the typed name");
    CHECK(strcmp(out, "FOX, look out!") == 0, "typed upper case name is used");

    // Typed names may hold spaces and signs; punctuation around the word stays.
    changed = Replace("Fox: look!", "A B", NULL, NULL, NULL, out);
    CHECK(changed == 1, "a name with a space changes");
    CHECK(strcmp(out, "A B: look!") == 0, "space and colon are kept around the name");

    // Other message codes and the next-box code pass through in order.
    Encode("FOX", in, COOP_RADIO_TEXT_MAX);
    in[3] = MSG_NXT;
    in[4] = MSG_END;
    {
        const char* names[4] = { "CAPTAIN", NULL, NULL, NULL };
        uint16_t outCodes[COOP_RADIO_TEXT_MAX];

        changed = CoopRadioText_ReplaceNames(in, names, outCodes, COOP_RADIO_TEXT_MAX);
        CHECK(changed == 1, "message with NXT changes");
        CHECK(outCodes[7] == MSG_NXT, "NXT stays after the replaced name");
        CHECK(outCodes[8] == MSG_END, "end code is written after NXT");
        Decode(outCodes, out, COOP_RADIO_TEXT_MAX);
        CHECK(strcmp(out, "CAPTAIN") == 0, "text before NXT is the name");
    }

    // Too small an output keeps the original word rather than cutting the message; end code still fits.
    Encode("Fox!", in, COOP_RADIO_TEXT_MAX);
    {
        const char* names[4] = { "CAPTAIN", NULL, NULL, NULL };

        memset(small, 0x5A, sizeof(small));
        changed = CoopRadioText_ReplaceNames(in, names, small, 4);
        CHECK(changed == 0, "a name that does not fit is not changed");
        CHECK(small[0] == in[0] && small[1] == in[1] && small[2] == in[2] && small[3] == MSG_END,
              "original word and end code fit");
    }

    // A longer message with several replacements fits in the buffer, and every word is replaced.
    {
        const char* names[4] = { "CAPTAIN", "WING", "SLIP", "HAT" };
        uint16_t outCodes[COOP_RADIO_TEXT_MAX];
        char input[160] = "Fox, Falco, Slippy, Peppy, Fox, Falco, Slippy, Peppy, Fox, Falco, Slippy, Peppy.";

        Encode(input, in, COOP_RADIO_TEXT_MAX);
        changed = CoopRadioText_ReplaceNames(in, names, outCodes, COOP_RADIO_TEXT_MAX);
        CHECK(changed == 1, "many replacements change");
        Decode(outCodes, out, COOP_RADIO_TEXT_MAX);
        CHECK(strstr(out, "Fox") == NULL && strstr(out, "Falco") == NULL && strstr(out, "Slippy") == NULL &&
                  strstr(out, "Peppy") == NULL,
              "no character name is left");
        CHECK(strstr(out, "CAPTAIN, WING, SLIP, HAT, CAPTAIN, WING, SLIP, HAT, CAPTAIN, WING, SLIP, HAT.") != NULL,
              "all names are replaced in order");
    }

    // The mapped form: the longer name spreads over the positions of the original word, and the rest stays 1:1.
    {
        const char* names[4] = { "CAPTAIN", NULL, NULL, NULL };
        uint16_t outCodes[COOP_RADIO_TEXT_MAX];
        int32_t prefix[COOP_RADIO_TEXT_MAX];

        Encode("Fox, go!", in, COOP_RADIO_TEXT_MAX);
        changed = CoopRadioText_ReplaceNamesMapped(in, names, outCodes, COOP_RADIO_TEXT_MAX, prefix, COOP_RADIO_TEXT_MAX);
        CHECK(changed == 1, "mapped replacement changes");
        Decode(outCodes, out, COOP_RADIO_TEXT_MAX);
        CHECK(strcmp(out, "CAPTAIN, go!") == 0, "mapped text holds the name");
        CHECK(prefix[0] == 0, "prefix starts at zero");
        CHECK(prefix[1] == 3 && prefix[2] == 5 && prefix[3] == 7, "name codes spread over the word's three letters");
        CHECK(prefix[4] == 8 && prefix[5] == 9 && prefix[6] == 10 && prefix[7] == 11 && prefix[8] == 12,
              "codes after the word stay one for one");
    }

    // Longer names fit the radio box (19 columns per line): a line that fits at normal scale stays 1.0, and a line
    // made wider by an 8-character name gets a smaller horizontal draw scale so it stays inside the box.
    {
        const char* names[4] = { "ABCDEFGH", NULL, NULL, NULL };
        uint16_t outCodes[COOP_RADIO_TEXT_MAX];
        uint16_t controls[4];
        float scale;

        Encode("FOX, go!", in, COOP_RADIO_TEXT_MAX);
        changed = CoopRadioText_ReplaceNames(in, names, outCodes, COOP_RADIO_TEXT_MAX);
        CHECK(changed == 1, "8-character name changes a short line");
        CHECK(CoopRadioText_MaxLine(outCodes) == 13, "ABCDEFGH, go! is 13 columns");
        CHECK(CoopRadioText_FitScale(outCodes, COOP_RADIO_TEXT_BOX_COLS) == 1.0f,
              "a short named line needs no scaling");

        Encode("Fox, look out!", in, COOP_RADIO_TEXT_MAX);
        changed = CoopRadioText_ReplaceNames(in, names, outCodes, COOP_RADIO_TEXT_MAX);
        CHECK(changed == 1, "8-character name changes Fox, look out!");
        Decode(outCodes, out, COOP_RADIO_TEXT_MAX);
        CHECK(strcmp(out, "ABCDEFGH, look out!") == 0, "long name keeps the sentence");
        CHECK(CoopRadioText_MaxLine(outCodes) == 19, "ABCDEFGH, look out! is exactly 19 columns");
        CHECK(CoopRadioText_FitScale(outCodes, COOP_RADIO_TEXT_BOX_COLS) == 1.0f,
              "a line at exactly 19 columns stays at normal scale");

        names[0] = NULL;
        names[1] = "ABCDEFGH";
        Encode("FALCO, watch out!", in, COOP_RADIO_TEXT_MAX);
        changed = CoopRadioText_ReplaceNames(in, names, outCodes, COOP_RADIO_TEXT_MAX);
        CHECK(changed == 1, "8-character name changes Falco, watch out!");
        Decode(outCodes, out, COOP_RADIO_TEXT_MAX);
        CHECK(strcmp(out, "ABCDEFGH, watch out!") == 0, "long Falco name keeps the sentence");
        CHECK(CoopRadioText_MaxLine(outCodes) == 20, "ABCDEFGH, watch out! is 20 columns");
        scale = CoopRadioText_FitScale(outCodes, COOP_RADIO_TEXT_BOX_COLS);
        CHECK(fabsf(scale - (19.0f / 20.0f)) < 0.0001f, "a 20-column line scales to 19/20");

        names[0] = "ABCDEFGH";
        names[1] = NULL;
        Encode("FOX, watch out now!", in, COOP_RADIO_TEXT_MAX);
        CHECK(CoopRadioText_MaxLine(in) == 19, "the original line is 19 columns");
        changed = CoopRadioText_ReplaceNames(in, names, outCodes, COOP_RADIO_TEXT_MAX);
        CHECK(changed == 1, "8-character name changes the full-width line");
        Decode(outCodes, out, COOP_RADIO_TEXT_MAX);
        CHECK(strcmp(out, "ABCDEFGH, watch out now!") == 0, "long name keeps the full-width sentence");
        CHECK(CoopRadioText_MaxLine(outCodes) == 24, "ABCDEFGH, watch out now! is 24 columns");
        scale = CoopRadioText_FitScale(outCodes, COOP_RADIO_TEXT_BOX_COLS);
        CHECK(fabsf(scale - (19.0f / 24.0f)) < 0.0001f, "a 24-column line scales to 19/24");

        Encode("AB\nFALCO, watch out!", in, COOP_RADIO_TEXT_MAX);
        names[0] = NULL;
        names[1] = "ABCDEFGH";
        changed = CoopRadioText_ReplaceNames(in, names, outCodes, COOP_RADIO_TEXT_MAX);
        CHECK(changed == 1, "a name on the second line changes");
        Decode(outCodes, out, COOP_RADIO_TEXT_MAX);
        CHECK(strcmp(out, "AB\nABCDEFGH, watch out!") == 0, "the new line stays and the long name is on line two");
        CHECK(CoopRadioText_MaxLine(outCodes) == 20, "the widest line wins across a new line");
        scale = CoopRadioText_FitScale(outCodes, COOP_RADIO_TEXT_BOX_COLS);
        CHECK(fabsf(scale - (19.0f / 20.0f)) < 0.0001f, "the second line sets the scale");

        Encode("ABCDEFGH\nAB", in, COOP_RADIO_TEXT_MAX);
        CHECK(CoopRadioText_MaxLine(in) == 8, "a new line resets the column count");
        CHECK(CoopRadioText_FitScale(in, COOP_RADIO_TEXT_BOX_COLS) == 1.0f, "both lines fit at normal scale");

        controls[0] = MSG_A;
        controls[1] = MSG_CLF;
        controls[2] = MSG_CLF;
        controls[3] = MSG_END;
        CHECK(CoopRadioText_MaxLine(controls) == 5, "a C-button sign counts as two columns");
        CHECK(CoopRadioText_MaxLine(NULL) == 0, "NULL message has no line width");
        CHECK(CoopRadioText_FitScale(NULL, COOP_RADIO_TEXT_BOX_COLS) == 1.0f, "NULL message scales to 1");
    }

    // NULL arguments do not crash.
    CHECK(CoopRadioText_ReplaceNames(NULL, none, small, 4) == false, "NULL message returns false");
    CHECK(CoopRadioText_ReplaceNames(in, none, NULL, 4) == false, "NULL output returns false");
    CHECK(CoopRadioText_ReplaceNames(in, none, small, 0) == false, "zero capacity returns false");

    if (sFailed != 0) {
        printf("radio_text_test: %d of %d checks failed\n", sFailed, sChecks);
        return 1;
    }
    printf("radio_text_test: PASS %d checks\n", sChecks);
    return 0;
}
