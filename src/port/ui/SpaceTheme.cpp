#include "SpaceTheme.h"

#include <cmath>
#include <cstdint>

namespace {

constexpr float kPi = 3.14159265358979323846f;

float Hash01(uint32_t value) {
    value = (value ^ 61u) ^ (value >> 16);
    value *= 9u;
    value ^= value >> 4;
    value *= 0x27d4eb2du;
    value ^= value >> 15;
    return static_cast<float>(value & 0xFFFFFFu) / static_cast<float>(0x1000000u);
}

ImU32 WithAlpha(const ImVec4& color, float alpha) {
    return IM_COL32(static_cast<int>(color.x * 255.0f + 0.5f), static_cast<int>(color.y * 255.0f + 0.5f),
                    static_cast<int>(color.z * 255.0f + 0.5f), static_cast<int>(alpha * 255.0f + 0.5f));
}

void DrawArwingMark(ImDrawList* drawList, const ImVec2& center, float size) {
    // A small top-down Arwing silhouette: nose up, swept wings and twin tail fins.
    const ImVec2 nose(center.x, center.y - size);
    const ImVec2 leftWing(center.x - size * 1.15f, center.y + size * 0.35f);
    const ImVec2 leftInner(center.x - size * 0.34f, center.y + size * 0.12f);
    const ImVec2 leftTail(center.x - size * 0.48f, center.y + size * 0.88f);
    const ImVec2 tail(center.x, center.y + size * 0.56f);
    const ImVec2 rightTail(center.x + size * 0.48f, center.y + size * 0.88f);
    const ImVec2 rightInner(center.x + size * 0.34f, center.y + size * 0.12f);
    const ImVec2 rightWing(center.x + size * 1.15f, center.y + size * 0.35f);

    const ImVec2 outline[] = { nose, leftWing, leftInner, leftTail, tail, rightTail, rightInner, rightWing };
    const ImVec2 wing[] = { nose, leftWing, tail, rightWing };
    const ImVec2 leftFin[] = { leftInner, leftTail, tail };
    const ImVec2 rightFin[] = { rightInner, tail, rightTail };
    const ImU32 fill = IM_COL32(70, 150, 255, 20);
    const ImU32 line = IM_COL32(130, 205, 255, 55);
    drawList->AddConvexPolyFilled(wing, IM_ARRAYSIZE(wing), fill);
    drawList->AddConvexPolyFilled(leftFin, IM_ARRAYSIZE(leftFin), fill);
    drawList->AddConvexPolyFilled(rightFin, IM_ARRAYSIZE(rightFin), fill);
    drawList->AddPolyline(outline, IM_ARRAYSIZE(outline), line, ImDrawFlags_Closed, 1.2f);

    // Cockpit glint in Corneria gold.
    const ImVec2 cockpit[] = { ImVec2(center.x, center.y - size * 0.42f), ImVec2(center.x - size * 0.12f, center.y - size * 0.12f),
                               ImVec2(center.x, center.y + size * 0.02f), ImVec2(center.x + size * 0.12f, center.y - size * 0.12f) };
    drawList->AddConvexPolyFilled(cockpit, IM_ARRAYSIZE(cockpit), IM_COL32(255, 190, 80, 70));
}

void DrawCornerBrackets(ImDrawList* drawList, const ImVec2& min, const ImVec2& max) {
    const float inset = 6.0f;
    const float length = 14.0f;
    const ImU32 color = IM_COL32(90, 175, 255, 105);
    const float thickness = 1.4f;
    const ImVec2 a(min.x + inset, min.y + inset);
    const ImVec2 b(max.x - inset, max.y - inset);

    drawList->AddLine(a, ImVec2(a.x + length, a.y), color, thickness);
    drawList->AddLine(a, ImVec2(a.x, a.y + length), color, thickness);
    drawList->AddLine(ImVec2(b.x, a.y), ImVec2(b.x - length, a.y), color, thickness);
    drawList->AddLine(ImVec2(b.x, a.y), ImVec2(b.x, a.y + length), color, thickness);
    drawList->AddLine(ImVec2(a.x, b.y), ImVec2(a.x + length, b.y), color, thickness);
    drawList->AddLine(ImVec2(a.x, b.y), ImVec2(a.x, b.y - length), color, thickness);
    drawList->AddLine(b, ImVec2(b.x - length, b.y), color, thickness);
    drawList->AddLine(b, ImVec2(b.x, b.y - length), color, thickness);
}

} // namespace

namespace SpaceTheme {

void ApplyStyle() {
    ImGuiStyle& style = ImGui::GetStyle();

    // Keep the main F1 window square: its menu bar must stay one solid colour for the version label pixel test.
    // The Co-op window rounds its own corners in MenuWindow::Draw.
    style.WindowRounding = 0.0f;
    style.ChildRounding = 4.0f;
    style.FrameRounding = 4.0f;
    style.PopupRounding = 4.0f;
    style.ScrollbarRounding = 4.0f;
    style.GrabRounding = 4.0f;
    style.TabRounding = 4.0f;

    style.Colors[ImGuiCol_Text] = Starlight;
    style.Colors[ImGuiCol_TextDisabled] = MutedStarlight;
    style.Colors[ImGuiCol_WindowBg] = DeepSpace;
    style.Colors[ImGuiCol_ChildBg] = ImVec4(0.035f, 0.050f, 0.115f, 0.92f);
    style.Colors[ImGuiCol_PopupBg] = PanelNavy;
    style.Colors[ImGuiCol_Border] = Border;
    style.Colors[ImGuiCol_BorderShadow] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    style.Colors[ImGuiCol_FrameBg] = PanelNavyLight;
    style.Colors[ImGuiCol_FrameBgHovered] = ImVec4(0.10f, 0.20f, 0.42f, 1.0f);
    style.Colors[ImGuiCol_FrameBgActive] = ImVec4(0.14f, 0.30f, 0.58f, 1.0f);
    style.Colors[ImGuiCol_TitleBg] = PanelNavy;
    style.Colors[ImGuiCol_TitleBgActive] = ImVec4(0.06f, 0.14f, 0.32f, 1.0f);
    style.Colors[ImGuiCol_TitleBgCollapsed] = DeepSpace;
    // Solid and opaque: the version label test reads this bar as one background colour.
    style.Colors[ImGuiCol_MenuBarBg] = DeepSpace;
    style.Colors[ImGuiCol_ScrollbarBg] = ImVec4(0.02f, 0.03f, 0.07f, 0.85f);
    style.Colors[ImGuiCol_ScrollbarGrab] = ImVec4(0.12f, 0.28f, 0.55f, 1.0f);
    style.Colors[ImGuiCol_ScrollbarGrabHovered] = ArwingBlue;
    style.Colors[ImGuiCol_ScrollbarGrabActive] = CorneriaGold;
    style.Colors[ImGuiCol_CheckMark] = CorneriaGold;
    style.Colors[ImGuiCol_SliderGrab] = ImVec4(0.55f, 0.80f, 1.0f, 0.90f);
    style.Colors[ImGuiCol_SliderGrabActive] = CorneriaGold;
    style.Colors[ImGuiCol_Button] = Button;
    style.Colors[ImGuiCol_ButtonHovered] = ButtonHovered;
    style.Colors[ImGuiCol_ButtonActive] = ButtonActive;
    style.Colors[ImGuiCol_Header] = ImVec4(0.16f, 0.42f, 0.82f, 0.45f);
    style.Colors[ImGuiCol_HeaderHovered] = ImVec4(0.16f, 0.42f, 0.82f, 0.85f);
    style.Colors[ImGuiCol_HeaderActive] = ImVec4(0.95f, 0.55f, 0.15f, 0.85f);
    style.Colors[ImGuiCol_Separator] = ImVec4(0.20f, 0.48f, 0.90f, 0.45f);
    style.Colors[ImGuiCol_SeparatorHovered] = CorneriaGold;
    style.Colors[ImGuiCol_SeparatorActive] = CorneriaOrange;
    style.Colors[ImGuiCol_ResizeGrip] = ImVec4(0.20f, 0.48f, 0.90f, 0.35f);
    style.Colors[ImGuiCol_ResizeGripHovered] = ArwingBlueBright;
    style.Colors[ImGuiCol_ResizeGripActive] = CorneriaGold;
    style.Colors[ImGuiCol_Tab] = PanelNavyLight;
    style.Colors[ImGuiCol_TabHovered] = ArwingBlue;
    style.Colors[ImGuiCol_TabActive] = ImVec4(0.10f, 0.24f, 0.48f, 1.0f);
    style.Colors[ImGuiCol_TabUnfocused] = PanelNavy;
    style.Colors[ImGuiCol_TabUnfocusedActive] = PanelNavyLight;
    style.Colors[ImGuiCol_PlotLines] = ArwingBlueBright;
    style.Colors[ImGuiCol_PlotLinesHovered] = CorneriaGold;
    style.Colors[ImGuiCol_PlotHistogram] = CorneriaGold;
    style.Colors[ImGuiCol_PlotHistogramHovered] = CorneriaOrange;
    style.Colors[ImGuiCol_TableHeaderBg] = PanelNavyLight;
    style.Colors[ImGuiCol_TableBorderStrong] = ImVec4(0.20f, 0.48f, 0.90f, 0.65f);
    style.Colors[ImGuiCol_TableBorderLight] = ImVec4(0.20f, 0.48f, 0.90f, 0.30f);
    style.Colors[ImGuiCol_TableRowBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    style.Colors[ImGuiCol_TableRowBgAlt] = ImVec4(1.0f, 1.0f, 1.0f, 0.035f);
    style.Colors[ImGuiCol_TextSelectedBg] = ImVec4(0.16f, 0.42f, 0.82f, 0.45f);
    style.Colors[ImGuiCol_DragDropTarget] = CorneriaGold;
    style.Colors[ImGuiCol_NavHighlight] = CorneriaGold;
    style.Colors[ImGuiCol_NavWindowingHighlight] = ImVec4(1.0f, 0.72f, 0.22f, 0.70f);
    style.Colors[ImGuiCol_NavWindowingDimBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.55f);
    style.Colors[ImGuiCol_ModalWindowDimBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.65f);
}

void DrawWindowBackdrop(ImDrawList* drawList, const ImVec2& min, const ImVec2& max, float timeSeconds) {
    if (drawList == nullptr) {
        return;
    }
    const float width = max.x - min.x;
    const float height = max.y - min.y;
    if (width < 40.0f || height < 40.0f) {
        return;
    }

    drawList->PushClipRect(min, max, true);

    // Soft nebula clouds: Arwing blue at the top left, Corneria orange at the bottom right, a little violet between.
    drawList->AddCircleFilled(ImVec2(min.x + width * 0.12f, min.y + height * 0.16f), width * 0.58f,
                              IM_COL32(28, 74, 170, 34), 48);
    drawList->AddCircleFilled(ImVec2(min.x + width * 0.95f, min.y + height * 0.78f), width * 0.52f,
                              IM_COL32(230, 110, 30, 24), 48);
    drawList->AddCircleFilled(ImVec2(min.x + width * 0.55f, min.y + height * 0.45f), width * 0.46f,
                              IM_COL32(80, 50, 160, 16), 48);

    // A planet horizon in the bottom-right corner, with a thin atmosphere rim and an orbital ring.
    const ImVec2 planetCenter(max.x + width * 0.12f, max.y + height * 0.06f);
    const float planetRadius = width * 0.58f;
    drawList->AddCircleFilled(planetCenter, planetRadius, IM_COL32(14, 44, 78, 85), 64);
    drawList->AddCircle(planetCenter, planetRadius, IM_COL32(90, 180, 255, 100), 64, 1.5f);
    drawList->AddCircle(planetCenter, planetRadius + 4.0f, IM_COL32(255, 170, 70, 45), 64, 1.0f);
    drawList->AddCircle(planetCenter, planetRadius + 14.0f, IM_COL32(120, 200, 255, 38), 64, 1.0f);

    // Deterministic star field: each star keeps its place and twinkles on its own phase.
    constexpr int kStarCount = 128;
    for (int i = 0; i < kStarCount; ++i) {
        const uint32_t seed = static_cast<uint32_t>(i) * 7u + 1u;
        const float x = Hash01(seed);
        const float y = Hash01(seed + 1u);
        const float size = 0.55f + Hash01(seed + 2u) * 1.35f;
        const float phase = Hash01(seed + 3u) * kPi * 2.0f;
        const float speed = 0.55f + Hash01(seed + 4u) * 1.7f;
        const float twinkle = 0.55f + 0.45f * std::sin(timeSeconds * speed + phase);
        const float alpha = (0.20f + 0.46f * Hash01(seed + 5u)) * twinkle;
        const ImVec2 point(min.x + x * width, min.y + y * height);

        ImU32 color;
        if (i % 11 == 0) {
            color = IM_COL32(255, 205, 120, static_cast<int>(alpha * 255.0f + 0.5f));
        } else if (i % 5 == 0) {
            color = IM_COL32(140, 200, 255, static_cast<int>(alpha * 255.0f + 0.5f));
        } else {
            color = IM_COL32(225, 235, 255, static_cast<int>(alpha * 255.0f + 0.5f));
        }

        if (size < 1.1f) {
            drawList->AddRectFilled(ImVec2(point.x - 0.5f, point.y - 0.5f), ImVec2(point.x + 0.5f, point.y + 0.5f), color);
        } else {
            drawList->AddCircleFilled(point, size, color, 6);
            if (size > 1.65f) {
                drawList->AddLine(ImVec2(point.x - 3.0f, point.y), ImVec2(point.x + 3.0f, point.y), color, 1.0f);
                drawList->AddLine(ImVec2(point.x, point.y - 3.0f), ImVec2(point.x, point.y + 3.0f), color, 1.0f);
            }
        }
    }

    // Faint Arwing mark in the bottom-right corner, over the planet and behind the controls.
    DrawArwingMark(drawList, ImVec2(max.x - 40.0f, max.y - 40.0f), 22.0f);

    // Corner brackets and a blue-to-gold line under the title bar give the window a cockpit HUD frame.
    DrawCornerBrackets(drawList, min, max);
    drawList->AddRectFilledMultiColor(ImVec2(min.x, min.y), ImVec2(max.x, min.y + 2.0f),
                                      WithAlpha(ArwingBlue, 0.85f), WithAlpha(CorneriaGold, 0.85f),
                                      WithAlpha(CorneriaGold, 0.85f), WithAlpha(ArwingBlue, 0.85f));

    drawList->PopClipRect();
}

} // namespace SpaceTheme
