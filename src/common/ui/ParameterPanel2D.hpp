#pragma once
#include "Presentation3D.hpp"
#include "WorkspaceUiState.hpp"
#include "imgui_internal.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <unordered_map>

namespace SeisWave::Ui {
// Stateless presentation shared by physics workspaces. Callers own all inputs and actions.
inline const char *parameterLabel2D(const char *en, const char *zh) {
    return Seis3D::Curvilinear::Ui::language3D() ? zh : en;
}
// Mutually exclusive choices share one selection treatment across themes.
inline bool parameterChoice2D(const char *caption, bool selected, float width) {
    using namespace Seis3D::Curvilinear::Ui;
    const auto &theme = palette3D();
    const auto tint = [&](float amount) {
        const auto a = theme.panel, b = theme.accent;
        return ImVec4(a.x + (b.x-a.x)*amount, a.y + (b.y-a.y)*amount, a.z + (b.z-a.z)*amount, 1);
    };
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.f);
    ImGui::PushStyleColor(ImGuiCol_Button, selected ? tint(.17f) : theme.input);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, tint(selected ? .23f : .12f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, tint(.28f));
    const bool hit = ImGui::Button(caption, {width, 0});
    if (selected) {
        const auto a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        const float inset = std::min(width * .2f, 12.f);
        ImGui::GetWindowDrawList()->AddRectFilled({a.x + inset, b.y - 3}, {b.x - inset, b.y},
                                                  ImGui::GetColorU32(theme.accent), 1.5f);
    }
    ImGui::PopStyleColor(3);
    ImGui::PopStyleVar();
    return hit;
}
inline void parameterTabs2D(int &category) {
    using namespace Seis3D::Curvilinear::Ui;
    const char *en[]{"Model", "Survey", "Run", "Display", "Export"};
    const char *zh[]{"建模", "采集", "运行", "显示", "导出"};
    // Allocate by caption width. Keep one row and the selected font even in a narrow dock.
    const auto &names = language3D() ? zh : en;
    const float space = ImGui::GetContentRegionAvail().x - 4 * 4.f;
    float widths[5]{}, total = 0;
    for (int i = 0; i < 5; ++i) {
        widths[i] = std::ceil(ImGui::CalcTextSize(names[i]).x) + 8;
        total += widths[i];
    }
    if (total > space) {
        ImGui::SetNextItemWidth(-1);
        ImGui::Combo("##ParameterPage", &category, names, 5);
        return;
    }
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {4, ImGui::GetStyle().ItemSpacing.y});
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {3, ImGui::GetStyle().FramePadding.y});
    for (int i = 0; i < 5; ++i) {
        if (i)
            ImGui::SameLine();
        const auto caption =
            std::string(parameterLabel2D(en[i], zh[i])) + "###ParameterTab" + std::to_string(i);
        const float width = i == 4 ? ImGui::GetContentRegionAvail().x :
                                     std::floor(widths[i] + (space - total) / 5);
        if (parameterChoice2D(caption.c_str(), category == i, width))
            category = i;
    }
    ImGui::PopStyleVar(2);
}
inline void parameterGroupButtons2D(int &epoch, bool &expanded) {
    using namespace Seis3D::Curvilinear::Ui;
    if (functionButton3D(
            parameterLabel2D("Expand all###ParameterExpandAll", "全部展开###ParameterExpandAll"),
            FunctionRole3D::Display)) {
        ++epoch;
        expanded = true;
    }
    ImGui::SameLine();
    if (functionButton3D(parameterLabel2D("Collapse all###ParameterCollapseAll",
                                          "全部折叠###ParameterCollapseAll"),
                         FunctionRole3D::Display)) {
        ++epoch;
        expanded = false;
    }
}
inline bool parameterGroup2D(const char *title, ImGuiTreeNodeFlags flags, int epoch, bool expanded,
                             std::unordered_map<ImGuiID, int> &applied) {
    const auto id = ImGui::GetID(title);
    if (epoch && applied[id] != epoch) {
        ImGui::SetNextItemOpen(expanded);
        applied[id] = epoch;
    }
    return ImGui::CollapsingHeader(title, flags);
}
struct ParameterSession2D {
    bool ready{}, dirty{};
    double frequency{}, dt{};
    std::string error;
    bool running{}, busy{}, completed{}, paused{};
    std::string warning;
    bool building{}, cancellingBuild{};
    std::string activeText() const {
        if (!ready)
            return parameterLabel2D("Model not built yet", "模型尚未构建");
        char value[128];
        std::snprintf(value, sizeof(value), "%s f0 %.2f Hz | dt %.5f ms",
                      parameterLabel2D("Active", "生效"), frequency, dt * 1000);
        return value;
    }
    const char *stateText() const {
        if (!error.empty())
            return parameterLabel2D("Operation incomplete (view details)",
                                    "操作未完成（查看详情）");
        if (building)
            return cancellingBuild
                       ? parameterLabel2D("Cancellation requested; waiting for the current "
                                          "initialization stage.",
                                          "已请求取消，正在等待当前初始化阶段结束。")
                       : parameterLabel2D("Building in background; current results are retained.",
                                          "正在后台构建，当前结果保留。");
        if (!ready)
            return parameterLabel2D("Build the model to start a simulation.",
                                    "请先应用参数并构建模型。");
        if (dirty && (paused || completed))
            return parameterLabel2D(
                "Applying edits restarts at t=0 and replaces current fields / records.",
                "应用修改会从零重算，并替换当前波场与记录。");
        return dirty ? parameterLabel2D("Pending changes: reset / apply or Run.",
                                        "参数待应用：重置并应用，或运行。")
                     : parameterLabel2D("Parameters applied", "参数已生效");
    }
    const char *phaseText() const {
        if (building)
            return sessionPhaseText(cancellingBuild ? SessionPhase::CancellingBuild
                                                    : SessionPhase::Building,
                                    Seis3D::Curvilinear::Ui::language3D() != 0);
        const SessionPhase phase = !ready      ? SessionPhase::Unbuilt
                                   : running   ? SessionPhase::Running
                                   : busy      ? SessionPhase::Pausing
                                   : completed ? SessionPhase::Completed
                                   : paused    ? SessionPhase::Paused
                                               : SessionPhase::Ready;
        return sessionPhaseText(phase, Seis3D::Curvilinear::Ui::language3D() != 0);
    }
    float height() const {
        const auto &style = ImGui::GetStyle();
        const float width = std::max(40.f, ImGui::GetContentRegionAvail().x);
        return std::ceil(
            ImGui::GetFontSize() + 2 * style.SeparatorTextPadding.y +
            ImGui::CalcTextSize((std::string(phaseText()) + " | " + activeText()).c_str(), nullptr,
                                false, width)
                .y +
            ImGui::CalcTextSize(stateText(), nullptr, false, width).y +
            2.4f * ImGui::GetFrameHeight() + 5 * style.ItemSpacing.y + 6 +
            (!error.empty() ? ImGui::GetFrameHeight() + style.ItemSpacing.y : 0) +
            (error.empty() && !building && !warning.empty()
                 ? ImGui::CalcTextSize(warning.c_str(), nullptr, false, width).y +
                       style.ItemSpacing.y
                 : 0) +
            (building ? ImGui::GetFrameHeight() + style.ItemSpacing.y : 0));
    }
};
struct ParameterActions2D {
    bool rebuild{}, undo{}, defaults{}, cancelBuild{};
    ImRect rebuildRect, undoRect, defaultsRect, cancelRect, errorDetailsRect, copyErrorRect;
};
inline void parameterErrorDetails2D(const ParameterSession2D &session, ParameterActions2D &actions) {
    if (!session.error.empty()) {
        if (ImGui::SmallButton(parameterLabel2D("Error details###ParameterErrorDetails",
                                                "错误详情###ParameterErrorDetails")))
            ImGui::OpenPopup("ParameterErrorPopup");
        actions.errorDetailsRect = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
        ImGui::SetNextWindowSize({std::min(640.f, ImGui::GetMainViewport()->WorkSize.x * .9f), 0},
                                 ImGuiCond_Appearing);
        if (ImGui::BeginPopup("ParameterErrorPopup")) {
            const float textHeight =
                std::min(ImGui::GetMainViewport()->WorkSize.y * .5f,
                         ImGui::CalcTextSize(session.error.c_str(), nullptr, false,
                                             ImGui::GetContentRegionAvail().x)
                                 .y +
                             2 * ImGui::GetStyle().WindowPadding.y);
            ImGui::BeginChild("##ParameterErrorText", {0, textHeight}, ImGuiChildFlags_None);
            ImGui::TextWrapped("%s", session.error.c_str());
            ImGui::EndChild();
            if (ImGui::SmallButton(parameterLabel2D("Copy details###ParameterCopyError",
                                                    "复制详情###ParameterCopyError")))
                ImGui::SetClipboardText(session.error.c_str());
            actions.copyErrorRect = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
            ImGui::EndPopup();
        }
    }
}
inline ParameterActions2D parameterSession2D(const ParameterSession2D &session) {
    using namespace Seis3D::Curvilinear::Ui;
    ParameterActions2D actions;
    ImGui::SeparatorText(parameterLabel2D("Session / rebuild", "会话与重置"));
    ImGui::TextWrapped("%s | %s", session.phaseText(), session.activeText().c_str());
    ImGui::PushStyleColor(
        ImGuiCol_Text, functionColor3D(!session.error.empty()              ? FunctionRole3D::Danger
                                       : (!session.ready || session.dirty) ? FunctionRole3D::Warning
                                                                           : FunctionRole3D::Run));
    ImGui::TextWrapped("%s", session.stateText());
    if (!session.error.empty() && ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", session.error.c_str());
    ImGui::PopStyleColor();
    if (session.error.empty() && !session.building && !session.warning.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, functionColor3D(FunctionRole3D::Warning));
        ImGui::TextWrapped("%s", session.warning.c_str());
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip(
                "%s",
                parameterLabel2D(
                    "Sampling warning for the active model. Reduce grid spacing or source "
                    "frequency and rebuild; see numerical diagnostics.",
                    "这是当前生效模型的采样提示。可减小网格间距或降低主频，重建后核对数值诊断。"));
        ImGui::PopStyleColor();
    }
    parameterErrorDetails2D(session, actions);
    if (session.building) {
        actions.cancelBuild =
            functionButton3D(parameterLabel2D("Cancel model build###ParameterCancelBuild",
                                              "取消模型构建###ParameterCancelBuild"),
                             FunctionRole3D::Warning, {-1, 0});
        actions.cancelRect = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
    }
    ImGui::BeginDisabled(session.building);
    actions.rebuild =
        functionButton3D(parameterLabel2D("Reset / apply parameters###ParameterApply",
                                          "重置并应用参数###ParameterApply"),
                         session.dirty ? FunctionRole3D::Warning : FunctionRole3D::Model,
                         {-1, ImGui::GetFrameHeight() * 1.4f});
    actions.rebuildRect = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
    const float half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) / 2;
    ImGui::BeginDisabled(!session.ready);
    actions.undo =
        functionButton3D(parameterLabel2D("Undo edits###ParameterUndo", "撤销修改###ParameterUndo"),
                         FunctionRole3D::Display, {half, 0});
    actions.undoRect = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
    if (!session.ready && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s",
                          parameterLabel2D("Build a model before restoring active parameters.",
                                           "构建模型后才能恢复已生效的参数。"));
    ImGui::EndDisabled();
    ImGui::SameLine();
    actions.defaults = functionButton3D(
        parameterLabel2D("Defaults###ParameterDefaults", "恢复默认###ParameterDefaults"),
        FunctionRole3D::Display, {half, 0});
    actions.defaultsRect = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
    ImGui::EndDisabled();
    return actions;
}
} // namespace SeisWave::Ui
