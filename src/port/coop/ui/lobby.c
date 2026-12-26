// The in-game co-op lobby, see lobby.h.

#ifdef USE_NETWORKING

#include "lobby.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "port/coop/game/names.h"
#include "port/coop/game/ship_color.h"
#include "port/coop/game/ship_model.h"
#include "version_text.h"

// A line holds 320 pixels less 16 on each side (view.c draws the hit flash to 320 too).
#define LOBBY_TEXT_WIDTH 288
#define LOBBY_SPACE 8 // the small font's advance for a space

// The N64 pad's B, Z and R button bits (controller.h): the emote buttons.
#define LOBBY_PAD_B 0x4000u
#define LOBBY_PAD_Z 0x2000u
#define LOBBY_PAD_R 0x0010u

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
        "STD", "CRM", "GLD", "EMR", "AZR", "VLT", "TEL", "RSE", "CST",
    };

    return (scheme < COOP_SHIP_SCHEME_COUNT) ? sShort[scheme] : sShort[COOP_SHIP_SCHEME_DEFAULT];
}

// The ship model's name in the lobby's font: the table name, with no apostrophe ("BILLS SHIP"), on one line.
static void ModelNameText(uint8_t model, char* out, size_t cap) {
    const char* name = CoopShipModel_Name(model);
    char clean[COOP_LOBBY_LINE_SIZE];
    size_t n = 0;

    for (; (*name != '\0') && (n + 1 < sizeof(clean)); name++) {
        if (*name != '\'') {
            clean[n++] = *name;
        }
    }
    clean[n] = '\0';
    Filter(clean, out, cap);
}

// A short code for the ship model in a player line that would otherwise be wider than LOBBY_TEXT_WIDTH.
static const char* ShipModelShortName(uint8_t model) {
    static const char* const sShort[COOP_SHIP_MODEL_COUNT] = {
        "ARW", "WLF", "UPW", "VF1", "VF2", "ATK", "BIL", "KAT", "VSA",
    };

    return (model < COOP_SHIP_MODEL_COUNT) ? sShort[model] : sShort[COOP_SHIP_MODEL_ARWING];
}

// A client's line: P<slot>[ YOU][ HOST]: [name - ]character - ship model - ship color[ - ping ms][ READY]. The ship
// model shows for every player, the Arwing too. When the ready check is on, READY or NOT READY follows the line. When
// the full line is wider than the screen, the ship color and model use their short codes, then the character and the
// ready text shorten, then the separators tighten; the text never goes past LOBBY_TEXT_WIDTH.
static void PlayerLine(const CoopMenuPlayer* p, int32_t index, uint8_t self, bool readyCheck, char* out, size_t cap) {
    char line[COOP_LOBBY_LINE_SIZE * 2];
    char modelName[COOP_LOBBY_LINE_SIZE];
    char modelFull[COOP_LOBBY_LINE_SIZE + 8];
    const char* modelShort = ShipModelShortName(p->model);
    const char* hero;
    const char* you = (index == self) ? " YOU" : "";
    const char* host = (index == 0) ? " HOST" : "";
    const char* talk = p->speaking ? " [SPEAKING]" : "";
    const char* ready = readyCheck ? (p->ready ? " READY" : " NOT READY") : "";
    size_t n;
    bool unpicked = p->character == COOP_CHARACTER_UNPICKED;
    int stage;

    if (unpicked) {
        hero = "NO CHARACTER YET";
    } else {
        hero = CoopSession_CharacterName(p->character);
        if (hero[0] == '\0') {
            hero = "NO CHARACTER";
        }
    }
    ModelNameText(p->model, modelName, sizeof(modelName));
    snprintf(modelFull, sizeof(modelFull), " - %s", modelName);
    if (p->name[0] != '\0') {
        snprintf(line, sizeof(line), "P%d%s%s%s: %s - %s%s - %s", (int) index + 1, you, host, talk, p->name, hero,
                 modelFull, CoopShipColor_Name(p->ship));
    } else {
        snprintf(line, sizeof(line), "P%d%s%s%s: %s%s - %s", (int) index + 1, you, host, talk, hero, modelFull,
                 CoopShipColor_Name(p->ship));
    }
    if (p->hasPing) {
        n = strlen(line);
        snprintf(line + n, sizeof(line) - n, " - %u MS", (unsigned) p->pingMs);
    }
    n = strlen(line);
    snprintf(line + n, sizeof(line) - n, "%s", ready);
    Filter(line, out, cap);
    if (TextWidth(out) <= LOBBY_TEXT_WIDTH) {
        return;
    }
    // Shortening stages: the three-letter color code and the three-letter ship model code with the usual " - "
    // separators first (the text stays easy to read), then the character, the ready text and the HOST / [SPEAKING]
    // tags shorten. From stage 4 the separators tighten too (no spaces around the dashes, the ping as "33MS"). The
    // text never goes past LOBBY_TEXT_WIDTH.
    for (stage = 0; stage < 7; stage++) {
        const bool tight = stage >= 4;
        const char* ship = ShipShortName(p->ship);
        const char* h = hero;
        const char* r = ready;
        const char* hostTag = host;
        const char* talkTag = talk;
        const char* sep = tight ? "-" : " - ";
        char modelPart[32] = "";
        char pingText[32] = "";

        if (stage >= 1) {
            snprintf(modelPart, sizeof(modelPart), "%s%s", sep, modelShort);
        } else {
            snprintf(modelPart, sizeof(modelPart), "%s%s", sep, modelName);
        }
        if ((stage >= 2) && unpicked) {
            h = "NO CHARACTER";
        }
        if ((stage >= 3) && unpicked) {
            h = "NONE";
        }
        if (stage >= 5) {
            r = readyCheck ? (p->ready ? " OK" : " WAIT") : "";
        }
        if (stage >= 6) {
            hostTag = "";
            talkTag = "";
        }
        if (p->hasPing) {
            snprintf(pingText, sizeof(pingText), "%s%uMS", sep, (unsigned) p->pingMs);
        }
        if (p->name[0] != '\0') {
            snprintf(line, sizeof(line), "P%d%s%s%s: %s%s%s%s%s%s%s%s", (int) index + 1, you, hostTag, talkTag, p->name,
                     sep, h, modelPart, sep, ship, pingText, r);
        } else {
            snprintf(line, sizeof(line), "P%d%s%s%s: %s%s%s%s%s%s", (int) index + 1, you, hostTag, talkTag, h, modelPart,
                     sep, ship, pingText, r);
        }
        Filter(line, out, cap);
        if (TextWidth(out) <= LOBBY_TEXT_WIDTH) {
            return;
        }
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
static CoopLobbyRoomApi sRoomApi;
static bool sHasRoomApi = false;

void CoopLobby_SetRoomApi(const CoopLobbyRoomApi* api) {
    if (api == NULL) {
        memset(&sRoomApi, 0, sizeof(sRoomApi));
        sHasRoomApi = false;
        return;
    }
    sRoomApi = *api;
    sHasRoomApi = (api->modeCount != NULL) && (api->modeName != NULL) && (api->mode != NULL) &&
                  (api->setMode != NULL) && (api->levelCount != NULL) && (api->levelName != NULL) &&
                  (api->levelIndex != NULL) && (api->setLevel != NULL);
}

void CoopLobby_SetVersion(const char* buildId, const char* releaseTag) {
    char label[64];

    if ((buildId != NULL) && (buildId[0] != '\0') &&
        CoopUi_VersionLabelText(buildId, releaseTag, false, label, sizeof(label))) {
        Filter(label, sVersion, sizeof(sVersion));
    } else {
        sVersion[0] = '\0';
    }
    Filter("F1: UPDATES", sUpdateHint, sizeof(sUpdateHint));
}

void CoopLobby_Reset(CoopLobby* lobby) {
    if (lobby != NULL) {
        memset(lobby, 0, sizeof(*lobby));
        lobby->selected = 0;
    }
}

// The names of players not ready yet, as "P2, P3" ("" when every present player is ready).
static void NotReadyNames(const CoopMenuView* menu, char* out, size_t cap) {
    size_t n = 0;
    int32_t i;

    out[0] = '\0';
    for (i = 0; i < COOP_SESSION_PLAYERS; i++) {
        if (menu->players[i].present && !menu->players[i].ready) {
            int wrote = snprintf(out + n, cap - n, "%sP%d", (n > 0) ? ", " : "", (int) i + 1);

            if ((wrote < 0) || ((size_t) wrote >= (cap - n))) {
                break;
            }
            n += (size_t) wrote;
        }
    }
}

// One host row that cycles the game's room choices (mode or start level): disabled when there is only one choice.
static void RoomRow(CoopLobbyView* out, CoopLobbyRowKind kind, int32_t count, int32_t at, const char* prefix,
                    const char* (*nameAt)(int32_t index)) {
    CoopLobbyRow* row;
    char line[COOP_LOBBY_LINE_SIZE];
    const char* name;

    if (count <= 0) {
        return;
    }
    name = ((at >= 0) && (at < count)) ? nameAt(at) : NULL;
    row = &out->rows[out->rowCount];
    row->kind = kind;
    row->enabled = count > 1;
    snprintf(line, sizeof(line), "%s%s", prefix, ((name != NULL) && (name[0] != '\0')) ? name : "?");
    Filter(line, row->label, sizeof(row->label));
    out->rowCount++;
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
    if (menu->hostRoom) {
        out->countdown = menu->hostCountdown;
    }
    if (lobby != NULL) {
        snprintf(out->log, sizeof(out->log), "%s", lobby->log);
    }
    out->shipScheme = (menu->shipScheme < COOP_SHIP_SCHEME_COUNT) ? menu->shipScheme : COOP_SHIP_SCHEME_DEFAULT;
    out->shipModel = (menu->shipModel < COOP_SHIP_MODEL_COUNT) ? menu->shipModel : COOP_SHIP_MODEL_ARWING;
    out->shipModel2 = (menu->shipModel2 < COOP_SHIP_MODEL_COUNT) ? menu->shipModel2 : COOP_SHIP_MODEL_ARWING;
    out->shipPair = menu->showChoices2; // a split-screen pair holds two seats: both ship model rows show
    out->shipAccent = (menu->shipAccent < COOP_SHIP_ACCENT_COUNT) ? menu->shipAccent : COOP_SHIP_ACCENT_MATCH;
    memcpy(out->shipCustom, menu->shipCustom, 3);
    memcpy(out->shipAccentCustom, menu->shipAccentCustom, 3);
    snprintf(out->title, sizeof(out->title), "CO-OP LOBBY");
    out->statusLines = Wrap(menu->status, out->status, COOP_LOBBY_SHORT_LINES);
    for (i = 0; i < COOP_SESSION_PLAYERS; i++) {
        if (!menu->players[i].present) {
            continue;
        }
        int32_t line = out->playerLines;

        if (line >= COOP_SESSION_PLAYERS) {
            break;
        }
        if (menu->players[i].character == COOP_CHARACTER_UNPICKED) {
            unpicked = true;
        }
        out->slots[line] = (uint8_t) i;
        PlayerLine(&menu->players[i], i, menu->self, menu->readyCheck, out->players[line], COOP_LOBBY_LINE_SIZE);
        out->ships[line] = menu->players[i].ship;
        out->shipsModel[line] = menu->players[i].model;
        out->shipsAccent[line] = menu->players[i].accent;
        memcpy(out->shipsCustom[line], menu->players[i].custom, 3);
        memcpy(out->shipsAccentCustom[line], menu->players[i].accentCustom, 3);
        out->playerLines++;
    }
    // The room's rules: the host's own choices, or on a client the host's room info (SESSION_ROOM) with its mode and
    // start level in front. The text is kept short: two lines on the host, up to three on a client.
    if ((menu->phase == COOP_MENU_HOSTING) || menu->hostRoom) {
        const bool local = menu->phase == COOP_MENU_HOSTING;
        const unsigned balance = local ? (menu->balanceCoop ? 1u : 0u) : menu->hostBalanceCoop;
        const unsigned shared = local ? (menu->sharedLives ? 1u : 0u) : menu->hostSharedLives;
        const unsigned lives = local ? menu->lives : menu->hostLives;
        const unsigned friendly = local ? menu->friendlyFire : menu->hostFriendlyFire;
        const unsigned maxPlayers = local ? menu->maxPlayers : menu->hostMaxPlayers;
        const unsigned late = local ? (menu->lateJoin ? 1u : 0u) : menu->hostLateJoin;
        const unsigned ready = local ? (menu->readyCheck ? 1u : 0u) : menu->hostReadyCheck;
        const char* friendlyText = (friendly == 2) ? "FRIENDLY FULL" : ((friendly == 1) ? "FRIENDLY HALF" : "FRIENDLY OFF");
        const char* balanceText = balance ? "CO-OP" : "ORIGINAL";
        char rulesText[COOP_LOBBY_LINE_SIZE * 2];
        int n;

        if (!local && ((menu->hostModeName[0] != '\0') || (menu->hostLevelName[0] != '\0'))) {
            n = snprintf(rulesText, sizeof(rulesText), "MODE: %s - LEVEL: %s - %s - %s LIVES",
                         (menu->hostModeName[0] != '\0') ? menu->hostModeName : "?",
                         (menu->hostLevelName[0] != '\0') ? menu->hostLevelName : "?", balanceText,
                         shared ? "SHARED" : "SEPARATE");
        } else {
            n = snprintf(rulesText, sizeof(rulesText), "%s - %s LIVES", balanceText, shared ? "SHARED" : "SEPARATE");
        }
        if ((n > 0) && ((size_t) n < sizeof(rulesText))) {
            if (lives != 0) {
                n += snprintf(rulesText + n, sizeof(rulesText) - (size_t) n, " %u", lives);
            }
            if (((size_t) n < sizeof(rulesText))) {
                n += snprintf(rulesText + n, sizeof(rulesText) - (size_t) n, " - %s - READY %s - MAX %u", friendlyText,
                             ready ? "ON" : "OFF", maxPlayers);
            }
            if (late && ((size_t) n < sizeof(rulesText))) {
                snprintf(rulesText + n, sizeof(rulesText) - (size_t) n, " - LATE JOIN");
            }
        }
        // The host's rules fit two lines; a client's mode and level line in front need up to three.
        out->ruleLines = Wrap(rulesText, out->rules, local ? COOP_LOBBY_SHORT_LINES : COOP_LOBBY_LINES);
    }
    if (menu->showChoices) {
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
        if (sHasRoomApi) {
            RoomRow(out, COOP_LOBBY_ROW_MODE, sRoomApi.modeCount(), sRoomApi.mode(), "MODE: ", sRoomApi.modeName);
            RoomRow(out, COOP_LOBBY_ROW_LEVEL, sRoomApi.levelCount(), sRoomApi.levelIndex(), "START LEVEL: ",
                    sRoomApi.levelName);
        }
    }
    {
        CoopLobbyRow* row = &out->rows[out->rowCount];
        char modelName[COOP_LOBBY_LINE_SIZE];
        char line[COOP_LOBBY_LINE_SIZE];

        row->kind = COOP_LOBBY_ROW_SHIP_MODEL;
        row->enabled = true;
        ModelNameText(out->shipModel, modelName, sizeof(modelName));
        // A split-screen pair names both seats' rows; a single seat's row keeps its short name.
        snprintf(line, sizeof(line), "%sSHIP: %s", out->shipPair ? "P1 " : "", modelName);
        Filter(line, row->label, sizeof(row->label));
        out->rowCount++;
        if (out->shipPair) {
            row = &out->rows[out->rowCount];
            row->kind = COOP_LOBBY_ROW_SHIP_MODEL2;
            row->enabled = true;
            ModelNameText(out->shipModel2, modelName, sizeof(modelName));
            snprintf(line, sizeof(line), "P2 SHIP: %s", modelName);
            Filter(line, row->label, sizeof(row->label));
            out->rowCount++;
        }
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
    // Ready sits after Ship color and before Leave, so the rows before and after it keep their places for the pad.
    if ((menu->phase == COOP_MENU_JOINED) && menu->readyCheck) {
        CoopLobbyRow* row = &out->rows[out->rowCount];

        row->kind = COOP_LOBBY_ROW_READY;
        row->enabled = true;
        snprintf(row->label, sizeof(row->label), "%s", menu->selfReady ? "CANCEL READY" : "READY");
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
        char notReady[COOP_LOBBY_LINE_SIZE];

        NotReadyNames(menu, notReady, sizeof(notReady));
        if (unpicked) {
            out->hintLines = Wrap("CHOOSE A CHARACTER FIRST.", out->hint, COOP_LOBBY_SHORT_LINES);
        } else if (menu->readyCheck && (notReady[0] != '\0')) {
            char line[COOP_LOBBY_LINE_SIZE];

            snprintf(line, sizeof(line), "WAITING FOR %s TO GET READY.", notReady);
            out->hintLines = Wrap(line, out->hint, COOP_LOBBY_SHORT_LINES);
        } else {
            out->hintLines = Wrap("WAITING FOR PLAYERS TO GET READY.", out->hint, COOP_LOBBY_SHORT_LINES);
        }
    } else if ((menu->phase == COOP_MENU_JOINED) && (menu->level[0] != '\0')) {
        out->hintLines = Wrap(menu->level, out->hint, COOP_LOBBY_SHORT_LINES);
    }
    if (menu->message[0] != '\0') {
        out->messageLines = Wrap(menu->message, out->message, COOP_LOBBY_SHORT_LINES);
    }
    // Hint and message share at most two lines: a longer message takes them and the waiting hint gives way to it.
    if ((out->hintLines + out->messageLines) > COOP_LOBBY_SHORT_LINES) {
        out->hintLines = 0;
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

int32_t CoopLobby_StartRow(const CoopLobbyView* view) {
    int32_t i;

    if (view != NULL) {
        for (i = 0; i < view->rowCount; i++) {
            if ((view->rows[i].kind == COOP_LOBBY_ROW_START) && view->rows[i].enabled) {
                return i;
            }
        }
    }
    return -1;
}

// Cycles a setting row by dir (+1 right or confirm, -1 left): the ship model, the ship color presets or the host's mode
// or start level.
static void CycleRow(CoopMenu* menu, const CoopLobbyRow* row, int32_t dir) {
    CoopLobbyRowKind kind = row->kind;
    int32_t count = 0;
    int32_t at = 0;

    if (kind == COOP_LOBBY_ROW_SHIP_MODEL) {
        // All the game's own ships, the Arwing first; an unknown held id cycles as the Arwing.
        count = COOP_SHIP_MODEL_COUNT;
        at = (menu->shipModel < count) ? menu->shipModel : ((dir > 0) ? (count - 1) : 0);
    } else if (kind == COOP_LOBBY_ROW_SHIP_MODEL2) {
        // The second local seat of a split-screen pair, the same choices.
        count = COOP_SHIP_MODEL_COUNT;
        at = (menu->shipModel2 < count) ? menu->shipModel2 : ((dir > 0) ? (count - 1) : 0);
    } else if (kind == COOP_LOBBY_ROW_SHIP) {
        // The pad and the confirm key cycle the eight preset colors; Custom is picked in Settings.
        count = COOP_SHIP_SCHEME_PRESETS;
        at = ((menu->shipScheme >= 0) && (menu->shipScheme < count)) ? menu->shipScheme : ((dir > 0) ? (count - 1) : 0);
    } else if ((kind == COOP_LOBBY_ROW_MODE) && sHasRoomApi) {
        count = sRoomApi.modeCount();
        at = sRoomApi.mode();
    } else if ((kind == COOP_LOBBY_ROW_LEVEL) && sHasRoomApi) {
        count = sRoomApi.levelCount();
        at = sRoomApi.levelIndex();
    }
    if (count <= 1) {
        return;
    }
    at = (((at + dir) % count) + count) % count;
    if (kind == COOP_LOBBY_ROW_SHIP_MODEL) {
        CoopMenu_SetSeatShipModel(menu, 0, (uint8_t) at);
    } else if (kind == COOP_LOBBY_ROW_SHIP_MODEL2) {
        CoopMenu_SetSeatShipModel(menu, 1, (uint8_t) at);
    } else if (kind == COOP_LOBBY_ROW_SHIP) {
        CoopMenu_SetShip(menu, (uint8_t) at);
    } else if (kind == COOP_LOBBY_ROW_MODE) {
        sRoomApi.setMode(at);
    } else {
        sRoomApi.setLevel(at);
    }
}

void CoopLobby_Key(CoopLobby* lobby, CoopMenu* menu, CoopLobbyKey key) {
    CoopMenuView mv;
    CoopLobbyView lv;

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
            if ((lv.selected >= 0) && (lv.selected < lv.rowCount)) {
                CycleRow(menu, &lv.rows[lv.selected], (key == COOP_LOBBY_RIGHT) ? 1 : -1);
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
                    case COOP_LOBBY_ROW_MODE:
                    case COOP_LOBBY_ROW_LEVEL:
                    case COOP_LOBBY_ROW_SHIP_MODEL:
                    case COOP_LOBBY_ROW_SHIP_MODEL2:
                    case COOP_LOBBY_ROW_SHIP:
                        CycleRow(menu, row, 1);
                        break;
                    case COOP_LOBBY_ROW_READY:
                        CoopMenu_SetReady(menu, !CoopMenu_IsReady(menu));
                        break;
                    case COOP_LOBBY_ROW_LEAVE:
                        CoopMenu_Leave(menu);
                        lobby->selected = 0;
                        break;
                }
            }
            break;
        case COOP_LOBBY_START:
            if (CoopLobby_StartRow(&lv) >= 0) {
                CoopMenu_Start(menu);
            }
            break;
    }
}

bool CoopLobby_AutoStart(CoopLobby* lobby, bool eligible) {
    if (lobby == NULL) {
        return false;
    }
    if (!eligible) {
        lobby->autoDone = false;
        return false;
    }
    if (lobby->autoDone) {
        return false;
    }
    lobby->autoDone = true;
    return true;
}

uint8_t CoopLobby_Emotes(CoopLobby* lobby, bool active, uint16_t press, bool rawB, bool blocked) {
    uint8_t mask = 0;

    if (lobby == NULL) {
        return 0;
    }
    if (!active) {
        lobby->emoteB = rawB;
        return 0;
    }
    if (((press & LOBBY_PAD_B) != 0) || (!blocked && rawB && !lobby->emoteB)) {
        mask |= COOP_LOBBY_EMOTE_HI;
    }
    if ((press & LOBBY_PAD_Z) != 0) {
        mask |= COOP_LOBBY_EMOTE_GOOD_LUCK;
    }
    if ((press & LOBBY_PAD_R) != 0) {
        mask |= COOP_LOBBY_EMOTE_READY;
    }
    lobby->emoteB = rawB;
    return mask;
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

// A character name in the lobby's font ("FALCO").
static void HeroTag(uint8_t character, char* out, size_t cap) {
    char hero[32];

    snprintf(hero, sizeof(hero), "%s", CoopSession_CharacterName(character));
    Filter(hero, out, cap);
}

// One event line for the first change since the last tick: a join, a leave, a character pick or a ship color.
void CoopLobby_Tick(CoopLobby* lobby, const CoopMenuView* menu, uint32_t nowMs) {
    uint8_t mask = 0;
    char text[COOP_LOBBY_LINE_SIZE];
    bool announced = false;
    int32_t i;

    if ((lobby == NULL) || (menu == NULL)) {
        return;
    }
    if ((lobby->log[0] != '\0') && ((int32_t) (nowMs - lobby->logUntilMs) >= 0)) {
        lobby->log[0] = '\0';
    }
    if (!menu->inLobby) {
        lobby->tracked = false;
        return;
    }
    for (i = 0; i < COOP_SESSION_PLAYERS; i++) {
        if (menu->players[i].present) {
            mask |= (uint8_t) (1u << i);
        }
    }
    text[0] = '\0';
    if (lobby->tracked) {
        for (i = 0; i < COOP_SESSION_PLAYERS && !announced; i++) {
            const bool was = (lobby->presentMask & (1u << i)) != 0;
            const bool is = (mask & (1u << i)) != 0;

            if (!was && is) {
                if (menu->players[i].character != COOP_CHARACTER_UNPICKED) {
                    char hero[32];

                    HeroTag(menu->players[i].character, hero, sizeof(hero));
                    snprintf(text, sizeof(text), "P%d JOINED AS %s", (int) i + 1, hero);
                } else {
                    snprintf(text, sizeof(text), "P%d JOINED", (int) i + 1);
                }
                announced = true;
            } else if (was && !is) {
                snprintf(text, sizeof(text), "P%d LEFT", (int) i + 1);
                announced = true;
            } else if (is && (menu->players[i].model != lobby->model[i])) {
                char modelName[32];

                ModelNameText(menu->players[i].model, modelName, sizeof(modelName));
                snprintf(text, sizeof(text), "P%d CHANGED SHIP TO %s", (int) i + 1, modelName);
                announced = true;
            } else if (is && (menu->players[i].ship != lobby->ship[i])) {
                snprintf(text, sizeof(text), "P%d CHANGED COLOR TO %s", (int) i + 1,
                         CoopShipColor_Name(menu->players[i].ship));
                announced = true;
            } else if (is && (menu->players[i].character != lobby->character[i]) &&
                       (menu->players[i].character != COOP_CHARACTER_UNPICKED)) {
                char hero[32];

                HeroTag(menu->players[i].character, hero, sizeof(hero));
                snprintf(text, sizeof(text), "P%d CHOSE %s", (int) i + 1, hero);
                announced = true;
            }
        }
    }
    if (announced) {
        Filter(text, lobby->log, sizeof(lobby->log));
        lobby->logUntilMs = nowMs + COOP_LOBBY_LOG_MS;
    }
    lobby->tracked = true;
    lobby->presentMask = mask;
    for (i = 0; i < COOP_SESSION_PLAYERS; i++) {
        lobby->character[i] = menu->players[i].present ? menu->players[i].character : 0;
        lobby->ship[i] = menu->players[i].present ? menu->players[i].ship : 0;
        lobby->model[i] = menu->players[i].present ? menu->players[i].model : 0;
    }
}

// Samples each player's 48 x 48 picture to COOP_LOBBY_PIC x COOP_LOBBY_PIC pixels by averaging every block.
void CoopLobby_SetPictures(CoopLobbyView* out, const CoopSessionAvatars* avatars) {
    int32_t line;

    if (out == NULL) {
        return;
    }
    for (line = 0; line < out->playerLines && line < COOP_SESSION_PLAYERS; line++) {
        const int slot = out->slots[line];
        int px, py;

        out->hasPicture[line] = false;
        if ((avatars == NULL) || (slot < 0) || (slot >= COOP_SESSION_PLAYERS) || !avatars->present[slot]) {
            continue;
        }
        out->hasPicture[line] = true;
        for (py = 0; py < COOP_LOBBY_PIC; py++) {
            for (px = 0; px < COOP_LOBBY_PIC; px++) {
                const int x0 = (px * COOP_AVATAR_SIZE) / COOP_LOBBY_PIC;
                const int x1 = ((px + 1) * COOP_AVATAR_SIZE) / COOP_LOBBY_PIC;
                const int y0 = (py * COOP_AVATAR_SIZE) / COOP_LOBBY_PIC;
                const int y1 = ((py + 1) * COOP_AVATAR_SIZE) / COOP_LOBBY_PIC;
                uint32_t sum[3] = { 0, 0, 0 };
                int count = 0;
                int x, y;
                uint8_t* at = &out->pictures[line][(py * COOP_LOBBY_PIC + px) * 3];

                for (y = y0; y < y1; y++) {
                    for (x = x0; x < x1; x++) {
                        const uint8_t* texel = &avatars->rgb[slot][(y * COOP_AVATAR_SIZE + x) * 3];

                        sum[0] += texel[0];
                        sum[1] += texel[1];
                        sum[2] += texel[2];
                        count++;
                    }
                }
                if (count > 0) {
                    at[0] = (uint8_t) (sum[0] / (uint32_t) count);
                    at[1] = (uint8_t) (sum[1] / (uint32_t) count);
                    at[2] = (uint8_t) (sum[2] / (uint32_t) count);
                }
            }
        }
    }
}

// The chat and emote line: the newest message sent or received within COOP_CHAT_SHOW_MS, wrapped to one line of the
// lobby's small font and width (longer text ends in "..").
void CoopLobby_SetChat(CoopLobbyView* out, const CoopChat* chat, uint32_t nowMs) {
    const CoopChatLine* line = NULL;
    char raw[COOP_LOBBY_LINE_SIZE * 2];
    char wrapped[1][COOP_LOBBY_LINE_SIZE];
    int32_t i;

    if (out == NULL) {
        return;
    }
    out->chat[0] = '\0';
    if (chat == NULL) {
        return;
    }
    for (i = CoopChat_Count(chat) - 1; i >= 0; i--) {
        const CoopChatLine* at = CoopChat_At(chat, i);

        if (at == NULL) {
            return;
        }
        if ((uint32_t) (nowMs - at->atMs) < COOP_CHAT_SHOW_MS) {
            line = at;
            break;
        }
    }
    if (line == NULL) {
        return;
    }
    snprintf(raw, sizeof(raw), "%s: %s", (line->speaker[0] != '\0') ? line->speaker : "?", line->text);
    if (Wrap(raw, wrapped, 1) > 0) {
        snprintf(out->chat, COOP_LOBBY_LINE_SIZE, "%s", wrapped[0]);
    }
}

#endif
