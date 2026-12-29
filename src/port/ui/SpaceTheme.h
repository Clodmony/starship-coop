#pragma once

#include <imgui.h>

// Star Fox-inspired space theme for the F1 menu bar, its popup menus and the Co-op window.
// The menu bar stays one solid colour: tools/coop/version_test.py reads its pixels to find the build label.
namespace SpaceTheme {

inline constexpr ImVec4 DeepSpace = ImVec4(0.020f, 0.028f, 0.070f, 1.0f);
inline constexpr ImVec4 PanelNavy = ImVec4(0.045f, 0.065f, 0.145f, 1.0f);
inline constexpr ImVec4 PanelNavyLight = ImVec4(0.075f, 0.110f, 0.230f, 1.0f);
inline constexpr ImVec4 ArwingBlue = ImVec4(0.16f, 0.42f, 0.82f, 1.0f);
inline constexpr ImVec4 ArwingBlueBright = ImVec4(0.30f, 0.72f, 1.0f, 1.0f);
inline constexpr ImVec4 CorneriaGold = ImVec4(1.0f, 0.72f, 0.22f, 1.0f);
inline constexpr ImVec4 CorneriaOrange = ImVec4(0.95f, 0.42f, 0.10f, 1.0f);
inline constexpr ImVec4 Starlight = ImVec4(0.90f, 0.95f, 1.0f, 1.0f);
inline constexpr ImVec4 MutedStarlight = ImVec4(0.58f, 0.70f, 0.88f, 1.0f);
inline constexpr ImVec4 Border = ImVec4(0.20f, 0.48f, 0.90f, 0.60f);
inline constexpr ImVec4 FrameBorder = ImVec4(0.02f, 0.05f, 0.12f, 0.90f);
inline constexpr ImVec4 Button = ImVec4(0.10f, 0.24f, 0.48f, 1.0f);
inline constexpr ImVec4 ButtonHovered = ImVec4(0.16f, 0.42f, 0.82f, 1.0f);
inline constexpr ImVec4 ButtonActive = ImVec4(0.95f, 0.55f, 0.15f, 1.0f);

// Sets the ImGui colours and rounding for the F1 UI. It does not change padding or spacing, so controls stay in place.
void ApplyStyle();

// Draws the space backdrop inside the content area of a window: nebula, stars, a planet arc, corner brackets,
// a top accent line and a faint Arwing mark. It only draws behind the widgets and does not change the layout.
void DrawWindowBackdrop(ImDrawList* drawList, const ImVec2& min, const ImVec2& max, float timeSeconds);

} // namespace SpaceTheme
