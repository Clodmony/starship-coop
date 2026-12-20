// The in-game co-op lobby, see lobby.h.

#ifdef USE_NETWORKING

#include "lobby.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "port/coop/game/names.h"
#include "port/coop/game/ship_color.h"
#include "version_text.h"

// A line holds 320 pixels less 16 on each side (view.c draws the hit flash to 320 too).
#define LOBBY_TEXT_WIDTH 288
#define LOBBY_SPACE 8 // the small font's advance for a space

// The advance the game's small font gives a glyph (Graphics_DisplaySmallText, src/engine/fox_std_lib.c).
static int32_t GlyphWidth(char c) {
    switch (c) {
        case '!':
        case ':':
        case 'I':
            return 4;
        case '-':
            return 6;
        case '.':
        case '0':
        case '1':
        case '2':
        case '3':
        case '4':
        case '5':
        case '6':
        case '7':
        case '8':
        case '9':
            return 9;
        default:
            return 8;
    }
}

static int32_t TextWidth(const char* text) {
    int32_t width = 0;

    for (; *text != '\0'; text++) {
        width += GlyphWidth(*text);
    }
    return width;
}

// What the game's small font draws: upper-case letters, digits, space and - . ! : ; everything else becomes a space,
// with one space between words and none at the ends.
static void Filter(const char* in, char* out, size_t cap) {
    size_t n = 0;
    bool gap = false;

    if (cap == 0) {
        return;
    }
    for (; *in != '\0'; in++) {
        char c = (char) toupper((unsigned char) *in);

        if ((c == ' ') || (strchr(COOP_NAME_CHARS, c) == NULL)) {
            gap = (n > 0);
            continue;
        }
        if (gap) {
            if (n + 2 >= cap) {
                break;
            }
            out[n++] = ' ';
        }
        gap = false;
        if (n + 1 >= cap) {
            break;
        }
        out[n++] = c;
    }
    out[n] = '\0';
}

// Greedy word wrap into at most maxLines lines of LOBBY_TEXT_WIDTH pixels: words move to the next line whole; only a
// word wider than a whole line is cut where it has to be. Text that does not fit ends in "..", with the last line
// trimmed until the two dots fit. Returns the number of lines written.
static int32_t Wrap(const char* in, char lines[][COOP_LOBBY_LINE_SIZE], int32_t maxLines) {
    static char text[COOP_SESSION_TEXT];
    char line[COOP_LOBBY_LINE_SIZE];
    int32_t lineWidth = 0;
    size_t len = 0;
    int32_t count = 0;
    bool cut = false;
    size_t at = 0;

    Filter(in, text, sizeof(text));
    line[0] = '\0';
    while ((text[at] != '\0') && !cut) {
        size_t wordEnd;
        int32_t wordWidth = 0;
        size_t i;

        while (text[at] == ' ') {
            at++;
        }
        if (text[at] == '\0') {
            break;
        }
        wordEnd = at;
        while ((text[wordEnd] != '\0') && (text[wordEnd] != ' ')) {
            wordWidth += GlyphWidth(text[wordEnd]);
            wordEnd++;
        }
        if ((len > 0) && (lineWidth + LOBBY_SPACE + wordWidth > LOBBY_TEXT_WIDTH)) {
            if (count >= maxLines) {
                cut = true;
                break;
            }
            snprintf(lines[count], COOP_LOBBY_LINE_SIZE, "%s", line);
            count++;
            len = 0;
            line[0] = '\0';
            lineWidth = 0;
        }
        if (len > 0) {
            line[len++] = ' ';
            line[len] = '\0';
            lineWidth += LOBBY_SPACE;
        }
        for (i = at; i < wordEnd; i++) {
            int32_t cw = GlyphWidth(text[i]);

            if ((lineWidth + cw > LOBBY_TEXT_WIDTH) && (len > 0)) {
                if (count >= maxLines) {
                    cut = true;
                    break;
                }
                snprintf(lines[count], COOP_LOBBY_LINE_SIZE, "%s", line);
                count++;
                len = 0;
                line[0] = '\0';
                lineWidth = 0;
            }
            if (len + 2 >= COOP_LOBBY_LINE_SIZE) {
                cut = true;
                break;
            }
            line[len++] = text[i];
            line[len] = '\0';
            lineWidth += cw;
        }
        at = wordEnd;
    }
    if (!cut && (len > 0)) {
        if (count < maxLines) {
            snprintf(lines[count], COOP_LOBBY_LINE_SIZE, "%s", line);
            count++;
        } else {
            cut = true;
        }
    }
    if (cut && (count > 0)) {
        char* last = lines[count - 1];
        int32_t width = TextWidth(last);

        while ((strlen(last) > 0) && (width + (2 * GlyphWidth('.')) > LOBBY_TEXT_WIDTH)) {
            last[strlen(last) - 1] = '\0';
            width = TextWidth(last);
        }
        if ((strlen(last) + 3) <= COOP_LOBBY_LINE_SIZE) {
            strcat(last, "..");
        }
    }
    return count;
}

// A short code for a player line that would otherwise be wider than LOBBY_TEXT_WIDTH.
static const char* ShipShortName(uint8_t scheme) {
    static const char* const sShort[COOP_SHIP_SCHEME_COUNT] = {
        "STD", "CRM", "GLD", "EMR", "AZR", "VLT", "TEL", "RSE",
    };

    return (scheme < COOP_SHIP_SCHEME_COUNT) ? sShort[scheme] : sShort[COOP_SHIP_SCHEME_DEFAULT];
}

// A client's line: P<slot>[ YOU]: [name - ]character - ship color[ - ping ms]. When the full line is wider than the
// screen, the ship color uses its short code and the separators tighten; the text never goes past LOBBY_TEXT_WIDTH.
static void PlayerLine(const CoopMenuPlayer* p, int32_t index, uint8_t self, char* out, size_t cap) {
    char line[COOP_LOBBY_LINE_SIZE * 2];
    char ping[32] = "";
    const char* hero;
    const char* you = (index == self) ? " YOU" : "";
    const char* talk = p->speaking ? " [SPEAKING]" : "";
    size_t n;
    bool unpicked = p->character == COOP_CHARACTER_UNPICKED;

    if (unpicked) {
        hero = "NO CHARACTER YET";
    } else {
        hero = CoopSession_CharacterName(p->character);
        if (hero[0] == '\0') {
            hero = "NO CHARACTER";
        }
    }
    if (p->name[0] != '\0') {
        snprintf(line, sizeof(line), "P%d%s%s: %s - %s - %s", (int) index + 1, you, talk, p->name, hero,
                 CoopShipColor_Name(p->ship));
    } else {
        snprintf(line, sizeof(line), "P%d%s%s: %s - %s", (int) index + 1, you, talk, hero,
                 CoopShipColor_Name(p->ship));
    }
    if (p->hasPing) {
        n = strlen(line);
        snprintf(line + n, sizeof(line) - n, " - %u MS", (unsigned) p->pingMs);
        snprintf(ping, sizeof(ping), "-%uMS", (unsigned) p->pingMs);
    }
    Filter(line, out, cap);
    if (TextWidth(out) <= LOBBY_TEXT_WIDTH) {
        return;
    }
    // Tight form: no spaces around the dashes and the three-letter ship code.
    for (;;) {
        const char* ship = ShipShortName(p->ship);

        if (p->name[0] != '\0') {
            snprintf(line, sizeof(line), "P%d%s%s: %s-%s-%s%s", (int) index + 1, you, talk, p->name, hero, ship,
                     ping);
        } else {
            snprintf(line, sizeof(line), "P%d%s%s: %s-%s%s", (int) index + 1, you, talk, hero, ship, ping);
        }
        Filter(line, out, cap);
        if ((TextWidth(out) <= LOBBY_TEXT_WIDTH) || !unpicked) {
            return;
        }
        hero = "NONE"; // the only part still too wide with an eight-letter name and a long ping
        unpicked = false;
    }
}

// The slot that holds a character, or -1 when nobody does.
static int32_t Holder(const CoopMenuView* m, uint8_t character) {
    int32_t i;

    for (i = 0; i < COOP_SESSION_PLAYERS; i++) {
        if (m->players[i].present && (m->players[i].character == character)) {
            return i;
        }
    }
    return -1;
}

static char sVersion[COOP_LOBBY_LINE_SIZE] = "";
static char sUpdateHint[COOP_LOBBY_LINE_SIZE] = "";

void CoopLobby_SetVersion(const char* buildId, const char* releaseTag) {
    char label[64];

    if ((buildId != NULL) && (buildId[0] != '\0') &&
        CoopUi_VersionLabelText(buildId, releaseTag, false, label, sizeof(label))) {
        Filter(label, sVersion, sizeof(sVersion));
    } else {
        sVersion[0] = '\0';
    }
    Filter("Updates: Co-op window - F1", sUpdateHint, sizeof(sUpdateHint));
}

void CoopLobby_Reset(CoopLobby* lobby) {
    if (lobby != NULL) {
        lobby->selected = 0;
    }
}

void CoopLobby_View(const CoopLobby* lobby, const CoopMenuView* menu, CoopLobbyView* out) {
    bool unpicked = false;
    int32_t i;

    memset(out, 0, sizeof(*out));
    out->selected = -1;
    out->active = menu->inLobby;
    if (!out->active) {
        return;
    }
    out->host = menu->phase == COOP_MENU_HOSTING;
    out->shipScheme = (menu->shipScheme < COOP_SHIP_SCHEME_COUNT) ? menu->shipScheme : COOP_SHIP_SCHEME_DEFAULT;
    snprintf(out->title, sizeof(out->title), "CO-OP LOBBY");
    out->statusLines = Wrap(menu->status, out->status, COOP_LOBBY_LINES);
    for (i = 0; i < COOP_SESSION_PLAYERS; i++) {
        if (!menu->players[i].present) {
            continue;
        }
        if (menu->players[i].character == COOP_CHARACTER_UNPICKED) {
            unpicked = true;
        }
        PlayerLine(&menu->players[i], i, menu->self, out->players[out->playerLines], COOP_LOBBY_LINE_SIZE);
        out->ships[out->playerLines] = menu->players[i].ship;
        out->playerLines++;
    }
    if (menu->showChoices) {
        out->showChoiceHeading = true;
        for (i = 0; i < COOP_MENU_CHOICES; i++) {
            CoopLobbyRow* row = &out->rows[out->rowCount];

            row->kind = COOP_LOBBY_ROW_CHOICE;
            row->character = menu->choices[i].character;
            row->enabled = menu->choices[i].enabled;
            row->current = Holder(menu, row->character) == (int32_t) menu->self;
            Filter(menu->choices[i].label, row->label, sizeof(row->label));
            out->rowCount++;
        }
    }
    if (menu->showStart) {
        CoopLobbyRow* row = &out->rows[out->rowCount];

        row->kind = COOP_LOBBY_ROW_START;
        row->enabled = menu->canStart;
        snprintf(row->label, sizeof(row->label), "START THE LEVEL");
        out->rowCount++;
    }
    {
        CoopLobbyRow* row = &out->rows[out->rowCount];
        char line[COOP_LOBBY_LINE_SIZE];

        row->kind = COOP_LOBBY_ROW_SHIP;
        row->enabled = true;
        snprintf(line, sizeof(line), "SHIP COLOR: %s", CoopShipColor_Name(menu->shipScheme));
        Filter(line, row->label, sizeof(row->label));
        out->rowCount++;
    }
    if (menu->phase != COOP_MENU_IDLE) {
        CoopLobbyRow* row = &out->rows[out->rowCount];

        row->kind = COOP_LOBBY_ROW_LEAVE;
        row->enabled = true;
        snprintf(row->label, sizeof(row->label), "LEAVE THE SESSION");
        out->rowCount++;
    }
    if (menu->showStart && !menu->canStart) {
        out->hintLines = Wrap(unpicked ? "EVERY PLAYER HAS TO CHOOSE A CHARACTER FIRST."
                                       : "WAITING FOR THE PLAYERS TO GET READY.",
                              out->hint, COOP_LOBBY_LINES);
    } else if ((menu->phase == COOP_MENU_JOINED) && (menu->level[0] != '\0')) {
        out->hintLines = Wrap(menu->level, out->hint, COOP_LOBBY_LINES);
    }
    if (menu->message[0] != '\0') {
        out->messageLines = Wrap(menu->message, out->message, COOP_LOBBY_LINES);
    }
    snprintf(out->version, sizeof(out->version), "%s", sVersion);
    snprintf(out->updateHint, sizeof(out->updateHint), "%s", sUpdateHint);
    if (out->rowCount > 0) {
        int32_t sel = (lobby != NULL) ? lobby->selected : 0;

        if (sel < 0) {
            sel = 0;
        }
        if (sel >= out->rowCount) {
            sel = out->rowCount - 1;
        }
        out->selected = sel;
    }
}

void CoopLobby_Key(CoopLobby* lobby, CoopMenu* menu, CoopLobbyKey key) {
    CoopMenuView mv;
    CoopLobbyView lv;
    int32_t i;

    if ((lobby == NULL) || (menu == NULL)) {
        return;
    }
    CoopMenu_View(menu, &mv);
    CoopLobby_View(lobby, &mv, &lv);
    if (!lv.active) {
        return;
    }
    switch (key) {
        case COOP_LOBBY_UP:
            if (lv.selected > 0) {
                lobby->selected = lv.selected - 1;
            }
            break;
        case COOP_LOBBY_DOWN:
            if ((lv.selected >= 0) && (lv.selected + 1 < lv.rowCount)) {
                lobby->selected = lv.selected + 1;
            }
            break;
        case COOP_LOBBY_LEFT:
        case COOP_LOBBY_RIGHT:
            if ((lv.selected >= 0) && (lv.selected < lv.rowCount) &&
                (lv.rows[lv.selected].kind == COOP_LOBBY_ROW_SHIP)) {
                int32_t count = COOP_SHIP_SCHEME_COUNT;
                int32_t current = menu->shipScheme;
                int32_t next;

                if ((current < 0) || (current >= count)) {
                    current = 0;
                }
                next = (key == COOP_LOBBY_RIGHT) ? ((current + 1) % count) : ((current + count - 1) % count);
                CoopMenu_SetShip(menu, (uint8_t) next);
            }
            break;
        case COOP_LOBBY_CONFIRM:
            if ((lv.selected >= 0) && (lv.selected < lv.rowCount) && lv.rows[lv.selected].enabled) {
                const CoopLobbyRow* row = &lv.rows[lv.selected];

                switch (row->kind) {
                    case COOP_LOBBY_ROW_CHOICE:
                        CoopMenu_Pick(menu, row->character);
                        break;
                    case COOP_LOBBY_ROW_START:
                        CoopMenu_Start(menu);
                        break;
                    case COOP_LOBBY_ROW_SHIP:
                        CoopMenu_SetShip(menu, (uint8_t) ((menu->shipScheme + 1) % COOP_SHIP_SCHEME_COUNT));
                        break;
                    case COOP_LOBBY_ROW_LEAVE:
                        CoopMenu_Leave(menu);
                        lobby->selected = 0;
                        break;
                }
            }
            break;
        case COOP_LOBBY_START:
            for (i = 0; i < lv.rowCount; i++) {
                if ((lv.rows[i].kind == COOP_LOBBY_ROW_START) && lv.rows[i].enabled) {
                    CoopMenu_Start(menu);
                    break;
                }
            }
            break;
    }
}

void CoopLobby_Choose(CoopLobby* lobby, CoopMenu* menu, int32_t row) {
    CoopMenuView mv;
    CoopLobbyView lv;

    if ((lobby == NULL) || (menu == NULL)) {
        return;
    }
    CoopMenu_View(menu, &mv);
    CoopLobby_View(lobby, &mv, &lv);
    if (!lv.active || (row < 0) || (row >= lv.rowCount)) {
        return;
    }
    lobby->selected = row;
    if (lv.rows[row].enabled) {
        CoopLobby_Key(lobby, menu, COOP_LOBBY_CONFIRM);
    }
}

#endif
