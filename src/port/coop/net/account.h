#ifndef COOP_NET_ACCOUNT_H
#define COOP_NET_ACCOUNT_H

// Open Net player accounts, the pure rules (account.c): what a server address, username, password and profile look
// like, the JSON of each request and reply, and the sign-in state machine. The HTTP side is account_http.h (libcurl's
// multi interface on the menu's own thread, no blocking wait; tests feed the replies by hand). Nothing here is in the
// game state or the state hash: an account only fills in the same profile a player types by hand (lobby name,
// picture, ship colors, preferred wingman). See docs/coop/DESIGN.md and tools/coop/accounts_server.py.
//
// Requests and replies (JSON over HTTP, server tools/coop/accounts_server.py):
//   POST   /v1/register  {"username","password","profile"}  -> 201 {"username","token","profile"}
//   POST   /v1/login     {"username","password"}            -> 200 {"username","token","profile"}
//   GET    /v1/profile   (Bearer token)                     -> 200 {"username","profile"}
//   PUT    /v1/profile   (Bearer token) {"profile"}         -> 200 {"username","profile"}
//   POST   /v1/logout    (Bearer token)                     -> 200 {"ok":true}
//   DELETE /v1/account   (Bearer token) {"password"}        -> 200 {"ok":true}
// Errors: HTTP 400, 401, 403, 404, 405, 409, 411, 413, 429 or 500 with {"error":"..."}.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "port/coop/game/names.h"

#ifdef __cplusplus
extern "C" {
#endif

#define COOP_ACCOUNT_URL_MAX 160            // http(s)://host[:port][/path], without the trailing slash
#define COOP_ACCOUNT_USER_MIN 3
#define COOP_ACCOUNT_USER_MAX 20            // letters, digits and _ (sent and kept in lower case)
#define COOP_ACCOUNT_PASS_MIN 8
#define COOP_ACCOUNT_PASS_MAX 64            // printable ASCII characters
#define COOP_ACCOUNT_TOKEN_MAX 64           // 64 lower-case hex characters
#define COOP_ACCOUNT_NAME_MAX COOP_NAME_MAX // the lobby name rules: at most 8 characters from COOP_NAME_CHARS
#define COOP_ACCOUNT_PICTURE_SIZE 48        // the 48 x 48 RGB picture the lobby sends (avatar.h COOP_AVATAR_BYTES)
#define COOP_ACCOUNT_PICTURE_BYTES (COOP_ACCOUNT_PICTURE_SIZE * COOP_ACCOUNT_PICTURE_SIZE * 3)
#define COOP_ACCOUNT_PICTURE_B64 (((COOP_ACCOUNT_PICTURE_BYTES + 2) / 3) * 4) // 9216 characters
#define COOP_ACCOUNT_BODY_MAX 10240         // enough for a profile with a picture (about 9,330 bytes of JSON)
#define COOP_ACCOUNT_STATUS_MAX 160

// The choices a profile holds, as in ship_color.h and session.h: scheme 0 to 8, accent 0 to 9, wingman 0 (none) or 1
// (Falco) to 3 (Peppy).
#define COOP_ACCOUNT_SCHEME_COUNT 9
#define COOP_ACCOUNT_ACCENT_COUNT 10
#define COOP_ACCOUNT_WINGMAN_MAX 3

typedef struct {
    char name[COOP_ACCOUNT_NAME_MAX + 1]; // cleaned with the lobby name rules (upper case)
    bool hasPicture;
    uint8_t picture[COOP_ACCOUNT_PICTURE_BYTES];
    uint8_t scheme;
    uint8_t accent;
    uint8_t custom[3];
    uint8_t accentCustom[3];
    uint8_t wingman;
} CoopAccountProfile;

typedef enum {
    COOP_ACCOUNT_REQ_NONE = 0,
    COOP_ACCOUNT_REQ_LOGIN,    // POST /v1/login
    COOP_ACCOUNT_REQ_REGISTER, // POST /v1/register
    COOP_ACCOUNT_REQ_RESTORE,  // GET /v1/profile with the saved token
    COOP_ACCOUNT_REQ_PUSH,     // PUT /v1/profile
    COOP_ACCOUNT_REQ_LOGOUT    // POST /v1/logout
} CoopAccountRequestKind;

// One request ready for the HTTP layer.
typedef struct {
    CoopAccountRequestKind kind;
    char method[8];
    char url[COOP_ACCOUNT_URL_MAX + 40];
    char token[COOP_ACCOUNT_TOKEN_MAX + 1]; // "" when the request carries no token
    char body[COOP_ACCOUNT_BODY_MAX];       // "" when the request has no body
} CoopAccountRequest;

// The Account box's state.
typedef struct {
    bool signedIn;
    bool waiting;               // a request is in flight (waiting for CoopAccount_HandleReply)
    CoopAccountRequestKind pending;
    char user[COOP_ACCOUNT_USER_MAX + 1]; // the signed-in username (lower case)
    char token[COOP_ACCOUNT_TOKEN_MAX + 1];
    char status[COOP_ACCOUNT_STATUS_MAX]; // the line the box shows
    CoopAccountProfile profile;           // the profile that came with sign-in, restore or push
} CoopAccountState;

// What the caller must do after CoopAccount_HandleReply, as bits:
#define COOP_ACCOUNT_APPLY_NONE 0
#define COOP_ACCOUNT_APPLY_PROFILE 1    // a profile arrived: put it into the game, save the token and username
#define COOP_ACCOUNT_APPLY_SIGNED_OUT 2 // forget the saved token

// ---- Checks and helpers ----
// The server address, cleaned (lower-case scheme and host, spaces at the ends and trailing slashes dropped); false
// when it is not http:// or https:// with a host and no spaces or control characters.
bool CoopAccount_CleanServer(const char* text, char* out, size_t cap);
bool CoopAccount_ValidUsername(const char* username); // 3 to 20 letters, digits, _
bool CoopAccount_ValidPassword(const char* password); // 8 to 64 printable ASCII characters
bool CoopAccount_ValidToken(const char* token);       // 64 lower-case hex characters
void CoopAccount_LowerUser(const char* in, char* out, size_t cap); // username in lower case
void CoopAccount_CleanName(const char* in, char* out);             // the lobby rules (COOP_NAME_CHARS, upper case, 8 max)
void CoopAccount_EmptyProfile(CoopAccountProfile* profile);        // no name, no picture, colors 0, wingman 0
// True when the profile can go to the server; needName also asks for a name (to register or to push).
bool CoopAccount_ValidProfile(const CoopAccountProfile* profile, bool needName, char* err, size_t errCap);

// ---- Base64 and JSON ----
size_t CoopAccount_Base64Encode(const uint8_t* data, size_t len, char* out, size_t cap); // 0 when cap is too small
bool CoopAccount_Base64Decode(const char* text, uint8_t* out, size_t cap, size_t* lenOut);
size_t CoopAccount_BuildRegister(const char* username, const char* password, const CoopAccountProfile* profile,
                                 char* out, size_t cap);
size_t CoopAccount_BuildLogin(const char* username, const char* password, char* out, size_t cap);
size_t CoopAccount_BuildProfile(const CoopAccountProfile* profile, char* out, size_t cap);
size_t CoopAccount_BuildDelete(const char* password, char* out, size_t cap);
// Replies. False with a short reason in err when the JSON is wrong or a field is off.
bool CoopAccount_ParseAuth(const char* json, char* userOut, size_t userCap, char* tokenOut, size_t tokenCap,
                           CoopAccountProfile* profileOut, char* err, size_t errCap);
bool CoopAccount_ParseProfile(const char* json, char* userOut, size_t userCap, CoopAccountProfile* profileOut,
                              char* err, size_t errCap);
bool CoopAccount_ParseError(const char* json, char* out, size_t cap); // the "error" text; "" when there is none
bool CoopAccount_ParseOk(const char* json);

// ---- State machine ----
void CoopAccount_Reset(CoopAccountState* state);
// Begin* fill request and set waiting; false (status says why) on bad input, while a request is in flight, or when
// the account is not signed in but must be. server is the address the player typed (cleaned into the URL).
bool CoopAccount_BeginLogin(CoopAccountState* state, const char* server, const char* username, const char* password,
                            CoopAccountRequest* request);
bool CoopAccount_BeginRegister(CoopAccountState* state, const char* server, const char* username, const char* password,
                               const CoopAccountProfile* profile, CoopAccountRequest* request);
bool CoopAccount_BeginRestore(CoopAccountState* state, const char* server, const char* token, CoopAccountRequest* request);
bool CoopAccount_BeginPush(CoopAccountState* state, const char* server, const CoopAccountProfile* profile,
                           CoopAccountRequest* request);
bool CoopAccount_BeginLogout(CoopAccountState* state, const char* server, CoopAccountRequest* request);
// A request could not be handed to the HTTP layer: back to idle, with why in status.
void CoopAccount_Fail(CoopAccountState* state, const char* why);
// A reply came back: status is the HTTP status code, or 0 for no answer (transportError says why). Returns the
// COOP_ACCOUNT_APPLY_* bits and sets state->status; state->profile holds the reply's profile when APPLY_PROFILE is set.
int CoopAccount_HandleReply(CoopAccountState* state, int status, const char* body, const char* transportError);

#ifdef __cplusplus
}
#endif

#endif
