#pragma once

// The identity of the running game, for the handshake. Call after the game has loaded its archives.

#include "identity.h"

#ifdef __cplusplus
extern "C" {
#endif

// The git commit this game was built from; every use of the id goes through here.
const char* CoopIdentity_BuildId(void);
// The release tag built into this game (for example "v0.1.0-coop-alpha1"), or "" for a local/test build.
const char* CoopIdentity_ReleaseTag(void);

void CoopIdentity_FromGame(CoopIdentity* out);

#ifdef __cplusplus
}
#endif
