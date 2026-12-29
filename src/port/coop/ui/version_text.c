#include "version_text.h"

#include <stdio.h>
#include <string.h>

#define DIRTY "-dirty"

typedef struct {
    int major;
    int minor;
    int patch;
    char stage; // '\0' for a release, otherwise 'a' (alpha), 'b' (beta) or 'r' (rc)
    int number;
} ReleaseTag;

static bool ReadNumber(const char** text, int* out) {
    int value = 0;
    int digits = 0;

    while (**text >= '0' && **text <= '9') {
        if (digits >= 6) {
            return false; // 6 digits at most, the same limit as the tools' tag checks
        }
        value = value * 10 + (**text - '0');
        (*text)++;
        digits++;
    }
    if (digits == 0) {
        return false;
    }
    *out = value;
    return true;
}

// vX.Y.Z-coop or vX.Y.Z-coop-(alpha|beta|rc)N. Release builds validate the same shape when they get their tag.
static bool ParseReleaseTag(const char* tag, ReleaseTag* out) {
    const char* p = tag;

    if (p == NULL || *p != 'v') {
        return false;
    }
    p++;
    if (!ReadNumber(&p, &out->major) || *p != '.') {
        return false;
    }
    p++;
    if (!ReadNumber(&p, &out->minor) || *p != '.') {
        return false;
    }
    p++;
    if (!ReadNumber(&p, &out->patch) || strncmp(p, "-coop", 5) != 0) {
        return false;
    }
    p += 5;
    out->stage = '\0';
    out->number = 0;
    if (*p == '\0') {
        return true;
    }
    if (*p != '-') {
        return false;
    }
    p++;
    if (strncmp(p, "alpha", 5) == 0) {
        out->stage = 'a';
        p += 5;
    } else if (strncmp(p, "beta", 4) == 0) {
        out->stage = 'b';
        p += 4;
    } else if (strncmp(p, "rc", 2) == 0) {
        out->stage = 'r';
        p += 2;
    } else {
        return false;
    }
    if (!ReadNumber(&p, &out->number)) {
        return false;
    }
    return *p == '\0';
}

// The compact version shown in the menu bar: v0.1.0, v0.1.0-a1, v0.1.0-b2 or v0.1.0-rc1.
static bool CompactReleaseTag(const char* tag, char* out, size_t size) {
    ReleaseTag parsed;
    int n;

    if (!ParseReleaseTag(tag, &parsed)) {
        return false;
    }
    if (parsed.stage == '\0') {
        n = snprintf(out, size, "v%d.%d.%d", parsed.major, parsed.minor, parsed.patch);
    } else if (parsed.stage == 'a') {
        n = snprintf(out, size, "v%d.%d.%d-a%d", parsed.major, parsed.minor, parsed.patch, parsed.number);
    } else if (parsed.stage == 'b') {
        n = snprintf(out, size, "v%d.%d.%d-b%d", parsed.major, parsed.minor, parsed.patch, parsed.number);
    } else {
        n = snprintf(out, size, "v%d.%d.%d-rc%d", parsed.major, parsed.minor, parsed.patch, parsed.number);
    }
    return n > 0 && (size_t) n < size;
}

static bool IsDirty(const char* buildId) {
    size_t length = strlen(buildId);

    return (length >= strlen(DIRTY)) && (strcmp(buildId + length - strlen(DIRTY), DIRTY) == 0);
}

bool CoopUi_VersionLabelText(const char* buildId, const char* releaseTag, bool shortForm, char* out, size_t size) {
    const char* id = (buildId != NULL) ? buildId : "";
    char version[32];

    if (size == 0) {
        return false;
    }
    out[0] = '\0';
    if (releaseTag != NULL && releaseTag[0] != '\0' && !IsDirty(id) && CompactReleaseTag(releaseTag, version, sizeof(version))) {
        snprintf(out, size, "%s%s", shortForm ? "" : "Co-op ", version);
        return true;
    }
    if (shortForm && !IsDirty(id)) {
        return false;
    }
    // The first 8 characters: with the Co-op menu in the bar, all 12 do not fit the default window of 640.
    snprintf(out, size, "%s%.8s%s", shortForm ? "" : "Co-op ", id, IsDirty(id) ? DIRTY : "");
    return true;
}

void CoopUi_VersionLine(const char* buildId, const char* releaseTag, char* out, size_t size) {
    const char* id = (buildId != NULL && buildId[0] != '\0') ? buildId : "unknown";
    ReleaseTag parsed;
    bool hasTag = (releaseTag != NULL) && (releaseTag[0] != '\0') && ParseReleaseTag(releaseTag, &parsed);

    if (size == 0) {
        return;
    }
    if (hasTag && !IsDirty(id)) {
        snprintf(out, size, "Release %s, build %s", releaseTag, id);
    } else if (hasTag) {
        snprintf(out, size, "Build %s (dirty build of %s, not a release)", id, releaseTag);
    } else {
        snprintf(out, size, "Build %s (test build, not a release)", id);
    }
}
