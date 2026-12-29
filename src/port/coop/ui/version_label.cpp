#include "version_label.h"

#include <imgui.h>

#include "port/coop/session/identity_game.h"
#include "version_text.h"

// Where `label` starts at the right end of the bar, false when it does not fit after the menus.
static bool LabelFits(const char* label, float* x) {
    *x = ImGui::GetWindowWidth() - ImGui::CalcTextSize(label).x - ImGui::GetStyle().ItemSpacing.x;
    return *x >= ImGui::GetCursorPosX();
}

void CoopUi_DrawVersionLabel(void) {
    char label[64];
    float x;
    const char* buildId = CoopIdentity_BuildId();
    const char* releaseTag = CoopIdentity_ReleaseTag();

    // The full label, or the short one when the bar is narrow: a dirty build keeps "-dirty", and a release build shows
    // its compact version (v0.1.0-a1) instead of the commit.
    CoopUi_VersionLabelText(buildId, releaseTag, false, label, sizeof(label));
    if (!LabelFits(label, &x) &&
        !(CoopUi_VersionLabelText(buildId, releaseTag, true, label, sizeof(label)) && LabelFits(label, &x))) {
        return;
    }
    ImGui::SetCursorPosX(x);
    ImGui::TextDisabled("%s", label);
}
