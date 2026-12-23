#ifndef COOP_NET_ACCOUNT_HTTP_H
#define COOP_NET_ACCOUNT_HTTP_H

// The HTTP side of Open Net accounts (account_http.cpp): one small JSON request at a time with libcurl's multi
// interface on the menu's own thread - Start queues it, Poll drives it once a frame and hands back the reply when it
// is in. No blocking wait, so a slow or unreachable account server never freezes the Co-op window. Plain HTTP and
// HTTPS (certificate checked). Where the game is built without the network library (COOP_ACCOUNT_HTTP not set),
// Start says no and Poll stays false.

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// Most bytes of one reply (a profile with a picture is about 9,400 bytes of JSON).
#define COOP_ACCOUNT_REPLY_MAX 16384
// Most milliseconds a request may take from start to finish, and to connect.
#define COOP_ACCOUNT_HTTP_TIMEOUT_MS 10000
#define COOP_ACCOUNT_HTTP_CONNECT_MS 5000

// Starts one request: method "GET", "POST", "PUT" or "DELETE"; url; token ("" for none; sent as
// "Authorization: Bearer <token>"); body ("" for none; JSON). False when a request is already running or libcurl
// could not start one.
bool CoopAccountHttp_Start(const char* method, const char* url, const char* token, const char* body);
// Call once a frame. True when the running request finished: fills status (the HTTP status, or 0 when there was no
// answer, with error saying why), body (NUL-terminated, at most bodyCap - 1 bytes; "" when none) and error ("" when
// an answer came). Returns false while it is still running or when nothing is running. The request is done either way.
bool CoopAccountHttp_Poll(int* status, char* body, size_t bodyCap, char* error, size_t errorCap);
// Drops a running request and frees libcurl's handles (window closed, game exit, tests).
void CoopAccountHttp_Stop(void);
// True while a request is running.
bool CoopAccountHttp_Busy(void);

#ifdef __cplusplus
}
#endif

#endif
