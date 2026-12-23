// Open Net player accounts: pure C rules, JSON and the sign-in state machine (see account.h).
#include "port/coop/net/account.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

// ------------------------------------------------------------------------------------------------------------------
// Small text helpers
// ------------------------------------------------------------------------------------------------------------------

static void CopyText(char* out, size_t cap, const char* in) {
    if ((out == NULL) || (cap == 0)) {
        return;
    }
    snprintf(out, cap, "%s", (in != NULL) ? in : "");
}

static void SetStatus(CoopAccountState* state, const char* text) {
    CopyText(state->status, sizeof(state->status), text);
}

static bool IsLowerHex(char c) {
    return (((c >= '0') && (c <= '9')) || ((c >= 'a') && (c <= 'f')));
}

void CoopAccount_LowerUser(const char* in, char* out, size_t cap) {
    size_t n = 0;
    if ((out == NULL) || (cap == 0)) {
        return;
    }
    for (; (in != NULL) && (in[n] != '\0') && (n + 1 < cap); n++) {
        char c = in[n];
        out[n] = ((c >= 'A') && (c <= 'Z')) ? (char) (c - 'A' + 'a') : c;
    }
    out[n] = '\0';
}

void CoopAccount_CleanName(const char* in, char* out) {
    size_t n = 0;
    if (out == NULL) {
        return;
    }
    for (; (in != NULL) && (*in != '\0') && (n < COOP_ACCOUNT_NAME_MAX); in++) {
        char c = ((*in >= 'a') && (*in <= 'z')) ? (char) (*in - 'a' + 'A') : *in;
        if ((strchr(COOP_NAME_CHARS, c) != NULL) && !((c == ' ') && (n == 0))) {
            out[n++] = c;
        }
    }
    while ((n > 0) && (out[n - 1] == ' ')) {
        n--;
    }
    out[n] = '\0';
}

bool CoopAccount_ValidUsername(const char* username) {
    size_t i, len;
    if (username == NULL) {
        return false;
    }
    len = strlen(username);
    if ((len < COOP_ACCOUNT_USER_MIN) || (len > COOP_ACCOUNT_USER_MAX)) {
        return false;
    }
    for (i = 0; i < len; i++) {
        char c = username[i];
        if (!(((c >= 'a') && (c <= 'z')) || ((c >= 'A') && (c <= 'Z')) || ((c >= '0') && (c <= '9')) || (c == '_'))) {
            return false;
        }
    }
    return true;
}

bool CoopAccount_ValidPassword(const char* password) {
    size_t i, len;
    if (password == NULL) {
        return false;
    }
    len = strlen(password);
    if ((len < COOP_ACCOUNT_PASS_MIN) || (len > COOP_ACCOUNT_PASS_MAX)) {
        return false;
    }
    for (i = 0; i < len; i++) {
        unsigned char c = (unsigned char) password[i];
        if ((c < 0x20) || (c > 0x7E)) {
            return false;
        }
    }
    return true;
}

bool CoopAccount_ValidToken(const char* token) {
    size_t i;
    if (token == NULL) {
        return false;
    }
    if (strlen(token) != COOP_ACCOUNT_TOKEN_MAX) {
        return false;
    }
    for (i = 0; i < COOP_ACCOUNT_TOKEN_MAX; i++) {
        if (!IsLowerHex(token[i])) {
            return false;
        }
    }
    return true;
}

bool CoopAccount_CleanServer(const char* text, char* out, size_t cap) {
    char work[COOP_ACCOUNT_URL_MAX + 1];
    size_t len, schemeLen, hostLen, i;
    if ((out == NULL) || (cap == 0)) {
        return false;
    }
    out[0] = '\0';
    if (text == NULL) {
        return false;
    }
    while ((*text == ' ') || (*text == '\t')) {
        text++;
    }
    CopyText(work, sizeof(work), text);
    len = strlen(work);
    while ((len > 0) && ((work[len - 1] == ' ') || (work[len - 1] == '\t'))) {
        work[--len] = '\0';
    }
    if ((len == 0) || (strlen(text) > COOP_ACCOUNT_URL_MAX)) {
        return false;
    }
    for (i = 0; (i < len) && (i < 8); i++) {
        work[i] = (char) tolower((unsigned char) work[i]);
    }
    if (strncmp(work, "http://", 7) == 0) {
        schemeLen = 7;
    } else if (strncmp(work, "https://", 8) == 0) {
        schemeLen = 8;
    } else {
        return false;
    }
    while ((len > schemeLen) && (work[len - 1] == '/')) {
        work[--len] = '\0';
    }
    if (len == schemeLen) {
        return false;
    }
    for (i = schemeLen; i < len; i++) {
        unsigned char c = (unsigned char) work[i];
        if ((c <= 0x20) || (c >= 0x7F)) {
            return false;
        }
        if (strchr("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-_:/[]%", (int) c) == NULL) {
            return false;
        }
    }
    // Lower-case the host (up to the first '/' after the scheme).
    hostLen = 0;
    while ((schemeLen + hostLen < len) && (work[schemeLen + hostLen] != '/')) {
        work[schemeLen + hostLen] = (char) tolower((unsigned char) work[schemeLen + hostLen]);
        hostLen++;
    }
    if ((hostLen == 0) || (work[schemeLen] == '/')) {
        return false;
    }
    // The host (a name, or [IPv6]) and an optional ':port': digits only, 1 to 65535.
    {
        const char* host = work + schemeLen;
        size_t pos = 0, colonPos = 0, colons = 0;
        bool bracketed = false;
        if (host[0] == '[') {
            bracketed = true;
            for (pos = 0; pos < hostLen; pos++) {
                if (host[pos] == ']') {
                    break;
                }
            }
            if ((pos >= hostLen) || (pos < 3)) {
                return false;
            }
            pos++; // after ']'
        }
        for (; pos < hostLen; pos++) {
            if (host[pos] == ':') {
                colons++;
                colonPos = pos;
            } else if (!bracketed && (strchr("abcdefghijklmnopqrstuvwxyz0123456789.-_", (int) host[pos]) == NULL)) {
                return false;
            }
        }
        if (colons > 1) {
            return false;
        }
        if (colons == 1) {
            long port = 0;
            size_t digits = 0;
            if (colonPos == 0) {
                return false;
            }
            for (pos = colonPos + 1; pos < hostLen; pos++) {
                if ((host[pos] < '0') || (host[pos] > '9') || (digits >= 5)) {
                    return false;
                }
                port = (port * 10) + (host[pos] - '0');
                digits++;
            }
            if ((digits == 0) || (port < 1) || (port > 65535)) {
                return false;
            }
        }
    }
    if (len + 1 > cap) {
        return false;
    }
    CopyText(out, cap, work);
    return true;
}

void CoopAccount_EmptyProfile(CoopAccountProfile* profile) {
    if (profile != NULL) {
        memset(profile, 0, sizeof(*profile));
    }
}

bool CoopAccount_ValidProfile(const CoopAccountProfile* profile, bool needName, char* err, size_t errCap) {
    char clean[COOP_ACCOUNT_NAME_MAX + 1];
    if ((err != NULL) && (errCap > 0)) {
        err[0] = '\0';
    }
    if (profile == NULL) {
        CopyText(err, errCap, "There is no profile.");
        return false;
    }
    CoopAccount_CleanName(profile->name, clean);
    if (clean[0] == '\0') {
        if (needName) {
            CopyText(err, errCap, "Type your name first.");
            return false;
        }
    } else if (strcmp(clean, profile->name) != 0) {
        CopyText(err, errCap, "The name has characters the game cannot show.");
        return false;
    }
    if (profile->scheme >= COOP_ACCOUNT_SCHEME_COUNT) {
        CopyText(err, errCap, "The ship color is out of range.");
        return false;
    }
    if (profile->accent >= COOP_ACCOUNT_ACCENT_COUNT) {
        CopyText(err, errCap, "The ship accent is out of range.");
        return false;
    }
    if (profile->wingman > COOP_ACCOUNT_WINGMAN_MAX) {
        CopyText(err, errCap, "The wingman choice is out of range.");
        return false;
    }
    return true;
}

// ------------------------------------------------------------------------------------------------------------------
// Base64
// ------------------------------------------------------------------------------------------------------------------

static const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

size_t CoopAccount_Base64Encode(const uint8_t* data, size_t len, char* out, size_t cap) {
    size_t outLen = ((len + 2) / 3) * 4;
    size_t i, o = 0;
    if ((out == NULL) || (cap < outLen + 1) || ((data == NULL) && (len > 0))) {
        return 0;
    }
    for (i = 0; i < len; i += 3) {
        uint32_t v = (uint32_t) data[i] << 16;
        bool two = (i + 1 < len);
        bool three = (i + 2 < len);
        if (two) {
            v |= (uint32_t) data[i + 1] << 8;
        }
        if (three) {
            v |= (uint32_t) data[i + 2];
        }
        out[o++] = kB64[(v >> 18) & 63];
        out[o++] = kB64[(v >> 12) & 63];
        out[o++] = two ? kB64[(v >> 6) & 63] : '=';
        out[o++] = three ? kB64[v & 63] : '=';
    }
    out[o] = '\0';
    return o;
}

static int B64Value(char c) {
    if ((c >= 'A') && (c <= 'Z')) {
        return c - 'A';
    }
    if ((c >= 'a') && (c <= 'z')) {
        return c - 'a' + 26;
    }
    if ((c >= '0') && (c <= '9')) {
        return c - '0' + 52;
    }
    if (c == '+') {
        return 62;
    }
    if (c == '/') {
        return 63;
    }
    return -1;
}

bool CoopAccount_Base64Decode(const char* text, uint8_t* out, size_t cap, size_t* lenOut) {
    size_t len, i, o = 0;
    if ((text == NULL) || (out == NULL) || (lenOut == NULL)) {
        return false;
    }
    *lenOut = 0;
    len = strlen(text);
    if ((len == 0) || ((len % 4) != 0)) {
        return false;
    }
    for (i = 0; i < len; i += 4) {
        int a = B64Value(text[i]);
        int b = B64Value(text[i + 1]);
        int c = (text[i + 2] == '=') ? -2 : B64Value(text[i + 2]);
        int d = (text[i + 3] == '=') ? -2 : B64Value(text[i + 3]);
        uint32_t v;
        size_t n;
        if ((a < 0) || (b < 0) || (c == -1) || (d == -1)) {
            return false;
        }
        if ((c == -2) && (d != -2)) {
            return false; // '=' only as the last two characters, together
        }
        if (((c == -2) || (d == -2)) && (i + 4 != len)) {
            return false; // padding only in the last group
        }
        n = (c == -2) ? 1 : ((d == -2) ? 2 : 3);
        if (o + n > cap) {
            return false;
        }
        v = ((uint32_t) a << 18) | ((uint32_t) b << 12);
        if (c >= 0) {
            v |= (uint32_t) c << 6;
        }
        if (d >= 0) {
            v |= (uint32_t) d;
        }
        out[o++] = (uint8_t) ((v >> 16) & 0xFF);
        if (n >= 2) {
            out[o++] = (uint8_t) ((v >> 8) & 0xFF);
        }
        if (n >= 3) {
            out[o++] = (uint8_t) (v & 0xFF);
        }
    }
    *lenOut = o;
    return true;
}

// ------------------------------------------------------------------------------------------------------------------
// JSON writing
// ------------------------------------------------------------------------------------------------------------------

typedef struct {
    char* out;
    size_t cap;
    size_t len;
    bool ok;
} Out;

static void Out_Raw(Out* o, const char* text) {
    size_t n;
    if (!o->ok) {
        return;
    }
    n = strlen(text);
    if (o->len + n + 1 > o->cap) {
        o->ok = false;
        return;
    }
    memcpy(o->out + o->len, text, n);
    o->len += n;
    o->out[o->len] = '\0';
}

static void Out_Printf(Out* o, const char* fmt, ...) {
    char tmp[64];
    va_list args;
    va_start(args, fmt);
    vsnprintf(tmp, sizeof(tmp), fmt, args);
    va_end(args);
    Out_Raw(o, tmp);
}

// A JSON string with the characters JSON cannot hold written as \uXXXX escapes.
static void Out_String(Out* o, const char* text) {
    char esc[8];
    size_t i;
    Out_Raw(o, "\"");
    for (i = 0; (text != NULL) && (text[i] != '\0'); i++) {
        unsigned char c = (unsigned char) text[i];
        if ((c == '"') || (c == '\\')) {
            esc[0] = '\\';
            esc[1] = (char) c;
            esc[2] = '\0';
        } else if (c == '\n') {
            CopyText(esc, sizeof(esc), "\\n");
        } else if (c == '\r') {
            CopyText(esc, sizeof(esc), "\\r");
        } else if (c == '\t') {
            CopyText(esc, sizeof(esc), "\\t");
        } else if (c < 0x20) {
            snprintf(esc, sizeof(esc), "\\u%04x", (unsigned) c);
        } else {
            esc[0] = (char) c;
            esc[1] = '\0';
        }
        Out_Raw(o, esc);
    }
    Out_Raw(o, "\"");
}

static void Out_Profile(Out* o, const CoopAccountProfile* p) {
    Out_Raw(o, "{\"name\":");
    Out_String(o, p->name);
    Out_Raw(o, ",\"picture\":\"");
    if (p->hasPicture) {
        char b64[COOP_ACCOUNT_PICTURE_B64 + 4];
        if (CoopAccount_Base64Encode(p->picture, COOP_ACCOUNT_PICTURE_BYTES, b64, sizeof(b64)) == 0) {
            o->ok = false;
            return;
        }
        Out_Raw(o, b64);
    }
    Out_Raw(o, "\",\"scheme\":");
    Out_Printf(o, "%u", (unsigned) p->scheme);
    Out_Raw(o, ",\"accent\":");
    Out_Printf(o, "%u", (unsigned) p->accent);
    Out_Raw(o, ",\"custom\":[");
    Out_Printf(o, "%u,%u,%u", (unsigned) p->custom[0], (unsigned) p->custom[1], (unsigned) p->custom[2]);
    Out_Raw(o, "],\"accent_custom\":[");
    Out_Printf(o, "%u,%u,%u", (unsigned) p->accentCustom[0], (unsigned) p->accentCustom[1], (unsigned) p->accentCustom[2]);
    Out_Raw(o, "],\"wingman\":");
    Out_Printf(o, "%u", (unsigned) p->wingman);
    Out_Raw(o, "}");
}

static size_t Out_Finish(Out* o) {
    return o->ok ? o->len : 0;
}

size_t CoopAccount_BuildRegister(const char* username, const char* password, const CoopAccountProfile* profile,
                                 char* out, size_t cap) {
    Out o = { out, cap, 0, (out != NULL) && (cap > 0) };
    char user[COOP_ACCOUNT_USER_MAX + 1];
    if ((password == NULL) || (profile == NULL)) {
        return 0;
    }
    if (o.ok) {
        out[0] = '\0';
    }
    CoopAccount_LowerUser(username, user, sizeof(user));
    Out_Raw(&o, "{\"username\":");
    Out_String(&o, user);
    Out_Raw(&o, ",\"password\":");
    Out_String(&o, password);
    Out_Raw(&o, ",\"profile\":");
    Out_Profile(&o, profile);
    Out_Raw(&o, "}");
    return Out_Finish(&o);
}

size_t CoopAccount_BuildLogin(const char* username, const char* password, char* out, size_t cap) {
    Out o = { out, cap, 0, (out != NULL) && (cap > 0) };
    char user[COOP_ACCOUNT_USER_MAX + 1];
    if (password == NULL) {
        return 0;
    }
    if (o.ok) {
        out[0] = '\0';
    }
    CoopAccount_LowerUser(username, user, sizeof(user));
    Out_Raw(&o, "{\"username\":");
    Out_String(&o, user);
    Out_Raw(&o, ",\"password\":");
    Out_String(&o, password);
    Out_Raw(&o, "}");
    return Out_Finish(&o);
}

size_t CoopAccount_BuildProfile(const CoopAccountProfile* profile, char* out, size_t cap) {
    Out o = { out, cap, 0, (out != NULL) && (cap > 0) };
    if (profile == NULL) {
        return 0;
    }
    if (o.ok) {
        out[0] = '\0';
    }
    Out_Raw(&o, "{\"profile\":");
    Out_Profile(&o, profile);
    Out_Raw(&o, "}");
    return Out_Finish(&o);
}

size_t CoopAccount_BuildDelete(const char* password, char* out, size_t cap) {
    Out o = { out, cap, 0, (out != NULL) && (cap > 0) };
    if (password == NULL) {
        return 0;
    }
    if (o.ok) {
        out[0] = '\0';
    }
    Out_Raw(&o, "{\"password\":");
    Out_String(&o, password);
    Out_Raw(&o, "}");
    return Out_Finish(&o);
}

// ------------------------------------------------------------------------------------------------------------------
// JSON reading
// ------------------------------------------------------------------------------------------------------------------

static const char* SkipWs(const char* p) {
    while ((*p == ' ') || (*p == '\t') || (*p == '\n') || (*p == '\r')) {
        p++;
    }
    return p;
}

static bool ParseHex4(const char** p, unsigned* out) {
    unsigned v = 0;
    int i;
    for (i = 0; i < 4; i++) {
        char c = (*p)[i];
        unsigned d;
        if ((c >= '0') && (c <= '9')) {
            d = (unsigned) (c - '0');
        } else if ((c >= 'a') && (c <= 'f')) {
            d = (unsigned) (c - 'a' + 10);
        } else if ((c >= 'A') && (c <= 'F')) {
            d = (unsigned) (c - 'A' + 10);
        } else {
            return false;
        }
        v = (v << 4) | d;
    }
    *p += 4;
    *out = v;
    return true;
}

// A JSON string at *p, decoded into out (UTF-8; \uXXXX written as up to 3 bytes). Fails when it does not fit.
static bool ParseString(const char** p, char* out, size_t cap) {
    const char* s = *p;
    size_t n = 0;
    if ((out == NULL) || (cap == 0) || (*s != '"')) {
        return false;
    }
    s++;
    while (*s != '\0') {
        unsigned char c = (unsigned char) *s;
        char emit[4];
        size_t en = 0;
        if (c == '"') {
            out[n] = '\0';
            *p = s + 1;
            return true;
        }
        if (c < 0x20) {
            return false;
        }
        if (c == '\\') {
            s++;
            c = (unsigned char) *s;
            if ((c == '"') || (c == '\\') || (c == '/')) {
                emit[0] = (char) c;
                en = 1;
                s++;
            } else if (c == 'b') {
                emit[0] = '\b';
                en = 1;
                s++;
            } else if (c == 'f') {
                emit[0] = '\f';
                en = 1;
                s++;
            } else if (c == 'n') {
                emit[0] = '\n';
                en = 1;
                s++;
            } else if (c == 'r') {
                emit[0] = '\r';
                en = 1;
                s++;
            } else if (c == 't') {
                emit[0] = '\t';
                en = 1;
                s++;
            } else if (c == 'u') {
                unsigned cp;
                s++;
                if (!ParseHex4(&s, &cp)) {
                    return false;
                }
                if (cp < 0x80) {
                    emit[0] = (char) cp;
                    en = 1;
                } else if (cp < 0x800) {
                    emit[0] = (char) (0xC0 | (cp >> 6));
                    emit[1] = (char) (0x80 | (cp & 0x3F));
                    en = 2;
                } else {
                    emit[0] = (char) (0xE0 | (cp >> 12));
                    emit[1] = (char) (0x80 | ((cp >> 6) & 0x3F));
                    emit[2] = (char) (0x80 | (cp & 0x3F));
                    en = 3;
                }
            } else {
                return false;
            }
        } else {
            emit[0] = (char) c;
            en = 1;
            s++;
        }
        if (n + en + 1 > cap) {
            return false;
        }
        memcpy(out + n, emit, en);
        n += en;
    }
    return false;
}

static bool SkipString(const char** p) {
    const char* s = *p;
    if (*s != '"') {
        return false;
    }
    s++;
    while (*s != '\0') {
        unsigned char c = (unsigned char) *s;
        if (c == '"') {
            *p = s + 1;
            return true;
        }
        if (c < 0x20) {
            return false;
        }
        if (c == '\\') {
            s++;
            c = (unsigned char) *s;
            if (c == 'u') {
                unsigned cp;
                s++;
                if (!ParseHex4(&s, &cp)) {
                    return false;
                }
            } else if (strchr("\"\\/bfnrt", (int) c) != NULL) {
                s++;
            } else {
                return false;
            }
        } else {
            s++;
        }
    }
    return false;
}

static bool ParseInt(const char** p, int* out) {
    const char* s = SkipWs(*p);
    bool neg = false;
    int v = 0, digits = 0;
    if (*s == '-') {
        neg = true;
        s++;
    }
    while ((*s >= '0') && (*s <= '9')) {
        if (v > 100000000) {
            return false;
        }
        v = (v * 10) + (*s - '0');
        s++;
        digits++;
    }
    if (digits == 0) {
        return false;
    }
    if ((*s == '.') || (*s == 'e') || (*s == 'E')) {
        return false; // only whole numbers are read
    }
    *out = neg ? -v : v;
    *p = s;
    return true;
}

// Any JSON value at *p, skipped (unknown fields in a reply).
static bool SkipValue(const char** p, int depth) {
    const char* s = SkipWs(*p);
    if (depth > 12) {
        return false;
    }
    if (*s == '"') {
        *p = s;
        return SkipString(p);
    }
    if (*s == '{') {
        s++;
        s = SkipWs(s);
        if (*s == '}') {
            *p = s + 1;
            return true;
        }
        for (;;) {
            s = SkipWs(s);
            if (!SkipString(&s)) {
                return false;
            }
            s = SkipWs(s);
            if (*s != ':') {
                return false;
            }
            s++;
            *p = s;
            if (!SkipValue(p, depth + 1)) {
                return false;
            }
            s = SkipWs(*p);
            if (*s == ',') {
                s++;
                continue;
            }
            if (*s == '}') {
                *p = s + 1;
                return true;
            }
            return false;
        }
    }
    if (*s == '[') {
        s++;
        s = SkipWs(s);
        if (*s == ']') {
            *p = s + 1;
            return true;
        }
        for (;;) {
            *p = s;
            if (!SkipValue(p, depth + 1)) {
                return false;
            }
            s = SkipWs(*p);
            if (*s == ',') {
                s++;
                continue;
            }
            if (*s == ']') {
                *p = s + 1;
                return true;
            }
            return false;
        }
    }
    if (strncmp(s, "true", 4) == 0) {
        *p = s + 4;
        return true;
    }
    if (strncmp(s, "false", 5) == 0) {
        *p = s + 5;
        return true;
    }
    if (strncmp(s, "null", 4) == 0) {
        *p = s + 4;
        return true;
    }
    if ((*s == '-') || ((*s >= '0') && (*s <= '9'))) {
        const char* q = s;
        while ((*q == '-') || (*q == '+') || (*q == '.') || (*q == 'e') || (*q == 'E') || ((*q >= '0') && (*q <= '9'))) {
            q++;
        }
        if (q == s) {
            return false;
        }
        *p = q;
        return true;
    }
    return false;
}

// Reads the member name at *p (at its opening quote) into name when it fits the buffer. False on bad JSON; *fits
// says whether the whole name is in name (a name too long for the buffer is well-formed JSON, skipped by the caller).
static bool ReadName(const char** p, char* name, size_t cap, bool* fits) {
    const char* after = *p;
    const char* check = *p;
    if (!SkipString(&after)) {
        return false;
    }
    *fits = ParseString(&check, name, cap) && (check == after);
    *p = after;
    return true;
}

// True when the whole text is one JSON value and nothing else (the shape of every reply the game reads).
static bool WholeJson(const char* json) {
    const char* s = json;
    if (json == NULL) {
        return false;
    }
    if (!SkipValue(&s, 0)) {
        return false;
    }
    return (*SkipWs(s) == '\0');
}

// Finds key in the JSON object at json. True and *val at the value's first character when it is there.
static bool FindMember(const char* json, const char* key, const char** val) {
    const char* s;
    if (json == NULL) {
        return false;
    }
    s = SkipWs(json);
    if (*s != '{') {
        return false;
    }
    s++;
    s = SkipWs(s);
    if (*s == '}') {
        return false;
    }
    for (;;) {
        char name[64];
        bool fits = false;
        s = SkipWs(s);
        if (!ReadName(&s, name, sizeof(name), &fits)) {
            return false;
        }
        s = SkipWs(s);
        if (*s != ':') {
            return false;
        }
        s++;
        s = SkipWs(s);
        if (fits && (strcmp(name, key) == 0)) {
            *val = s;
            return true;
        }
        if (!SkipValue(&s, 1)) {
            return false;
        }
        s = SkipWs(s);
        if (*s == ',') {
            s++;
            continue;
        }
        return false; // '}' or bad JSON: the key is not in the object
    }
}

static void SetErr(char* err, size_t errCap, const char* text) {
    CopyText(err, errCap, text);
}

static bool ParseRgb(const char** p, uint8_t out[3]) {
    const char* s = SkipWs(*p);
    int i, v;
    if (*s != '[') {
        return false;
    }
    s++;
    for (i = 0; i < 3; i++) {
        if (i > 0) {
            s = SkipWs(s);
            if (*s != ',') {
                return false;
            }
            s++;
        }
        if (!ParseInt(&s, &v) || (v < 0) || (v > 255)) {
            return false;
        }
        out[i] = (uint8_t) v;
    }
    s = SkipWs(s);
    if (*s != ']') {
        return false;
    }
    *p = s + 1;
    return true;
}

// One profile object: all seven fields, each in range, nothing else needed.
static bool ParseProfileValue(const char** p, CoopAccountProfile* out, char* err, size_t errCap) {
    const char* s = SkipWs(*p);
    bool haveName = false, havePicture = false, haveScheme = false, haveAccent = false;
    bool haveCustom = false, haveAccentCustom = false, haveWingman = false;
    char pictureText[COOP_ACCOUNT_PICTURE_B64 + 8];
    memset(out, 0, sizeof(*out));
    if (*s != '{') {
        SetErr(err, errCap, "the profile is not an object");
        return false;
    }
    s++;
    s = SkipWs(s);
    if (*s == '}') {
        s++;
    } else {
        for (;;) {
            char key[32];
            bool fits = false;
            s = SkipWs(s);
            if (!ReadName(&s, key, sizeof(key), &fits)) {
                SetErr(err, errCap, "bad profile key");
                return false;
            }
            s = SkipWs(s);
            if (*s != ':') {
                SetErr(err, errCap, "bad profile");
                return false;
            }
            s++;
            s = SkipWs(s);
            if (!fits) {
                if (!SkipValue(&s, 1)) {
                    SetErr(err, errCap, "bad profile field");
                    return false;
                }
            } else if (strcmp(key, "name") == 0) {
                char name[COOP_ACCOUNT_NAME_MAX + 8];
                if (!ParseString(&s, name, sizeof(name))) {
                    SetErr(err, errCap, "bad profile name");
                    return false;
                }
                CoopAccount_CleanName(name, out->name);
                if ((out->name[0] == '\0') || (strcmp(name, out->name) != 0)) {
                    SetErr(err, errCap, "the profile name is not a lobby name");
                    return false;
                }
                haveName = true;
            } else if (strcmp(key, "picture") == 0) {
                size_t decoded = 0;
                if (!ParseString(&s, pictureText, sizeof(pictureText))) {
                    SetErr(err, errCap, "bad profile picture");
                    return false;
                }
                if (pictureText[0] == '\0') {
                    out->hasPicture = false;
                } else {
                    if ((strlen(pictureText) != COOP_ACCOUNT_PICTURE_B64) ||
                        !CoopAccount_Base64Decode(pictureText, out->picture, sizeof(out->picture), &decoded) ||
                        (decoded != COOP_ACCOUNT_PICTURE_BYTES)) {
                        SetErr(err, errCap, "the profile picture is not a 48 x 48 picture");
                        return false;
                    }
                    out->hasPicture = true;
                }
                havePicture = true;
            } else if (strcmp(key, "scheme") == 0) {
                int v;
                if (!ParseInt(&s, &v) || (v < 0) || (v >= COOP_ACCOUNT_SCHEME_COUNT)) {
                    SetErr(err, errCap, "the profile ship color is off");
                    return false;
                }
                out->scheme = (uint8_t) v;
                haveScheme = true;
            } else if (strcmp(key, "accent") == 0) {
                int v;
                if (!ParseInt(&s, &v) || (v < 0) || (v >= COOP_ACCOUNT_ACCENT_COUNT)) {
                    SetErr(err, errCap, "the profile ship accent is off");
                    return false;
                }
                out->accent = (uint8_t) v;
                haveAccent = true;
            } else if (strcmp(key, "custom") == 0) {
                if (!ParseRgb(&s, out->custom)) {
                    SetErr(err, errCap, "the profile custom color is off");
                    return false;
                }
                haveCustom = true;
            } else if (strcmp(key, "accent_custom") == 0) {
                if (!ParseRgb(&s, out->accentCustom)) {
                    SetErr(err, errCap, "the profile custom accent is off");
                    return false;
                }
                haveAccentCustom = true;
            } else if (strcmp(key, "wingman") == 0) {
                int v;
                if (!ParseInt(&s, &v) || (v < 0) || (v > COOP_ACCOUNT_WINGMAN_MAX)) {
                    SetErr(err, errCap, "the profile wingman is off");
                    return false;
                }
                out->wingman = (uint8_t) v;
                haveWingman = true;
            } else {
                if (!SkipValue(&s, 1)) {
                    SetErr(err, errCap, "bad profile field");
                    return false;
                }
            }
            s = SkipWs(s);
            if (*s == ',') {
                s++;
                continue;
            }
            if (*s == '}') {
                s++;
                break;
            }
            SetErr(err, errCap, "bad profile");
            return false;
        }
    }
    if (!(haveName && havePicture && haveScheme && haveAccent && haveCustom && haveAccentCustom && haveWingman)) {
        SetErr(err, errCap, "the profile is missing a field");
        return false;
    }
    *p = s;
    return true;
}

bool CoopAccount_ParseAuth(const char* json, char* userOut, size_t userCap, char* tokenOut, size_t tokenCap,
                           CoopAccountProfile* profileOut, char* err, size_t errCap) {
    const char* val;
    char user[COOP_ACCOUNT_USER_MAX + 8];
    char token[COOP_ACCOUNT_TOKEN_MAX + 8];
    if ((userOut == NULL) || (tokenOut == NULL) || (profileOut == NULL)) {
        return false;
    }
    userOut[0] = '\0';
    tokenOut[0] = '\0';
    memset(profileOut, 0, sizeof(*profileOut));
    if ((err != NULL) && (errCap > 0)) {
        err[0] = '\0';
    }
    if (!WholeJson(json)) {
        SetErr(err, errCap, "the reply is not valid JSON");
        return false;
    }
    if (!FindMember(json, "username", &val)) {
        SetErr(err, errCap, "no username in the reply");
        return false;
    }
    if (!ParseString(&val, user, sizeof(user)) || !CoopAccount_ValidUsername(user)) {
        SetErr(err, errCap, "bad username in the reply");
        return false;
    }
    if (!FindMember(json, "token", &val) || !ParseString(&val, token, sizeof(token)) || !CoopAccount_ValidToken(token)) {
        SetErr(err, errCap, "bad token in the reply");
        return false;
    }
    if (!FindMember(json, "profile", &val)) {
        SetErr(err, errCap, "no profile in the reply");
        return false;
    }
    if (!ParseProfileValue(&val, profileOut, err, errCap)) {
        memset(profileOut, 0, sizeof(*profileOut));
        return false;
    }
    CoopAccount_LowerUser(user, userOut, userCap);
    CopyText(tokenOut, tokenCap, token);
    return true;
}

bool CoopAccount_ParseProfile(const char* json, char* userOut, size_t userCap, CoopAccountProfile* profileOut,
                              char* err, size_t errCap) {
    const char* val;
    char user[COOP_ACCOUNT_USER_MAX + 8];
    if ((userOut == NULL) || (profileOut == NULL)) {
        return false;
    }
    userOut[0] = '\0';
    memset(profileOut, 0, sizeof(*profileOut));
    if ((err != NULL) && (errCap > 0)) {
        err[0] = '\0';
    }
    if (!WholeJson(json)) {
        SetErr(err, errCap, "the reply is not valid JSON");
        return false;
    }
    if (!FindMember(json, "username", &val)) {
        SetErr(err, errCap, "no username in the reply");
        return false;
    }
    if (!ParseString(&val, user, sizeof(user)) || !CoopAccount_ValidUsername(user)) {
        SetErr(err, errCap, "bad username in the reply");
        return false;
    }
    if (!FindMember(json, "profile", &val)) {
        SetErr(err, errCap, "no profile in the reply");
        return false;
    }
    if (!ParseProfileValue(&val, profileOut, err, errCap)) {
        memset(profileOut, 0, sizeof(*profileOut));
        return false;
    }
    CoopAccount_LowerUser(user, userOut, userCap);
    return true;
}

bool CoopAccount_ParseError(const char* json, char* out, size_t cap) {
    const char* val;
    if ((out == NULL) || (cap == 0)) {
        return false;
    }
    out[0] = '\0';
    if (!FindMember(json, "error", &val)) {
        return false;
    }
    return ParseString(&val, out, cap);
}

bool CoopAccount_ParseOk(const char* json) {
    const char* val;
    if (!FindMember(json, "ok", &val)) {
        return false;
    }
    return (strncmp(val, "true", 4) == 0);
}

// ------------------------------------------------------------------------------------------------------------------
// State machine
// ------------------------------------------------------------------------------------------------------------------

void CoopAccount_Reset(CoopAccountState* state) {
    if (state == NULL) {
        return;
    }
    memset(state, 0, sizeof(*state));
    SetStatus(state, "Not signed in.");
}

static bool StartRequest(CoopAccountState* state, CoopAccountRequest* request, CoopAccountRequestKind kind,
                         const char* method, const char* url, const char* path, const char* token, const char* body) {
    if (state->waiting) {
        return false;
    }
    memset(request, 0, sizeof(*request));
    request->kind = kind;
    CopyText(request->method, sizeof(request->method), method);
    snprintf(request->url, sizeof(request->url), "%s%s", url, path);
    CopyText(request->token, sizeof(request->token), token);
    CopyText(request->body, sizeof(request->body), body);
    state->waiting = true;
    state->pending = kind;
    return true;
}

bool CoopAccount_BeginLogin(CoopAccountState* state, const char* server, const char* username, const char* password,
                            CoopAccountRequest* request) {
    char url[COOP_ACCOUNT_URL_MAX + 1];
    char user[COOP_ACCOUNT_USER_MAX + 1];
    char body[COOP_ACCOUNT_BODY_MAX];
    if ((state == NULL) || (request == NULL) || state->waiting) {
        return false;
    }
    if (state->signedIn) {
        SetStatus(state, "You are already signed in.");
        return false;
    }
    if (!CoopAccount_CleanServer(server, url, sizeof(url))) {
        SetStatus(state, "Enter the account server address (http://... or https://...).");
        return false;
    }
    if (!CoopAccount_ValidUsername(username)) {
        SetStatus(state, "Username: 3 to 20 letters, digits or _.");
        return false;
    }
    if (!CoopAccount_ValidPassword(password)) {
        SetStatus(state, "Password: 8 to 64 characters.");
        return false;
    }
    CoopAccount_LowerUser(username, user, sizeof(user));
    if (CoopAccount_BuildLogin(user, password, body, sizeof(body)) == 0) {
        SetStatus(state, "Could not build the sign-in request.");
        return false;
    }
    if (!StartRequest(state, request, COOP_ACCOUNT_REQ_LOGIN, "POST", url, "/v1/login", "", body)) {
        return false;
    }
    memset(body, 0, sizeof(body)); // the copy in request->body stays; this one had the password
    SetStatus(state, "Signing in...");
    return true;
}

bool CoopAccount_BeginRegister(CoopAccountState* state, const char* server, const char* username, const char* password,
                               const CoopAccountProfile* profile, CoopAccountRequest* request) {
    char url[COOP_ACCOUNT_URL_MAX + 1];
    char user[COOP_ACCOUNT_USER_MAX + 1];
    char body[COOP_ACCOUNT_BODY_MAX];
    char err[COOP_ACCOUNT_STATUS_MAX];
    if ((state == NULL) || (request == NULL) || state->waiting) {
        return false;
    }
    if (state->signedIn) {
        SetStatus(state, "You are already signed in.");
        return false;
    }
    if (!CoopAccount_CleanServer(server, url, sizeof(url))) {
        SetStatus(state, "Enter the account server address (http://... or https://...).");
        return false;
    }
    if (!CoopAccount_ValidUsername(username)) {
        SetStatus(state, "Username: 3 to 20 letters, digits or _.");
        return false;
    }
    if (!CoopAccount_ValidPassword(password)) {
        SetStatus(state, "Password: 8 to 64 characters.");
        return false;
    }
    if (!CoopAccount_ValidProfile(profile, true, err, sizeof(err))) {
        SetStatus(state, err);
        return false;
    }
    CoopAccount_LowerUser(username, user, sizeof(user));
    if (CoopAccount_BuildRegister(user, password, profile, body, sizeof(body)) == 0) {
        SetStatus(state, "Could not build the sign-up request.");
        return false;
    }
    if (!StartRequest(state, request, COOP_ACCOUNT_REQ_REGISTER, "POST", url, "/v1/register", "", body)) {
        memset(body, 0, sizeof(body));
        return false;
    }
    memset(body, 0, sizeof(body));
    SetStatus(state, "Creating account...");
    return true;
}

bool CoopAccount_BeginRestore(CoopAccountState* state, const char* server, const char* token, CoopAccountRequest* request) {
    char url[COOP_ACCOUNT_URL_MAX + 1];
    if ((state == NULL) || (request == NULL) || state->waiting || state->signedIn) {
        return false;
    }
    if (!CoopAccount_CleanServer(server, url, sizeof(url))) {
        SetStatus(state, "Enter the account server address (http://... or https://...).");
        return false;
    }
    if (!CoopAccount_ValidToken(token)) {
        SetStatus(state, "Saved sign-in is not valid.");
        return false;
    }
    if (!StartRequest(state, request, COOP_ACCOUNT_REQ_RESTORE, "GET", url, "/v1/profile", token, "")) {
        return false;
    }
    CopyText(state->token, sizeof(state->token), token);
    SetStatus(state, "Checking saved sign-in...");
    return true;
}

bool CoopAccount_BeginPush(CoopAccountState* state, const char* server, const CoopAccountProfile* profile,
                           CoopAccountRequest* request) {
    char url[COOP_ACCOUNT_URL_MAX + 1];
    char body[COOP_ACCOUNT_BODY_MAX];
    char err[COOP_ACCOUNT_STATUS_MAX];
    if ((state == NULL) || (request == NULL) || state->waiting) {
        return false;
    }
    if (!state->signedIn || !CoopAccount_ValidToken(state->token)) {
        SetStatus(state, "Sign in first.");
        return false;
    }
    if (!CoopAccount_CleanServer(server, url, sizeof(url))) {
        SetStatus(state, "Enter the account server address (http://... or https://...).");
        return false;
    }
    if (!CoopAccount_ValidProfile(profile, true, err, sizeof(err))) {
        SetStatus(state, err);
        return false;
    }
    if (CoopAccount_BuildProfile(profile, body, sizeof(body)) == 0) {
        SetStatus(state, "Could not build the profile request.");
        return false;
    }
    if (!StartRequest(state, request, COOP_ACCOUNT_REQ_PUSH, "PUT", url, "/v1/profile", state->token, body)) {
        return false;
    }
    SetStatus(state, "Saving profile...");
    return true;
}

bool CoopAccount_BeginLogout(CoopAccountState* state, const char* server, CoopAccountRequest* request) {
    char url[COOP_ACCOUNT_URL_MAX + 1];
    if ((state == NULL) || (request == NULL) || state->waiting) {
        return false;
    }
    if (!state->signedIn) {
        return false;
    }
    if (!CoopAccount_CleanServer(server, url, sizeof(url))) {
        SetStatus(state, "Enter the account server address (http://... or https://...).");
        return false;
    }
    if (!StartRequest(state, request, COOP_ACCOUNT_REQ_LOGOUT, "POST", url, "/v1/logout", state->token, "")) {
        return false;
    }
    SetStatus(state, "Signing out...");
    return true;
}

void CoopAccount_Fail(CoopAccountState* state, const char* why) {
    if (state == NULL) {
        return;
    }
    state->waiting = false;
    state->pending = COOP_ACCOUNT_REQ_NONE;
    SetStatus(state, ((why != NULL) && (why[0] != '\0')) ? why : "Could not start the account request.");
}

// The server's error text, cut at 100 characters for the status line: "Could not reach the account server: <reason>."
static void SetUnreachable(CoopAccountState* state, const char* why) {
    char text[COOP_ACCOUNT_STATUS_MAX];
    size_t n;
    if ((why == NULL) || (why[0] == '\0')) {
        why = "no answer";
    }
    CopyText(text, sizeof(text), why);
    n = strlen(text);
    while ((n > 0) && ((text[n - 1] == '.') || (text[n - 1] == ' ') || (text[n - 1] == '\n') || (text[n - 1] == '\r'))) {
        text[--n] = '\0';
    }
    if (n > 100) {
        text[100] = '\0';
    }
    snprintf(state->status, sizeof(state->status), "Could not reach the account server: %.100s.", text);
}

int CoopAccount_HandleReply(CoopAccountState* state, int status, const char* body, const char* transportError) {
    CoopAccountRequestKind kind;
    char err[COOP_ACCOUNT_STATUS_MAX];
    char errText[COOP_ACCOUNT_STATUS_MAX];
    char user[COOP_ACCOUNT_USER_MAX + 1];
    char token[COOP_ACCOUNT_TOKEN_MAX + 1];
    CoopAccountProfile profile;

    if ((state == NULL) || !state->waiting) {
        return COOP_ACCOUNT_APPLY_NONE;
    }
    kind = state->pending;
    state->waiting = false;
    state->pending = COOP_ACCOUNT_REQ_NONE;
    if ((body == NULL) || (body[0] == '\0')) {
        body = "{}";
    }
    err[0] = '\0';
    errText[0] = '\0';
    user[0] = '\0';
    token[0] = '\0';
    memset(&profile, 0, sizeof(profile));

    // No answer at all: the saved sign-in stays, a sign-out is done on this computer too.
    if (status == 0) {
        if (kind == COOP_ACCOUNT_REQ_LOGOUT) {
            state->signedIn = false;
            CopyText(state->user, sizeof(state->user), "");
            CopyText(state->token, sizeof(state->token), "");
            SetStatus(state, "Signed out.");
            return COOP_ACCOUNT_APPLY_SIGNED_OUT;
        }
        if (kind == COOP_ACCOUNT_REQ_RESTORE) {
            // Keep the saved token: the server may just be off for now.
            SetStatus(state, "Could not reach the account server. Signed in? Try again later.");
            return COOP_ACCOUNT_APPLY_NONE;
        }
        SetUnreachable(state, transportError);
        return COOP_ACCOUNT_APPLY_NONE;
    }

    switch (kind) {
    case COOP_ACCOUNT_REQ_LOGIN:
    case COOP_ACCOUNT_REQ_REGISTER:
        if ((status == 200) || (status == 201)) {
            if (CoopAccount_ParseAuth(body, user, sizeof(user), token, sizeof(token), &profile, err, sizeof(err))) {
                state->signedIn = true;
                CopyText(state->user, sizeof(state->user), user);
                CopyText(state->token, sizeof(state->token), token);
                state->profile = profile;
                snprintf(state->status, sizeof(state->status), "Signed in as %s.", state->user);
                return COOP_ACCOUNT_APPLY_PROFILE;
            }
            snprintf(state->status, sizeof(state->status), "The account server sent a reply the game cannot read: %.90s.", err);
            return COOP_ACCOUNT_APPLY_NONE;
        }
        if (status == 409) {
            SetStatus(state, "That username is taken.");
        } else if (status == 401) {
            SetStatus(state, "Wrong username or password.");
        } else if (status == 403) {
            SetStatus(state, "The account server does not take new sign-ups.");
        } else if (status == 429) {
            SetStatus(state, "Too many tries. Wait a minute and try again.");
        } else if ((status >= 300) && (status <= 399)) {
            SetStatus(state, "The account server sent a redirect. Use its https:// address.");
        } else if (status == 400) {
            CoopAccount_ParseError(body, errText, sizeof(errText));
            snprintf(state->status, sizeof(state->status), "The account server refused that: %.100s.", (errText[0] != '\0') ? errText : "bad request");
        } else {
            snprintf(state->status, sizeof(state->status), "The account server had a problem (%d). Try again.", status);
        }
        return COOP_ACCOUNT_APPLY_NONE;

    case COOP_ACCOUNT_REQ_RESTORE:
        if (status == 200) {
            if (CoopAccount_ParseProfile(body, user, sizeof(user), &profile, err, sizeof(err))) {
                state->signedIn = true;
                CopyText(state->user, sizeof(state->user), user);
                state->profile = profile;
                snprintf(state->status, sizeof(state->status), "Signed in as %s.", state->user);
                return COOP_ACCOUNT_APPLY_PROFILE;
            }
            snprintf(state->status, sizeof(state->status), "The account server sent a reply the game cannot read: %.90s.", err);
            return COOP_ACCOUNT_APPLY_NONE;
        }
        if (status == 401) {
            state->signedIn = false;
            CopyText(state->user, sizeof(state->user), "");
            CopyText(state->token, sizeof(state->token), "");
            SetStatus(state, "Your sign-in has ended. Sign in again.");
            return COOP_ACCOUNT_APPLY_SIGNED_OUT;
        }
        if ((status >= 300) && (status <= 399)) {
            SetStatus(state, "The account server sent a redirect. Use its https:// address.");
            return COOP_ACCOUNT_APPLY_NONE;
        }
        snprintf(state->status, sizeof(state->status), "The account server had a problem (%d).", status);
        return COOP_ACCOUNT_APPLY_NONE;

    case COOP_ACCOUNT_REQ_PUSH:
        if (status == 200) {
            if (CoopAccount_ParseProfile(body, user, sizeof(user), &profile, err, sizeof(err))) {
                state->profile = profile;
            }
            SetStatus(state, "Profile saved to account.");
            return COOP_ACCOUNT_APPLY_NONE;
        }
        if (status == 401) {
            state->signedIn = false;
            CopyText(state->user, sizeof(state->user), "");
            CopyText(state->token, sizeof(state->token), "");
            SetStatus(state, "Your sign-in has ended. Sign in again.");
            return COOP_ACCOUNT_APPLY_SIGNED_OUT;
        }
        if ((status >= 300) && (status <= 399)) {
            SetStatus(state, "The account server sent a redirect. Use its https:// address.");
        } else if (status == 400) {
            CoopAccount_ParseError(body, errText, sizeof(errText));
            snprintf(state->status, sizeof(state->status), "The account server refused that: %.100s.", (errText[0] != '\0') ? errText : "bad request");
        } else {
            snprintf(state->status, sizeof(state->status), "The account server had a problem (%d). Try again.", status);
        }
        return COOP_ACCOUNT_APPLY_NONE;

    case COOP_ACCOUNT_REQ_LOGOUT:
        state->signedIn = false;
        CopyText(state->user, sizeof(state->user), "");
        CopyText(state->token, sizeof(state->token), "");
        if ((status == 200) && CoopAccount_ParseOk(body)) {
            SetStatus(state, "Signed out.");
        } else if (status == 401) {
            SetStatus(state, "Signed out. The sign-in had already ended.");
        } else {
            SetStatus(state, "Signed out.");
        }
        return COOP_ACCOUNT_APPLY_SIGNED_OUT;

    default:
        return COOP_ACCOUNT_APPLY_NONE;
    }
}
