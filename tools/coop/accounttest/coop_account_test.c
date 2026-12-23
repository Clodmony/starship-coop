// Tests the Open Net account rules without a game and without a network: src/port/coop/net/account.c (the checks
// on server address, username, password, token and profile; base64; the JSON of every request and reply; the
// sign-in state machine with the status lines) through tools/coop/account_test.py. Replies are the JSON that
// tools/coop/accounts_server.py sends, fed in by hand.

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/coop/net/account.h"

static int sChecks;
static int sFails;

static void Check(int ok, const char* what) {
    sChecks++;
    if (!ok) {
        sFails++;
        printf("FAIL %s\n", what);
    }
}

static void CheckText(const char* got, const char* want, const char* what) {
    sChecks++;
    if (strcmp(got, want) != 0) {
        sFails++;
        printf("FAIL %s: got \"%s\", want \"%s\"\n", what, got, want);
    }
}

// A profile object written the way the server writes it (name, picture, scheme, accent, wingman, custom,
// accent_custom), for the reply JSON in these tests.
static void ProfileJson(char* out, size_t cap, const CoopAccountProfile* p) {
    char picture[COOP_ACCOUNT_PICTURE_B64 + 4];
    size_t n;

    picture[0] = '\0';
    if (p->hasPicture) {
        CoopAccount_Base64Encode(p->picture, COOP_ACCOUNT_PICTURE_BYTES, picture, sizeof(picture));
    }
    n = (size_t) snprintf(out, cap,
                          "{\"name\":\"%s\",\"picture\":\"%s\",\"scheme\":%u,\"accent\":%u,\"wingman\":%u,"
                          "\"custom\":[%u,%u,%u],\"accent_custom\":[%u,%u,%u]}",
                          p->name, picture, (unsigned) p->scheme, (unsigned) p->accent, (unsigned) p->wingman,
                          (unsigned) p->custom[0], (unsigned) p->custom[1], (unsigned) p->custom[2],
                          (unsigned) p->accentCustom[0], (unsigned) p->accentCustom[1], (unsigned) p->accentCustom[2]);
    (void) n;
}

static void AuthJson(char* out, size_t cap, const char* user, const char* token, const CoopAccountProfile* p) {
    char prof[COOP_ACCOUNT_BODY_MAX];

    ProfileJson(prof, sizeof(prof), p);
    snprintf(out, cap, "{\"username\":\"%s\",\"token\":\"%s\",\"profile\":%s}", user, token, prof);
}

static void ProfileReplyJson(char* out, size_t cap, const char* user, const CoopAccountProfile* p) {
    char prof[COOP_ACCOUNT_BODY_MAX];

    ProfileJson(prof, sizeof(prof), p);
    snprintf(out, cap, "{\"username\":\"%s\",\"profile\":%s}", user, prof);
}

static const char* const kToken = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
static const char* const kToken2 = "fedcba9876543210fedcba9876543210fedcba9876543210fedcba9876543210";
static const char* const kServer = "http://127.0.0.1:36101";

static void SimpleProfile(CoopAccountProfile* p, const char* name) {
    CoopAccount_EmptyProfile(p);
    snprintf(p->name, sizeof(p->name), "%s", name);
}

static void RichProfile(CoopAccountProfile* p) {
    size_t i;

    CoopAccount_EmptyProfile(p);
    snprintf(p->name, sizeof(p->name), "FOX-1");
    p->hasPicture = true;
    for (i = 0; i < COOP_ACCOUNT_PICTURE_BYTES; i++) {
        p->picture[i] = (uint8_t) ((i * 7 + 3) % 256);
    }
    p->picture[0] = 0;
    p->picture[COOP_ACCOUNT_PICTURE_BYTES - 1] = 255;
    p->scheme = 8;
    p->accent = 9;
    p->custom[0] = 1;
    p->custom[1] = 2;
    p->custom[2] = 3;
    p->accentCustom[0] = 250;
    p->accentCustom[1] = 251;
    p->accentCustom[2] = 252;
    p->wingman = 3;
}

// ---- Checks and helpers ----

static void RuleChecks(void) {
    char out[COOP_ACCOUNT_URL_MAX + 8];
    char clean[COOP_ACCOUNT_NAME_MAX + 1];
    char big[COOP_ACCOUNT_URL_MAX + 16];

    Check(CoopAccount_ValidUsername("ana_01"), "username: ana_01");
    Check(CoopAccount_ValidUsername("ABC"), "username: ABC");
    Check(CoopAccount_ValidUsername("abcdefghijklmnopqrst"), "username: 20 characters");
    Check(!CoopAccount_ValidUsername("ab"), "username: 2 characters refused");
    Check(!CoopAccount_ValidUsername("abcdefghijklmnopqrstu"), "username: 21 characters refused");
    Check(!CoopAccount_ValidUsername("ana-01"), "username: dash refused");
    Check(!CoopAccount_ValidUsername("ana 01"), "username: space refused");
    Check(!CoopAccount_ValidUsername("an\xc3\xa1"), "username: non-ASCII refused");
    Check(!CoopAccount_ValidUsername(""), "username: empty refused");
    Check(!CoopAccount_ValidUsername(NULL), "username: NULL refused");

    Check(CoopAccount_ValidPassword("secret123"), "password: secret123");
    Check(CoopAccount_ValidPassword("        "), "password: 8 spaces");
    Check(CoopAccount_ValidPassword("xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx"), "password: 64 characters");
    Check(!CoopAccount_ValidPassword("short7"), "password: 7 characters refused");
    Check(!CoopAccount_ValidPassword("xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx"), "password: 65 characters refused");
    Check(!CoopAccount_ValidPassword("p\xc3\xa4ssw\xc3\xb6rd123"), "password: non-ASCII refused");
    Check(!CoopAccount_ValidPassword("tab\there12"), "password: tab refused");
    Check(!CoopAccount_ValidPassword("new\nline12"), "password: newline refused");
    Check(!CoopAccount_ValidPassword(NULL), "password: NULL refused");

    Check(CoopAccount_ValidToken(kToken), "token: 64 lower-case hex");
    Check(!CoopAccount_ValidToken(""), "token: empty refused");
    Check(!CoopAccount_ValidToken(NULL), "token: NULL refused");
    {
        char t[80];
        snprintf(t, sizeof(t), "%s", kToken);
        t[63] = '\0';
        Check(!CoopAccount_ValidToken(t), "token: 63 characters refused");
        snprintf(t, sizeof(t), "%s0", kToken);
        Check(!CoopAccount_ValidToken(t), "token: 65 characters refused");
        snprintf(t, sizeof(t), "%s", kToken);
        t[0] = 'A';
        Check(!CoopAccount_ValidToken(t), "token: upper-case letter refused");
        snprintf(t, sizeof(t), "%s", kToken);
        t[10] = 'g';
        Check(!CoopAccount_ValidToken(t), "token: non-hex letter refused");
    }

    Check(CoopAccount_CleanServer("http://127.0.0.1:36101", out, sizeof(out)) && strcmp(out, "http://127.0.0.1:36101") == 0,
          "server: http://127.0.0.1:36101");
    Check(CoopAccount_CleanServer("  HTTPS://Example.COM/  ", out, sizeof(out)) && strcmp(out, "https://example.com") == 0,
          "server: spaces and case cleaned, trailing slash dropped");
    Check(CoopAccount_CleanServer("http://example.com/accounts/", out, sizeof(out)) && strcmp(out, "http://example.com/accounts") == 0,
          "server: a path stays");
    Check(CoopAccount_CleanServer("https://accounts.example.com:8443", out, sizeof(out)), "server: https with a port");
    Check(CoopAccount_CleanServer("http://[::1]:36101", out, sizeof(out)), "server: IPv6 host");
    Check(!CoopAccount_CleanServer(NULL, out, sizeof(out)), "server: NULL refused");
    Check(!CoopAccount_CleanServer("", out, sizeof(out)), "server: empty refused");
    Check(!CoopAccount_CleanServer("example.com:36101", out, sizeof(out)), "server: no http:// refused");
    Check(!CoopAccount_CleanServer("ftp://example.com", out, sizeof(out)), "server: ftp:// refused");
    Check(!CoopAccount_CleanServer("http://", out, sizeof(out)), "server: no host refused");
    Check(!CoopAccount_CleanServer("http:///path", out, sizeof(out)), "server: slash right after :// refused");
    Check(!CoopAccount_CleanServer("http://exa mple.com", out, sizeof(out)), "server: space in host refused");
    Check(!CoopAccount_CleanServer("http://example.com/a b", out, sizeof(out)), "server: space in path refused");
    Check(!CoopAccount_CleanServer("http://example.com?x=1", out, sizeof(out)), "server: query refused");
    Check(!CoopAccount_CleanServer("http://example.com#top", out, sizeof(out)), "server: fragment refused");
    Check(!CoopAccount_CleanServer("http://example.com:", out, sizeof(out)), "server: empty port refused");
    Check(!CoopAccount_CleanServer("http://example.com:0", out, sizeof(out)), "server: port 0 refused");
    Check(!CoopAccount_CleanServer("http://example.com:65536", out, sizeof(out)), "server: port 65536 refused");
    Check(!CoopAccount_CleanServer("http://example.com:12x", out, sizeof(out)), "server: port with a letter refused");
    Check(!CoopAccount_CleanServer("http://:36101", out, sizeof(out)), "server: port without a host refused");
    Check(!CoopAccount_CleanServer("http://[::1", out, sizeof(out)), "server: unclosed IPv6 bracket refused");
    memset(big, 'a', sizeof(big) - 1);
    big[sizeof(big) - 1] = '\0';
    memcpy(big, "http://", 7);
    Check(!CoopAccount_CleanServer(big, out, sizeof(out)), "server: a very long address refused");
    Check(CoopAccount_CleanServer("http://example.com", out, 19), "server: buffer of exactly the length fits");
    Check(!CoopAccount_CleanServer("http://example.com", out, 18), "server: small buffer refused");

    CoopAccount_CleanName("ana", clean);
    CheckText(clean, "ANA", "name: lower to upper");
    CoopAccount_CleanName(" fox-1 ", clean);
    CheckText(clean, "FOX-1", "name: spaces at the ends dropped");
    CoopAccount_CleanName("a  b", clean);
    CheckText(clean, "A  B", "name: two spaces inside stay");
    CoopAccount_CleanName("TOOLONGNAME", clean);
    CheckText(clean, "TOOLONGN", "name: cut to 8");
    CoopAccount_CleanName("a?b", clean);
    CheckText(clean, "AB", "name: a character outside the lobby set dropped");
    CoopAccount_CleanName("!!!", clean);
    CheckText(clean, "!!!", "name: ! stays");
    CoopAccount_CleanName("   ", clean);
    CheckText(clean, "", "name: only spaces is empty");
    CoopAccount_CleanName(NULL, clean);
    CheckText(clean, "", "name: NULL is empty");
}

static void ProfileRuleChecks(void) {
    CoopAccountProfile p;
    char err[COOP_ACCOUNT_STATUS_MAX];

    SimpleProfile(&p, "ANA");
    Check(CoopAccount_ValidProfile(&p, true, err, sizeof(err)), "profile: a plain name is valid");
    SimpleProfile(&p, "");
    Check(CoopAccount_ValidProfile(&p, false, err, sizeof(err)), "profile: empty name is valid when not needed");
    Check(!CoopAccount_ValidProfile(&p, true, err, sizeof(err)), "profile: empty name refused when needed");
    CheckText(err, "Type your name first.", "profile: the empty name reason");
    SimpleProfile(&p, "ana");
    Check(!CoopAccount_ValidProfile(&p, true, err, sizeof(err)), "profile: a name not cleaned is refused");
    SimpleProfile(&p, "ANA");
    p.scheme = COOP_ACCOUNT_SCHEME_COUNT;
    Check(!CoopAccount_ValidProfile(&p, true, err, sizeof(err)), "profile: scheme 9 refused");
    p.scheme = 0;
    p.accent = COOP_ACCOUNT_ACCENT_COUNT;
    Check(!CoopAccount_ValidProfile(&p, true, err, sizeof(err)), "profile: accent 10 refused");
    p.accent = 0;
    p.wingman = COOP_ACCOUNT_WINGMAN_MAX + 1;
    Check(!CoopAccount_ValidProfile(&p, true, err, sizeof(err)), "profile: wingman 4 refused");
    Check(!CoopAccount_ValidProfile(NULL, true, err, sizeof(err)), "profile: NULL refused");
}

// ---- Base64 and JSON ----

static void Base64Checks(void) {
    char out[64];
    uint8_t bytes[8];
    size_t n;

    Check(CoopAccount_Base64Encode((const uint8_t*) "Man", 3, out, sizeof(out)) == 4 && strcmp(out, "TWFu") == 0, "base64: Man");
    Check(CoopAccount_Base64Encode((const uint8_t*) "Ma", 2, out, sizeof(out)) == 4 && strcmp(out, "TWE=") == 0, "base64: Ma");
    Check(CoopAccount_Base64Encode((const uint8_t*) "M", 1, out, sizeof(out)) == 4 && strcmp(out, "TQ==") == 0, "base64: M");
    Check(CoopAccount_Base64Encode((const uint8_t*) "1234567890abcdef", 16, out, sizeof(out)) == 24, "base64: 16 bytes to 24 characters");
    Check(CoopAccount_Base64Encode((const uint8_t*) "Man", 3, out, 4) == 0, "base64: small buffer refused");
    Check(CoopAccount_Base64Decode("TWFu", bytes, sizeof(bytes), &n) && (n == 3) && (memcmp(bytes, "Man", 3) == 0), "base64: decode TWFu");
    Check(CoopAccount_Base64Decode("TWE=", bytes, sizeof(bytes), &n) && (n == 2) && (memcmp(bytes, "Ma", 2) == 0), "base64: decode TWE=");
    Check(CoopAccount_Base64Decode("TQ==", bytes, sizeof(bytes), &n) && (n == 1) && (bytes[0] == 'M'), "base64: decode TQ==");
    Check(!CoopAccount_Base64Decode("TQ=", bytes, sizeof(bytes), &n), "base64: length not a multiple of 4 refused");
    Check(!CoopAccount_Base64Decode("T===", bytes, sizeof(bytes), &n), "base64: T=== refused");
    Check(!CoopAccount_Base64Decode("====", bytes, sizeof(bytes), &n), "base64: ==== refused");
    Check(!CoopAccount_Base64Decode("TW=A", bytes, sizeof(bytes), &n), "base64: lone padding refused");
    Check(!CoopAccount_Base64Decode("TW!u", bytes, sizeof(bytes), &n), "base64: bad character refused");
    Check(!CoopAccount_Base64Decode("TWFuTWFu", bytes, 5, &n), "base64: output buffer too small refused");
    Check(!CoopAccount_Base64Decode("", bytes, sizeof(bytes), &n), "base64: empty refused");
    Check(!CoopAccount_Base64Decode(NULL, bytes, sizeof(bytes), &n), "base64: NULL refused");

    // The 48 x 48 picture round trip.
    {
        CoopAccountProfile p;
        char text[COOP_ACCOUNT_PICTURE_B64 + 4];
        uint8_t decoded[COOP_ACCOUNT_PICTURE_BYTES];
        size_t got = 0;

        RichProfile(&p);
        Check(CoopAccount_Base64Encode(p.picture, COOP_ACCOUNT_PICTURE_BYTES, text, sizeof(text)) == COOP_ACCOUNT_PICTURE_B64,
              "base64: a picture is 9216 characters");
        Check(text[COOP_ACCOUNT_PICTURE_B64 - 1] != '=', "base64: 6912 bytes take no padding");
        Check(CoopAccount_Base64Decode(text, decoded, sizeof(decoded), &got) && (got == COOP_ACCOUNT_PICTURE_BYTES) &&
                  (memcmp(decoded, p.picture, COOP_ACCOUNT_PICTURE_BYTES) == 0),
              "base64: a picture round-trips byte for byte");
    }
}

static void BuildChecks(void) {
    CoopAccountProfile p;
    char body[COOP_ACCOUNT_BODY_MAX];
    char want[512];
    static const char kProfileHead[] = "{\"profile\":{\"name\":\"FOX-1\",\"picture\":\"";

    Check(CoopAccount_BuildLogin("Ana_01", "secret123", body, sizeof(body)) > 0 &&
              strcmp(body, "{\"username\":\"ana_01\",\"password\":\"secret123\"}") == 0,
          "login JSON: exact, username in lower case");
    Check(CoopAccount_BuildLogin("ana_01", "ab\"c\\de1", body, sizeof(body)) > 0 &&
              strcmp(body, "{\"username\":\"ana_01\",\"password\":\"ab\\\"c\\\\de1\"}") == 0,
          "login JSON: quote and backslash escaped");
    Check(CoopAccount_BuildLogin("ana_01", "secret123", body, 20) == 0, "login JSON: small buffer refused");

    SimpleProfile(&p, "ANA");
    Check(CoopAccount_BuildRegister("ana_01", "secret123", &p, body, sizeof(body)) > 0, "register JSON: written");
    snprintf(want, sizeof(want),
             "{\"username\":\"ana_01\",\"password\":\"secret123\",\"profile\":{\"name\":\"ANA\",\"picture\":\"\","
             "\"scheme\":0,\"accent\":0,\"custom\":[0,0,0],\"accent_custom\":[0,0,0],\"wingman\":0}}");
    CheckText(body, want, "register JSON: exact");

    RichProfile(&p);
    Check(CoopAccount_BuildProfile(&p, body, sizeof(body)) > 0, "profile JSON: with picture written");
    Check(strlen(body) < COOP_ACCOUNT_BODY_MAX, "profile JSON: with picture fits the body buffer");
    Check(strncmp(body, kProfileHead, strlen(kProfileHead)) == 0, "profile JSON: starts with name and picture");
    Check(strstr(body, "\",\"scheme\":8,\"accent\":9,\"custom\":[1,2,3],\"accent_custom\":[250,251,252],\"wingman\":3}}") != NULL,
          "profile JSON: the numbers at the end");
    SimpleProfile(&p, "ANA");
    Check(CoopAccount_BuildProfile(&p, body, sizeof(body)) > 0 &&
              strcmp(body, "{\"profile\":{\"name\":\"ANA\",\"picture\":\"\",\"scheme\":0,\"accent\":0,\"custom\":[0,0,0],"
                           "\"accent_custom\":[0,0,0],\"wingman\":0}}") == 0,
          "profile JSON: exact without picture");
    Check(CoopAccount_BuildDelete("secret123", body, sizeof(body)) > 0 && strcmp(body, "{\"password\":\"secret123\"}") == 0,
          "delete JSON: exact");
    Check(CoopAccount_BuildRegister("ana_01", "secret123", NULL, body, sizeof(body)) == 0, "register JSON: NULL profile refused");
}

// Copies the profile object out of a reply that has a "profile" member.
static void ProfilePart(const char* reply, char* out, size_t cap) {
    const char* at = strstr(reply, "\"profile\":");
    size_t n;

    if (cap == 0) {
        return;
    }
    out[0] = '\0';
    if (at == NULL) {
        return;
    }
    at += 10;
    n = strlen(at);
    if ((n > 0) && (at[n - 1] == '}')) {
        n--; // drop the reply's own closing brace
    }
    if (n + 1 > cap) {
        n = cap - 1;
    }
    memcpy(out, at, n);
    out[n] = '\0';
}

static void ParseChecks(void) {
    CoopAccountProfile p, out;
    char user[COOP_ACCOUNT_USER_MAX + 1];
    char token[COOP_ACCOUNT_TOKEN_MAX + 1];
    char err[COOP_ACCOUNT_STATUS_MAX];
    char json[COOP_ACCOUNT_BODY_MAX + 1024];
    char want[COOP_ACCOUNT_BODY_MAX + 2048];
    char part[COOP_ACCOUNT_BODY_MAX + 16];
    char text[128];

    SimpleProfile(&p, "ANA");
    AuthJson(json, sizeof(json), "ana_01", kToken, &p);
    Check(CoopAccount_ParseAuth(json, user, sizeof(user), token, sizeof(token), &out, err, sizeof(err)), "auth parse: a plain reply");
    CheckText(user, "ana_01", "auth parse: username");
    CheckText(token, kToken, "auth parse: token");
    CheckText(out.name, "ANA", "auth parse: name");
    Check(!out.hasPicture && (out.scheme == 0) && (out.wingman == 0), "auth parse: no picture and zero choices");

    RichProfile(&p);
    AuthJson(json, sizeof(json), "Ana_01", kToken, &p);
    Check(CoopAccount_ParseAuth(json, user, sizeof(user), token, sizeof(token), &out, err, sizeof(err)), "auth parse: with picture");
    CheckText(user, "ana_01", "auth parse: username lowered");
    Check(out.hasPicture && (memcmp(out.picture, p.picture, COOP_ACCOUNT_PICTURE_BYTES) == 0), "auth parse: picture bytes equal");
    Check((out.scheme == 8) && (out.accent == 9) && (out.wingman == 3), "auth parse: scheme, accent, wingman");
    Check((out.custom[0] == 1) && (out.custom[1] == 2) && (out.custom[2] == 3), "auth parse: custom color");
    Check((out.accentCustom[0] == 250) && (out.accentCustom[1] == 251) && (out.accentCustom[2] == 252), "auth parse: accent custom");

    // Another field order, spaces, unknown fields of every kind, and escapes in unknown strings: still read.
    ProfileJson(part, sizeof(part), &p);
    snprintf(want, sizeof(want),
             " { \"extra\" : [1, -2.5e3, true, false, null, {\"deep\":[\"x\\\"y\", \"\\u00e9\"]}], \"profile\" : %s , "
             "\"token\" : \"%s\" , \"username\" : \"ana_01\" } ",
             part, kToken);
    Check(CoopAccount_ParseAuth(want, user, sizeof(user), token, sizeof(token), &out, err, sizeof(err)),
          "auth parse: fields in any order with unknown fields");
    Check(strcmp(out.name, "FOX-1") == 0 && memcmp(out.picture, p.picture, COOP_ACCOUNT_PICTURE_BYTES) == 0, "auth parse: values still right");

    ProfileReplyJson(json, sizeof(json), "ana_01", &p);
    Check(CoopAccount_ParseProfile(json, user, sizeof(user), &out, err, sizeof(err)), "profile parse: a reply with a picture");
    CheckText(user, "ana_01", "profile parse: username");
    Check(out.hasPicture && (memcmp(out.picture, p.picture, COOP_ACCOUNT_PICTURE_BYTES) == 0), "profile parse: picture");

    // Bad replies, each with its reason.
    Check(!CoopAccount_ParseAuth("", user, sizeof(user), token, sizeof(token), &out, err, sizeof(err)), "auth parse: empty refused");
    Check(err[0] != '\0', "auth parse: empty has a reason");
    Check(!CoopAccount_ParseAuth("not json", user, sizeof(user), token, sizeof(token), &out, err, sizeof(err)), "auth parse: not JSON refused");
    Check(!CoopAccount_ParseAuth("[]", user, sizeof(user), token, sizeof(token), &out, err, sizeof(err)), "auth parse: array refused");
    snprintf(json, sizeof(json), "{\"username\":\"ana_01\",\"profile\":%s}", "{\"name\":\"ANA\",\"picture\":\"\",\"scheme\":0,\"accent\":0,\"custom\":[0,0,0],\"accent_custom\":[0,0,0],\"wingman\":0}");
    Check(!CoopAccount_ParseAuth(json, user, sizeof(user), token, sizeof(token), &out, err, sizeof(err)), "auth parse: no token refused");
    ProfileReplyJson(want, sizeof(want), "ana_01", &p);
    ProfilePart(want, part, sizeof(part));
    Check(part[0] == '{' && part[strlen(part) - 1] == '}', "profile part: the test cuts the profile object cleanly");
    snprintf(json, sizeof(json), "{\"username\":\"ana_01\",\"token\":\"%s\",\"profile\":%s}", "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcde", part);
    Check(!CoopAccount_ParseAuth(json, user, sizeof(user), token, sizeof(token), &out, err, sizeof(err)), "auth parse: 63-character token refused");
    snprintf(json, sizeof(json), "{\"username\":\"ana_01\",\"token\":\"%s\",\"profile\":%s}", kToken, part);
    Check(CoopAccount_ParseAuth(json, user, sizeof(user), token, sizeof(token), &out, err, sizeof(err)), "auth parse: rebuilt reply is fine");
    memcpy(json, want, strlen(want));
    memcpy(json + strlen(want), " x", 3);
    Check(!CoopAccount_ParseAuth(json, user, sizeof(user), token, sizeof(token), &out, err, sizeof(err)), "auth parse: text after the object refused");
    {
        // Truncated at many lengths from 1 to the end: never a crash, never accepted.
        size_t i, n = strlen(json);
        for (i = 0; i < n; i += 7) {
            char cut[COOP_ACCOUNT_BODY_MAX + 1024];
            memcpy(cut, json, i);
            cut[i] = '\0';
            Check(!CoopAccount_ParseAuth(cut, user, sizeof(user), token, sizeof(token), &out, err, sizeof(err)),
                  "auth parse: a cut reply refused");
        }
    }

    // Profile values off: every one refused.
    {
        struct {
            const char* what;
            const char* from;
            const char* to;
        } cases[] = {
            { "lower-case name", "\"name\":\"ANA\"", "\"name\":\"ana\"" },
            { "name with a bad letter", "\"name\":\"ANA\"", "\"name\":\"AN?\"" },
            { "empty name", "\"name\":\"ANA\"", "\"name\":\"\"" },
            { "name of 9 characters", "\"name\":\"ANA\"", "\"name\":\"TOOLONGNM\"" },
            { "scheme 9", "\"scheme\":8", "\"scheme\":9" },
            { "negative scheme", "\"scheme\":8", "\"scheme\":-1" },
            { "fractional scheme", "\"scheme\":8", "\"scheme\":1.5" },
            { "accent 10", "\"accent\":9", "\"accent\":10" },
            { "wingman 4", "\"wingman\":3", "\"wingman\":4" },
            { "custom 256", "\"custom\":[1,2,3]", "\"custom\":[1,2,256]" },
            { "custom 2 values", "\"custom\":[1,2,3]", "\"custom\":[1,2]" },
            { "custom negative", "\"custom\":[1,2,3]", "\"custom\":[1,-2,3]" },
            { "accent custom 4 values", "\"accent_custom\":[250,251,252]", "\"accent_custom\":[250,251,252,1]" },
            { "picture too short", "\"picture\":\"\"", "\"picture\":\"TWFu\"" },
            { "picture bad base64", "\"picture\":\"\"", "\"picture\":\"!!!!\"" },
            { "scheme as a string", "\"scheme\":8", "\"scheme\":\"8\"" },
        };
        size_t i;
        for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
            const char* at;
            bool plain = (strstr(cases[i].from, "ANA") != NULL) || (strncmp(cases[i].from, "\"picture\":\"\"", 12) == 0);
            if (plain) {
                SimpleProfile(&p, "ANA");
            } else {
                RichProfile(&p);
            }
            ProfileReplyJson(want, sizeof(want), "ana_01", &p);
            at = strstr(want, cases[i].from);
            Check(at != NULL, "profile parse: the test finds the field to break");
            if (at == NULL) {
                continue;
            }
            snprintf(json, sizeof(json), "%.*s%s%s", (int) (at - want), want, cases[i].to, at + strlen(cases[i].from));
            Check(!CoopAccount_ParseProfile(json, user, sizeof(user), &out, err, sizeof(err)), cases[i].what);
        }
        // A missing field.
        ProfileReplyJson(want, sizeof(want), "ana_01", &p);
        {
            char* at = strstr(want, ",\"wingman\":3");
            Check(at != NULL, "profile parse: the test finds wingman");
            if (at != NULL) {
                snprintf(json, sizeof(json), "%.*s}", (int) (at - want), want);
                Check(!CoopAccount_ParseProfile(json, user, sizeof(user), &out, err, sizeof(err)), "wingman missing refused");
                Check(err[0] != '\0', "wingman missing has a reason");
            }
        }
        // The 48 x 48 picture in a reply: 9216 base64 characters accepted, 9215 and 9220 refused.
        {
            char textB64[COOP_ACCOUNT_PICTURE_B64 + 8];
            uint8_t raw[COOP_ACCOUNT_PICTURE_BYTES];
            char* at;
            memset(raw, 7, sizeof(raw));
            CoopAccount_Base64Encode(raw, sizeof(raw), textB64, sizeof(textB64));
            RichProfile(&p);
            memset(p.picture, 7, sizeof(p.picture));
            ProfileReplyJson(want, sizeof(want), "ana_01", &p);
            Check(strstr(want, textB64) != NULL, "profile parse: the reply holds the 9216-character picture");
            Check(CoopAccount_ParseProfile(want, user, sizeof(user), &out, err, sizeof(err)) && out.hasPicture &&
                      (memcmp(out.picture, raw, sizeof(raw)) == 0),
                  "profile parse: 9216 picture characters accepted");
            // One character less: the picture text is cut at the end.
            at = strstr(want, textB64);
            if (at != NULL) {
                memmove(at + COOP_ACCOUNT_PICTURE_B64 - 1, at + COOP_ACCOUNT_PICTURE_B64, strlen(at + COOP_ACCOUNT_PICTURE_B64) + 1);
                Check(!CoopAccount_ParseProfile(want, user, sizeof(user), &out, err, sizeof(err)), "profile parse: a picture of 9215 characters refused");
            }
            // Four more characters: 9220.
            ProfileReplyJson(want, sizeof(want), "ana_01", &p);
            at = strstr(want, textB64);
            if (at != NULL) {
                size_t tail = strlen(at + COOP_ACCOUNT_PICTURE_B64);
                memmove(at + COOP_ACCOUNT_PICTURE_B64 + 4, at + COOP_ACCOUNT_PICTURE_B64, tail + 1);
                memcpy(at + COOP_ACCOUNT_PICTURE_B64, "AAAA", 4);
                Check(!CoopAccount_ParseProfile(want, user, sizeof(user), &out, err, sizeof(err)), "profile parse: a picture of 9220 characters refused");
            }
        }
    }

    Check(CoopAccount_ParseError("{\"error\":\"wrong username or password\"}", text, sizeof(text)) &&
              strcmp(text, "wrong username or password") == 0,
          "error parse: text");
    Check(CoopAccount_ParseError("{\"error\":\"a\\\"b\"}", text, sizeof(text)) && strcmp(text, "a\"b") == 0, "error parse: escape");
    Check(!CoopAccount_ParseError("{\"ok\":true}", text, sizeof(text)) && text[0] == '\0', "error parse: none leaves empty text");
    Check(!CoopAccount_ParseError("", text, sizeof(text)), "error parse: empty refused");
    Check(CoopAccount_ParseOk("{\"ok\":true}"), "ok parse: true");
    Check(!CoopAccount_ParseOk("{\"ok\":false}"), "ok parse: false");
    Check(!CoopAccount_ParseOk("{}"), "ok parse: missing");
    Check(!CoopAccount_ParseOk(""), "ok parse: empty");

    // A unicode escape in an unknown field, and a 64-character key: skipped, not a crash.
    {
        char key[80];
        memset(key, 'k', 70);
        key[70] = '\0';
        ProfileReplyJson(json, sizeof(json), "ana_01", &p);
        ProfilePart(json, part, sizeof(part));
        snprintf(want, sizeof(want), "{\"username\":\"ana_01\",\"%s\":\"\\ud83d\\ude00\",\"profile\":%s}", key, part);
        Check(CoopAccount_ParseProfile(want, user, sizeof(user), &out, err, sizeof(err)), "profile parse: unknown long key and escapes skipped");
    }
}

// ---- State machine ----

static void FlowChecks(void) {
    CoopAccountState st;
    CoopAccountRequest req;
    CoopAccountProfile p, rich;
    char json[COOP_ACCOUNT_BODY_MAX + 256];
    int apply;

    SimpleProfile(&p, "ANA");
    RichProfile(&rich);
    memset(&req, 0, sizeof(req));

    CoopAccount_Reset(&st);
    Check(!st.signedIn && !st.waiting && (st.pending == COOP_ACCOUNT_REQ_NONE) && (st.user[0] == '\0') && (st.token[0] == '\0'),
          "reset: idle, no user, no token");
    CheckText(st.status, "Not signed in.", "reset: status");

    // Bad input never starts a request, and says what is wrong.
    Check(!CoopAccount_BeginLogin(&st, "example.com", "ana_01", "secret123", &req), "login: bad server refused");
    CheckText(st.status, "Enter the account server address (http://... or https://...).", "login: bad server status");
    Check(!CoopAccount_BeginLogin(&st, kServer, "ab", "secret123", &req), "login: short username refused");
    CheckText(st.status, "Username: 3 to 20 letters, digits or _.", "login: short username status");
    Check(!CoopAccount_BeginLogin(&st, kServer, "ana_01", "short", &req), "login: short password refused");
    CheckText(st.status, "Password: 8 to 64 characters.", "login: short password status");
    Check(!st.waiting, "login: refused attempts do not wait");

    // Sign in.
    Check(CoopAccount_BeginLogin(&st, "  HTTP://127.0.0.1:36101/ ", "Ana_01", "secret123", &req), "login: starts");
    Check(st.waiting && (st.pending == COOP_ACCOUNT_REQ_LOGIN), "login: waiting on a login");
    CheckText(req.method, "POST", "login: method");
    CheckText(req.url, "http://127.0.0.1:36101/v1/login", "login: URL");
    CheckText(req.token, "", "login: no token");
    CheckText(req.body, "{\"username\":\"ana_01\",\"password\":\"secret123\"}", "login: body");
    CheckText(st.status, "Signing in...", "login: status while waiting");
    Check(!CoopAccount_BeginLogin(&st, kServer, "ana_01", "secret123", &req), "login: a second start while waiting refused");
    CheckText(st.status, "Signing in...", "login: the status stays while waiting");

    AuthJson(json, sizeof(json), "ana_01", kToken, &p);
    apply = CoopAccount_HandleReply(&st, 200, json, "");
    Check(apply == COOP_ACCOUNT_APPLY_PROFILE, "login 200: apply the profile");
    Check(st.signedIn && !st.waiting && (st.pending == COOP_ACCOUNT_REQ_NONE), "login 200: signed in, not waiting");
    CheckText(st.user, "ana_01", "login 200: user");
    CheckText(st.token, kToken, "login 200: token");
    CheckText(st.profile.name, "ANA", "login 200: profile name");
    CheckText(st.status, "Signed in as ana_01.", "login 200: status");
    {
        int a2 = CoopAccount_HandleReply(&st, 200, json, "");
        Check(a2 == COOP_ACCOUNT_APPLY_NONE, "reply with nothing waiting: ignored");
        Check(st.signedIn, "reply with nothing waiting: still signed in");
    }
    Check(!CoopAccount_BeginLogin(&st, kServer, "ana_01", "secret123", &req), "login while signed in: refused");
    CheckText(st.status, "You are already signed in.", "login while signed in: status");
    Check(!CoopAccount_BeginRegister(&st, kServer, "bob_02", "secret123", &p, &req), "register while signed in: refused");
    CheckText(st.status, "You are already signed in.", "register while signed in: status");

    // Sign out on the server side to go on with the signed-out flows.
    Check(CoopAccount_BeginLogout(&st, kServer, &req), "prep: logout starts");
    apply = CoopAccount_HandleReply(&st, 200, "{\"ok\":true}", "");
    Check(apply == COOP_ACCOUNT_APPLY_SIGNED_OUT && !st.signedIn, "prep: signed out");

    // Wrong password, the rate limit, a taken name, closed sign-ups, a refusal, a server fault, no answer.
    Check(CoopAccount_BeginLogin(&st, kServer, "ana_01", "wrongpass1", &req), "login again: starts");
    apply = CoopAccount_HandleReply(&st, 401, "{\"error\":\"wrong username or password\"}", "");
    Check(apply == COOP_ACCOUNT_APPLY_NONE && !st.signedIn, "login 401: no apply");
    CheckText(st.status, "Wrong username or password.", "login 401: status");

    Check(CoopAccount_BeginLogin(&st, kServer, "ana_01", "wrongpass1", &req), "login again: starts (2)");
    apply = CoopAccount_HandleReply(&st, 429, "{\"error\":\"too many tries\"}", "");
    Check(apply == COOP_ACCOUNT_APPLY_NONE, "login 429: no apply");
    CheckText(st.status, "Too many tries. Wait a minute and try again.", "login 429: status");

    Check(CoopAccount_BeginRegister(&st, kServer, "ana_01", "secret123", &p, &req), "register: starts");
    CheckText(req.method, "POST", "register: method");
    CheckText(req.url, "http://127.0.0.1:36101/v1/register", "register: URL");
    CheckText(st.status, "Creating account...", "register: status while waiting");
    apply = CoopAccount_HandleReply(&st, 409, "{\"error\":\"that username is taken\"}", "");
    Check(apply == COOP_ACCOUNT_APPLY_NONE && !st.signedIn, "register 409: no apply");
    CheckText(st.status, "That username is taken.", "register 409: status");

    Check(CoopAccount_BeginRegister(&st, kServer, "bob_02", "secret123", &p, &req), "register: starts (2)");
    apply = CoopAccount_HandleReply(&st, 403, "{\"error\":\"new sign-ups are closed\"}", "");
    Check(apply == COOP_ACCOUNT_APPLY_NONE, "register 403: no apply");
    CheckText(st.status, "The account server does not take new sign-ups.", "register 403: status");

    Check(CoopAccount_BeginRegister(&st, kServer, "bob_02", "secret123", &p, &req), "register: starts (3)");
    apply = CoopAccount_HandleReply(&st, 400, "{\"error\":\"profile name must be 1 to 8 characters: A-Z, 0-9, space and - . ! :\"}", "");
    Check(apply == COOP_ACCOUNT_APPLY_NONE, "register 400: no apply");
    CheckText(st.status, "The account server refused that: profile name must be 1 to 8 characters: A-Z, 0-9, space and - . ! :.",
              "register 400: status with the server's reason");
    Check(CoopAccount_BeginRegister(&st, kServer, "bob_02", "secret123", &p, &req), "register: starts (4)");
    Check(CoopAccount_BeginLogin(&st, kServer, "ana_01", "secret123", &req) == 0, "begin while waiting: refused");
    apply = CoopAccount_HandleReply(&st, 400, "not even json", "");
    CheckText(st.status, "The account server refused that: bad request.", "400 without an error text: generic reason");
    (void) apply;

    Check(CoopAccount_BeginLogin(&st, kServer, "ana_01", "secret123", &req), "login: starts (3)");
    apply = CoopAccount_HandleReply(&st, 500, "{\"error\":\"database is busy\"}", "");
    Check(apply == COOP_ACCOUNT_APPLY_NONE, "login 500: no apply");
    CheckText(st.status, "The account server had a problem (500). Try again.", "login 500: status");

    // A redirect (for example http:// typed for a server that sends it to https://) is not followed.
    Check(CoopAccount_BeginLogin(&st, kServer, "ana_01", "secret123", &req), "login: starts (3b)");
    apply = CoopAccount_HandleReply(&st, 302, "", "");
    Check(apply == COOP_ACCOUNT_APPLY_NONE && !st.signedIn, "login 302: no apply");
    CheckText(st.status, "The account server sent a redirect. Use its https:// address.", "login 302: status");

    Check(CoopAccount_BeginLogin(&st, kServer, "ana_01", "secret123", &req), "login: starts (4)");
    apply = CoopAccount_HandleReply(&st, 0, "", "Could not resolve host: accounts.example.com");
    Check(apply == COOP_ACCOUNT_APPLY_NONE && !st.waiting, "login 0: no apply");
    CheckText(st.status, "Could not reach the account server: Could not resolve host: accounts.example.com.", "login 0: status");
    Check(CoopAccount_BeginLogin(&st, kServer, "ana_01", "secret123", &req), "login: starts (5)");
    apply = CoopAccount_HandleReply(&st, 0, "", "");
    Check(apply == COOP_ACCOUNT_APPLY_NONE, "login 0 without a reason: no apply");
    CheckText(st.status, "Could not reach the account server: no answer.", "login 0 without a reason: status");

    // A long reason is cut at 100 characters; the one line account_http.cpp sends for a refused certificate fits.
    Check(CoopAccount_BeginLogin(&st, kServer, "ana_01", "secret123", &req), "login: starts (5b)");
    apply = CoopAccount_HandleReply(&st, 0, "", "0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789 X");
    Check(apply == COOP_ACCOUNT_APPLY_NONE, "login 0 with a long reason: no apply");
    CheckText(st.status, "Could not reach the account server: 0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789.", "login 0 with a long reason: cut at 100");
    Check(CoopAccount_BeginLogin(&st, kServer, "ana_01", "secret123", &req), "login: starts (5c)");
    apply = CoopAccount_HandleReply(&st, 0, "", "certificate check failed: wrong name, expired, not trusted or revoked");
    Check(apply == COOP_ACCOUNT_APPLY_NONE, "login 0 with a certificate reason: no apply");
    CheckText(st.status, "Could not reach the account server: certificate check failed: wrong name, expired, not trusted or revoked.", "login 0 with a certificate reason: status");

    // A reply the game cannot read.
    Check(CoopAccount_BeginLogin(&st, kServer, "ana_01", "secret123", &req), "login: starts (6)");
    apply = CoopAccount_HandleReply(&st, 200, "{\"username\":\"ana_01\"}", "");
    Check(apply == COOP_ACCOUNT_APPLY_NONE && !st.signedIn && !st.waiting, "login 200 with a broken reply: no apply, idle");
    Check(strncmp(st.status, "The account server sent a reply the game cannot read: ", 54) == 0, "login 200 with a broken reply: status");

    // Register with a full profile, then push a changed one.
    Check(CoopAccount_BeginRegister(&st, kServer, "ana_01", "secret123", &rich, &req), "register rich: starts");
    Check(strstr(req.body, "\"picture\":\"") != NULL && strstr(req.body, "\"wingman\":3}") != NULL, "register rich: body holds picture and wingman");
    AuthJson(json, sizeof(json), "ana_01", kToken, &rich);
    apply = CoopAccount_HandleReply(&st, 201, json, "");
    Check(apply == COOP_ACCOUNT_APPLY_PROFILE && st.signedIn, "register 201: apply the profile");
    Check(st.profile.hasPicture && (memcmp(st.profile.picture, rich.picture, COOP_ACCOUNT_PICTURE_BYTES) == 0), "register 201: picture in the state");
    CheckText(st.status, "Signed in as ana_01.", "register 201: status");

    SimpleProfile(&p, "");
    Check(!CoopAccount_BeginPush(&st, kServer, &p, &req), "push: no name refused");
    CheckText(st.status, "Type your name first.", "push: no name status");

    SimpleProfile(&p, "FOX-1");
    p.scheme = 2;
    p.wingman = 1;
    Check(CoopAccount_BeginPush(&st, kServer, &p, &req), "push: starts");
    Check(st.waiting && (st.pending == COOP_ACCOUNT_REQ_PUSH), "push: waiting on a push");
    CheckText(req.method, "PUT", "push: method");
    CheckText(req.url, "http://127.0.0.1:36101/v1/profile", "push: URL");
    CheckText(req.token, kToken, "push: token from the sign-in");
    Check(strncmp(req.body, "{\"profile\":{\"name\":\"FOX-1\",", 24) == 0, "push: body holds the profile");
    CheckText(st.status, "Saving profile...", "push: status while waiting");
    ProfileReplyJson(json, sizeof(json), "ana_01", &p);
    apply = CoopAccount_HandleReply(&st, 200, json, "");
    Check(apply == COOP_ACCOUNT_APPLY_NONE && st.signedIn, "push 200: stays signed in, nothing to apply");
    CheckText(st.status, "Profile saved to account.", "push 200: status");
    Check(strcmp(st.profile.name, "FOX-1") == 0 && (st.profile.scheme == 2) && (st.profile.wingman == 1), "push 200: state profile follows");

    Check(CoopAccount_BeginPush(&st, kServer, &p, &req), "push: starts (2)");
    apply = CoopAccount_HandleReply(&st, 301, "", "");
    Check(apply == COOP_ACCOUNT_APPLY_NONE && st.signedIn, "push 301: stays signed in");
    CheckText(st.status, "The account server sent a redirect. Use its https:// address.", "push 301: status");

    Check(CoopAccount_BeginPush(&st, kServer, &p, &req), "push: starts (3)");
    apply = CoopAccount_HandleReply(&st, 401, "{\"error\":\"not signed in\"}", "");
    Check(apply == COOP_ACCOUNT_APPLY_SIGNED_OUT && !st.signedIn && (st.token[0] == '\0') && (st.user[0] == '\0'),
          "push 401: signed out and the token cleared");
    CheckText(st.status, "Your sign-in has ended. Sign in again.", "push 401: status");
    Check(!CoopAccount_BeginPush(&st, kServer, &p, &req), "push while signed out: refused");
    CheckText(st.status, "Sign in first.", "push while signed out: status");
    Check(!CoopAccount_BeginLogout(&st, kServer, &req), "logout while signed out: refused");

    // Restore from a saved token.
    Check(!CoopAccount_BeginRestore(&st, kServer, "short", &req), "restore: a bad token refused");
    Check(CoopAccount_BeginRestore(&st, kServer, kToken2, &req), "restore: starts");
    Check(st.waiting && (st.pending == COOP_ACCOUNT_REQ_RESTORE) && !st.signedIn, "restore: waiting, not yet signed in");
    CheckText(req.method, "GET", "restore: method");
    CheckText(req.url, "http://127.0.0.1:36101/v1/profile", "restore: URL");
    CheckText(req.token, kToken2, "restore: the saved token");
    CheckText(req.body, "", "restore: no body");
    CheckText(st.status, "Checking saved sign-in...", "restore: status while waiting");
    apply = CoopAccount_HandleReply(&st, 308, "", "");
    Check(apply == COOP_ACCOUNT_APPLY_NONE && !st.signedIn && !st.waiting, "restore 308: nothing applied, idle");
    CheckText(st.status, "The account server sent a redirect. Use its https:// address.", "restore 308: status");
    Check(CoopAccount_BeginRestore(&st, kServer, kToken2, &req), "restore: starts again");
    ProfileReplyJson(json, sizeof(json), "ana_01", &p);
    apply = CoopAccount_HandleReply(&st, 200, json, "");
    Check(apply == COOP_ACCOUNT_APPLY_PROFILE && st.signedIn, "restore 200: apply the profile");
    CheckText(st.user, "ana_01", "restore 200: user");
    CheckText(st.token, kToken2, "restore 200: the token stays");
    CheckText(st.profile.name, "FOX-1", "restore 200: profile");
    CheckText(st.status, "Signed in as ana_01.", "restore 200: status");
    Check(!CoopAccount_BeginRestore(&st, kServer, kToken2, &req), "restore while signed in: refused");

    // Logout with the server answering, and again when it cannot be reached.
    Check(CoopAccount_BeginLogout(&st, kServer, &req), "logout: starts");
    Check(st.waiting && (st.pending == COOP_ACCOUNT_REQ_LOGOUT), "logout: waiting on a logout");
    CheckText(req.method, "POST", "logout: method");
    CheckText(req.url, "http://127.0.0.1:36101/v1/logout", "logout: URL");
    CheckText(req.token, kToken2, "logout: token");
    CheckText(req.body, "", "logout: no body");
    CheckText(st.status, "Signing out...", "logout: status while waiting");
    apply = CoopAccount_HandleReply(&st, 200, "{\"ok\":true}", "");
    Check(apply == COOP_ACCOUNT_APPLY_SIGNED_OUT && !st.signedIn && (st.token[0] == '\0') && (st.user[0] == '\0'), "logout 200: signed out");
    CheckText(st.status, "Signed out.", "logout 200: status");

    Check(CoopAccount_BeginRestore(&st, kServer, kToken, &req), "restore after logout: starts");
    apply = CoopAccount_HandleReply(&st, 401, "{\"error\":\"not signed in\"}", "");
    Check(apply == COOP_ACCOUNT_APPLY_SIGNED_OUT && !st.signedIn && (st.token[0] == '\0'), "restore 401: signed out, token cleared");
    CheckText(st.status, "Your sign-in has ended. Sign in again.", "restore 401: status");

    Check(CoopAccount_BeginRestore(&st, kServer, kToken, &req), "restore with the server off: starts");
    apply = CoopAccount_HandleReply(&st, 0, "", "Could not connect to server");
    Check(apply == COOP_ACCOUNT_APPLY_NONE && !st.signedIn && !st.waiting, "restore 0: nothing applied, idle");
    CheckText(st.token, kToken, "restore 0: the saved token stays in the state");
    Check(strstr(st.status, "Could not reach the account server") != NULL, "restore 0: status says the server was not reached");
    Check(CoopAccount_BeginRestore(&st, kServer, kToken, &req), "restore again after a missed try: starts");
    CheckText(st.status, "Checking saved sign-in...", "restore again: status");

    // A logout with no answer still signs out on this computer.
    Check(CoopAccount_BeginLogin(&st, kServer, "ana_01", "secret123", &req) == 0, "login while restoring: refused");
    apply = CoopAccount_HandleReply(&st, 200, "{\"username\":\"ana_01\",\"token\":\"" , "");
    Check(apply == COOP_ACCOUNT_APPLY_NONE, "broken restore reply: nothing applied");
    Check(CoopAccount_BeginRestore(&st, kServer, kToken2, &req), "restore with a good token: starts");
    ProfileReplyJson(json, sizeof(json), "ana_01", &p);
    apply = CoopAccount_HandleReply(&st, 200, json, "");
    Check(apply == COOP_ACCOUNT_APPLY_PROFILE && st.signedIn, "restore (2): signed in");
    Check(CoopAccount_BeginLogout(&st, kServer, &req), "logout with no answer: starts");
    apply = CoopAccount_HandleReply(&st, 0, "", "Could not connect to server");
    Check(apply == COOP_ACCOUNT_APPLY_SIGNED_OUT && !st.signedIn && (st.token[0] == '\0'), "logout 0: signed out on this computer");
    CheckText(st.status, "Signed out.", "logout 0: status");

    // A logout the server answers with 401: signed out all the same.
    ProfileReplyJson(json, sizeof(json), "ana_01", &p);
    Check(CoopAccount_BeginLogin(&st, kServer, "ana_01", "secret123", &req), "login for the last logout: starts");
    AuthJson(json, sizeof(json), "ana_01", kToken2, &p);
    apply = CoopAccount_HandleReply(&st, 200, json, "");
    Check(apply == COOP_ACCOUNT_APPLY_PROFILE && st.signedIn, "login for the last logout: signed in");
    Check(CoopAccount_BeginLogout(&st, kServer, &req), "logout already ended: starts");
    apply = CoopAccount_HandleReply(&st, 401, "{\"error\":\"not signed in\"}", "");
    Check(apply == COOP_ACCOUNT_APPLY_SIGNED_OUT && !st.signedIn && (st.token[0] == '\0'), "logout 401: signed out");
    CheckText(st.status, "Signed out. The sign-in had already ended.", "logout 401: status");

    // The HTTP layer could not start the request.
    Check(CoopAccount_BeginLogin(&st, kServer, "ana_01", "secret123", &req), "login for Fail: starts");
    CoopAccount_Fail(&st, "Could not start the account request.");
    Check(!st.waiting && (st.pending == COOP_ACCOUNT_REQ_NONE), "Fail: idle again");
    CheckText(st.status, "Could not start the account request.", "Fail: status");
    CoopAccount_Fail(&st, "");
    CheckText(st.status, "Could not start the account request.", "Fail without words: generic status");
    Check(CoopAccount_BeginLogin(&st, kServer, "ana_01", "secret123", &req), "login after Fail: starts");
    apply = CoopAccount_HandleReply(&st, 200, "{\"username\":\"ana_01\",\"token\":\"" , "");
    Check(apply == COOP_ACCOUNT_APPLY_NONE && !st.waiting, "broken login reply: idle again");
}

int main(void) {
    RuleChecks();
    ProfileRuleChecks();
    Base64Checks();
    BuildChecks();
    ParseChecks();
    FlowChecks();
    printf("%s %d checks, %d failed\n", (sFails == 0) ? "PASS" : "FAIL", sChecks, sFails);
    return (sFails == 0) ? 0 : 1;
}
