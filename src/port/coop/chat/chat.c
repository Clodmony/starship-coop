// Text chat, see chat.h.

#ifdef USE_NETWORKING

#include "chat.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "port/coop/game/names.h"
#include "port/coop/net/protocol.h"
#include "port/coop/chat/chat_font.h"

static CoopChat sGame;
static const char* const sQuickText[COOP_CHAT_QUICK_COUNT] = { "Help!", "Nice shot!", "Thanks!", "Watch out!" };

CoopChat* CoopChat_Game(void) {
    return &sGame;
}

void CoopChat_Reset(CoopChat* chat) {
    if (chat != NULL) {
        memset(chat, 0, sizeof(*chat));
    }
}

const char* CoopChat_QuickText(int32_t index) {
    return ((index >= 0) && (index < COOP_CHAT_QUICK_COUNT)) ? sQuickText[index] : "";
}

bool CoopChat_CharAllowed(uint32_t codepoint) {
    return CoopChatChar_Allowed(codepoint);
}

static int32_t TextWidth(const char* text) {
    int32_t width = 0;
    const char* p = text;

    while (*p != '\0') {
        uint32_t codepoint = CoopText_Next(&p);

        if (codepoint == 0) {
            break;
        }
        width += CoopText_Advance(codepoint);
    }
    return width;
}

void CoopChat_Clean(const char* in, char* out) {
    size_t n = 0;
    int32_t count = 0;
    bool gap = false;

    if (out == NULL) {
        return;
    }
    out[0] = '\0';
    if (in != NULL) {
        const char* p = in;

        while (*p != '\0') {
            const char* start = p;
            uint32_t codepoint = CoopText_Next(&p);
            size_t bytes;

            if (codepoint == 0) {
                break;
            }
            if ((codepoint == ' ') || !CoopChat_CharAllowed(codepoint)) {
                gap = (count > 0);
                continue;
            }
            bytes = (size_t) (p - start);
            if (gap) {
                if ((count + 2 > COOP_CHAT_MAX) || (n + 1 + bytes > COOP_CHAT_TEXT_SIZE - 1)) {
                    break;
                }
                out[n++] = ' ';
                out[n] = '\0';
                count++;
            }
            if ((count + 1 > COOP_CHAT_MAX) || (n + bytes > COOP_CHAT_TEXT_SIZE - 1)) {
                break;
            }
            memcpy(out + n, start, bytes);
            n += bytes;
            out[n] = '\0';
            count++;
            gap = false;
        }
    }
    out[n] = '\0';
}

static bool ValidText(const char* text) {
    size_t len;
    const char* p;
    int32_t count = 0;

    if (text == NULL) {
        return false;
    }
    len = strlen(text);
    if ((len == 0) || (len > COOP_CHAT_TEXT_SIZE - 1) || (text[0] == ' ') || (text[len - 1] == ' ')) {
        return false;
    }
    p = text;
    while (*p != '\0') {
        const char* start = p;
        uint32_t codepoint = CoopText_Next(&p);

        if ((codepoint == 0) || (codepoint == 0xFFFD) || !CoopChat_CharAllowed(codepoint)) {
            return false;
        }
        if ((codepoint == ' ') && (start > text) && (start[-1] == ' ')) {
            return false;
        }
        count++;
        if (count > COOP_CHAT_MAX) {
            return false;
        }
    }
    return true;
}

uint16_t CoopChat_PacketWrite(uint8_t* out, uint8_t sender, const char* text) {
    size_t len;

    if ((out == NULL) || (text == NULL) || (sender >= COOP_CHAT_PLAYERS) || !ValidText(text)) {
        return 0;
    }
    len = strlen(text);
    out[0] = sender;
    out[1] = (uint8_t) len;
    memcpy(out + 2, text, len);
    return (uint16_t) (2 + len);
}

bool CoopChat_PacketRead(const uint8_t* data, uint16_t size, uint8_t* sender, char* text) {
    uint8_t len;

    if ((data == NULL) || (text == NULL) || (size < 2) || (data[0] >= COOP_CHAT_PLAYERS)) {
        return false;
    }
    len = data[1];
    if ((size != (uint16_t) (2 + len)) || (len == 0) || (len > COOP_CHAT_MAX * 2)) {
        return false;
    }
    memcpy(text, data + 2, len);
    text[len] = '\0';
    if ((strlen(text) != len) || !ValidText(text)) {
        return false;
    }
    if (sender != NULL) {
        *sender = data[0];
    }
    return true;
}

static uint16_t MinuteOfDay(void) {
    time_t seconds = time(NULL);
    struct tm local;

#ifdef _WIN32
    if (localtime_s(&local, &seconds) != 0) {
        return 0xFFFF;
    }
#else
    if (localtime_r(&seconds, &local) == NULL) {
        return 0xFFFF;
    }
#endif
    return (uint16_t) ((local.tm_hour * 60) + local.tm_min);
}

static void AddLine(CoopChat* chat, const CoopSession* session, uint8_t sender, const char* text, uint32_t nowMs) {
    CoopChatLine* line;

    if (chat->count >= COOP_CHAT_HISTORY) {
        memmove(&chat->lines[0], &chat->lines[1], sizeof(chat->lines[0]) * (COOP_CHAT_HISTORY - 1));
        chat->count = COOP_CHAT_HISTORY - 1;
    }
    line = &chat->lines[chat->count];
    memset(line, 0, sizeof(*line));
    line->sender = sender;
    CoopChat_Speaker(session, sender, line->speaker, sizeof(line->speaker));
    snprintf(line->text, sizeof(line->text), "%s", text);
    line->atMs = nowMs;
    line->minuteOfDay = MinuteOfDay();
    chat->count++;
}

bool CoopChat_Send(CoopChat* chat, CoopSession* session, const char* text, uint32_t nowMs) {
    uint8_t packet[COOP_CHAT_PACKET_SIZE];
    char clean[COOP_CHAT_TEXT_SIZE];
    uint16_t size;
    int self;
    int i;

    if ((chat == NULL) || (session == NULL) || (text == NULL)) {
        return false;
    }
    CoopChat_Clean(text, clean);
    if (clean[0] == '\0') {
        return false;
    }
    self = CoopSession_Self(session);
    if ((self < 0) || (self >= COOP_CHAT_PLAYERS)) {
        return false;
    }
    size = CoopChat_PacketWrite(packet, (uint8_t) self, clean);
    if (size == 0) {
        return false;
    }
    if (self == 0) {
        for (i = 0; i < COOP_NET_MAX_PEERS; i++) {
            if ((CoopSession_PeerIdentity(session, i) != NULL) &&
                !CoopSession_Send(session, i, COOP_MSG_CHAT, packet, size, COOP_NET_RELIABLE)) {
                return false;
            }
        }
    } else if (!CoopSession_Send(session, 0, COOP_MSG_CHAT, packet, size, COOP_NET_RELIABLE)) {
        return false;
    }
    AddLine(chat, session, (uint8_t) self, clean, nowMs);
    return true;
}

void CoopChat_Message(CoopChat* chat, CoopSession* session, int peer, const uint8_t* data, uint16_t size,
                      uint32_t nowMs) {
    uint8_t sender;
    char text[COOP_CHAT_TEXT_SIZE];
    int self;
    int i;

    if ((chat == NULL) || (session == NULL)) {
        return;
    }
    if (!CoopChat_PacketRead(data, size, &sender, text)) {
        return;
    }
    self = CoopSession_Self(session);
    if ((self < 0) || (self >= COOP_CHAT_PLAYERS)) {
        return;
    }
    if (self == 0) {
        // On the host a client's message must carry that client's own player slot. Pass it on to the other clients.
        if ((peer < 0) || (peer >= COOP_NET_MAX_PEERS) || (sender != (uint8_t) (peer + 1))) {
            return;
        }
        for (i = 0; i < COOP_NET_MAX_PEERS; i++) {
            if (i != peer) {
                CoopSession_Send(session, i, COOP_MSG_CHAT, data, size, COOP_NET_RELIABLE);
            }
        }
    } else {
        // A client hears the host and, through the host, the other clients; never itself.
        if ((peer != 0) || (sender == (uint8_t) self)) {
            return;
        }
    }
    AddLine(chat, session, sender, text, nowMs);
}

uint16_t CoopChat_CalloutPacketWrite(uint8_t* out, uint8_t sender, uint8_t actor) {
    if ((out == NULL) || (sender >= COOP_CHAT_PLAYERS) || (actor >= COOP_CHAT_CALLOUT_ACTORS)) {
        return 0;
    }
    out[0] = sender;
    out[1] = actor;
    return COOP_CHAT_CALLOUT_PACKET_SIZE;
}

bool CoopChat_CalloutPacketRead(const uint8_t* data, uint16_t size, uint8_t* sender, uint8_t* actor) {
    if ((data == NULL) || (size != COOP_CHAT_CALLOUT_PACKET_SIZE) || (data[0] >= COOP_CHAT_PLAYERS) ||
        (data[1] >= COOP_CHAT_CALLOUT_ACTORS)) {
        return false;
    }
    if (sender != NULL) {
        *sender = data[0];
    }
    if (actor != NULL) {
        *actor = data[1];
    }
    return true;
}

static void SetCallout(CoopChat* chat, unsigned sender, uint8_t actor, uint32_t nowMs) {
    chat->calloutActor[sender] = actor;
    chat->calloutUntilMs[sender] = nowMs + COOP_CHAT_CALLOUT_SHOW_MS;
    if (chat->calloutUntilMs[sender] == 0) {
        chat->calloutUntilMs[sender] = 1;
    }
}

bool CoopChat_SendCallout(CoopChat* chat, CoopSession* session, uint8_t actor, uint32_t nowMs) {
    uint8_t packet[COOP_CHAT_CALLOUT_PACKET_SIZE];
    uint16_t size;
    int self;
    int i;

    if ((chat == NULL) || (session == NULL) || (actor >= COOP_CHAT_CALLOUT_ACTORS)) {
        return false;
    }
    self = CoopSession_Self(session);
    if ((self < 0) || (self >= COOP_CHAT_PLAYERS)) {
        return false;
    }
    size = CoopChat_CalloutPacketWrite(packet, (uint8_t) self, actor);
    if (size == 0) {
        return false;
    }
    if (self == 0) {
        for (i = 0; i < COOP_NET_MAX_PEERS; i++) {
            if ((CoopSession_PeerIdentity(session, i) != NULL) &&
                !CoopSession_Send(session, i, COOP_MSG_CALLOUT, packet, size, COOP_NET_RELIABLE)) {
                return false;
            }
        }
    } else if (!CoopSession_Send(session, 0, COOP_MSG_CALLOUT, packet, size, COOP_NET_RELIABLE)) {
        return false;
    }
    SetCallout(chat, (unsigned) self, actor, nowMs);
    AddLine(chat, session, (uint8_t) self, COOP_CHAT_CALLOUT_TEXT, nowMs);
    return true;
}

void CoopChat_CalloutMessage(CoopChat* chat, CoopSession* session, int peer, const uint8_t* data, uint16_t size,
                             uint32_t nowMs) {
    uint8_t sender;
    uint8_t actor;
    int self;
    int i;

    if ((chat == NULL) || (session == NULL)) {
        return;
    }
    if (!CoopChat_CalloutPacketRead(data, size, &sender, &actor)) {
        return;
    }
    self = CoopSession_Self(session);
    if ((self < 0) || (self >= COOP_CHAT_PLAYERS)) {
        return;
    }
    if (self == 0) {
        if ((peer < 0) || (peer >= COOP_NET_MAX_PEERS) || (sender != (uint8_t) (peer + 1))) {
            return;
        }
        for (i = 0; i < COOP_NET_MAX_PEERS; i++) {
            if (i != peer) {
                CoopSession_Send(session, i, COOP_MSG_CALLOUT, data, size, COOP_NET_RELIABLE);
            }
        }
    } else if ((peer != 0) || (sender == (uint8_t) self)) {
        return;
    }
    SetCallout(chat, sender, actor, nowMs);
    AddLine(chat, session, sender, COOP_CHAT_CALLOUT_TEXT, nowMs);
}

void CoopChat_TickCallouts(CoopChat* chat, uint32_t nowMs) {
    int i;

    if (chat == NULL) {
        return;
    }
    for (i = 0; i < COOP_CHAT_PLAYERS; i++) {
        if ((chat->calloutUntilMs[i] != 0) && ((int32_t) (nowMs - chat->calloutUntilMs[i]) >= 0)) {
            chat->calloutUntilMs[i] = 0;
        }
    }
}

bool CoopChat_CalloutIsActor(const CoopChat* chat, uint8_t actor, int32_t sender) {
    if ((chat == NULL) || (sender < 0) || (sender >= COOP_CHAT_PLAYERS)) {
        return false;
    }
    return (chat->calloutUntilMs[sender] != 0) && (chat->calloutActor[sender] == actor);
}

bool CoopChat_CalloutForSender(const CoopChat* chat, int32_t sender, uint8_t* actor) {
    if ((chat == NULL) || (sender < 0) || (sender >= COOP_CHAT_PLAYERS) || (chat->calloutUntilMs[sender] == 0)) {
        return false;
    }
    if (actor != NULL) {
        *actor = chat->calloutActor[sender];
    }
    return true;
}

int32_t CoopChat_Count(const CoopChat* chat) {
    return (chat != NULL) ? chat->count : 0;
}

const CoopChatLine* CoopChat_At(const CoopChat* chat, int32_t index) {
    return ((chat != NULL) && (index >= 0) && (index < chat->count)) ? &chat->lines[index] : NULL;
}

void CoopChat_Speaker(const CoopSession* session, uint8_t sender, char* out, size_t cap) {
    const CoopSessionNames* names = (session != NULL) ? CoopSession_Names(session) : NULL;

    if ((out == NULL) || (cap == 0)) {
        return;
    }
    if ((names != NULL) && (sender < COOP_SESSION_PLAYERS) && (names->name[sender][0] != '\0')) {
        snprintf(out, cap, "%s", names->name[sender]);
    } else {
        snprintf(out, cap, "P%u", (unsigned) sender + 1u);
    }
}

void CoopChat_PlayerColor(uint8_t sender, uint8_t* r, uint8_t* g, uint8_t* b) {
    static const uint8_t kColors[COOP_CHAT_PLAYERS][3] = {
        { 255, 172, 82 },  // player 1: orange
        { 112, 190, 255 }, // player 2: sky blue
        { 128, 235, 142 }, // player 3: green
        { 248, 152, 224 }, // player 4: pink
    };
    const uint8_t* color = kColors[sender < COOP_CHAT_PLAYERS ? sender : 0];

    if (r != NULL) {
        *r = color[0];
    }
    if (g != NULL) {
        *g = color[1];
    }
    if (b != NULL) {
        *b = color[2];
    }
}

void CoopChat_TimeText(const CoopChatLine* line, char* out, size_t cap) {
    if ((out == NULL) || (cap == 0)) {
        return;
    }
    if ((line == NULL) || (line->minuteOfDay >= (24 * 60))) {
        snprintf(out, cap, "--:--");
        return;
    }
    snprintf(out, cap, "%02u:%02u", (unsigned) (line->minuteOfDay / 60), (unsigned) (line->minuteOfDay % 60));
}

// One try at wrapping clean text into at most maxLines lines of COOP_CHAT_SCREEN_WIDTH pixels. Without splitWords a
// word that fits on a line of its own and not on this one moves to the next line whole; a word wider than a line is
// cut where it has to be either way. With splitWords any word may break at the line edge. Sets *cut when not all of
// the text fits.
static int32_t WrapWith(const char* text, char lines[][COOP_CHAT_SCREEN_TEXT], int32_t maxLines, bool splitWords,
                        bool* cut) {
    char line[COOP_CHAT_SCREEN_TEXT];
    size_t len = 0;
    int32_t width = 0;
    int32_t count = 0;
    const char* at = text;

    line[0] = '\0';
    *cut = false;
    while (*at != '\0') {
        const char* wordStart;
        const char* wordEnd;
        const char* p;
        int32_t wordWidth = 0;

        while (*at == ' ') {
            at++;
        }
        if (*at == '\0') {
            break;
        }
        wordStart = at;
        wordEnd = at;
        while ((*wordEnd != '\0') && (*wordEnd != ' ')) {
            const char* next = wordEnd;
            uint32_t codepoint = CoopText_Next(&next);

            wordWidth += CoopText_Advance(codepoint);
            wordEnd = next;
        }
        if (!splitWords && (len > 0) && (width + 8 + wordWidth > COOP_CHAT_SCREEN_WIDTH) &&
            (wordWidth <= COOP_CHAT_SCREEN_WIDTH)) {
            if (count >= maxLines) {
                *cut = true;
                return count;
            }
            snprintf(lines[count], COOP_CHAT_SCREEN_TEXT, "%s", line);
            count++;
            len = 0;
            line[0] = '\0';
            width = 0;
        }
        p = wordStart;
        while (p < wordEnd) {
            const char* next = p;
            uint32_t codepoint = CoopText_Next(&next);
            size_t bytes = (size_t) (next - p);
            int32_t cw = CoopText_Advance(codepoint);
            int32_t gap = ((p == wordStart) && (len > 0)) ? 8 : 0;

            if (width + gap + cw > COOP_CHAT_SCREEN_WIDTH) {
                if (len > 0) {
                    if (count >= maxLines) {
                        *cut = true;
                        return count;
                    }
                    snprintf(lines[count], COOP_CHAT_SCREEN_TEXT, "%s", line);
                    count++;
                    len = 0;
                    line[0] = '\0';
                    width = 0;
                    gap = 0;
                }
            }
            if ((gap > 0) && (len + 2 < COOP_CHAT_SCREEN_TEXT)) {
                line[len++] = ' ';
                line[len] = '\0';
                width += 8;
            }
            if (len + bytes >= COOP_CHAT_SCREEN_TEXT) {
                *cut = true;
                return count;
            }
            memcpy(line + len, p, bytes);
            len += bytes;
            line[len] = '\0';
            width += cw;
            p = next;
        }
        at = wordEnd;
    }
    if (len > 0) {
        if (count >= maxLines) {
            *cut = true;
        } else {
            snprintf(lines[count], COOP_CHAT_SCREEN_TEXT, "%s", line);
            count++;
        }
    }
    return count;
}

static void AddDots(char lines[][COOP_CHAT_SCREEN_TEXT], int32_t count) {
    char* last;
    size_t len;
    int32_t width;

    if (count <= 0) {
        return;
    }
    last = lines[count - 1];
    width = TextWidth(last);
    while ((strlen(last) > 0) && (width + (2 * CoopText_Advance('.')) > COOP_CHAT_SCREEN_WIDTH)) {
        unsigned char* bytes = (unsigned char*) last;

        len = strlen(last);
        len--;
        while ((len > 0) && ((bytes[len] & 0xC0) == 0x80)) {
            len--;
        }
        last[len] = '\0';
        width = TextWidth(last);
    }
    len = strlen(last);
    while ((len > 0) && (last[len - 1] == ' ')) {
        last[--len] = '\0';
    }
    if ((len + 3) <= COOP_CHAT_SCREEN_TEXT) {
        strcat(last, "..");
    }
}

// Greedy word wrap of clean text into at most maxLines lines of COOP_CHAT_SCREEN_WIDTH pixels. Words move to the next
// line whole where they can; when that would cut text, a second try breaks words at the line edge. Text that still
// does not fit ends in "..". Returns the number of lines written.
static int32_t Wrap(const char* text, char lines[][COOP_CHAT_SCREEN_TEXT], int32_t maxLines) {
    bool cut = false;
    int32_t count = WrapWith(text, lines, maxLines, false, &cut);

    if (cut) {
        bool stillCut = false;

        count = WrapWith(text, lines, maxLines, true, &stillCut);
        if (stillCut) {
            AddDots(lines, count);
        }
    }
    return count;
}

int32_t CoopChat_ScreenLines(const CoopChat* chat, uint32_t nowMs, CoopChatScreenLine* out, int32_t max) {
    int32_t first;
    int32_t i;
    int32_t count = 0;

    if ((chat == NULL) || (out == NULL) || (max <= 0)) {
        return 0;
    }
    first = (chat->count > COOP_CHAT_SCREEN_MESSAGES) ? (chat->count - COOP_CHAT_SCREEN_MESSAGES) : 0;
    for (i = first; i < chat->count; i++) {
        const CoopChatLine* line = &chat->lines[i];
        char full[COOP_NAME_MAX + 2 + COOP_CHAT_TEXT_SIZE];
        char wrapped[2][COOP_CHAT_SCREEN_TEXT];
        uint8_t speakerBytes = (uint8_t) (strlen(line->speaker) + 2);
        int32_t parts;
        int32_t k;

        if ((uint32_t) (nowMs - line->atMs) >= COOP_CHAT_SHOW_MS) {
            continue;
        }
        snprintf(full, sizeof(full), "%s: %s", line->speaker, line->text);
        parts = Wrap(full, wrapped, 2);
        for (k = 0; k < parts; k++) {
            if (count >= max) {
                return count;
            }
            snprintf(out[count].text, sizeof(out[count].text), "%s", wrapped[k]);
            out[count].sender = line->sender;
            out[count].speakerBytes = (k == 0) ? speakerBytes : 0;
            count++;
        }
    }
    return count;
}

#endif
