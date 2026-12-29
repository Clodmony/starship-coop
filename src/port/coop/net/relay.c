// Relay connection helpers, see relay.h.

#include "relay.h"

#include <string.h>

bool CoopRelay_CodeValid(const char* code) {
    int i;

    if (code == NULL || code[COOP_RELAY_CODE_LEN] != '\0') {
        return false;
    }
    for (i = 0; i < COOP_RELAY_CODE_LEN; i++) {
        char c = code[i];

        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) {
            return false;
        }
    }
    return true;
}

bool CoopRelay_NormalizeCode(const char* text, char out[COOP_RELAY_CODE_LEN + 1]) {
    int n = 0;
    const char* p;

    if (text == NULL || out == NULL) {
        return false;
    }
    for (p = text; *p != '\0'; p++) {
        unsigned char c = (unsigned char) *p;

        if (c == '-' || c == ' ' || c == '\t') {
            continue;
        }
        if (c >= 'a' && c <= 'z') {
            c = (unsigned char) (c - 'a' + 'A');
        }
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) || n >= COOP_RELAY_CODE_LEN) {
            return false;
        }
        out[n++] = (char) c;
    }
    if (n != COOP_RELAY_CODE_LEN) {
        return false;
    }
    out[n] = '\0';
    return true;
}

void CoopRelay_FormatCode(const char* code, char out[COOP_RELAY_CODE_TEXT_SIZE]) {
    if (out == NULL) {
        return;
    }
    if (!CoopRelay_CodeValid(code)) {
        out[0] = '\0';
        return;
    }
    memcpy(out, code, 4);
    out[4] = '-';
    memcpy(out + 5, code + 4, 4);
    out[COOP_RELAY_CODE_TEXT_SIZE - 1] = '\0';
}

bool CoopRelay_ParseServer(const char* text, char* host, size_t hostSize, uint16_t* port) {
    const char* start;
    const char* end;
    const char* colon = NULL;
    const char* p;
    unsigned long value = 0;
    size_t len;

    if (text == NULL || host == NULL || hostSize == 0 || port == NULL) {
        return false;
    }
    start = text;
    while (*start == ' ' || *start == '\t') {
        start++;
    }
    end = start + strlen(start);
    while (end > start && (end[-1] == ' ' || end[-1] == '\t')) {
        end--;
    }
    if (end == start) {
        return false;
    }
    for (p = start; p < end; p++) {
        if (*p == ':') {
            if (colon != NULL) {
                return false;
            }
            colon = p;
        } else if (*p == ' ' || *p == '\t') {
            return false;
        }
    }
    if (colon != NULL) {
        if (colon == start || colon + 1 == end) {
            return false;
        }
        for (p = colon + 1; p < end; p++) {
            if (*p < '0' || *p > '9') {
                return false;
            }
            value = value * 10 + (unsigned long) (*p - '0');
            if (value > 65535) {
                return false;
            }
        }
        if (value == 0) {
            return false;
        }
        *port = (uint16_t) value;
        len = (size_t) (colon - start);
    } else {
        *port = COOP_RELAY_DEFAULT_PORT;
        len = (size_t) (end - start);
    }
    if (len == 0 || len >= hostSize) {
        return false;
    }
    memcpy(host, start, len);
    host[len] = '\0';
    return true;
}

int CoopRelay_JoinResultFromWire(uint8_t reason) {
    switch (reason) {
        case 0:
            return COOP_RELAY_JOIN_ACCEPTED;
        case 1:
            return COOP_RELAY_JOIN_NO_ROOM;
        case 2:
            return COOP_RELAY_JOIN_FULL;
        case 3:
            return COOP_RELAY_JOIN_CLOSED;
        default:
            return COOP_RELAY_JOIN_PENDING;
    }
}

int CoopRelay_HostResultFromWire(uint8_t reason) {
    switch (reason) {
        case 0:
            return COOP_RELAY_HOST_REGISTERED;
        case 1:
            return COOP_RELAY_HOST_ROOM_IN_USE;
        case 2:
            return COOP_RELAY_HOST_FULL;
        case 3:
            return COOP_RELAY_HOST_BLOCKED;
        default:
            return COOP_RELAY_HOST_PENDING;
    }
}

int CoopRelay_CheckResultFromWire(uint8_t status) {
    switch (status) {
        case 0:
            return COOP_RELAY_CHECK_SERVER_UP;
        case 1:
            return COOP_RELAY_CHECK_ROOM_OPEN;
        case 2:
            return COOP_RELAY_CHECK_ROOM_NOT_FOUND;
        case 3:
            return COOP_RELAY_CHECK_ROOM_FULL;
        default:
            return COOP_RELAY_CHECK_NO_ANSWER;
    }
}
