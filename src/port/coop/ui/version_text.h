#pragma once

#include <stdbool.h>
#include <stddef.h>

// The text of the version label (version_label.h) and the Co-op window's build line, apart from ImGui so
// tools/coop/version_test.py can compile it alone. The build id is a commit's first 12 characters, with "-dirty" after
// them for a build made from uncommitted changes (tools/coop/cmake/coop_build_id.cmake). A clean release build also
// carries its release tag (for example "v0.1.0-coop-alpha1") from the same header (#358).
//
// Menu bar label (the full form fits the default window of 640):
// - clean release:  "Co-op v0.1.0-a1" and the short form "v0.1.0-a1" (beta -> -b1, rc -> -rc1, final -> v1.2.3);
// - clean test:     "Co-op <8>", no short form;
// - dirty test:     "Co-op <8>-dirty", short "<8>-dirty";
// - dirty build with a release tag is not that release: it shows the dirty build id, never the release tag.
// The Co-op window shows the full tag and full build id in one line (CoopUi_VersionLine).

#ifdef __cplusplus
extern "C" {
#endif

// Writes the full or the short label for `buildId` (and optional `releaseTag`, may be NULL or "") into `out` (always
// terminated). Returns false, with `out` empty, when there is no such form.
bool CoopUi_VersionLabelText(const char* buildId, const char* releaseTag, bool shortForm, char* out, size_t size);

// Writes the clear build line for the Co-op window: "Release <tag>, build <id>" for a clean release build, or
// "Build <id> (test build, not a release)" / "Build <id> (dirty build of <tag>, not a release)" for others.
// Always terminates when size > 0.
void CoopUi_VersionLine(const char* buildId, const char* releaseTag, char* out, size_t size);

#ifdef __cplusplus
}
#endif
