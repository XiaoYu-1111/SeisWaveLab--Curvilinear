#pragma once
#include "ParameterPanel2D.hpp"
#include "PrimaryAction.hpp"
#include "ScalarLegendStrip.hpp"

namespace SeisWave::Ui {
// Reflow paired actions when the next complete caption would cross the field area.
inline void continueButtonRow2D(const char *caption) {
    const auto &style = ImGui::GetStyle();
    const float end = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    const float next = ImGui::GetItemRectMax().x + style.ItemSpacing.x;
    if (next + ImGui::CalcTextSize(caption).x + 2 * style.FramePadding.x <= end)
        ImGui::SameLine();
}
// Presentation only. The workbench owns the staged model and dispatches commands.
inline bool elasticGroupTools(int &epoch, bool &expanded, bool diagnosticsAvailable) {
    const auto label = parameterLabel2D;
    bool jump = false;
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    const float pad = 3.f;
    const float slot = (ImGui::GetContentRegionAvail().x - 2 * gap) / 3;
    const char *names[]{label("Expand", "展开"), label("Collapse", "折叠"), label("Checks", "诊断")};
    float longest = 1;
    for (auto name : names) longest = std::max(longest, ImGui::CalcTextSize(name).x);
    if (slot < longest + 2 * pad) {
        names[0] = "+";
        names[1] = "−";
        names[2] = label("Info", "诊断");
    }
    for (int i = 0; i < 3; ++i) {
        if (i) ImGui::SameLine();
        ImGui::PushID(i);
        ImGui::BeginDisabled(i == 2 && !diagnosticsAvailable);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0,0,0,0));
        ImGui::PushStyleColor(ImGuiCol_Text, i == 2 ?
            Seis3D::Curvilinear::Ui::functionColor3D(Seis3D::Curvilinear::Ui::FunctionRole3D::Model)
            : Seis3D::Curvilinear::Ui::palette3D().muted);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {pad, 0});
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.f);
        const bool pressed = ImGui::Button(names[i], {std::floor(slot), 0});
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(2);
        if (pressed) {
            if (i == 2) jump = true;
            else { ++epoch; expanded = i == 0; }
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", i == 0 ? label("Expand all groups", "展开全部分组")
                                     : i == 1 ? label("Collapse all groups", "折叠全部分组")
                                     : diagnosticsAvailable ? label("Inspect active model and mesh", "查看生效模型与网格诊断")
                                     : label("Build a model and use docked panels", "请先构建模型并开启左侧停靠面板"));
        ImGui::EndDisabled();
        ImGui::PopID();
    }
    return jump;
}

struct ElasticFooter2D {
    const ParameterSession2D &state;
    bool hasWarning() const {
        return state.error.empty() && !state.building && !state.warning.empty();
    }
    const char *primaryLabel() const {
        const auto label = parameterLabel2D;
        return state.building ? label("Cancel###ParameterCancelBuild", "取消构建###ParameterCancelBuild")
             : state.dirty ? label("Apply###ParameterApply", "应用重建###ParameterApply")
                           : label("Rebuild###ParameterApply", "重新构建###ParameterApply");
    }
    const char *undoLabel() const { return parameterLabel2D("Undo###ParameterUndo", "撤销###ParameterUndo"); }
    const char *defaultsLabel() const { return parameterLabel2D("Defaults###ParameterDefaults", "默认值###ParameterDefaults"); }
    static float buttonWidth(const char *caption) {
        return ImGui::CalcTextSize(caption, nullptr, true).x + 2 * ImGui::GetStyle().FramePadding.x + 2;
    }
    bool splitActions() const {
        return buttonWidth(primaryLabel()) + buttonWidth(undoLabel()) + buttonWidth(defaultsLabel()) +
            2 * ImGui::GetStyle().ItemSpacing.x > ImGui::GetContentRegionAvail().x;
    }
    float height() const {
        const float spacing = ImGui::GetStyle().ItemSpacing.y;
        return std::ceil(ImGui::GetTextLineHeightWithSpacing() + ImGui::GetFrameHeight() +
                         2 * spacing + 4 + (hasWarning() ? ImGui::GetTextLineHeightWithSpacing() : 0) +
                         (splitActions() ? ImGui::GetFrameHeightWithSpacing() : 0));
    }
    ParameterActions2D draw() const {
        using namespace Seis3D::Curvilinear::Ui;
        const auto label = parameterLabel2D;
        ParameterActions2D actions;
        ImGui::Separator();
        const bool replaces = state.ready && (state.running || state.paused || state.completed || state.busy);
        const char *status = state.building ? state.phaseText()
                           : !state.ready ? label("Not built", "未构建")
                           : state.dirty ? (replaces ? label("Pending · rebuild at t=0", "待应用 · 将从零重算")
                                                    : label("Pending edits", "参数待应用"))
                                         : state.phaseText();
        const auto role = !state.error.empty() ? FunctionRole3D::Danger :
                          state.building || state.dirty ? FunctionRole3D::Warning :
                          !state.running && state.paused && !state.completed ? FunctionRole3D::Model :
                          FunctionRole3D::Run;
        if (!state.error.empty()) {
            ImGui::TextColored(functionColor3D(role), "%s", label("Failed", "操作失败"));
            ImGui::SameLine();
            parameterErrorDetails2D(state, actions);
        } else {
            if (ImGui::CalcTextSize(status).x > ImGui::GetContentRegionAvail().x && !state.building && state.dirty)
                status = label("Pending edits", "参数待应用");
            ImGui::TextColored(functionColor3D(role), "%s", status);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s\n%s", state.activeText().c_str(), state.stateText());
            if (state.ready && !state.building && !state.dirty) {
                char detail[96];
                std::snprintf(detail, sizeof(detail), label("|  Active %.3g Hz", "|  生效主频 %.3g Hz"), state.frequency);
                if (ImGui::GetContentRegionAvail().x > ImGui::CalcTextSize(status).x +
                    ImGui::CalcTextSize(detail).x + ImGui::GetStyle().ItemSpacing.x) {
                    ImGui::SameLine();
                    ImGui::TextDisabled("%s", detail);
                }
            }
        }
        if (hasWarning()) {
            ImGui::TextColored(functionColor3D(FunctionRole3D::Warning), "%s", state.warning.c_str());
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", label("Check spacing and frequency in diagnostics.",
                                            "请在诊断中核对网格间距与主频。"));
        }
        const char *primary = primaryLabel(), *undo = undoLabel(), *defaults = defaultsLabel();
        const bool split = splitActions();
        const float gap = ImGui::GetStyle().ItemSpacing.x;
        const float space = ImGui::GetContentRegionAvail().x - gap;
        const float extra = std::max(0.f, space - buttonWidth(undo) - buttonWidth(defaults)
                                                - (split ? 0.f : buttonWidth(primary) + gap));
        const float primaryWidth = split ? -1.f : buttonWidth(primary) + extra * .5f;
        const float undoWidth = buttonWidth(undo) + extra * (split ? .5f : .25f);
        ImGui::BeginDisabled(state.building && state.cancellingBuild);
        const bool hit = functionButton3D(primary, state.dirty || state.building ? FunctionRole3D::Warning
                                                                               : FunctionRole3D::Model,
                                          {primaryWidth, 0});
        actions.rebuildRect = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
        if (state.building) {
            actions.cancelRect = actions.rebuildRect;
            actions.cancelBuild = hit;
        } else {
            actions.rebuild = hit;
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", label("Rebuild from t=0. Successful rebuild replaces fields and records.",
                                             "从零构建。成功后替换现有波场和接收记录。"));
        }
        ImGui::EndDisabled();
        if (!split) ImGui::SameLine();
        ImGui::BeginDisabled(state.building || !state.ready || (!state.dirty && state.error.empty()));
        actions.undo = ImGui::Button(undo, {undoWidth, 0});
        actions.undoRect = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", label("Revert edits and keep results", "撤销草稿修改，保留当前结果"));
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(state.building);
        actions.defaults = ImGui::Button(defaults, {-1, 0});
        actions.defaultsRect = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", label("Restore default parameters in draft", "将草稿恢复为默认参数"));
        ImGui::EndDisabled();
        return actions;
    }
};
// Keep the time readout stationary and avoid dark text over a saturated fill.
inline void elasticProgress2D(float fraction, const char *text) {
    using namespace Seis3D::Curvilinear::Ui;
    const auto pos = ImGui::GetCursorScreenPos();
    const float w = std::max(1.f, ImGui::GetContentRegionAvail().x);
    const float h = ImGui::GetFrameHeight();
    const auto color = functionColor3D(FunctionRole3D::Run);
    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ImVec4(color.x, color.y, color.z, .22f));
    ImGui::ProgressBar(fraction, {w, h}, "");
    ImGui::PopStyleColor();
    auto *draw = ImGui::GetWindowDrawList();
    if (fraction > 0)
        draw->AddRectFilled({pos.x, pos.y + h - 3}, {pos.x + w * std::min(fraction, 1.f), pos.y + h},
                            ImGui::GetColorU32(color));
    const ImVec2 size = ImGui::CalcTextSize(text);
    char percent[24];
    std::snprintf(percent, sizeof(percent), "%.1f%%", 100 * fraction);
    const auto *caption = size.x + 6 <= w ? text : percent;
    const float left = std::max(0.f, (w - ImGui::CalcTextSize(caption).x) * .5f);
    draw->PushClipRect(pos, {pos.x + w, pos.y + h}, true);
    draw->AddText({pos.x + left, pos.y + (h - size.y) * .5f}, ImGui::GetColorU32(ImGuiCol_Text), caption);
    draw->PopClipRect();
    if (caption != text && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", text);
}

// Shallow dock panes use a single row of titles and a narrow calibrated strip.
// The full title, units and exact limits stay available on hover.
inline void drawCompactLegend2D(std::span<const ScalarLegend> legends) {
    if (legends.empty()) return;
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    const float width = std::max(1.f, (ImGui::GetContentRegionAvail().x + gap) / legends.size() - gap);
    ImGui::PushFont(nullptr, std::min(16.f, ImGui::GetFontSize()));
    for (const auto &legend : legends) {
        if (&legend != legends.data()) ImGui::SameLine();
        const auto pos = ImGui::GetCursorScreenPos();
        auto *draw = ImGui::GetWindowDrawList();
        char range[72];
        if (legend.low == legend.high) std::snprintf(range, sizeof(range), "%.6g", legend.low);
        else std::snprintf(range, sizeof(range), "%.4g … %.4g", legend.low, legend.high);
        const float offset = width - ImGui::CalcTextSize(range).x;
        const ImU32 text = ImGui::GetColorU32(ImGuiCol_Text);
        draw->PushClipRect(pos, {pos.x + width, pos.y + 34}, true);
        if (offset > ImGui::CalcTextSize(legend.title.c_str()).x + 6)
            draw->AddText({pos.x + offset, pos.y}, text, range);
        draw->AddText(pos, text, legend.title.c_str());
        for (int i = 0; i < 128; ++i)
            draw->AddRectFilled({pos.x + width * i / 128, pos.y + 21},
                                {pos.x + width * (i + 1) / 128, pos.y + 29}, legend.color(i / 127.));
        draw->PopClipRect();
        ImGui::Dummy({width, 34});
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s\n%.6g … %.6g", legend.title.c_str(), legend.low, legend.high);
    }
    ImGui::PopFont();
}
} // namespace SeisWave::Ui
