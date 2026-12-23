// HTTP side of Open Net accounts (account_http.h): libcurl's multi interface, one request at a time, no threads.
#include "port/coop/net/account_http.h"

#include <cstdio>
#include <cstring>
#include <string>

#if defined(COOP_ACCOUNT_HTTP) && COOP_ACCOUNT_HTTP

#include <curl/curl.h>

namespace {

const char* const kUserAgent = "Starship-CoOp-Account/1";

// One request. Static: the menu has one Account box, and libcurl's callbacks need a fixed address.
struct Request {
    CURLM* multi;
    CURL* easy;
    curl_slist* headers;
    std::string body;  // the request body, kept alive until libcurl is done with it
    std::string reply; // the reply body, up to COOP_ACCOUNT_REPLY_MAX - 1 bytes
    char errorBuffer[CURL_ERROR_SIZE];
    bool running;
    bool overflow; // the reply did not fit in COOP_ACCOUNT_REPLY_MAX - 1 bytes
    bool curlReady;
};

Request sRequest = { nullptr, nullptr, nullptr, std::string(), std::string(), { 0 }, false, false, false };

// Writes zeroes over text before clearing it: it can hold a password, a token or a picture.
void Wipe(std::string& text) {
    volatile char* data = text.empty() ? nullptr : &text[0];
    for (size_t i = 0; i < text.size(); i++) {
        data[i] = 0;
    }
    text.clear();
}

void Cleanup() {
    if (sRequest.easy != nullptr) {
        if (sRequest.multi != nullptr) {
            curl_multi_remove_handle(sRequest.multi, sRequest.easy);
        }
        curl_easy_cleanup(sRequest.easy);
        sRequest.easy = nullptr;
    }
    if (sRequest.multi != nullptr) {
        curl_multi_cleanup(sRequest.multi);
        sRequest.multi = nullptr;
    }
    if (sRequest.headers != nullptr) {
        curl_slist_free_all(sRequest.headers);
        sRequest.headers = nullptr;
    }
    Wipe(sRequest.body);
    Wipe(sRequest.reply);
    sRequest.errorBuffer[0] = '\0';
    sRequest.overflow = false;
    sRequest.running = false;
}

size_t OnWrite(char* data, size_t size, size_t count, void* user) {
    Request* request = static_cast<Request*>(user);
    size_t bytes = size * count;
    if (bytes == 0) {
        return 0;
    }
    if (request->reply.size() + bytes > COOP_ACCOUNT_REPLY_MAX - 1) {
        request->overflow = true;
        return 0; // stops the transfer: libcurl reports a write error
    }
    request->reply.append(data, bytes);
    return bytes;
}

bool AddHeader(const char* text) {
    curl_slist* list = curl_slist_append(sRequest.headers, text);
    if (list == nullptr) {
        return false;
    }
    sRequest.headers = list;
    return true;
}

// A refusal of the server's TLS certificate (wrong name, expired, not trusted, revoked): the Account box gets one
// short line for any of them. Schannel's own text ("schannel: next InitializeSecurityContext failed: ...") is long,
// so the box would cut it in the middle of a word. Other failures keep libcurl's text.
bool CertificateProblem(CURLcode code, const char* text) {
    if (code == CURLE_PEER_FAILED_VERIFICATION) {
        return true;
    }
    if (std::strstr(text, "schannel:") == nullptr) {
        return false;
    }
    return (std::strstr(text, "certificate") != nullptr) || (std::strstr(text, "CERT_") != nullptr) ||
           (std::strstr(text, "CRYPT_E_") != nullptr) || (std::strstr(text, "SEC_E_WRONG_PRINCIPAL") != nullptr);
}

} // namespace

bool CoopAccountHttp_Start(const char* method, const char* url, const char* token, const char* body) {
    bool hasBody, hasToken;
    if (sRequest.running) {
        return false;
    }
    if ((method == nullptr) || (url == nullptr)) {
        return false;
    }
    if (!sRequest.curlReady) {
        if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
            return false;
        }
        sRequest.curlReady = true;
    }
    Cleanup();
    sRequest.multi = curl_multi_init();
    sRequest.easy = curl_easy_init();
    if ((sRequest.multi == nullptr) || (sRequest.easy == nullptr)) {
        Cleanup();
        return false;
    }
    hasBody = (body != nullptr) && (body[0] != '\0');
    hasToken = (token != nullptr) && (token[0] != '\0');

    CURL* easy = sRequest.easy;
    curl_easy_setopt(easy, CURLOPT_URL, url);
    curl_easy_setopt(easy, CURLOPT_USERAGENT, kUserAgent);
    curl_easy_setopt(easy, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(easy, CURLOPT_FOLLOWLOCATION, 0L); // a redirect must not carry the token to another place
    curl_easy_setopt(easy, CURLOPT_CONNECTTIMEOUT_MS, (long) COOP_ACCOUNT_HTTP_CONNECT_MS);
    curl_easy_setopt(easy, CURLOPT_TIMEOUT_MS, (long) COOP_ACCOUNT_HTTP_TIMEOUT_MS);
    curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, OnWrite);
    curl_easy_setopt(easy, CURLOPT_WRITEDATA, &sRequest);
    curl_easy_setopt(easy, CURLOPT_ERRORBUFFER, sRequest.errorBuffer);
    curl_easy_setopt(easy, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(easy, CURLOPT_SSL_VERIFYHOST, 2L);
#ifdef CURLSSLOPT_REVOKE_BEST_EFFORT
    // Windows (Schannel): a revocation check that cannot be made (a private CA with no list, or an OCSP/CRL responder
    // that is down) must not stop the sign-in. A certificate known to be revoked is still refused. Other backends
    // ignore this option.
    curl_easy_setopt(easy, CURLOPT_SSL_OPTIONS, (long) CURLSSLOPT_REVOKE_BEST_EFFORT);
#endif

    if (std::strcmp(method, "GET") != 0) {
        curl_easy_setopt(easy, CURLOPT_CUSTOMREQUEST, method);
        if (hasBody) {
            sRequest.body.assign(body);
            curl_easy_setopt(easy, CURLOPT_POSTFIELDS, sRequest.body.c_str());
            curl_easy_setopt(easy, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t) sRequest.body.size());
        } else {
            curl_easy_setopt(easy, CURLOPT_POSTFIELDSIZE, 0L);
        }
    }

    bool headersOk = AddHeader("Content-Type: application/json") && AddHeader("Accept: application/json") &&
                     AddHeader("Expect:"); // no "100 Continue" round trip before a POST or PUT
    if (headersOk && hasToken) {
        std::string auth = "Authorization: Bearer ";
        auth += token;
        headersOk = AddHeader(auth.c_str());
        Wipe(auth);
    }
    if (!headersOk) {
        Cleanup();
        return false;
    }
    curl_easy_setopt(easy, CURLOPT_HTTPHEADER, sRequest.headers);
    if (curl_multi_add_handle(sRequest.multi, sRequest.easy) != CURLM_OK) {
        Cleanup();
        return false;
    }
    sRequest.running = true;
    return true;
}

bool CoopAccountHttp_Poll(int* status, char* body, size_t bodyCap, char* error, size_t errorCap) {
    int running = 0;
    int left = 0;
    CURLMsg* msg;
    CURLcode code;
    long httpStatus = 0;

    if (status != nullptr) {
        *status = 0;
    }
    if ((body != nullptr) && (bodyCap > 0)) {
        body[0] = '\0';
    }
    if ((error != nullptr) && (errorCap > 0)) {
        error[0] = '\0';
    }
    if (!sRequest.running) {
        return false;
    }
    curl_multi_perform(sRequest.multi, &running);
    msg = curl_multi_info_read(sRequest.multi, &left);
    if ((running > 0) || (msg == nullptr)) {
        return false;
    }
    code = msg->data.result;
    curl_easy_getinfo(sRequest.easy, CURLINFO_RESPONSE_CODE, &httpStatus);
    if (code == CURLE_OK) {
        if (status != nullptr) {
            *status = (int) httpStatus;
        }
        if ((body != nullptr) && (bodyCap > 0)) {
            size_t n = sRequest.reply.size();
            if (n > bodyCap - 1) {
                n = bodyCap - 1;
            }
            std::memcpy(body, sRequest.reply.data(), n);
            body[n] = '\0';
        }
    } else {
        const char* why;
        if (sRequest.overflow) {
            why = "the reply is too big";
        } else if (CertificateProblem(code, sRequest.errorBuffer)) {
            why = "certificate check failed: wrong name, expired, not trusted or revoked";
        } else if (sRequest.errorBuffer[0] != '\0') {
            why = sRequest.errorBuffer;
        } else {
            why = curl_easy_strerror(code);
        }
        if (status != nullptr) {
            *status = 0;
        }
        if ((error != nullptr) && (errorCap > 0)) {
            std::snprintf(error, errorCap, "%s", why);
        }
    }
    Cleanup();
    return true;
}

void CoopAccountHttp_Stop(void) {
    if (!sRequest.running && (sRequest.multi == nullptr) && (sRequest.easy == nullptr)) {
        Wipe(sRequest.reply);
        return;
    }
    Cleanup();
}

bool CoopAccountHttp_Busy(void) {
    return sRequest.running;
}

#else // no network library in this build

bool CoopAccountHttp_Start(const char* method, const char* url, const char* token, const char* body) {
    (void) method;
    (void) url;
    (void) token;
    (void) body;
    return false;
}

bool CoopAccountHttp_Poll(int* status, char* body, size_t bodyCap, char* error, size_t errorCap) {
    if (status != nullptr) {
        *status = 0;
    }
    if ((body != nullptr) && (bodyCap > 0)) {
        body[0] = '\0';
    }
    if ((error != nullptr) && (errorCap > 0)) {
        error[0] = '\0';
    }
    return false;
}

void CoopAccountHttp_Stop(void) {
}

bool CoopAccountHttp_Busy(void) {
    return false;
}

#endif
