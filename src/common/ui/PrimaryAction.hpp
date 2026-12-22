#pragma once
#include "Presentation3D.hpp"

namespace SeisWave::Ui {
// The main action is the only solid command. Use fixed text colours so
// contrast does not depend on the glass finish or the user's accent.
struct PrimaryActionColors {
    ImVec4 text, normal, hovered, pressed;
};
inline PrimaryActionColors primaryActionColors(Seis3D::Curvilinear::Ui::FunctionRole3D role) {
    using namespace Seis3D::Curvilinear::Ui;
    const bool light = palette3D().light;
    const auto base = functionColor3D(role);
    const auto mix = [base](float t, float target) {
        return ImVec4(base.x + (target-base.x)*t, base.y + (target-base.y)*t,
                      base.z + (target-base.z)*t, 1);
    };
    return {light ? ImVec4(1,1,1,1) : ImVec4(.025f,.063f,.103f,1), base,
            mix(.11f, light ? 0.f : 1.f), mix(light ? .24f : .12f, 0.f)};
}
inline bool primaryAction(const char *caption, Seis3D::Curvilinear::Ui::FunctionRole3D role,
                          ImVec2 size = {0, 0}) {
    const auto c = primaryActionColors(role);
    ImGui::PushStyleColor(ImGuiCol_Text, c.text);
    ImGui::PushStyleColor(ImGuiCol_Button, c.normal);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, c.hovered);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, c.pressed);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.f);
    const bool clicked = ImGui::Button(caption, size);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(4);
    return clicked;
}
} // namespace SeisWave::Ui
