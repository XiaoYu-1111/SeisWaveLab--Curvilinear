#include "GridDisplay2D.hpp"
#include "InitialModel2D.hpp"
#include "ScalarLegendStrip.hpp"
#include "ElasticPanelLayout2D.hpp"
#include "ElasticDraftCheck2D.hpp"
#include "PanelRegistry2D.hpp"
#include "WorkspaceUiState.hpp"
#include "FeedbackLog.hpp"
#include "FileInputPath.hpp"
#include "RecordExportBatch2D.hpp"
#include "ElasticSourcePicking2D.hpp"
#include "VisibleGrid2D.hpp"
#include "GridColorCache2D.hpp"
#include "NormalGridPreview2D.hpp"
#include "WorkspaceSidebar2D.hpp"
#include "ModelEditor2D.hpp"
#include "CommandStrip2D.hpp"
#include "AbsorberDisplay2D.hpp"
#include "ModuleNavigation2D.hpp"
#include "MenuWidgets.hpp"
#include "Workbench2D.hpp"
#include "../MemoryBudget2D.hpp"
#include "../MaterialProfile2D.hpp"
#include "AppRuntime.hpp"
#include "GlassMaterial.hpp"
#include "ParameterPanelHost.hpp"
#include "ThemeValidation.hpp"
#include "Seis2D/AsyncSimulation2D.hpp"
#include "WorkspaceTools.hpp"
#include "SimulationTiming.hpp"
#include "Presentation3D.hpp"
#include "RecordPalettes3D.hpp"
#include "RecordView.hpp"
#include "SeisCommon/SegyIo.hpp"
#include "SourceControls.hpp"
#ifdef _WIN32
// clang-format off
#include <windows.h>
#include <commdlg.h>
// clang-format on
#endif
#include "Seis2D/CurvilinearSolver2D.hpp"
#include "Seis2D/ModelPresets2D.hpp"
#include "Seis2D/ModelIo2D.hpp"
#include "SegyImportTask2D.hpp"
#include "Seis2D/SurfacePresets.hpp"
#include "Seis2D/SurfaceSurvey2D.hpp"
#include "imgui.h"
#include "imgui_internal.h"
#include "implot.h"
#include <GLFW/glfw3.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <limits>
#include <iomanip>
#include <numeric>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <thread>
namespace Seis2D::Curvilinear::Ui {
using namespace Seis3D::Curvilinear::Ui;
namespace {
struct ElevationExample {
    const char *file, *en, *zh;
};
constexpr ElevationExample elevationExamples[]{
    {"flat_2km.csv", "Flat surface / 2 km", "平地 / 2 km"},
    {"ridge_2km.csv", "Smooth ridge / 2 km", "平滑丘陵 / 2 km"},
    {"irregular_2km.csv", "Irregular samples / 2 km", "不等距采样 / 2 km"},
    {"valley_20km.csv", "Wide valley / 20 km", "宽域山谷 / 20 km"},
    {"hill_valley_1km.csv", "Hill + valley (+/-100 m) / 1 km", "山丘 + 沟谷（±100 m）/ 1 km"}};
const char *l(const char *en, const char *zh) {
    return language3D() ? zh : en;
}
std::string label(const char *en, const char *zh) {
    return std::string(l(en, zh)) + "###2D" + en;
}
bool button(const char *en, const char *zh, FunctionRole3D role, ImVec2 size = {0, 0}) {
    const auto text = label(en, zh);
    return functionButton3D(text.c_str(), role, size);
}
ImU32 paletteColor(double t, int palette) {
    const auto &stops = Seis3D::Curvilinear::RecordPalettes::wavePalette(palette);
    const double x = std::clamp(std::isfinite(t) ? t : .5, 0.0, 1.0) * 4;
    const int i = std::min(3, static_cast<int>(x));
    const float f = static_cast<float>(x - i);
    return ImGui::ColorConvertFloat4ToU32({stops[i][0] * (1 - f) + stops[i + 1][0] * f,
                                           stops[i][1] * (1 - f) + stops[i + 1][1] * f,
                                           stops[i][2] * (1 - f) + stops[i + 1][2] * f, 1});
}
void quad(ImDrawList *draw, const ImVec2 *points, const ImU32 *colors) {
    draw->PrimReserve(6, 4);
    const auto base = static_cast<ImDrawIdx>(draw->_VtxCurrentIdx);
    for (int i : {0, 1, 2, 0, 2, 3})
        draw->PrimWriteIdx(static_cast<ImDrawIdx>(base + i));
    for (int i = 0; i < 4; ++i)
        draw->PrimWriteVtx(points[i], ImGui::GetFontTexUvWhitePixel(), colors[i]);
}
bool validPhysicalDimensions(const Parameters &p) {
    return p.nx >= 8 && p.nz >= 8 && p.nx <= maxAxisNodes && p.nz <= maxAxisNodes;
}
void fitAcquisition(Parameters &p) {
    if (!validPhysicalDimensions(p)) return;
    p.sourceX = p.sourceX < 0 ? -1 : std::clamp(p.sourceX, 2, std::max(2, p.nx - 3));
    const int margin =
        p.source.kind == SeisWave::SourceKind::IsotropicMoment && p.nx >= 11 && p.nz >= 11 ? 5 : 2;
    p.sourceX = p.sourceX < 0 ? -1 : std::clamp(p.sourceX, margin, std::max(margin, p.nx - 1 - margin));
    p.sourceZ = std::clamp(p.sourceZ, p.source.kind==SeisWave::SourceKind::IsotropicMoment?margin:0, std::max(margin, p.nz - 1 - margin));
    p.receiverStart = std::clamp(p.receiverStart, 0, std::max(0, p.nx - 1));
    p.receiverDepth = std::clamp(p.receiverDepth, 0, std::max(0, p.nz - 1));
    p.receiverStride = std::max(1, p.receiverStride);
    p.receiverCount =
        std::max(1, std::min({p.receiverCount, 1024, 1 + (p.nx - 1 - p.receiverStart) / p.receiverStride}));
}
void applyWorkbenchDefaults2D(Parameters &p) {
    p = Parameters{};
    SeisWave::Ui::applyInitialModel2D(p);
    p.externalAbsorption = true;
    p.autoSurfaceReceivers = true;
    p.absorber = Absorber::CfsPml;
}
struct ElasticDraft2D {
    Parameters parameters;
    ComputeSettings3D compute;
    int backend{};
    std::optional<Parameters> internalModel, externalModel;
    SeisWave::Ui::FeedbackLog feedback;
    SeisWave::Ui::TerrainEditorState2D terrain, internalTerrain;
};
std::array<std::optional<ElasticDraft2D>,2> elasticDrafts2D;
struct Workbench {
    SeisWave::Ui::ModuleNavigation2D navigation;
    bool rememberDraft{};
    AsyncSimulation simulation;
    Parameters staged;
    std::optional<Parameters> internalModelDraft,externalModelDraft;
    SeisWave::Ui::TerrainEditorState2D internalTerrainDraft;
    enum class AfterBuild { None, Run, Step };
    struct LoadedModel {
        ModelDocument document;
        std::array<double, 2> vpRange{};
        bool fallback{};
    };
    SeisWave::Ui::ModelReadTask2D<LoadedModel> modelTask;
    struct PendingBuild {
        ComputeSettings3D compute;
        SeisWave::Ui::TerrainEditorState2D terrain;
        AfterBuild after{};
        std::optional<LoadedModel> loaded;
    };
    std::optional<PendingBuild> pendingBuild;
    ComputeSettings3D settings, activeSettings;
    int selectedBackend{}, category{}, component{}, wavePalette{1}, modelPalette{1}, modelComponent{},
        selectedReceiver{};
    bool running{}, home{}, help{}, fit{true}, grid{true}, sponge{}, lastExternalOverlay{},normalized{true}, showWave{true},
        showModel{true}, showSurfaceNormals{};
    int renderedSurfaceNormals{};
    bool normalGridPreview{}, previewGridFit{true};
    int previewGridDensity{1};
    float normalGridStrength{1.f}, normalGridBendFraction{.10f};
    int previewGridCells{};
    SeisWave::Ui::NormalGridPreviewCache2D normalGridCache;
    std::uint64_t geometryRevision{1};
    double previewMinJacobian{};
    bool grayBackdrop{};
    ImRect grayBackdropRect;
    ImU32 materialColor(double value) const {
        // Preserve the selected material palette while previewing a neutral
        // underlay. Keep both extremes off pure black and white.
        return grayBackdrop ? paletteColor(.38 + .48 * value, 3) : paletteColor(value, modelPalette);
    }
    float gain{10}, absorberOpacity{SeisWave::Ui::defaultAbsorberOpacity2D};
    int renderedAbsorberCells{}, renderedTargetCells{};
    double displayedWaveRange{};
    bool lockWaveScale{};
    // Velocity components share a range for direct Vx/Vz comparison. Pressure is independent.
    double velocityLimit{1.e-4}, pressureLimit{1.};
    double &waveLimit() { return component == 3 ? pressureLimit : velocityLimit; }
    double waveRange() const {
        if (lockWaveScale) return component == 3 ? pressureLimit : velocityLimit;
        return gain > 0.f ? framePeak / gain : framePeak;
    }
    ImVec4 blendWave(ImVec4 base, double value, double range) const {
        if (!showWave || (!lockWaveScale && gain <= 0.f) || !std::isfinite(value)) return base;
        const double norm = std::clamp(value / range, component == 2 ? 0. : -1., 1.);
        const auto wave = ImGui::ColorConvertU32ToFloat4(
            paletteColor(component == 2 ? norm : .5 + .5 * norm, wavePalette));
        const float alpha = showModel ? static_cast<float>(std::min(1., std::abs(norm) * 4)) : .95f;
        return {base.x * (1 - alpha) + wave.x * alpha, base.y * (1 - alpha) + wave.y * alpha,
                base.z * (1 - alpha) + wave.z * alpha, 1};
    }
    double lastClipLimit{}, clippedPercent{};
    std::uint64_t clipRevision{};
    std::string error, status;
    SeisWave::Ui::FeedbackLog feedback;
    bool showOperationLog{};
    std::vector<float> frame;
    std::uint64_t frameRevision{}, peakRevision{};
    struct WaveColorStyle {
        std::uint64_t frame{}, geometry{};
        double range{};
        float gain{}, opacity{};
        int component{}, modelComponent{}, wavePalette{}, modelPalette{};
        bool model{}, wave{}, absorber{}, gray{};
        std::array<float, 4> background{};
        std::size_t invalidSamples{};
        bool operator==(const WaveColorStyle &) const = default;
    };
    std::optional<WaveColorStyle> waveColorStyle;
    std::uint64_t waveColorGeneration{};
    std::array<SeisWave::Ui::GridColorCache2D, 4> waveColors;
    std::array<std::vector<ImVec2>, 4> wavePixels;
    bool verifyCachedColors{};
    std::uint64_t cacheReferenceChecks{}, cacheReferenceMismatches{};
    bool cacheWaveColors{true}; // The legacy path is retained for oversized/manual views.

    double framePeak{1e-30};
    std::size_t nonfiniteWaveSamples{};
    std::uint64_t invalidWaveRevision{};
    std::array<char, 2048> vts{}, csv{}, segy{}, importPath{}, surfacePath{}, modelPath{}, modelSavePath{}, vpModelPath{}, vsModelPath{}, densityModelPath{};
    double importedModelDx{5}, importedModelDz{5}, importedModelX0{}, importedModelZ0{}, importedComputeSpacing{};
    bool requestMaterialImport{}, sourcePickMode{};
    ImRect sourcePickRect, wavePlotRect;
    ImPlotRect wavePlotLimits;
    ImVec2 activeSourcePixel;
    bool pendingSourceMarker{};
    bool importedDensityGcc{true};
    std::array<double,2> importedVpRange{}, importedSurfaceRange{};
    int activeTerrainPreset{-1};
    SurfaceSamples activeTerrainPresetSource;
    ImRect layerEditRect;
    int renderStrideX{5}, renderStrideZ{5}, gridDisplayStride{5};
    int requestedRenderStrideX{5},requestedRenderStrideZ{5};
    bool autoWaveRenderStride{true};
    int requestedWaveStrideX{1},requestedWaveStrideZ{1};
    SeisWave::Ui::RecordView recordView;
    SeisWave::ImportedRecords imported;
    bool useImported{};
    int segyProfile{};
    bool segyAntiAlias{};
    double segyGain{1}, segyIntervalMs{.5};
    std::array<bool, 3> exportComponents{true, false, false};
    bool snapshotFollowDisplay{true}, snapshotMaterial{};
    std::array<bool, 7> snapshotComponents{false, true, false, false, false, false, false};
    std::array<std::array<double,2>,3> materialRangeCache{};
    std::array<bool,3> materialRangeReady{};
    std::uint64_t recordGeneration{1}, importedRevision{1};
    ImRect errorDetailsRect,copyErrorRect;
    ImRect rebuildRect, frequencyRect, sourceKindRect, sourceMomentRect,absorptionRect,computeGroupRect,externalAbsorptionRect,precisionRect;
    std::array<ImRect,2> precisionChoiceRects;
    std::array<ImRect,3> absorptionChoiceRects;
    ImRect snapshotToggleRect, snapshotSaveRect,attenuationToggleRect,attenuationQpRect;
    std::array<ImRect, 7> snapshotComponentRects;
    int lastHeight{};
    Seis3D::Curvilinear::CudaDeviceInventory3D inventory;
    ImRect homeRect,elapsedRect,imagingRect;
    ImRect surfaceReceiverRect,autoReceiverRect;
    std::array<ImVec4,2> runtimeOptionRects;
    bool layout{true}, domainVisible{}, focusParameters{};
    int lastWidth{};
    ImVec2 lastDockSize{};
    float lastDockFont{}, lastParameterFont{};
    bool lastRecordProcessing{},recordHeightConstrained{};
    float recordPreferredRatio{.31f},lastRecordRatio{};
    enum class LayoutPreset { Balanced, Model, Wave, Records };
    LayoutPreset layoutPreset{LayoutPreset::Balanced};
    struct SavedLayout {
        std::string ini;
        int mode{}, page{};
        bool parameters{}, summary{}, wave{}, records{};
    };
    std::optional<SavedLayout> beforePreset;
    void chooseLayout(LayoutPreset preset) {
        if (preset != LayoutPreset::Balanced && !beforePreset) {
            std::size_t n{};
            const char *ini = ImGui::SaveIniSettingsToMemory(&n);
            beforePreset = SavedLayout{std::string(ini, n), parameterHost.mode(), category,
                                       parameterWindow, summaryWindow, waveWindow, recordWindow};
        }
        if (preset == LayoutPreset::Balanced) beforePreset.reset();
        workspace.forgetFocus();
        SeisWave::Ui::setParameterDisplayMode(2, 0);
        lastParameterMode = 0;
        layoutPreset = preset;
        parameterWindow = summaryWindow = waveWindow = layout = true;
        recordWindow = preset != LayoutPreset::Wave;
        if (preset == LayoutPreset::Model) category = 0;
        if (preset == LayoutPreset::Wave) category = 3;
        if (preset == LayoutPreset::Records) category = 1;
    }
    void restoreBeforePreset() {
        if (!beforePreset) return;
        const auto &saved = *beforePreset;
        ImGui::LoadIniSettingsFromMemory(saved.ini.data(), saved.ini.size());
        SeisWave::Ui::setParameterDisplayMode(2, saved.mode);
        lastParameterMode = saved.mode;
        category = saved.page;
        parameterWindow = saved.parameters;
        summaryWindow = saved.summary;
        waveWindow = saved.wave;
        recordWindow = saved.records;
        layoutPreset = LayoutPreset::Balanced;
        layout = false;
        fit = true;
        lastRecordRatio = 0;
        beforePreset.reset();
    }
    void layoutMenu() {
        ImGui::BeginDisabled(!workspace.focused.empty());
        if (SeisWave::Ui::beginDropdownMenu(l("Layout presets", "布局预设"))) {
            if (ImGui::MenuItem(l("Model setup", "建模优先"))) chooseLayout(LayoutPreset::Model);
            if (ImGui::MenuItem(l("Wavefield", "波场优先"))) chooseLayout(LayoutPreset::Wave);
            if (ImGui::MenuItem(l("Receiver records", "记录优先"))) chooseLayout(LayoutPreset::Records);
            ImGui::Separator();
            if (ImGui::MenuItem(l("Return to previous layout", "返回预设前布局"), nullptr, false, beforePreset.has_value()))
                restoreBeforePreset();
            ImGui::EndMenu();
        }
        ImGui::EndDisabled();
    }
    ImGuiID parameterDockNode{}, recordDockNode{};
    float recordHeight{};
    SeisWave::Ui::ParameterPanelHost parameterHost{2};
    SeisWave::Ui::WorkspaceTools workspace;
    int floatingCategory{},lastParameterMode{};
    bool parameterWindow{true}, waveWindow{true}, recordWindow{true}, summaryWindow{true};
    SeisWave::Ui::PanelRegistry2D panels;
    int groupEpoch{};
    bool groupsExpanded{true};
    std::unordered_map<ImGuiID,int> groupApplied;
    SeisWave::Ui::ModelEditor2D modelEditor{staged,surfacePath,error,status};
    auto& editorState(){return modelEditor;}
    std::vector<double>& terrainPreviewX=modelEditor.terrainPreviewX;
    std::vector<double>& terrainPreviewZ=modelEditor.terrainPreviewZ;
    std::vector<Layer>& layerDraft=modelEditor.layerDraft;
    bool& openLayers=modelEditor.openLayers;
    bool& openTerrain=modelEditor.openTerrain;
    bool& zeroSurfaceX=modelEditor.zeroSurfaceX;
    int& layerPreset=modelEditor.layerPreset;
    int& terrainPreset=modelEditor.terrainPreset;
    int& terrainResampledNx=modelEditor.terrainResampledNx;
    double& terrainResampledSpacing=modelEditor.terrainResampledSpacing;
    SurfaceSamples& terrainPresetSource=modelEditor.terrainPresetSource;
    std::string& layerError=modelEditor.layerError;
    ImVec2& dialogViewport=modelEditor.dialogViewport;
    ImRect& layerUseRect=modelEditor.layerUseRect;
    ImRect& terrainDoneRect=modelEditor.terrainDoneRect;
    DraftIssue2D draftIssue;
    bool requestLocate[2]{}, locating{};
    ImRect issueRect, invalidFieldRect;
    void checkField(const void *field) {
        if (field != draftIssue.field) return;
        invalidFieldRect = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
        if (locating) ImGui::SetScrollHereY(.4f);
        const auto color = functionColor3D(FunctionRole3D::Danger);
        ImGui::GetWindowDrawList()->AddRect(invalidFieldRect.Min, invalidFieldRect.Max,
                                            ImGui::GetColorU32(color), 4, 0, 2);
        ImGui::PushStyleColor(ImGuiCol_Text, color);
        ImGui::TextWrapped("%s", l(draftIssue.en, draftIssue.zh));
        ImGui::PopStyleColor();
    }
    bool parameterGroup(const char *title, ImGuiTreeNodeFlags flags = 0) {
        return SeisWave::Ui::parameterGroup2D(title, flags, groupEpoch, groupsExpanded, groupApplied);
    }
    bool parameterGroup(const char *en, const char *zh, ImGuiTreeNodeFlags flags = 0) {
        const auto id = std::string(l(en, zh)) + "###2DGroup." + en;
        if (locating && draftIssue.group == en) {
            ImGui::SetNextItemOpen(true);
            groupApplied[ImGui::GetID(id.c_str())] = groupEpoch;
        }
        return parameterGroup(id.c_str(), flags);
    }
    SeisWave::Ui::WorkspaceUiState uiState() const {
        return {simulation.initialized(),
                dirty(),
                running,
                simulation.busy(),
                simulation.step(),
                simulation.totalSteps(),
                simulation.initializing(),
                simulation.initializationCancellationRequested()};
    }
#include "ElasticResultGuard2D.inc"
    void dispatch(SeisWave::Ui::WorkbenchAction action, bool confirmed = false) {
        if (pendingIntent != Intent::None || modelTask.busy()) return;
        if (!confirmed && !simulation.initializing() &&
            (action == Action::ClearResults || action == Action::ApplyParameters ||
             ((action == Action::SingleStep || (action == Action::ToggleRun && !running)) &&
              (dirty() || simulation.completed()))) && deferResultLoss(Intent::Command)) {
            pendingCommand = action;
            return;
        }
        using SeisWave::Ui::FeedbackSeverity;
        using SeisWave::Ui::WorkbenchAction;
        bool okay = true;
        const char *name = "";
        switch (action) {
        case WorkbenchAction::ToggleRun:
            if (simulation.initializing()) {
                dispatch(WorkbenchAction::CancelBuild);
                return;
            }
            name = l("Run / pause", "运行 / 暂停");
            if (running) {
                running = false;
                simulation.pause();
                status = l("Pause requested.", "已请求暂停。");
            } else if (dirty())
                okay = requestApply(AfterBuild::Run);
            else {
                okay = prepareRun(true);
                if (okay)
                    status = l("Running the active model.", "正在运行当前生效模型。");
            }
            break;
        case WorkbenchAction::SingleStep:
            name = l("Single step", "单步推进");
            if (simulation.initializing())
                return;
            if (dirty()) {
                okay = requestApply(AfterBuild::Step);
                break;
            }
            okay = prepareRun(false) && simulation.advance(1, error);
            if (okay)
                status = l("Advanced one accepted time step.", "已推进一个有效时间步。");
            break;
        case WorkbenchAction::ClearResults:
            if (!simulation.initialized() || simulation.initializing())
                return;
            name = l("Clear results", "清空计算结果");
            clear();
            okay = error.empty();
            if (okay)
                status = l("Fields and records cleared; model retained.",
                           "波场与记录已清空，模型配置保留。");
            break;
        case WorkbenchAction::ApplyParameters:
            name = l("Apply parameters", "应用参数");
            okay = requestApply();
            break;
        case WorkbenchAction::CancelBuild:
            name = l("Cancel build", "取消构建");
            simulation.cancelInitialization();
            status = l("Cancellation requested; waiting for the current initialization stage.",
                       "已请求取消，正在等待当前初始化阶段结束。");
            break;
        case WorkbenchAction::UndoEdits:
            if (simulation.initializing())
                return;
            name = l("Undo edits", "撤销参数修改");
            undoEdits();
            break;
        case WorkbenchAction::Defaults:
            if (simulation.initializing())
                return;
            name = l("Restore defaults", "恢复默认参数");
            restoreDefaults();
            break;
        }
        feedback.post(
            okay ? (simulation.initializing() ? FeedbackSeverity::Info : FeedbackSeverity::Success)
                 : FeedbackSeverity::Error,
            name, okay ? status : error);
        if (okay) {
            error.clear();
            if (action == WorkbenchAction::ToggleRun || action == WorkbenchAction::ClearResults ||
                action == WorkbenchAction::UndoEdits || action == WorkbenchAction::Defaults)
                sourcePickMode = false;
        }
    }
    void drawOperationLog() {
        if (!showOperationLog)
            return;
        const auto size = ImGui::GetMainViewport()->WorkSize;
        ImGui::SetNextWindowSize({std::min(1000.f, size.x * .85f), std::min(500.f, size.y * .75f)},
                                 ImGuiCond_FirstUseEver);
        if (!ImGui::Begin(
                l("Operation log###ElasticOperationLog", "操作日志###ElasticOperationLog"),
                &showOperationLog)) {
            ImGui::End();
            return;
        }
        if (button("Copy log", "复制日志", FunctionRole3D::Display))
            ImGui::SetClipboardText(feedback.text().c_str());
        ImGui::SameLine();
        if (button("Clear log", "清空日志", FunctionRole3D::Display))
            feedback.clear();
        ImGui::TextDisabled(
            "%s", l("Latest 100 operations; clearing this log does not clear simulation data.",
                    "保留最近100次操作；清空日志不会清除模拟数据。"));
        if (ImGui::BeginTable("##ElasticOperationLog", 4,
                              ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                                  ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY)) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn(l("Time", "时间"), ImGuiTableColumnFlags_WidthFixed,
                                    ImGui::GetFontSize() * 5);
            ImGui::TableSetupColumn(l("Status", "状态"), ImGuiTableColumnFlags_WidthFixed,
                                    ImGui::GetFontSize() * 4);
            ImGui::TableSetupColumn(l("Operation", "操作"), ImGuiTableColumnFlags_WidthFixed,
                                    ImGui::GetFontSize() * 8);
            ImGui::TableSetupColumn(l("Details", "详情"));
            ImGui::TableHeadersRow();
            for (auto it = feedback.entries().rbegin(); it != feedback.entries().rend(); ++it) {
                const auto role = it->severity == SeisWave::Ui::FeedbackSeverity::Error
                                      ? FunctionRole3D::Danger
                                  : it->severity == SeisWave::Ui::FeedbackSeverity::Warning
                                      ? FunctionRole3D::Warning
                                      : FunctionRole3D::Run;
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(SeisWave::Ui::feedbackTimeText(it->time).c_str());
                ImGui::TableNextColumn();
                ImGui::TextColored(
                    functionColor3D(role), "%s",
                    it->severity == SeisWave::Ui::FeedbackSeverity::Error     ? l("Failed", "失败")
                    : it->severity == SeisWave::Ui::FeedbackSeverity::Warning ? l("Warning", "警告")
                    : it->severity == SeisWave::Ui::FeedbackSeverity::Success
                        ? l("Complete", "完成")
                        : l("Info", "信息"));
                ImGui::TableNextColumn();
                ImGui::TextWrapped("%s", it->action.c_str());
                ImGui::TableNextColumn();
                ImGui::TextWrapped("%s", it->message.c_str());
            }
            ImGui::EndTable();
        }
        ImGui::End();
    }
    Workbench(bool viscoelastic = false, bool remember = false) {
        using SeisWave::Ui::ParameterCategory2D;
        panels.add({"elastic.model", ParameterCategory2D::Model, 10, "Model", "建模", [this] { drawModelPanels(); }});
        panels.add({"elastic.survey", ParameterCategory2D::Survey, 10, "Survey", "采集", [this] { drawSurveyPanels(); }});
        panels.add({"elastic.run", ParameterCategory2D::Run, 10, "Run", "运行", [this] { drawRunPanels(); }});
        panels.add({"elastic.display", ParameterCategory2D::Display, 10, "Display", "显示", [this] { drawDisplayPanels(); }});
        panels.add({"elastic.export", ParameterCategory2D::Export, 10, "Export", "导出", [this] { drawExportPanels(); }});
        panels.seal();
        modelEditor.browseTerrain=[this]{browse(surfacePath,false,true);};
        modelEditor.fitAcquisition=[](Parameters& p){fitAcquisition(p);};
        rememberDraft = remember;
        navigation.current =
            viscoelastic ? SeisWave::Ui::Module2D::Viscoelastic : SeisWave::Ui::Module2D::Elastic;
        applyWorkbenchDefaults2D(staged);
        inventory = Seis3D::Curvilinear::queryCudaDevices3D();
        selectedBackend = Seis3D::Curvilinear::selectCudaDevice3D(inventory).available ? 1 : 0;
        if (remember && elasticDrafts2D[viscoelastic ? 1 : 0]) {
            const auto &draft = *elasticDrafts2D[viscoelastic ? 1 : 0];
            staged = draft.parameters;
            settings = draft.compute;
            selectedBackend = draft.backend;
            internalModelDraft = draft.internalModel;
            externalModelDraft = draft.externalModel;
            feedback = draft.feedback;
            internalTerrainDraft = draft.internalTerrain;
            modelEditor.restoreTerrainState(draft.terrain);
        }
        if (auto model = SeisWave::Ui::modelMailbox2D().take(navigation.current)) {
            staged = std::move(model->model);
            settings = model->compute;
            selectedBackend = static_cast<int>(model->backend);
            terrainPreset = -1;
            terrainPresetSource.clear();
        }
        if (remember || viscoelastic)
            staged.attenuation.enabled = viscoelastic;
        if (staged.useImportedMaterial) {
            externalModelDraft = staged;
            restoreMaterialImportControls();
            terrainPreset = -1; terrainPresetSource.clear();
        } else {
            internalModelDraft = staged;
            internalTerrainDraft = modelEditor.terrainState();
        }
        const auto output = SeisWave::Ui::outputRoot() / "2d";
        std::filesystem::create_directories(output);
        const auto setPath = [&](auto &field, const char *file) {
            const auto name = (output / file).u8string();
            std::snprintf(field.data(), field.size(), "%s", reinterpret_cast<const char *>(name.c_str()));
        };
        setPath(vts, "wavefield.vts");
        setPath(modelPath, "model.vts");
        setPath(modelSavePath, "model.vts");
        setPath(csv, "receivers.csv");
        setPath(segy, "receivers.sgy");
        syncSurfaceReceivers();
    }
    void syncSurfaceReceivers(){
        if(staged.nx<8||staged.nz<8||staged.nx>maxAxisNodes||staged.nz>maxAxisNodes)return;
        const int margin=staged.absorbing&&!staged.externalAbsorption?Detail::domainLayout(staged).widthX:0;
        synchronizeSurfaceReceivers(staged,false,1024,margin);
    }
    ~Workbench() {
        if (rememberDraft) {
            auto p = staged;
            p.attenuation.enabled = navigation.current == SeisWave::Ui::Module2D::Viscoelastic;
            const auto terrain = modelEditor.terrainState();
            if (p.useImportedMaterial) externalModelDraft = p;
            else { internalModelDraft = p; internalTerrainDraft = terrain; }
            elasticDrafts2D[p.attenuation.enabled ? 1 : 0] =
                ElasticDraft2D{std::move(p), settings, selectedBackend, internalModelDraft, externalModelDraft, feedback, terrain, internalTerrainDraft};
        }
    }
    bool apply() {
        running = false;
        if (rememberDraft && staged.attenuation.enabled !=
                                 (navigation.current == SeisWave::Ui::Module2D::Viscoelastic)) {
            error = l("Switch to the matching physics module before rebuilding.",
                      "请先切换到对应的物理模块，再重建模型。");
            return false;
        }
        if (!syncTerrainPreset())
            return false;
        syncSurfaceReceivers();
        if (!simulation.initialize(staged, error, static_cast<BackendKind3D>(selectedBackend),
                                   settings))
            return false;
        finishModelApply(settings, modelEditor.terrainState());
        return true;
    }
    void finishModelApply(const ComputeSettings3D &compute,
                          const SeisWave::Ui::TerrainEditorState2D &terrain) {
        sourcePickMode = false;
        activeTerrainPreset = terrain.preset;
        activeTerrainPresetSource = terrain.source;
        activeSettings = compute;
        materialRangeReady.fill(false);
        ++geometryRevision;
        ++recordGeneration;
        recordView.invalidate();
        useImported = false;
        running = false;
        fit = true;
        selectedReceiver =
            std::clamp(selectedReceiver, 0, static_cast<int>(simulation.receivers().size()) - 1);
        status = l("Fresh 2D session initialized.", "二维会话已从零时刻重建。");
    }
    bool requestApply(AfterBuild after = AfterBuild::None) {
        if (simulation.initializing()) {
            error = l("A model build is already in progress.", "已有模型正在构建，请等待或取消。");
            return false;
        }
        running = false;
        simulation.pause();
        if (rememberDraft && staged.attenuation.enabled !=
                                 (navigation.current == SeisWave::Ui::Module2D::Viscoelastic)) {
            error = l("Select the matching physics module before rebuilding.",
                      "请先选择匹配的物理模块再构建。");
            return false;
        }
        if (!syncTerrainPreset())
            return false;
        syncSurfaceReceivers();
        auto request = PendingBuild{settings, modelEditor.terrainState(), after};
        if (!simulation.requestInitialize(staged, error,
                                          static_cast<BackendKind3D>(selectedBackend), settings))
            return false;
        pendingBuild = std::move(request);
        sourcePickMode = false;
        status = l("Building model in background; current fields and records are retained.",
                   "正在后台构建模型，当前波场和记录保留。");
        return true;
    }
    void pollModelBuild() {
        if (!simulation.initializing())
            return;
        std::string buildError;
        const auto update = simulation.pollInitialization(buildError);
        if (update == InitializationUpdate::Pending || update == InitializationUpdate::Idle)
            return;
        auto request = std::move(pendingBuild);
        pendingBuild.reset();
        if (update == InitializationUpdate::Applied && request) {
            finishModelApply(request->compute, request->terrain);
            if (request->loaded) commitLoadedModel(std::move(*request->loaded));
            error.clear();
            if (request->after == AfterBuild::Run)
                running = true;
            else if (request->after == AfterBuild::Step && !simulation.advance(1, error))
                running = false;
            feedback.post(error.empty() ? SeisWave::Ui::FeedbackSeverity::Success
                                        : SeisWave::Ui::FeedbackSeverity::Error,
                          l("Build model", "构建模型"), error.empty() ? status : error);
        } else if (update == InitializationUpdate::Failed) {
            running = false;
            error = buildError;
            feedback.post(SeisWave::Ui::FeedbackSeverity::Error, l("Build model", "构建模型"),
                          error);
        } else if (update == InitializationUpdate::Cancelled) {
            running = false;
            error.clear();
            status = l("Model build cancelled; previous model and results retained.",
                       "模型构建已取消，原模型和结果保留。");
            feedback.post(SeisWave::Ui::FeedbackSeverity::Info, l("Cancel build", "取消构建"),
                          status);
        }
    }
    std::string samplingWarning() const {
        const double ppw = simulation.diagnostics().ppw;
        if (!simulation.initialized() || !(ppw > 0 && ppw < 8))
            return {};
        char text[160];
        std::snprintf(
            text, sizeof(text),
            l("Active PPW %.2f < 8", "生效模型 PPW %.2f < 8"),
            ppw);
        return text;
    }
    bool dirty() const {
        return !simulation.initialized() || staged != simulation.parameters() ||
               settings != activeSettings ||
               selectedBackend != static_cast<int>(simulation.backend().kind);
    }
    SeisWave::RecordDataView liveRecords() const {
        SeisWave::RecordDataView data;
        data.dt = simulation.recordDt();
        data.revision = recordRevision();
        data.components = {"Vz", "Vx"};
        if (!simulation.initialized()) return data;
        const auto &p = simulation.parameters();
        const int sourceX = p.sourceX < 0 ? p.nx / 2 : p.sourceX;
        const auto &mesh = simulation.grid();
        const auto source = mesh.coordinates[mesh.modelIndex(sourceX, p.sourceZ)];
        const double ground = mesh.coordinates[mesh.modelIndex(sourceX, 0)][1];
        for (const auto &receiver : simulation.receivers()) {
            SeisWave::TraceView t;
            t.position = {receiver.position[0], 0, receiver.position[1]};
            t.source = {source[0], 0, source[1]};
            t.sourceSurfaceZ = ground;
            t.channels[0] = receiver.vz;
            t.channels[1] = receiver.vx;
            data.traces.push_back(t);
        }
        return data;
    }
    SeisWave::RecordDataView displayedRecords() const {
        return useImported ? imported.view((1ULL << 63) + importedRevision) : liveRecords();
    }
    bool prepareRun(bool continuous) {
        if (dirty()) {
            if (!apply()) {
                running = false;
                return false;
            }
        } else if (simulation.completed()) {
            if (!simulation.reset(error))
                return false;
            ++recordGeneration;
            recordView.invalidate();
        }
        useImported = false;
        running = continuous;
        return true;
    }
    void clear() {
        running = false;
        if (simulation.reset(error)) {
            ++recordGeneration;
            recordView.invalidate();
        }
    }
    bool reportFileOperation(const char *name, bool okay) {
        if (okay)
            error.clear();
        feedback.post(okay ? SeisWave::Ui::FeedbackSeverity::Success
                           : SeisWave::Ui::FeedbackSeverity::Error,
                      name, okay ? status : error);
        return okay;
    }
    std::optional<std::filesystem::path> prepareOutputFile(const char *value,
                                                           const char *extension) {
        const auto path =
            SeisWave::Ui::outputFileInputPath(value, SeisWave::Ui::outputRoot() / "2d", extension);
        if (!path) {
            error = path.message(language3D() != 0);
            return {};
        }
        std::error_code issue;
        if (!path.value.parent_path().empty())
            std::filesystem::create_directories(path.value.parent_path(), issue);
        if (issue) {
            error = issue.message();
            return {};
        }
        return path.value;
    }
    static std::string filePathText(const std::filesystem::path &path) {
        const auto text = path.u8string();
        return {reinterpret_cast<const char *>(text.data()), text.size()};
    }
    void importSegy() {
        const auto input = SeisWave::Ui::parseFileInputPath(importPath.data());
        if (!input) {
            error = input.message(language3D() != 0);
            reportFileOperation("SEG-Y", false);
            return;
        }
        const bool okay = SeisWave::readSegy(input.value, imported, error);
        if (okay) {
            importedRecordFile = input.value;
            useImported = true;
            ++importedRevision;
            recordView.invalidate();
            selectedReceiver = 0;
            recordWindow = true;
            status = std::string(l("Record loaded: ", "已载入记录：")) + filePathText(input.value);
        }
        reportFileOperation(l("Import record", "载入记录"), okay);
    }
    void exportSegy(bool confirmed = false) {
        const char *operation = l("Export SEG-Y", "导出 SEG-Y");
        const auto path = prepareOutputFile(segy.data(), ".sgy");
        if (!path) {
            reportFileOperation(operation, false);
            return;
        }
        const auto data = displayedRecords();
        int selected = 0;
        for (std::size_t c = 0; c < data.components.size(); ++c)
            selected += exportComponents[c];
        if (!selected) {
            error = l("Select at least one export component.", "请至少选择一个导出分量。");
            reportFileOperation(operation, false);
            return;
        }
        std::string destinations;
        std::vector<std::filesystem::path> files;
        std::vector<int> channels;
        for (std::size_t c = 0; c < data.components.size(); ++c)
            if (exportComponents[c]) {
                auto target = *path;
                if (selected > 1)
                    target = path->parent_path() /
                             (path->stem().native() +
                              std::filesystem::path("_" + data.components[c]).native() +
                              path->extension().native());
                files.push_back(target);
                channels.push_back(static_cast<int>(c));
                if (!destinations.empty()) destinations += "\n";
                destinations += filePathText(target);
            }
        if (!approveExport(files, Intent::ReplaceSegy, confirmed)) {
            if (pendingIntent == Intent::None) reportFileOperation(operation, false);
            return;
        }
        SeisWave::SegyExportOptions options;
        options.profile = static_cast<SeisWave::SegyExportProfile>(segyProfile);
        options.sampleGain = segyGain;
        options.sampleIntervalSeconds = segyProfile >= 2 ? segyIntervalMs * .001 : 0;
        options.antiAlias = segyAntiAlias && options.sampleIntervalSeconds > data.dt;
        const bool okay = SeisWave::Ui::publishRecords(files, !protectResults || confirmed,
            [&](std::size_t i, const std::filesystem::path &stagedFile) {
                return SeisWave::writeSegy(data, channels[i], stagedFile, error, options);
            }, error);
        if (!okay) {
            error += "\n" + destinations;
            reportFileOperation(operation, false);
            return;
        }
        noteExport(files, !useImported && selected == 2 && segyGain == 1 &&
                   (options.sampleIntervalSeconds == 0 || std::abs(options.sampleIntervalSeconds - data.dt) < 1e-12));
        status = std::string(options.antiAlias
                                 ? l("Low-pass SEG-Y exported: ", "低通重采样 SEG-Y 已导出：")
                                 : segyGain == 1
                                 ? l("Unity-gain SEG-Y exported: ", "倍率为 1 的 SEG-Y 已导出：")
                                 : l("Constant-scaled SEG-Y exported (multiplier in header): ",
                                     "固定倍率 SEG-Y 已导出（倍率见文本头）：")) +
                 destinations;
        reportFileOperation(operation, true);
    }
    bool exportCsv(bool confirmed = false) {
        const char *operation = l("Export receiver CSV", "导出接收记录 CSV");
        const auto path = prepareOutputFile(csv.data(), ".csv");
        if (!path)
            return reportFileOperation(operation, false);
        if (!approveExport({*path}, Intent::ReplaceCsv, confirmed))
            return pendingIntent == Intent::None && reportFileOperation(operation, false);
        const bool okay = writeReceivers(simulation, *path, error);
        if (okay) noteExport({*path}, true);
        if (okay)
            status = std::string(l("Active Vx/Vz CSV exported: ", "生效 Vx/Vz 记录已导出：")) +
                     filePathText(*path);
        return reportFileOperation(operation, okay);
    }
    SnapshotExportOptions snapshotOptions() const {
        auto options = displayedSnapshotOptions(component);
        if (!snapshotFollowDisplay)
            options.components = snapshotComponents;
        options.includeMaterial = snapshotMaterial;
        return options;
    }
    bool exportWavefield() {
        const char *operation = l("Export wavefield snapshot", "导出波场快照");
        const auto path = prepareOutputFile(vts.data(), ".vts");
        if (!path)
            return reportFileOperation(operation, false);
        const bool okay = writeSnapshot(simulation, *path, error, snapshotOptions());
        if (okay)
            status = std::string(l("Raw wavefield exported: ", "原始物理波场已导出：")) +
                     precisionName(simulation.parameters().precision) + " | " + filePathText(*path);
        return reportFileOperation(operation, okay);
    }
    void snapshotControls() {
        const bool changed = ImGui::Checkbox(l("Follow displayed component", "跟随当前显示分量"), &snapshotFollowDisplay);
        snapshotToggleRect = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
        if (changed && !snapshotFollowDisplay)
            snapshotComponents = displayedSnapshotOptions(component).components;
        if (!snapshotFollowDisplay) {
            const char *names[]{"Vx (m/s)", "Vz (m/s)", "|V| (m/s)", l("Pressure (Pa)", "压力（Pa）"),
                                "Sxx (Pa)", "Szz (Pa)", "Sxz (Pa)"};
            if (ImGui::BeginTable("##snapshotComponents", 2, ImGuiTableFlags_SizingStretchSame)) {
                for (int i = 0; i < 7; ++i) {
                    ImGui::TableNextColumn();
                    ImGui::Checkbox(names[i], &snapshotComponents[i]);
                    snapshotComponentRects[i] = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
                }
                ImGui::EndTable();
            }
            if (button("All wavefield components", "全选波场分量", FunctionRole3D::Display, {-1, 0}))
                snapshotComponents.fill(true);
        }
        ImGui::Checkbox(l("Include Vp / Vs / density", "附带 Vp / Vs / 密度"), &snapshotMaterial);
        const auto options = snapshotOptions();
        const char *names[]{"Vx", "Vz", "|V|", l("Pressure", "压力"), "Sxx", "Szz", "Sxz"};
        std::string selected;
        for (int i = 0; i < 7; ++i)
            if (options.components[i]) {
                if (!selected.empty()) selected += ", ";
                selected += names[i];
            }
        ImGui::TextWrapped("%s: %s", l("Export components", "将导出分量"),
                           selected.empty() ? l("None selected", "尚未选择") : selected.c_str());
        ImGui::TextWrapped("%s", l("Physical values in the active calculation precision; display gain, palette and normalization are excluded.",
                                   "按当前计算精度保存原始物理值，不应用显示增益、色带或归一化。"));
        ImGui::SetNextItemWidth(-1);
        ImGui::InputText("##2Dvts", vts.data(), vts.size());
        if (button("Snapshot save location", "选择快照保存位置", FunctionRole3D::Export, {-1, 0}))
            browse(vts, true, 2);
        ImGui::BeginDisabled(selected.empty() || !simulation.initialized());
        if (button("Export VTS snapshot", "导出 VTS 快照", FunctionRole3D::Export, {-1, 0}))
            exportWavefield();
        snapshotSaveRect = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
        ImGui::EndDisabled();
    }
    bool beginModelRead() {
        if (modelTask.busy() || materialTask.busy() || simulation.initializing()) return false;
        const auto input = SeisWave::Ui::parseFileInputPath(modelPath.data());
        if (!input) { error = input.message(language3D() != 0); return false; }
        running = false;
        simulation.pause();
        return modelTask.start([file = input.value](SegyImportProgress &state, LoadedModel &loaded,
                                                   std::string &message) {
            return readModelVts(file, loaded.document, message, &state) &&
                   SeisWave::Ui::importedVpBounds(loaded.document.parameters, state, loaded.vpRange);
        }, error);
    }
    bool completeModelRead() {
        LoadedModel loaded;
        if (!modelTask.take(loaded, error)) {
            if (modelTask.cancelled()) status = l("VTS load cancelled.", "已取消载入 VTS，原模型和记录保留。");
            else feedback.post(SeisWave::Ui::FeedbackSeverity::Error, "VTS", error);
            return false;
        }
        auto &document = loaded.document;
        document.compute.cudaDevice = -1;
        loaded.fallback = document.backend == BackendKind3D::Cuda &&
                          !Seis3D::Curvilinear::queryBackend3D(BackendKind3D::Cuda).available;
        if (loaded.fallback) document.backend = BackendKind3D::Cpu;
        if (rememberDraft && document.parameters.attenuation.enabled !=
                                 (navigation.current == SeisWave::Ui::Module2D::Viscoelastic)) {
            const auto target = document.parameters.attenuation.enabled
                                    ? SeisWave::Ui::Module2D::Viscoelastic
                                    : SeisWave::Ui::Module2D::Elastic;
            SeisWave::Ui::modelMailbox2D().post(
                target, {navigation.current, std::move(document.parameters), document.compute, document.backend});
            navigation.requested = SeisWave::Ui::moduleRoute(target);
            return true;
        }
        // Do not change the current draft, source paths or terrain until initialization succeeds.
        auto &p = document.parameters;
        const int margin = p.absorbing && !p.externalAbsorption ? Detail::domainLayout(p).widthX : 0;
        synchronizeSurfaceReceivers(p, false, 1024, margin);
        if (!simulation.requestInitialize(p, error, document.backend, document.compute)) return false;
        pendingBuild = PendingBuild{document.compute, {}, AfterBuild::None, std::move(loaded)};
        sourcePickMode = false;
        status = l("VTS verified. Rebuilding in background.", "VTS 校验通过，正在后台重建模型。");
        return true;
    }
    // Synchronous harness for noninteractive smoke checks. The UI polls on subsequent frames.
    bool loadModel() {
        if (!beginModelRead() || !completeModelRead()) return false;
        while (simulation.initializing()) {
            pollModelBuild();
            std::this_thread::yield();
        }
        return error.empty();
    }
    void commitLoadedModel(LoadedModel &&loaded) {
        auto &document = loaded.document;
        if (staged.useImportedMaterial) externalModelDraft = staged;
        else {
            internalModelDraft = staged;
            internalTerrainDraft = modelEditor.terrainState();
        }
        staged = std::move(document.parameters);
        settings = document.compute;
        selectedBackend = static_cast<int>(document.backend);
        modelEditor.restoreTerrainState({});
        if (staged.useImportedMaterial) {
            externalModelDraft = staged;
            importedVpRange = loaded.vpRange;
            restoreMaterialImportControls(true);
        } else {
            internalModelDraft = staged;
            internalTerrainDraft = modelEditor.terrainState();
        }
        status = loaded.fallback ? l("Model rebuilt at t=0 on CPU (CUDA unavailable here).", "模型已从 t=0 重建，本机 CUDA 不可用，采用 CPU。")
                                 : l("Model and simulation parameters restored at t=0.", "模型及模拟参数已恢复，从 t=0 开始。");
        if (std::abs(simulation.dt() - document.referenceDt) > 1e-10 * document.referenceDt)
            status += l(" Recomputed dt differs from the saved reference. Check active parameters.",
                        " 重新计算的 dt 与保存参考值不同，请核对生效参数面板。");
    }
    void restoreMaterialImportControls(bool rangeReady = false) {
        if (!staged.useImportedMaterial || !staged.importedMaterial) return;
        const auto &model = *staged.importedMaterial;
        importedModelDx = model.dx;
        importedModelDz = model.dz;
        importedComputeSpacing = staged.spacing;
        importedDensityGcc = model.sourceDensityInGPerCm3;
        std::snprintf(vpModelPath.data(), vpModelPath.size(), "%s", model.sourceVp.c_str());
        std::snprintf(vsModelPath.data(), vsModelPath.size(), "%s", model.sourceVs.c_str());
        std::snprintf(densityModelPath.data(), densityModelPath.size(), "%s", model.sourceDensity.c_str());
        if (!rangeReady) {
            importedVpRange = {std::numeric_limits<double>::infinity(), 0};
            for (float value : model.vp) if (value > 0) {
                importedVpRange[0] = std::min(importedVpRange[0], double(value));
                importedVpRange[1] = std::max(importedVpRange[1], double(value));
            }
        }
        const auto range = std::minmax_element(model.surfaceDepth.begin(), model.surfaceDepth.end());
        importedSurfaceRange = {*range.first, *range.second};
    }
    SeisWave::Ui::SegyImportTask2D materialTask;
    bool importMaterialModel(bool background = false) {
        if (rememberDraft && navigation.current == SeisWave::Ui::Module2D::Viscoelastic) {
            error = l("SEG-Y Q fields are not available yet. Import this model in the elastic module.", "当前尚未支持 SEG-Y Q 场，请在弹性模块导入该模型。");
            feedback.post(SeisWave::Ui::FeedbackSeverity::Warning, "SEG-Y", error); return false;
        }
        const auto vpInput = SeisWave::Ui::parseFileInputPath(vpModelPath.data());
        const auto vsInput = SeisWave::Ui::parseFileInputPath(vsModelPath.data());
        const auto rhoInput = SeisWave::Ui::parseFileInputPath(densityModelPath.data());
        if (!vpInput || !vsInput || !rhoInput) {
            error = (!vpInput ? vpInput : !vsInput ? vsInput : rhoInput).message(language3D() != 0);
            feedback.post(SeisWave::Ui::FeedbackSeverity::Error, "SEG-Y", error); return false;
        }
        SegyMaterialImportOptions options{importedModelDx, importedModelDz, importedModelX0,
                                          importedModelZ0, importedDensityGcc};
        if (!materialTask.start({vpInput.value, vsInput.value, rhoInput.value, options,
                                 importedComputeSpacing, false}, staged, error)) {
            feedback.post(SeisWave::Ui::FeedbackSeverity::Error, "SEG-Y", error);
            return false;
        }
        return background || completeMaterialImport();
    }
    bool completeMaterialImport() {
        Parameters next;
        if (!materialTask.take(next, error, &importedVpRange)) {
            if (materialTask.cancelled()) status = l("SEG-Y import cancelled.", "已取消 SEG-Y 导入。");
            else feedback.post(SeisWave::Ui::FeedbackSeverity::Error, "SEG-Y", error);
            return false;
        }
        fitAcquisition(next);
        if(!staged.useImportedMaterial) {
            internalModelDraft=staged;
            internalTerrainDraft=modelEditor.terrainState();
        }
        staged=std::move(next);
        restoreMaterialImportControls(true);
        terrainPreset = -1;
        terrainPresetSource.clear();
        openLayers = openTerrain = false;
        syncSurfaceReceivers();
        externalModelDraft=staged;
        status=l("SEG-Y Vp, Vs and density loaded. Apply to rebuild.","已载入 SEG-Y 的 Vp、Vs 和密度；应用后重建计算网格。");
        feedback.post(SeisWave::Ui::FeedbackSeverity::Success, "SEG-Y", status);
        return true;
    }
    bool sourceGeometryReady() const {
        return simulation.initialized() && SeisWave::Ui::sameElasticGeometry(staged, simulation.parameters());
    }
    bool placeSourceAt(std::array<double, 2> position) {
        if (!sourceGeometryReady() || running || simulation.busy() || simulation.initializing()) {
            error = l("Pause and apply geometry changes before selecting a source on the active model.",
                      "请先暂停并应用几何修改，再在生效模型中定位震源。");
            return false;
        }
        const auto pick = SeisWave::Ui::pickElasticSource(simulation.grid(), staged, position);
        if (!pick) {
            error = pick.failure == SeisWave::Ui::SourcePickFailure::InvalidGrid
                ? l("The grid cannot fit the selected source stencil; check model dimensions and source type.",
                    "当前网格无法容纳所选震源的边距，请检查模型尺寸和震源类型。")
                : l("Choose a point inside the solid target model, below its free surface.",
                    "请在目标模型的固体区域内单击；不能选择空气或模型外部。");
            feedback.post(SeisWave::Ui::FeedbackSeverity::Warning, l("Place source", "定位震源"), error);
            return false;
        }
        staged.sourceX = pick.x; staged.sourceZ = pick.z;
        sourcePickMode = false;
        char message[256];
        std::snprintf(message, sizeof(message), l("Source node (%d, %d), X %.2f m, Z %.2f m; apply to rebuild.",
                      "已选震源节点（%d，%d），X %.2f m，Z %.2f m；应用后重建。"), pick.x, pick.z, pick.position[0], pick.position[1]);
        status = message; error.clear();
        feedback.post(SeisWave::Ui::FeedbackSeverity::Success, l("Place source", "定位震源"), status);
        return true;
    }
    bool setComputeSpacing(double spacing) {
        if (!staged.useImportedMaterial) {
            staged.spacing = spacing;
            importedComputeSpacing = spacing;
            return true;
        }
        Parameters next;
        if (!resampleImportedMaterialGrid(staged, spacing, false, next, error)) return false;
        staged = std::move(next);
        importedComputeSpacing = staged.spacing;
        syncSurfaceReceivers();
        externalModelDraft = staged;
        materialRangeReady.fill(false);
        fit = true;
        status = l("Compute spacing changed; source dx/dz retained. Apply to rebuild.",
                   "计算间距与网格数已调整，原始 dx/dz 保持不变；应用后重建。");
        return true;
    }
    bool externalMaterialSupported() const {
        return !rememberDraft || navigation.current != SeisWave::Ui::Module2D::Viscoelastic;
    }
    void materialSourceControls() {
        ImGui::SeparatorText(l("Model source", "模型来源"));
        const float half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) / 2;
        if (SeisWave::Ui::parameterChoice2D(l("Internal###BuiltinModel", "程序内模型###BuiltinModel"),
                                           !staged.useImportedMaterial, half))
            selectMaterialSource(false);
        ImGui::SameLine();
        ImGui::BeginDisabled(!externalMaterialSupported());
        if (SeisWave::Ui::parameterChoice2D("SEG-Y###ExternalModel", staged.useImportedMaterial, half)) {
            if (externalModelDraft) selectMaterialSource(true);
            else requestMaterialImport = true;
        }
        if (!externalMaterialSupported() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", l("SEG-Y Q fields are not available; use the elastic module for external material models.", "尚未支持 SEG-Y Q 场；外部物性模型请使用弹性模块。"));
        ImGui::EndDisabled();
        if (staged.useImportedMaterial && staged.importedMaterial) {
            const auto &m = *staged.importedMaterial;
            ImGui::TextWrapped("%s %d × %d | dx %.4g m, dz %.4g m",
                              l("Source", "原始"), m.nx, m.nz, m.dx, m.dz);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Vp: %s\nVs: %s\nDensity: %s\n%s", m.sourceVp.c_str(), m.sourceVs.c_str(), m.sourceDensity.c_str(),
                                 m.sourceDensityInGPerCm3 ? "Source density: g/cm3; solver: kg/m3" : "Source / solver density: kg/m3");
        }
    }
    void selectMaterialSource(bool external){
        if(staged.useImportedMaterial==external)return;
        if(external){
            if(!externalModelDraft){error=l("Load a SEG-Y model first.","请先载入 SEG-Y 模型。");return;}
            internalModelDraft=staged;
            internalTerrainDraft=modelEditor.terrainState();
            staged=*externalModelDraft;staged.useImportedMaterial=true;
            restoreMaterialImportControls();
            status=l("SEG-Y material model selected; apply to rebuild the simulation.","已选择 SEG-Y 物性模型；应用后重建模拟。");
        }else{
            externalModelDraft=staged;
            if(internalModelDraft) staged=*internalModelDraft;
            else applyWorkbenchDefaults2D(staged);
            staged.useImportedMaterial=false;
            status=l("Program-generated model selected; adjust its terrain/layers, then apply.","已切换到程序内生成模型；可调整地形和层状参数后应用。");
        }
        if (staged.useImportedMaterial) { terrainPreset = -1; terrainPresetSource.clear(); }
        else modelEditor.restoreTerrainState(internalTerrainDraft);
        openLayers = openTerrain = false;
        error.clear();
        fitAcquisition(staged);syncSurfaceReceivers();materialRangeReady.fill(false);fit=true;
    }
    void materialImportControls() {
        if (requestMaterialImport) { ImGui::SetNextItemOpen(true, ImGuiCond_Always); requestMaterialImport = false; }
        if(parameterGroup("Import elastic properties from SEG-Y", "从 SEG-Y 导入弹性物性",0)){
            const auto fileRow = [&](const char *name, auto &buffer) {
                ImGui::PushID(name);
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(name);
                ImGui::SameLine(std::max(ImGui::CalcTextSize("Rho").x, ImGui::CalcTextSize(l("Rho", "密度")).x)
                                + ImGui::GetStyle().ItemSpacing.x);
                const float width = ImGui::CalcTextSize(l("Browse", "选择")).x + 2 * ImGui::GetStyle().FramePadding.x;
                ImGui::SetNextItemWidth(-width - ImGui::GetStyle().ItemSpacing.x);
                ImGui::InputTextWithHint("##path", ".sgy / .segy", buffer.data(), buffer.size());
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s\n%s", name, buffer.data());
                ImGui::SameLine();
                if (button("Browse", "选择", FunctionRole3D::Model, {width, 0})) browse(buffer, false, 3);
                ImGui::PopID();
            };
            fileRow("Vp", vpModelPath);
            fileRow("Vs", vsModelPath);
            fileRow(l("Rho", "密度"), densityModelPath);
            ImGui::TextWrapped("%s", l("Source spacing dx / dz (m)", "原始采样 dx / dz（m）"));
            const float half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) / 2;
            ImGui::SetNextItemWidth(half);
            ImGui::InputDouble("###matdx", &importedModelDx, 0, 0, "%.4f");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(-1);
            ImGui::InputDouble("###matdz", &importedModelDz, 0, 0, "%.4f");
            ImGui::Checkbox(l("Density values are g/cm³###ElasticSourceDensityUnit","原始密度为 g/cm³###ElasticSourceDensityUnit"),&importedDensityGcc);
            ImGui::TextWrapped("%s", importedDensityGcc ? l("Converted to kg/m³ on load", "载入时换算为 kg/m³")
                                                         : l("Source in kg/m³", "原始单位为 kg/m³"));
            ImGui::TextWrapped("%s", l("Compute h (m), 0 uses dx", "计算间距 h（m），0 沿用 dx"));
            ImGui::SetNextItemWidth(-1);
            ImGui::InputDouble("##ElasticImportComputeSpacing", &importedComputeSpacing, .5, 5, "%.4f");
            if (ImGui::TreeNode(l("Air mask and reload###SegyHelp", "空气掩码与重载说明###SegyHelp"))) {
                ImGui::TextWrapped("%s", l("The first solid sample defines each surface point. All traces share a depth datum. Keep the three original SEG-Y files for VTS reload.",
                    "每道首个有效样点定义地表。上部零值为空气，地下物性按统一深度采样。重开模型 VTS 需要三份原始文件。"));
                ImGui::TreePop();
            }
            if (staged.useImportedMaterial && staged.importedMaterial)
                ImGui::TextWrapped("%s Vp %.0f–%.0f m/s | %s %.0f–%.0f m",
                    l("Loaded", "已载入"), importedVpRange[0], importedVpRange[1],
                    l("Relative surface depth", "地表相对深度"), importedSurfaceRange[0], importedSurfaceRange[1]);
            ImGui::BeginDisabled(!externalMaterialSupported());
            if(button("Load Vp / Vs / density", "载入 Vp / Vs / 密度", FunctionRole3D::Model, {-1,0})) importMaterialModel(true);
            if (!externalMaterialSupported() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("%s", l("Import external materials in the elastic module; external Q fitting is not supported yet.", "请在弹性模块导入外部物性；当前尚未支持外部 Q 拟合。"));
            ImGui::EndDisabled();
        }
    }
    bool saveActiveModel() {
        if (!simulation.initialized()) {
            error = l("Build a model before exporting it.", "请先构建模型，再导出已生效模型。"); return false;
        }
        const auto output = SeisWave::Ui::outputFileInputPath(modelSavePath.data(), SeisWave::Ui::outputRoot() / "2d", ".vts");
        if (!output) { error = output.message(language3D() != 0); return false; }
        std::error_code fileError;
        if (!output.value.parent_path().empty()) std::filesystem::create_directories(output.value.parent_path(), fileError);
        if (fileError) { error = fileError.message(); return false; }
        const bool okay = writeModelVts(simulation, output.value, activeSettings, error);
        if (okay) status = simulation.parameters().useImportedMaterial
            ? l("Model saved with SEG-Y paths and hashes. Keep the originals.", "模型已保存原始 SEG-Y 路径及校验值，请保留源文件。")
            : l("Active model saved; pending edits are excluded.", "已保存当前生效模型，不包含待应用修改。");
        feedback.post(okay ? SeisWave::Ui::FeedbackSeverity::Success : SeisWave::Ui::FeedbackSeverity::Error,
                      l("Save active model", "保存生效模型"), okay ? status : error);
        return okay;
    }
    void modelFiles() {
        if (!parameterGroup("Model save / restore (.vts)", "模型保存与复现（.vts）", 0)) return;
        ImGui::TextWrapped("%s", l("Loading rebuilds at t=0. Linked SEG-Y sources are checked against SHA-256.",
                                   "载入时校验关联的 SEG-Y 源文件，成功后从 t=0 重建。"));
        ImGui::BeginDisabled(simulation.initializing());
        ImGui::TextUnformatted(l("Input model VTS", "载入模型路径"));
        ImGui::SetNextItemWidth(-1);
        ImGui::InputText("##2DmodelPath", modelPath.data(), modelPath.size());
        if (button("Browse model", "选择模型文件", FunctionRole3D::Model)) browse(modelPath, false, 2);
        SeisWave::Ui::continueButtonRow2D(l("Load model", "载入模型"));
        if (button("Load model", "载入模型", FunctionRole3D::Model) && !deferResultLoss(Intent::Load)) beginModelRead();
        ImGui::EndDisabled();
        ImGui::Separator();
        ImGui::TextUnformatted(l("Output active model VTS", "保存生效模型路径"));
        ImGui::SetNextItemWidth(-1);
        ImGui::InputText("##2DmodelSavePath", modelSavePath.data(), modelSavePath.size());
        if (button("Model save location", "选择保存位置", FunctionRole3D::Export, {-1,0})) browse(modelSavePath, true, 2);
        ImGui::BeginDisabled(!simulation.initialized());
        if (button("Save active model VTS", "保存当前生效模型 VTS", FunctionRole3D::Export, {-1,0})) saveActiveModel();
        ImGui::EndDisabled();
        if (dirty() && simulation.initialized()) ImGui::TextWrapped("%s", l("Exports use active parameters; pending edits and current records are retained.", "导出使用已生效参数；待应用修改与当前记录均保留。"));
    }
    void samplingControls() {
        ImGui::TextUnformatted(l("Record sampling interval", "记录采样间隔"));
        const double intervals[]{0, .5, 1, 2};
        int selected = 4;
        for (int i = 0; i < 4; ++i)
            if (staged.sampleIntervalMs == intervals[i]) selected = i;
        ImGui::SetNextItemWidth(-1);
        if (ImGui::Combo("##2DSamplePreset", &selected,
                         l("Each solver step\0" "0.5 ms\0" "1 ms\0" "2 ms\0Custom\0",
                           "每个计算步\0" "0.5 ms\0" "1 ms\0" "2 ms\0自定义\0")))
            staged.sampleIntervalMs = selected < 4 ? intervals[selected] : 1.5;
        if (selected == 4) {
            ImGui::SetNextItemWidth(-1);
            ImGui::InputDouble("###2DSampleMs", &staged.sampleIntervalMs, .1, 1, "%.5f ms");
            checkField(&staged.sampleIntervalMs);
        }
        ImGui::TextWrapped("%s", l("Uniform output times; linear interpolation between accepted steps. The solver dt is unchanged.",
                                   "按均匀时刻记录，步间线性插值；不改变求解 dt。"));
    }
    void browse(std::array<char, 2048> &path, bool save, int format = 0) {
#ifdef _WIN32
        std::array<wchar_t, 32768> name{};
        OPENFILENAMEW dialog{};
        dialog.lStructSize = sizeof(dialog);
        dialog.lpstrFile = name.data();
        dialog.nMaxFile = static_cast<DWORD>(name.size());
        dialog.lpstrFilter = format == 3 ? L"SEG-Y model (*.sgy;*.segy)\0*.sgy;*.segy\0All files\0*.*\0"
                            : format == 2 ? L"SeisWave model (*.vts)\0*.vts\0All files\0*.*\0"
                            : format == 1 ? L"Surface profile (*.csv;*.txt)\0*.csv;*.txt\0All files\0*.*\0"
                                          : L"SEG-Y (*.sgy;*.segy)\0*.sgy;*.segy\0All files\0*.*\0";
        dialog.lpstrDefExt = format == 2 ? L"vts" : format == 1 ? L"csv" : L"sgy";
        dialog.Flags = OFN_EXPLORER | OFN_PATHMUSTEXIST | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
        if (save ? GetSaveFileNameW(&dialog) : GetOpenFileNameW(&dialog)) {
            const auto utf8 = std::filesystem::path(name.data()).u8string();
            if (utf8.size() >= path.size()) {
                error = "Selected path is too long.";
                return;
            }
            std::snprintf(path.data(), path.size(), "%s", reinterpret_cast<const char *>(utf8.c_str()));
        }
#else
        (void)path;
        (void)save;
        (void)format;
#endif
    }
    void toolbar() {
        SeisWave::Ui::setGlassSceneActive(running);
        if(workspace.beginFrame()){layout=false;lastParameterMode=parameterHost.mode();}
        if(!workspace.message.empty())status=std::exchange(workspace.message,{});
        if (SeisWave::Ui::beginWorkbenchMenuBar()) {
            ImGui::BeginDisabled(simulation.initializing());
            if (button("Home", "主页", FunctionRole3D::Model) && !deferResultLoss(Intent::Home))
                home = true;
            homeRect = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
            navigation.draw(staged,settings,static_cast<BackendKind3D>(selectedBackend),error);
            if (navigation.requested && deferResultLoss(Intent::Route))
                pendingRoute = std::exchange(navigation.requested, 0);
            imagingRect=navigation.rootRect;
            ImGui::EndDisabled();
            if(SeisWave::Ui::MenuBarOverflow more({l("Workspace","工作区"),l("Appearance","界面外观"),l("Parameter panels","参数面板"),l("Help [F1]","帮助 [F1]")},l("More","更多"));more.open){
            if (SeisWave::Ui::beginDropdownMenu(l("Workspace", "工作区"))) {
                layoutMenu();
                ImGui::MenuItem(l("Operation log", "操作日志"), nullptr, &showOperationLog);
                std::array<bool,4> visibility{parameterWindow,summaryWindow,waveWindow,recordWindow};
                if(workspace.menu(2,visibility)){beforePreset.reset();layoutPreset=LayoutPreset::Balanced;lastRecordRatio=0;parameterWindow=visibility[0];summaryWindow=visibility[1];waveWindow=visibility[2];recordWindow=visibility[3];lastParameterMode=parameterHost.mode();layout=false;}
                ImGui::MenuItem(l("Parameters", "参数面板"), nullptr, &parameterWindow);
                ImGui::MenuItem(l("Active parameters", "当前生效参数"), nullptr, &summaryWindow);
                ImGui::MenuItem(l("Wavefield", "波场窗口"), nullptr, &waveWindow);
                ImGui::MenuItem(l("Receivers", "接收记录"), nullptr, &recordWindow);
                if (ImGui::MenuItem(l("Restore layout [F]", "恢复布局 [F]"))) {
                    chooseLayout(LayoutPreset::Balanced);
                }
                ImGui::EndMenu();
            }
            if (SeisWave::Ui::beginDropdownMenu(l("Appearance", "界面外观"))) {
                int language = language3D();
                ImGui::SetNextItemWidth(190);
                if (ImGui::Combo("##language2D", &language, "English\0简体中文\0"))
                    setLanguage3D(language);
                ImGui::SetNextItemWidth(230);
                if (ImGui::BeginCombo("##theme2D", themeName3D(themeIndex3D()))) {
                    for (int i = 0; i < themeCount3D; ++i)
                        if (ImGui::Selectable(themeName3D(i), themeIndex3D() == i))
                            applyTheme3D(i);
                    ImGui::EndCombo();
                }
                float font = SeisWave::Ui::interfaceFontSize();
                ImGui::SetNextItemWidth(230);
                if (ImGui::SliderFloat(l("Font size (px)", "字体大小（px）"), &font, 16, 28, "%.0f")) {
                    SeisWave::Ui::setInterfaceFontSize(font);
                }
                glassAppearanceControls3D();
                ImGui::EndMenu();
            }
            if (SeisWave::Ui::beginDropdownMenu(l("Parameter panels","参数面板"))) {
                if (parameterHost.menu()) parameterWindow = true;
                ImGui::Separator();
                int pixels = int(std::lround(SeisWave::Ui::elasticDockFontSize()));
                ImGui::SetNextItemWidth(190);
                if (ImGui::SliderInt(l("Dock font", "左栏字号"), &pixels, 16, 28, "%d px",
                                     ImGuiSliderFlags_AlwaysClamp))
                    SeisWave::Ui::setElasticDockFontOverride(pixels);
                if (ImGui::MenuItem(l("Auto (+3 px, up to 28)", "自动跟随（+3 px，最高 28）"),
                                    nullptr, !SeisWave::Ui::elasticDockFontOverride()))
                    SeisWave::Ui::setElasticDockFontOverride(0);
                ImGui::EndMenu();
            }
            if (button("Help [F1]", "帮助 [F1]", FunctionRole3D::Display))
                help = !help;
            }
            SeisWave::Ui::endWorkbenchMenuBar();
        }
        const auto *vp = ImGui::GetMainViewport();
        const auto elapsed=std::string(l("Compute time: ","计算耗时："))+SeisWave::Ui::computeElapsedText(simulation.diagnostics().totalStepMs);
        char progress[192];
        std::snprintf(progress,sizeof(progress),"%d / %d (%.1f%%) | t %.4f s | dt %.5f ms",simulation.step(),simulation.totalSteps(),
                      100.0*simulation.step()/std::max(1,simulation.totalSteps()),simulation.step()*simulation.dt(),simulation.dt()*1000);
        const char *runEnglish = simulation.initializing() ? "Cancel build" : running ? "Pause [Space]" : dirty() ? "Apply + run [Space]"
            : simulation.completed() ? "Restart [Space]" : simulation.step() > 0 ? "Continue [Space]" : "Run [Space]";
        const char *runChinese = simulation.initializing() ? "取消构建" : running ? "暂停 [Space]" : dirty() ? "应用并运行 [Space]"
            : simulation.completed() ? "重新运行 [Space]" : simulation.step() > 0 ? "继续运行 [Space]" : "运行 [Space]";
        const char* commands[]{l(runEnglish, runChinese),
            l("Step [N]","单步 [N]"),l("Clear [C]","清空 [C]"),l("Apply / rebuild","应用 / 重建"),l("Fit [R]","适配 [R]")};
        const auto& style=ImGui::GetStyle();std::array<float,7> widths{};
        for(int i=0;i<5;++i)widths[i]=ImGui::CalcTextSize(commands[i]).x+2*style.FramePadding.x;
        widths[5]=ImGui::CalcTextSize(elapsed.c_str()).x;
        widths[6]=ImGui::CalcTextSize(progress).x+2*style.FramePadding.x;
        SeisWave::Ui::CommandStrip2D strip(widths,{0,0,0,1,2,3,3},
            {l("Compute","计算"),l("Model","模型"),l("View","视图"),l("Status","状态")});
        const int rows=strip.rows(vp->WorkSize.x-2*style.WindowPadding.x);
        const float height=rows*ImGui::GetFrameHeight()+(rows-1)*style.ItemSpacing.y+2*style.WindowPadding.y;
        ImGui::SetNextWindowPos(vp->WorkPos);
        ImGui::SetNextWindowSize({vp->WorkSize.x, height});
        ImGui::Begin("##2DCommands", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoSavedSettings);
        const auto next=[&](int i){strip.next(i);};
        next(0);
        const auto runButtonLabel = std::string(l(runEnglish, runChinese)) + "###ElasticRunCommand";
        const auto actionRole = simulation.initializing() ? FunctionRole3D::Danger :
                                running ? FunctionRole3D::Model :
                                dirty() ? FunctionRole3D::Warning : FunctionRole3D::Run;
        if (SeisWave::Ui::primaryAction(runButtonLabel.c_str(), actionRole)) {
            dispatch(SeisWave::Ui::WorkbenchAction::ToggleRun);
        }
        next(1);
        ImGui::BeginDisabled(simulation.initializing());
        if (button("Step [N]", "单步 [N]", FunctionRole3D::Run))
            dispatch(SeisWave::Ui::WorkbenchAction::SingleStep);
        ImGui::EndDisabled();
        next(2);
        ImGui::BeginDisabled(!simulation.initialized() || simulation.initializing());
        if (button("Clear [C]", "清空 [C]", FunctionRole3D::Danger))
            dispatch(SeisWave::Ui::WorkbenchAction::ClearResults);
        if (!simulation.initialized() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", l("Build a model before clearing its fields and records.", "构建模型后才能清空对应波场和记录。"));
        ImGui::EndDisabled();
        next(3);
        ImGui::BeginDisabled(simulation.initializing());
        if(button("Apply / rebuild","应用 / 重建",FunctionRole3D::Model))dispatch(SeisWave::Ui::WorkbenchAction::ApplyParameters);
        ImGui::EndDisabled();
        next(4);
        if (button("Fit [R]", "适配 [R]", FunctionRole3D::Display))
            fit = true;
        next(5);ImGui::AlignTextToFramePadding();
        // Read after buttons so Clear/Step is reflected in the same UI frame.
        const auto currentElapsed=std::string(l("Compute time: ","计算耗时："))+SeisWave::Ui::computeElapsedText(simulation.diagnostics().totalStepMs);
        ImGui::TextUnformatted(currentElapsed.c_str());
        elapsedRect={ImGui::GetItemRectMin(),ImGui::GetItemRectMax()};
        if (ImGui::IsItemHovered() && ImGui::BeginTooltip()) {
            ImGui::TextUnformatted(SeisWave::Ui::computeElapsedHelp(language3D() != 0));
            if (simulation.initialized()) {
                const auto &d = simulation.diagnostics();
                const auto &active = simulation.parameters();
                ImGui::Separator();
                ImGui::Text("%s  |  %s  |  %d × %d",
                    simulation.backend().kind == BackendKind3D::Cuda ? "CUDA" : "CPU",
                    precisionName(active.precision), active.nx, active.nz);
                if (simulation.step() && d.totalStepMs > 0)
                    ImGui::Text(l("Mean %.3f ms/step", "平均 %.3f 毫秒/步"), d.totalStepMs / simulation.step());
                ImGui::Text(l("Solver arrays  %.1f MiB RAM  |  %.1f MiB VRAM",
                              "求解器数组  %.1f MiB 主存  |  %.1f MiB 显存"),
                            d.residentHostArrayBytes / 1048576., d.residentDeviceBytes / 1048576.);
            }
            ImGui::EndTooltip();
        }
        next(6);
        std::snprintf(progress,sizeof(progress),"%d / %d (%.1f%%) | t %.4f s | dt %.5f ms",simulation.step(),simulation.totalSteps(),
                      100.0*simulation.step()/std::max(1,simulation.totalSteps()),simulation.step()*simulation.dt(),simulation.dt()*1000);
        if (simulation.initializing()) ImGui::TextDisabled("%s", simulation.initializationCancellationRequested()
            ? l("Cancelling model build...", "正在取消模型构建…") : l("Building model in background...", "正在后台构建模型…"));
        else SeisWave::Ui::elasticProgress2D(
            static_cast<float>(simulation.step()) / std::max(1, simulation.totalSteps()), progress);
        ImGui::End();
        const ImVec2 pos{vp->WorkPos.x, vp->WorkPos.y + height};
        ImGui::SetNextWindowPos(pos);
        ImGui::SetNextWindowSize({vp->WorkSize.x, vp->WorkSize.y - height});
        ImGui::Begin("##2DDockHost", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoDocking |
                         ImGuiWindowFlags_NoSavedSettings);
        const auto id = ImGui::GetID("2DDock");
        const ImVec2 dockSize{vp->WorkSize.x, vp->WorkSize.y - height};
        const bool resized =
            lastDockSize.x > 0 && (lastDockSize.x != dockSize.x || lastDockSize.y != dockSize.y);
        auto *sidebar = ImGui::DockBuilderGetNode(parameterDockNode);
        const float sidebarWidth = sidebar ? sidebar->SizeRef.x : 0;
        SeisWave::Ui::resizeDockSpace2D(id, lastDockSize, dockSize);
        const float panelFont = SeisWave::Ui::elasticDockFontSize();
        if ((resized || panelFont != lastParameterFont) && sidebar && sidebar->ParentNode &&
            sidebar->ParentNode->SplitAxis == ImGuiAxis_X && sidebar->ParentNode->ChildNodes[0] == sidebar) {
            // Resize both sides of the split, retaining any extra width the user provided.
            auto *other = sidebar->ParentNode->ChildNodes[1];
            if (other) {
                const float total = std::max(1.f, sidebar->SizeRef.x + other->SizeRef.x);
                const float minimum = std::min(panelFont * 16.f, total * .40f);
                sidebar->SizeRef.x = std::clamp(sidebarWidth, minimum, total * .40f);
                other->SizeRef.x = total - sidebar->SizeRef.x;
            }
        }
        lastParameterFont = panelFont;
        const bool recordProcessing =
            recordView.settings.agc.enabled || recordView.settings.normalizeEach;
        const float recordMinimum =
            2 * ImGui::GetFrameHeight() + ImGui::GetFontSize() * (recordProcessing ? 2 : 1) +
            2 * ImGui::GetStyle().WindowPadding.y + 3 * ImGui::GetStyle().ItemSpacing.y +
            std::clamp(dockSize.y - 450.f, 88.f, 120.f);
        // Keep the compact legend and at least one plot row in the upper pane.
        const float recordCeiling = std::clamp(1.f - (158.f + 2 * ImGui::GetFontSize()) /
            std::max(1.f, dockSize.y - 24.f), .50f, .64f);
        // Automatic minimums are temporary; keep the user's preferred split so
        // enlarging the window or reducing the font restores the prior balance.
        const bool recordMetricsChanged = resized || lastDockFont != ImGui::GetFontSize() ||
                                          lastRecordProcessing != recordProcessing;
        auto *recordNode = ImGui::DockBuilderGetNode(recordDockNode);
        if (recordNode && recordNode->ParentNode &&
            recordNode->ParentNode->SplitAxis == ImGuiAxis_Y) {
            auto *parent = recordNode->ParentNode;
            auto *other = parent->ChildNodes[parent->ChildNodes[0] == recordNode ? 1 : 0];
            if (other) {
                const float total = std::max(1.f, recordNode->SizeRef.y + other->SizeRef.y);
                const float ratio = recordNode->SizeRef.y / total;
                if (lastRecordRatio <= 0 ||
                    (!recordMetricsChanged && std::abs(ratio - lastRecordRatio) > .02f)) {
                    recordPreferredRatio = ratio;
                    recordHeightConstrained = false;
                }
                if (recordMetricsChanged) {
                    if (!recordHeightConstrained)
                        recordPreferredRatio = ratio;
                    const float preferred = recordPreferredRatio * total;
                    const float minimum = std::min(recordMinimum, total * .64f);
                    const float desired = std::min(std::max(preferred, minimum),
                        layoutPreset == LayoutPreset::Records ? std::max(minimum, recordCeiling * total)
                                                              : std::max(1.f, total - 1));
                    recordNode->SizeRef.y = desired;
                    other->SizeRef.y = std::max(1.f, total - desired);
                    recordHeightConstrained = std::abs(desired - preferred) > .5f;
                }
                lastRecordRatio = recordNode->SizeRef.y / total;
            }
        }
        lastDockFont = ImGui::GetFontSize();
        lastRecordProcessing = recordProcessing;
        if (resized)
            fit = true;
        ImGui::DockSpace(id, {0, 0});
        if (lastParameterMode != parameterHost.mode()) {
            layout = !workspace.changeMode(lastParameterMode, parameterHost.mode());
            lastParameterMode = parameterHost.mode();
        }
        if (lastWidth != static_cast<int>(vp->Size.x) || lastHeight != static_cast<int>(vp->Size.y))
            fit = true;
        if (layout || !ImGui::DockBuilderGetNode(id)) {
            fit = true;
            ImGui::DockBuilderRemoveNode(id);
            ImGui::DockBuilderAddNode(id, ImGuiDockNodeFlags_DockSpace);
            ImGui::DockBuilderSetNodeSize(id, {vp->WorkSize.x - 24, vp->WorkSize.y - height - 20});
            ImGuiID main = id, left{}, records{};
            if (parameterHost.mode() != 1) {
                const auto fraction = layoutPreset == LayoutPreset::Model ? .39f :
                    layoutPreset == LayoutPreset::Balanced ? panelFont * 20.f / vp->Size.x :
                    std::max(320.f, panelFont * 16.f) / vp->Size.x;
                ImGui::DockBuilderSplitNode(main, ImGuiDir_Left,
                    std::clamp(fraction, layoutPreset == LayoutPreset::Balanced ? .25f : .22f, .40f), &left, &main);
            }
            focusParameters = true;
            recordPreferredRatio = layoutPreset == LayoutPreset::Records ? .62f : .31f;
            const float recordRatio =
                std::clamp(recordMinimum / std::max(1.f, dockSize.y),
                           std::min(recordPreferredRatio, recordCeiling), .64f);
            ImGui::DockBuilderSplitNode(main, ImGuiDir_Down, recordRatio, &records, &main);
            lastRecordRatio = recordRatio;
            recordHeightConstrained = std::abs(recordRatio - recordPreferredRatio) > .001f;
            parameterDockNode = left;
            recordDockNode = records;
            if (parameterHost.mode() != 1)
                ImGui::DockBuilderDockWindow(label("Parameters and run", "参数与运行").c_str(),
                                             left);
            if (parameterHost.mode() != 1)
                ImGui::DockBuilderDockWindow(
                    label("Active simulation parameters", "当前模拟参数").c_str(), left);
            ImGui::DockBuilderDockWindow(label("Curved X-Z wavefield", "曲面 X–Z 波场").c_str(),
                                         main);
            ImGui::DockBuilderDockWindow(label("Receiver records", "接收记录").c_str(), records);
            ImGui::DockBuilderFinish(id);
            layout = false;
            lastWidth = static_cast<int>(vp->Size.x);
            lastHeight = static_cast<int>(vp->Size.y);
        }
        lastWidth = static_cast<int>(vp->Size.x);
        lastHeight = static_cast<int>(vp->Size.y);
        ImGui::End();
    }
    void updateTerrainPreview(){modelEditor.updateTerrainPreview();}
    bool syncTerrainPreset(){return modelEditor.syncTerrainPreset();}
    bool chooseTerrainPreset(int i){return modelEditor.chooseTerrainPreset(i);}
    bool setTerrainPresetWidth(double w){return modelEditor.setTerrainPresetWidth(w);}
    void terrainPresetControls(){modelEditor.terrainPresetControls();}
    bool loadTerrain(){return modelEditor.loadTerrain();}
    void modelDialogs(){
        ImGui::BeginDisabled(simulation.initializing());
        modelEditor.modelDialogs();
        ImGui::EndDisabled();
    }
    void attenuationControls() {
        const auto input=[&](const char* en,const char* zh,double& value,double increment){ImGui::TextUnformatted(l(en,zh));ImGui::SetNextItemWidth(-1);const auto id=std::string("##")+en;ImGui::InputDouble(id.c_str(),&value,increment,increment*10,"%.3f");};
        if(parameterGroup("Qp / Qs attenuation (GSLS)", "Qp / Qs 黏弹性（GSLS）",0)) {
            auto& q=staged.attenuation;
            ImGui::BeginDisabled(rememberDraft);
            ImGui::Checkbox(l("Enable material attenuation","启用介质衰减"),&q.enabled);
            attenuationToggleRect={ImGui::GetItemRectMin(),ImGui::GetItemRectMax()};
            if (rememberDraft && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("%s", l("Select Elastic or Viscoelastic in the module menu; this switch follows that selection.", "请在模块菜单选择弹性或黏弹性，此开关由物理模块决定。"));
            ImGui::EndDisabled();
            if(q.enabled){
                if(!staged.layered){input("Qp","Qp",q.qp,5);attenuationQpRect={ImGui::GetItemRectMin(),ImGui::GetItemRectMax()};input("Qs","Qs",q.qs,5);}
                else ImGui::TextWrapped("%s",l("Qp/Qs are set per layer in the layer editor.","Qp/Qs 在层表编辑器中逐层设置。"));
                ImGui::SliderInt(l("Relaxation mechanisms","松弛机制数"),&q.mechanisms,1,3);
                input("Band minimum (Hz)","拟合频带下限（Hz）",q.minFrequency,1);input("Band maximum (Hz)","拟合频带上限（Hz）",q.maxFrequency,5);input("Reference frequency (Hz)","参考频率（Hz）",q.referenceFrequency,1);
                ImGui::TextWrapped("%s",l("Vp/Vs are phase velocities at the reference frequency. Q is fitted over this band; more mechanisms cost more memory. Passive bulk/shear checks may reject incompatible Qp/Qs.","Vp/Vs 为参考频率处相速度；Q 在所设频带内近似拟合。机制数越多，内存越大。不满足体积/剪切被动性的 Qp/Qs 将被拒绝。"));
                if(staged.frequency<q.minFrequency||2.5*staged.frequency>q.maxFrequency)ImGui::TextWrapped("%s",l("The source effective band may exceed the Q fit band.","源的有效频带可能超出 Q 拟合频带，请核对。"));
            }
        }
    }
#include "ElasticParameterPanels2D.inc"
    void undoEdits() {
        if (!simulation.initialized())
            return;
        staged = simulation.parameters();
        restoreMaterialImportControls();
        terrainPreset = activeTerrainPreset;
        terrainPresetSource = activeTerrainPresetSource;
        terrainResampledNx = staged.nx;
        terrainResampledSpacing = staged.spacing;
        updateTerrainPreview();
        settings = activeSettings;
        selectedBackend = static_cast<int>(simulation.backend().kind);
        error.clear();
        status = l("Edits reverted to the active model; results retained.",
                   "已恢复为当前生效参数，计算结果保留。");
    }
    void restoreDefaults() {
        applyWorkbenchDefaults2D(staged);
        importedComputeSpacing = 0;
        wavePalette = modelPalette = 1;
        grayBackdrop = false;
        syncSurfaceReceivers();
        if (rememberDraft)
            staged.attenuation.enabled = navigation.current == SeisWave::Ui::Module2D::Viscoelastic;
        terrainPreset = -1;
        terrainPresetSource.clear();
        error.clear();
        status =
            l("Defaults staged; apply to build the model.", "默认参数已写入草稿，应用后构建模型。");
    }
    void controls() {
        recordView.workspace = &workspace;
        if (parameterHost.mode() != 1)
            controlsPanel(false);
        drawOperationLog();
    }
    void floatingControls() {
        if (modelTask.draw(language3D() != 0)) completeModelRead();
        if (materialTask.draw(language3D() != 0)) completeMaterialImport();
        if (parameterHost.mode() == 0)
            return;
        std::swap(category, floatingCategory);
        controlsPanel(true);
        std::swap(category, floatingCategory);
    }
    std::string panelTitle(bool summary) const {
        auto title = summary ? label("Active simulation parameters", "当前模拟参数")
                             : label("Parameters and run", "参数与运行");
        // Shorten only the visible part. Existing saved dock layouts keep their IDs.
        const auto *pane = ImGui::FindWindowByName(title.c_str());
        if ((pane && pane->Size.x < ImGui::GetFontSize() * 20.f) || ImGui::GetMainViewport()->WorkSize.x < 1180)
            title.replace(0, title.find("###"), summary ? l("Active", "生效值") : l("Setup", "参数"));
        return title;
    }
    bool jumpToDiagnostics{}, auditChangesOnly{};
    void focusDockedPanel(bool summary) const {
        // Docked tabs are selected by the tab bar on the following frame.
        // SetNextWindowFocus alone only changes keyboard focus in this ImGui version.
        auto *window = ImGui::FindWindowByName(panelTitle(summary).c_str());
        if (window && window->DockNode && window->DockNode->TabBar && !window->DockTabIsVisible)
            window->DockNode->TabBar->NextSelectedTabId = window->TabId;
        ImGui::SetNextWindowFocus();
    }
    ImRect parameterFieldsRect, diagnosticsButtonRect, defaultsRect;
    void controlsPanel(bool floating) {
        if (!floating && !parameterWindow)
            return;
        if (!floating && focusParameters) {
            focusDockedPanel(false);
            focusParameters = false;
        }
        const auto title = floating ? label("Floating parameters 2D", "悬浮参数 · 二维")
                                    : panelTitle(false);
        if (floating)
            parameterHost.prepare(title.c_str());
        bool open = true;
        const bool visible = ImGui::Begin(title.c_str(), floating ? &open : &parameterWindow,
                                          floating ? parameterHost.flags() : 0);
        if (floating && !open)
            SeisWave::Ui::setParameterDisplayMode(2, 0);
        if (!visible) {
            ImGui::End();
            return;
        }
        if (floating)
            parameterHost.tools();
        const bool docked = !floating && ImGui::IsWindowDocked();
        if (docked) ImGui::PushFont(nullptr, SeisWave::Ui::elasticDockFontSize());
        draftIssue = simulation.initializing() ? DraftIssue2D{} : checkDraft2D(staged);
        locating = std::exchange(requestLocate[floating], false) && draftIssue.field;
        if (locating) category = draftIssue.page;
        SeisWave::Ui::parameterTabs2D(category);
        if (SeisWave::Ui::elasticGroupTools(groupEpoch, groupsExpanded,
                                            simulation.initialized() && parameterHost.mode() != 1)) {
            summaryWindow = true;
            jumpToDiagnostics = true;
        }
        diagnosticsButtonRect = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
        const SeisWave::Ui::ParameterSession2D session{
            simulation.initialized(),
            dirty(),
            simulation.parameters().frequency,
            simulation.dt(),
            error,
            running,
            simulation.busy(),
            simulation.completed(),
            simulation.step() > 0,
            samplingWarning(),
            simulation.initializing(),
            simulation.initializationCancellationRequested()};
        const SeisWave::Ui::ElasticFooter2D footer{session};
        // A child per category preserves each page's scroll offset across switches.
        ImGui::PushID(category);
        const float issueHeight = draftIssue.field ? ImGui::GetTextLineHeightWithSpacing() : 0.f;
        ImGui::BeginChild("##2DParameterFields", {0, -footer.height() - issueHeight}, ImGuiChildFlags_None,
                          ImGuiWindowFlags_AlwaysVerticalScrollbar);
        parameterFieldsRect = ImGui::GetCurrentWindow()->InnerRect;
        ImGui::PushTextWrapPos(0);
        ImGui::BeginDisabled(simulation.initializing() && category <= 2);
        for (const auto &panel : panels.panels()) {
            if (static_cast<int>(panel.category) != category)
                continue;
            ImGui::PushID(panel.id.c_str());
            panel.draw();
            ImGui::PopID();
        }
        ImGui::EndDisabled();
        if (parameterGroup("Diagnostics", "数值诊断") && simulation.initialized()) {
            const auto &d = simulation.diagnostics();
            ImGui::TextWrapped("%s", simulation.backend().deviceName.c_str());
            ImGui::Text(simulation.parameters().attenuation.enabled
                            ? "PPW %.2f | elastic-equivalent energy %.4g J/m"
                            : "PPW %.2f | Energy %.4g J/m",
                        d.ppw, d.energy);
            ImGui::Text("%.3f s | %.4f ms/step", d.totalStepMs / 1000,
                        simulation.step() ? d.totalStepMs / simulation.step() : 0);
            ImGui::Text("traction %.3g", d.tractionRelative);
            if (d.ppw < 8)
                ImGui::TextWrapped("%s", l("Sampling is below the 8 PPW reference.",
                                           "空间采样低于参考每波长 8 点。"));
        }
        if (!error.empty())
            ImGui::TextWrapped("%s", error.c_str());
        else
            ImGui::TextWrapped("%s", status.c_str());
        ImGui::PopTextWrapPos();
        ImGui::EndChild();
        ImGui::PopID();
        syncSurfaceReceivers();
        locating = false;
        if (draftIssue.field) {
            const auto caption = std::string(l("Locate  ", "定位  ")) + l(draftIssue.en, draftIssue.zh) + "###DraftIssue";
            const float available = ImGui::GetContentRegionAvail().x - 2 * ImGui::GetStyle().FramePadding.x;
            const bool compact = ImGui::CalcTextSize(caption.c_str(), nullptr, true).x > available;
            pushFunctionStyle3D(FunctionRole3D::Danger);
            requestLocate[floating] = ImGui::SmallButton(compact ? l("Locate error###DraftIssue", "定位错误###DraftIssue")
                                                                 : caption.c_str());
            issueRect = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
            if (compact && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", l(draftIssue.en, draftIssue.zh));
            popFunctionStyle3D();
        }
        const auto sessionActions = footer.draw();
        rebuildRect = sessionActions.rebuildRect;
        defaultsRect = sessionActions.defaultsRect;
        errorDetailsRect = sessionActions.errorDetailsRect;
        copyErrorRect = sessionActions.copyErrorRect;
        if (sessionActions.cancelBuild)
            dispatch(SeisWave::Ui::WorkbenchAction::CancelBuild);
        if (sessionActions.rebuild)
            dispatch(SeisWave::Ui::WorkbenchAction::ApplyParameters);
        if (sessionActions.undo)
            dispatch(SeisWave::Ui::WorkbenchAction::UndoEdits);
        if (sessionActions.defaults)
            dispatch(SeisWave::Ui::WorkbenchAction::Defaults);
        if (docked) ImGui::PopFont();
        ImGui::End();
    }
    MaterialProfile2D section;
    int profileField{}, profileRow{-1};
    void materialComparison(const Parameters &p, const Grid &g) {
        const auto &m = *p.importedMaterial;
        if (section.revision != geometryRevision || profileRow < 0)
            profileRow = std::clamp(int(std::lround(-m.z0 / m.dz)) + 1, 0, m.nz - 1);
        const char *fields[]{"Vp (m/s)", "Vs (m/s)", l("Density (kg/m3)", "密度 (kg/m³)")};
        ImGui::SetNextItemWidth(-1);
        ImGui::Combo("##ProfileField", &profileField, fields, 3);
        ImGui::TextUnformatted(l("Source row (zero-based)", "原始行号（从 0 起）"));
        ImGui::SetNextItemWidth(-1);
        ImGui::SliderInt("##ProfileRow", &profileRow, 0, m.nz - 1, "%d",
                         ImGuiSliderFlags_AlwaysClamp);
        section.update(p, g, profileRow, profileField, geometryRevision);
        ImGui::TextWrapped(l("Source Z %.3f m | Local Z %.3f m", "原始 Z %.3f m | 模型 Z %.3f m"),
                           section.sourceZ, section.z);
        const auto &a = section.raw, &b = section.target;
        const auto gridName = l("Grid", "网格");
        const auto plot = [&](bool surface) {
            if (!ImPlot::BeginPlot(surface ? "##airSurface" : "##materialSlice",
                                   {-1, 10 * ImGui::GetFontSize()}, ImPlotFlags_NoMouseText)) return;
            ImPlot::SetupAxes("X (m)", surface ? "Z (m)" : fields[profileField], ImPlotAxisFlags_AutoFit,
                              ImPlotAxisFlags_AutoFit | (surface ? ImPlotAxisFlags_Invert : 0));
            ImPlot::SetupLegend(ImPlotLocation_South, ImPlotLegendFlags_Outside | ImPlotLegendFlags_Horizontal);
            ImPlot::PlotLine("SEG-Y", a.x.data(), (surface ? a.surface : a.value).data(), int(a.x.size()));
            ImPlot::PlotScatter(gridName, b.x.data(), (surface ? b.surface : b.value).data(), int(b.x.size()));
            ImPlot::EndPlot();
        };
        plot(true);
        if (a.solid || b.solid) plot(false);
        const auto range = [&](const char *name, const MaterialProfile2D::Series &s) {
            if (s.solid) ImGui::TextWrapped("%s  %.3f - %.3f  (%zu)", name, s.low, s.high, s.solid);
            else ImGui::TextWrapped("%s  %s", name, l("No solid samples", "无有效固体样点"));
        };
        range("SEG-Y", a);
        range(gridName, b);
        ImGui::TextWrapped("%s", l("Surface above, constant-depth section below. Grid values interpolated vertically. Gaps indicate air or missing coverage.",
                                    "上图为地表，下图为等深剖面。计算网格沿物理深度线性插值。空缺表示空气或超出覆盖范围。"));
        if (a.stride > 1 || b.stride > 1)
            ImGui::TextWrapped(l("Display and range strides %d / %d", "图件和范围统计抽稀步长 %d / %d"), a.stride, b.stride);
    }
    void activeParameters() {
        if (!summaryWindow||parameterHost.mode()==1)
            return;
        if (jumpToDiagnostics) {
            focusDockedPanel(true);
            ImGui::SetNextWindowCollapsed(false);
        }
        if (!ImGui::Begin(panelTitle(true).c_str(), &summaryWindow) ||
            (jumpToDiagnostics && ImGui::GetCurrentWindow()->Hidden)) {
            ImGui::End();
            return;
        }
        const bool docked = ImGui::IsWindowDocked();
        if (docked) ImGui::PushFont(nullptr, SeisWave::Ui::elasticDockFontSize());
        if (!simulation.initialized()) {
            ImGui::TextWrapped("%s", simulation.initializing()
                ? l("Building the first model in background. Active parameters appear after a successful build.", "正在后台构建首个模型，成功后显示生效参数。")
                : l("No active model. Apply parameters to build one.", "当前尚无生效模型，请应用参数并构建。"));
            if (docked) ImGui::PopFont();
            ImGui::End(); return;
        }
        const auto &p = simulation.parameters();
        const auto &g = simulation.grid();
        const auto &d = simulation.diagnostics();
        const bool pending = dirty();
        ImGui::PushTextWrapPos(0);
        ImGui::TextColored(functionColor3D(pending ? FunctionRole3D::Warning : FunctionRole3D::Run), "%s",
                           pending ? l("Edits pending / active values below", "存在待应用修改 / 下列为生效值")
                                   : l("All parameters applied", "参数已全部生效"));
        if (pending)
            ImGui::TextWrapped("%s", l("Arrows show staged values. dt is recalculated only after a successful rebuild.",
                                       "箭头后为待应用值；仅在重建成功后更新 dt。"));
        ImGui::TextWrapped("%s", simulation.backend().deviceName.c_str());
        ImGui::Text("MacCormack DRP + RK4 / %s / %s", precisionName(p.precision),
                    p.attenuation.enabled ? "P-SV + GSLS" : "P-SV");
        ImGui::SeparatorText(l("Effective time / geometry", "生效时间与几何"));
        ImGui::Text("dt = %.8f ms", simulation.dt() * 1000);
        ImGui::Text("%s %.5f ms", l("Record dt", "记录间隔"), simulation.recordDt() * 1000);
        ImGui::Text("f0 %.3f Hz | CFL %.3f", p.frequency, p.cfl);
        if(p.absorbing&&p.absorber==Absorber::CfsPml)ImGui::Text("CFS-PML | %.2f MiB | dt limit %.6f ms",d.cpmlMemoryMiB,d.cpmlDt*1000);
        if(p.attenuation.enabled){ImGui::Text("GSLS %d | fref %.3f Hz | band %.3f..%.3f Hz",p.attenuation.mechanisms,p.attenuation.referenceFrequency,p.attenuation.minFrequency,p.attenuation.maxFrequency);if(!p.layered)ImGui::Text("Qp %.3f | Qs %.3f",p.attenuation.qp,p.attenuation.qs);}
        ImGui::Text("%d x %d | h %.4f m", p.nx, p.nz, p.spacing);
        ImGui::Text("%s: %s",l("Field/model precision","波场／模型精度"),precisionName(p.precision));
        ImGui::Text("%s %d x %d",l("Computation (with absorber)","计算节点（含吸收带）"),g.nx-2*ghost,g.nz-2*ghost);
        ImGui::TextUnformatted(p.source.kind == SeisWave::SourceKind::IsotropicMoment
                                   ? l("Isotropic moment source", "各向同性爆炸矩源")
                                   : l("Directional body force", "定向体力源"));
        ImGui::Text("t = %.5f s | %d / %d", simulation.step() * simulation.dt(), simulation.step(), simulation.totalSteps());
        ImGui::Text("%s %.5f s", l("Effective stop", "实际停止时刻"), simulation.totalSteps() * simulation.dt());
        ImGui::Text("X / Z = %.2f x %.2f m", (p.nx - 1) * p.spacing, (p.nz - 1) * p.spacing);
        ImGui::Text("%s %.3f m", l("Flatten", "展平深度"), g.flattenDepth);
        const auto src = g.coordinates[g.modelIndex((p.sourceX < 0 ? p.nx / 2 : p.sourceX),p.sourceZ)];
        ImGui::Text("%s (%.2f, %.2f) m", l("Source", "震源"), src[0], src[1]);
        const auto &traces = simulation.receivers();
        ImGui::Text("%zu %s | %zu %s", traces.size(), l("traces", "道"), traces.front().vx.size(), l("samples", "样点"));
        ImGui::Text("%s %.5f s", l("Last record", "记录末时刻"), (traces.front().vx.size() - 1) * simulation.recordDt());
        if (p.sampleIntervalMs > 0 && simulation.recordDt() < simulation.dt())
            ImGui::TextWrapped("%s", l("Output is denser than solver steps: interpolated samples add no temporal resolution.",
                                       "输出比计算步更密：插值不会提高原计算时间分辨率。"));
        if (simulation.recordDt() * 2 * 2.5 * p.frequency >= 1)
            ImGui::TextWrapped("%s", l("Record Nyquist is below the 2.5 f0 reference bandwidth; choose a shorter interval.",
                                       "记录奈奎斯特频率低于 2.5f0 参考频带，请缩短采样间隔。"));
        const bool auditOpen = ImGui::CollapsingHeader(l("Parameter audit###ModelAudit", "参数核对###ModelAudit"));
        if (auditOpen && pending)
            ImGui::Checkbox(l("Changed rows only###AuditDiff", "只看有变化的条目###AuditDiff"), &auditChangesOnly);
        int changedRows = 0;
        const auto number = [](double v) {
            char text[64];
            std::snprintf(text, sizeof(text), "%.8g", v);
            return std::string(text);
        };
        if (auditOpen && ImGui::BeginTable("##2DActiveTable", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                                                       ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn(l("Parameter", "参数"), ImGuiTableColumnFlags_WidthStretch, .48f);
            ImGui::TableSetupColumn(l("Active / pending", "生效 / 待应用"), ImGuiTableColumnFlags_WidthStretch, .52f);
            ImGui::TableHeadersRow();
            const auto row = [&](const char *en, const char *zh, const std::string &value,
                                 const std::string &edit, bool changed) {
                if (changed) ++changedRows;
                if (pending && auditChangesOnly && !changed) return;
                ImGui::TableNextRow(); ImGui::TableNextColumn();
                ImGui::TextWrapped("%s", l(en, zh)); ImGui::TableNextColumn();
                ImGui::TextWrapped("%s", value.c_str());
                if (changed) {
                    ImGui::PushStyleColor(ImGuiCol_Text, functionColor3D(FunctionRole3D::Warning));
                    ImGui::TextWrapped("-> %s", edit.c_str());
                    ImGui::PopStyleColor();
                }
            };
            const auto scalar = [&](const char *en, const char *zh, double active, double edit) {
                row(en, zh, number(active), number(edit), active != edit);
            };
#define ROW(en, zh, member) scalar(en, zh, p.member, staged.member)
            ROW("Nx", "X 节点", nx); ROW("Nz", "Z 节点", nz);
            ROW("Spacing (m)", "间距（m）", spacing);
            const auto source = [](const Parameters &m) {
                return m.useImportedMaterial ? "SEG-Y" : m.layered ? l("Layered", "内部分层") : l("Uniform", "内部均匀");
            };
            row("Material source", "介质来源", source(p), source(staged),
                p.useImportedMaterial != staged.useImportedMaterial || p.layered != staged.layered);
            if (p.useImportedMaterial || staged.useImportedMaterial) {
                const auto info = [&](const Parameters &m) -> std::string {
                    if (!m.useImportedMaterial || !m.importedMaterial) return "-";
                    const auto &src = *m.importedMaterial;
                    return std::to_string(src.nx) + " × " + std::to_string(src.nz) +
                           "  (" + number(src.dx) + " / " + number(src.dz) + " m)";
                };
                const auto a = info(p), b = info(staged);
                row("SEG-Y nodes (dx / dz)", "原始节点（dx / dz）", a, b, a != b);
                const auto fingerprint = [](const Parameters &m) -> std::string {
                    if (!m.useImportedMaterial || !m.importedMaterial) return "-";
                    const auto &src = *m.importedMaterial;
                    return src.sourceSha256[0].substr(0, 8) + " / " + src.sourceSha256[1].substr(0, 8) +
                           " / " + src.sourceSha256[2].substr(0, 8);
                };
                row("SHA-256 prefixes (Vp / Vs / rho)", "文件摘要前缀（Vp / Vs / 密度）",
                    fingerprint(p), fingerprint(staged),
                    !p.importedMaterial || !staged.importedMaterial || p.useImportedMaterial != staged.useImportedMaterial ||
                        p.importedMaterial->sourceSha256 != staged.importedMaterial->sourceSha256);
                const auto unit = [](const Parameters &m) {
                    return !m.useImportedMaterial || !m.importedMaterial ? "-" :
                           m.importedMaterial->sourceDensityInGPerCm3 ? "g/cm³" : "kg/m³";
                };
                row("Source density unit", "原始密度单位", unit(p), unit(staged),
                    std::string_view(unit(p)) != unit(staged));
            }
            const auto uniform = [](const Parameters &m) { return !m.useImportedMaterial && !m.layered; };
            if (uniform(p) || uniform(staged)) {
                const auto property = [&](const char *en, const char *zh, double active, double draft) {
                    row(en, zh, uniform(p) ? number(active) : "-", uniform(staged) ? number(draft) : "-",
                        uniform(p) != uniform(staged) || active != draft);
                };
                property("Uniform Vp (m/s)", "均匀 Vp（m/s）", p.vp, staged.vp);
                property("Uniform Vs (m/s)", "均匀 Vs（m/s）", p.vs, staged.vs);
                property("Density (kg/m³)", "均匀密度（kg/m³）", p.density, staged.density);
            }
            if (p.layered || staged.layered)
                row("Layer count", "层数", p.layered ? std::to_string(p.layers.size()) : "-",
                    staged.layered ? std::to_string(staged.layers.size()) + l(" (edited)", "（已修改）") : "-",
                    p.layered != staged.layered || p.layers != staged.layers);
            if (p.importedSurface || staged.importedSurface) {
                ROW("Datum (m)", "高程基准（m）", surfaceDatum);
                row("Surface samples", "地表样点", p.importedSurface ? std::to_string(p.surfaceSamples.size()) : "-",
                    staged.importedSurface ? std::to_string(staged.surfaceSamples.size()) + l(" (edited)", "（已修改）") : "-",
                    p.importedSurface != staged.importedSurface || p.surfaceSamples != staged.surfaceSamples);
            } else {
                ROW("Relief (m)", "起伏振幅（m）", relief); ROW("Wavelength (m)", "地形波长（m）", wavelength);
            }
            ROW("Flatten (0=auto)", "展平（0=自动）", flattenDepth);
            ROW("Frequency (Hz)", "主频（Hz）", frequency);
            ROW("Source sigma (m)", "震源标准差（m）", sourceSigmaM);
            ROW("Source radius (m)", "震源半径（m）", sourceRadiusM);
            if (p.attenuation.enabled || staged.attenuation.enabled) {
                ROW("Q enabled (0/1)", "衰减（0/1）", attenuation.enabled);
                ROW("Mechanisms", "松弛机制数", attenuation.mechanisms);
                ROW("Q band min (Hz)", "拟合下限（Hz）", attenuation.minFrequency);
                ROW("Q band max (Hz)", "拟合上限（Hz）", attenuation.maxFrequency);
                ROW("Reference (Hz)", "参考频率（Hz）", attenuation.referenceFrequency);
                if (!p.layered && !staged.layered) {
                    ROW("Qp", "Qp", attenuation.qp);
                    ROW("Qs", "Qs", attenuation.qs);
                }
            }
            scalar("Source kind (0=force, 1=moment)", "震源（0=力，1=矩）", static_cast<int>(p.source.kind), static_cast<int>(staged.source.kind));
            const auto direction = [&](const auto &v) { return number(v[0]) + ", " + number(v[1]) + ", " + number(v[2]); };
            row("Force direction XYZ (raw)", "力方向 XYZ（原值）", direction(p.source.direction), direction(staged.source.direction), p.source.direction != staged.source.direction);
            ROW("Force (N/m)", "体力（N/m）", forcePerLength); ROW("Moment (N)", "各向同性矩（N）", momentPerLength);
            ROW("Source X (-1=center)", "震源 X（-1=居中）", sourceX); ROW("Source Z", "震源 Z", sourceZ);
            ROW("Duration (s)", "时长（s）", duration); ROW("Step cap (0=duration)", "步数上限（0=按时长）", maxSteps);
            ROW("CFL", "CFL", cfl); ROW("Absorption (0/1)", "吸收层（0/1）", absorbing);
            scalar("Precision (0=FP64,1=FP32)","精度（0=FP64，1=FP32）",static_cast<int>(p.precision),static_cast<int>(staged.precision));
            ROW("External absorber (0/1)","吸收带外扩（0/1）",externalAbsorption);
            ROW("X sponge cells", "X 吸收格数", spongeX); ROW("Z sponge cells", "底部吸收格数", spongeZ);
            ROW("Sponge strength", "吸收强度", spongeStrength);
            scalar("Boundary kind (0=sponge,1=PML)","边界类型（0=海绵，1=PML）",static_cast<int>(p.absorber),static_cast<int>(staged.absorber));
            if(p.absorber==Absorber::CfsPml||staged.absorber==Absorber::CfsPml){
                scalar("PML target R","PML目标R",p.cpml.targetReflection,staged.cpml.targetReflection);
                scalar("PML kappa max","PML κ最大值",p.cpml.kappaMax,staged.cpml.kappaMax);
                scalar("PML Hz (0=source)","PML频率（0=随源）",p.cpml.frequency,staged.cpml.frequency);
            }
            ROW("Auto survey (0/1)", "自动布设（0/1）", autoSurfaceReceivers);
            if (p.autoSurfaceReceivers || staged.autoSurfaceReceivers) {
                ROW("Requested traces", "期望道数", receiverTargetCount);
            }
            ROW("Receiver start", "接收起点", receiverStart); ROW("Receiver count", "接收道数", receiverCount);
            ROW("Receiver index stride", "接收节点间隔", receiverStride); ROW("Receiver depth index", "接收深度索引", receiverDepth);
            ROW("Sample interval ms (0=dt)", "采样毫秒（0=dt）", sampleIntervalMs);
#undef ROW
            scalar("Backend (0=CPU, 1=CUDA)", "核心（0=CPU，1=CUDA）", static_cast<int>(simulation.backend().kind), selectedBackend);
            scalar("CPU threads requested", "请求 CPU 线程", activeSettings.cpuThreads, settings.cpuThreads);
            scalar("CUDA device requested (-1=auto)", "请求 CUDA 卡（-1=自动）", activeSettings.cudaDevice, settings.cudaDevice);
            ImGui::EndTable();
            if (pending && auditChangesOnly && !changedRows)
                ImGui::TextWrapped("%s", l("Pending settings outside this table. Review the draft before rebuilding.",
                                            "待应用修改未在表内列出，请在重建前核对草稿。"));
        }
        if (p.layered && ImGui::CollapsingHeader(l("Active layers", "生效层表"), ImGuiTreeNodeFlags_DefaultOpen)) {
            for (std::size_t i = 0; i < p.layers.size(); ++i) {
                const auto &v = p.layers[i];
                ImGui::TextWrapped("%zu: h %.2f m | Vp %.1f | Vs %.1f | rho %.1f", i + 1, v.thickness, v.vp, v.vs, v.density);
                if(p.attenuation.enabled)ImGui::Text("Qp %.3f | Qs %.3f",v.qp,v.qs);
            }
        }
        ImGui::SeparatorText(l("Numerical diagnostics", "数值诊断"));
        if (jumpToDiagnostics) ImGui::SetScrollHereY(0);
        ImGui::Text("PPW %.2f", d.ppw);
        char minJ[64];
        std::snprintf(minJ, sizeof(minJ), l("Full J min %.6f", "全域最小 J %.6f"), g.minJacobian);
        if (ImGui::GetContentRegionAvail().x - ImGui::GetItemRectSize().x >
            ImGui::CalcTextSize(minJ).x + ImGui::GetStyle().ItemSpacing.x + ImGui::GetStyle().WindowPadding.x)
            ImGui::SameLine();
        ImGui::TextUnformatted(minJ);
        if (p.useImportedMaterial && p.importedMaterial) {
            if (jumpToDiagnostics) ImGui::SetNextItemOpen(true);
            if (ImGui::CollapsingHeader(l("SEG-Y depth comparison###DepthProfile", "SEG-Y 等深剖面对照###DepthProfile")))
                materialComparison(p, g);
        }
        if (jumpToDiagnostics) ImGui::SetNextItemOpen(true);
        jumpToDiagnostics = false;
        if (ImGui::CollapsingHeader(l("Target grid quality###MeshQuality", "目标网格质量###MeshQuality"))) {
            const auto &quality = g.quality;
            const auto show = [&](const char *name, double value, const std::array<int, 2> &at) {
                const auto pos = g.coordinates[g.modelIndex(at[0], at[1])];
                ImGui::TextWrapped("%s %.5g  |  (i,k)=(%d,%d)  |  (X,Z)=(%.2f, %.2f) m",
                                   name, value, at[0], at[1], pos[0], pos[1]);
            };
            show(l("Min node J", "节点最小 J"), quality.minJacobian, quality.minJacobianNode);
            show(l("Min angle (deg)", "最小内角（度）"), quality.minAngleDeg, quality.minAngleCell);
            show(l("Max edge ratio", "最大长短边比"), quality.maxEdgeRatio, quality.maxRatioCell);
            ImGui::TextWrapped("%s", l("Zero-based target indices. Cells use the upper-left node. External strips excluded.",
                                       "索引从 0 开始，单元位置取左上节点。统计范围不含外扩吸收带。"));
        }
        ImGui::Text("%s | RAM %.1f MiB | CUDA %.1f MiB",precisionName(p.precision),d.residentHostArrayBytes/(1024.*1024),d.residentDeviceBytes/(1024.*1024));
        ImGui::Text("dt wave %.6f ms", d.waveDt * 1000);
        ImGui::Text("dt damping %.6f ms", d.dampingDt * 1000);
        ImGui::Text("dt source %.6f ms", d.sourceDt * 1000);
        if(p.absorbing&&p.absorber==Absorber::CfsPml)ImGui::Text("CFS-PML | %.2f MiB | dt limit %.6f ms",d.cpmlMemoryMiB,d.cpmlDt*1000);
        if(p.attenuation.enabled){ImGui::Text("GSLS %d | state fields %d | dt relax %.6f ms",p.attenuation.mechanisms,d.stateFields,d.relaxationDt*1000);ImGui::TextWrapped(l("Maximum fitted Q error %.2f%%; energy is an elastic-equivalent diagnostic, not total viscoelastic energy.","Q 拟合最大相对误差 %.2f%%；能量为弹性等效诊断，不是黏弹性总能量。"),d.maxRelativeQError*100);}
        ImGui::Text("%s %d", l("CPU workers", "生效 CPU 线程"), simulation.backend().workerThreads);
        ImGui::Text("%s %d", l("CUDA device", "生效 CUDA 卡"), simulation.backend().cudaDevice);
        ImGui::Text("%.3f s | %.4f ms/step", d.totalStepMs / 1000, simulation.step() ? d.totalStepMs / simulation.step() : 0);
        ImGui::PopTextWrapPos();
        if (docked) ImGui::PopFont();
        ImGui::End();
    }
    ImRect layerButtonRect;
    void waveViewTools(const Parameters &p) {
        // Keep view tools, dimensions and absorber status on the same line.
        // Report the current rendering strides in the tooltip, independent of the grid overlay.
        char dimensions[160], nodes[48];
        std::snprintf(nodes, sizeof(nodes), "%d × %d", p.nx, p.nz);
        std::snprintf(dimensions, sizeof(dimensions), "%s   |   %.4g × %.4g m   |   %.4g Hz",
                      nodes, (p.nx - 1) * p.spacing, (p.nz - 1) * p.spacing, p.frequency);
        const auto room = [] {
            return ImGui::GetCurrentWindow()->WorkRect.Max.x - ImGui::GetItemRectMax().x -
                   ImGui::GetStyle().ItemSpacing.x;
        };
        const auto layers = l("Layers", "图层");
        if (room() > ImGui::CalcTextSize(layers).x + 2 * ImGui::GetStyle().FramePadding.x) {
            ImGui::SameLine();
            if (ImGui::SmallButton(layers)) ImGui::OpenPopup("##WaveLayers");
            layerButtonRect = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
        }
        ImGui::SetNextWindowSizeConstraints({std::min(320.f, ImGui::GetMainViewport()->WorkSize.x * .8f), 0},
                                            {FLT_MAX, FLT_MAX});
        if (ImGui::BeginPopup("##WaveLayers")) {
            waveLayerControls();
            ImGui::TextDisabled("%s", l("Display only", "仅影响显示"));
            ImGui::SameLine();
            if (ImGui::SmallButton(l("Done", "完成")) ||
                (ImGui::IsWindowFocused() && !ImGui::IsAnyItemActive() && ImGui::IsKeyPressed(ImGuiKey_Escape)))
                ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        if (p.absorbing && p.externalAbsorption) {
            const char *toggle = sponge ? l("Absorber on [B]", "吸收带 开 [B]") : l("Absorber off [B]", "吸收带 关 [B]");
            if (room() > ImGui::CalcTextSize(toggle).x + 2 * ImGui::GetStyle().FramePadding.x) {
                ImGui::SameLine();
                if (ImGui::SmallButton(toggle)) sponge = !sponge;
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("%s", l("Show the absorber wavefield with the same amplitude scale. Exports keep only the target.",
                                               "吸收带与目标域共用波场色标，导出仍限于目标域。"));
            }
        }
        if (room() > ImGui::CalcTextSize(nodes).x) {
            const char *caption = room() > ImGui::CalcTextSize(dimensions).x ? dimensions : nodes;
            ImGui::SameLine();
            ImGui::TextDisabled("%s", caption);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s\n%s %d × %d\n%s %d × %d", dimensions, l("Wave stride", "波场采样步长"),
                                  renderStrideX, renderStrideZ, l("Grid stride", "网格线步长"),
                                  requestedRenderStrideX, requestedRenderStrideZ);
        }
    }
    void wavefield() {
        pendingSourceMarker = false;
        if (!waveWindow)
            return;
        const auto waveTitle = label("Curved X-Z wavefield", "曲面 X–Z 波场");
        const auto waveFlags = workspace.prepare(waveTitle.c_str());
        if (workspace.focused == waveTitle) {
            if (const auto *commands = ImGui::FindWindowByName("##2DCommands")) {
                const auto *viewport = ImGui::GetMainViewport();
                const float top =
                    std::max(viewport->WorkPos.y, commands->Pos.y + commands->Size.y) + 3;
                ImGui::SetNextWindowPos({viewport->WorkPos.x + 3, top});
                ImGui::SetNextWindowSize({viewport->WorkSize.x - 6,
                                          viewport->WorkPos.y + viewport->WorkSize.y - top - 3});
            }
        }
        if (!ImGui::Begin(waveTitle.c_str(), &waveWindow, waveFlags)) {
            ImGui::End();
            return;
        }
        workspace.tools(waveTitle.c_str());
        if (!simulation.initialized()) {
            ImGui::TextWrapped("%s", simulation.initializing()
                                         ? l("Building model in background... Display and layout "
                                             "controls remain available.",
                                             "正在后台构建模型…仍可调整显示与窗口布局。")
                                         : l("Apply model parameters to display the wavefield.",
                                             "请应用模型参数后查看波场。"));
            ImGui::End();
            return;
        }
        waveViewTools(simulation.parameters());
        std::string frameError;
        if (!simulation.readFrameIfChanged(component, frame, frameError, frameRevision, true)) {
            if (!frameError.empty())
                error = frameError;
            ImGui::TextWrapped("%s", frameError.empty() ? l("Refreshing wavefield in background...",
                                                            "后台正在刷新波场…")
                                                        : frameError.c_str());
            ImGui::End();
            return;
        }
        const bool compactWaveWindow = ImGui::GetContentRegionAvail().y < 225.f;
        const auto &p = simulation.parameters();
        const auto &g = simulation.grid();
        gain = std::isfinite(gain) ? std::clamp(gain, 0.f, 100.f) : 10.f;
        absorberOpacity = std::isfinite(absorberOpacity) ? std::clamp(absorberOpacity, 0.f, .5f)
                                                         : SeisWave::Ui::defaultAbsorberOpacity2D;
        const auto &material = modelComponent == 0 ? g.vp : modelComponent == 1 ? g.vs : g.density;
        if (!materialRangeReady[modelComponent]) {
            double lo = std::numeric_limits<double>::infinity(), hi = -lo;
            for (int k = 0; k < p.nz; ++k) {
                const auto row = material.begin() + g.modelIndex(0, k);
                const auto mm = std::minmax_element(row, row + p.nx);
                lo = std::min(lo, *mm.first);
                hi = std::max(hi, *mm.second);
            }
            materialRangeCache[modelComponent] = {lo, hi};
            materialRangeReady[modelComponent] = true;
        }
        const auto [minMaterial, maxMaterial] = materialRangeCache[modelComponent];
        constexpr double uniformColorPosition = .45;
        const auto domain = Detail::domainLayout(p);
        const auto frameIndex = [&](int i, int k) {
            return std::size_t(k) * domain.nx + (i + domain.offsetX);
        };
        const bool externalOverlay = p.absorbing && p.externalAbsorption && sponge;
        if (externalOverlay != lastExternalOverlay) {
            fit = true;
            lastExternalOverlay = externalOverlay;
        }
        if (peakRevision != frameRevision) {
            framePeak = 1e-30;
            nonfiniteWaveSamples = 0;
            for (int k = 0; k < p.nz; ++k)
                for (int i = 0; i < p.nx; ++i) {
                    const double value = frame[frameIndex(i, k)];
                    if (std::isfinite(value))
                        framePeak = std::max(framePeak, std::abs(value));
                    else
                        ++nonfiniteWaveSamples;
                }
            peakRevision = frameRevision;
        }
        if (nonfiniteWaveSamples && invalidWaveRevision != frameRevision) {
            running = false;
            simulation.pause();
            error =
                l("Nonfinite wavefield samples detected. Simulation paused; check material, grid "
                  "and time-step settings.",
                  "波场出现非有限值，已暂停；请检查介质、网格采样和时间步设置。原始数据未作修正。");
            feedback.post(SeisWave::Ui::FeedbackSeverity::Error, l("Wavefield display", "波场显示"),
                          error);
            invalidWaveRevision = frameRevision;
        }
        const bool visibleAmplitude = lockWaveScale || gain > 0.f;
        const bool relativeLabels = normalized && !lockWaveScale;
        const double range = waveRange();
        displayedWaveRange = visibleAmplitude ? range : 0.;
        if (lockWaveScale && (clipRevision != frameRevision || lastClipLimit != range)) {
            std::size_t clipped = 0;
            if (framePeak > range)
                for (int k = 0; k < p.nz; ++k)
                    for (int i = 0; i < p.nx; ++i)
                        clipped += std::abs(frame[frameIndex(i,k)]) > range;
            clippedPercent = 100. * double(clipped) / (double(p.nx) * p.nz);
            clipRevision = frameRevision;
            lastClipLimit = range;
        }
        const auto background = palette3D().background;
        const WaveColorStyle colorStyle{frameRevision,
                                        geometryRevision,
                                        range,
                                        visibleAmplitude ? 1.f : 0.f,
                                        absorberOpacity,
                                        component,
                                        modelComponent,
                                        wavePalette,
                                        modelPalette,
                                        showModel,
                                        showWave,
                                        sponge,
                                        grayBackdrop,
                                        {background.x, background.y, background.z, background.w},
                                        nonfiniteWaveSamples};
        if (!waveColorStyle || *waveColorStyle != colorStyle) {
            waveColorStyle = colorStyle;
            ++waveColorGeneration;
        }
        renderedAbsorberCells = 0;
        renderedTargetCells = 0;
        renderedSurfaceNormals = 0;
        std::vector<SeisWave::Ui::ScalarLegend> legends;
        char legendTitle[192];
        if (showWave && visibleAmplitude) {
            const char *name = component == 0   ? "Vz"
                               : component == 1 ? "Vx"
                               : component == 2 ? "|V|"
                                                : "p";
            const char *unit = component == 3 ? "Pa" : "m/s";
            if (lockWaveScale)
                std::snprintf(legendTitle, sizeof(legendTitle), "%s (%s) · %s", name, unit, l("fixed","固定"));
            else if (relativeLabels)
                std::snprintf(legendTitle, sizeof(legendTitle), "%s | 1 = %.3g %s", name, range,
                              unit);
            else
                std::snprintf(legendTitle, sizeof(legendTitle), "%s (%s)", name, unit);
            legends.push_back({legendTitle, component == 2 ? 0. : (relativeLabels ? -1. : -range),
                               relativeLabels ? 1. : range,
                               [this](double t) { return paletteColor(t, wavePalette); }});
        }
        if (showWave && !visibleAmplitude)
            ImGui::TextDisabled("%s", l("Wavefield muted (gain 0)", "波场显示已静音（增益为 0）"));
        if (showModel) {
            std::snprintf(legendTitle, sizeof(legendTitle), "%s (%s)",
                          modelComponent == 0   ? "Vp"
                          : modelComponent == 1 ? "Vs"
                                                : "Density",
                          modelComponent == 2 ? "kg/m3" : "m/s");
            legends.push_back({legendTitle, minMaterial, maxMaterial,
                               [this, uniform = minMaterial == maxMaterial](double t) {
                                   return materialColor(uniform ? uniformColorPosition : t);
                               }});
        }
        const auto gap = ImGui::GetStyle().ItemSpacing;
        const float legendHeight = compactWaveWindow && !legends.empty() ? 34.f :
            SeisWave::Ui::scalarLegendHeight(static_cast<int>(legends.size()), ImGui::GetContentRegionAvail().x);
        const float plotHeight = std::max(60.f, ImGui::GetContentRegionAvail().y - legendHeight -
                                               (legends.empty() ? 0 : gap.y) - 2);
        if (fit)
            ImPlot::SetNextAxesToFit();
        const auto previousInputMap = ImPlot::GetInputMap();
        if (sourcePickMode) {
            ImPlot::GetInputMap().Pan = ImGuiMouseButton_Middle;
            ImPlot::GetInputMap().Fit = ImGuiMouseButton_Middle;
        }
        if (ImPlot::BeginPlot("##curved2D", {-1, plotHeight},
                              ImPlotFlags_NoLegend | ImPlotFlags_Equal)) {
            const auto flags = plotHeight < 190 ? ImPlotAxisFlags_NoLabel : ImPlotAxisFlags_None;
            ImPlot::SetupAxes("X (m)", l("Depth (m)", "深度 (m)"),
                              flags | (plotHeight < 160 ? ImPlotAxisFlags_NoTickLabels : 0),
                              ImPlotAxisFlags_Invert | flags);
            // Fitting both bounds lets Equal expand the shorter axis, keeping the
            // complete model in view without distorting physical aspect ratios.
            const double xmax = (p.nx - 1) * p.spacing, zmax = (p.nz - 1) * p.spacing;
            const double normalLength = .07 * std::min(xmax, zmax);
            const double normalMargin = showSurfaceNormals ? normalLength : 0.;
            const double fitLeft =
                             (externalOverlay ? -domain.widthX * p.spacing : 0) - normalMargin,
                         fitRight = (externalOverlay ? xmax + domain.widthX * p.spacing : xmax) +
                                    normalMargin,
                         fitBottom = externalOverlay ? zmax + domain.widthZ * p.spacing : zmax;
            double zmin = 0;
            for (int i = externalOverlay ? -domain.offsetX : 0;
                 i < p.nx + (externalOverlay ? domain.offsetX : 0); ++i)
                zmin = std::min(zmin, g.coordinates[g.modelIndex(i, 0)][1]);
            zmin -= normalMargin;
            if (plotHeight < ImGui::GetFontSize() * 10) {
                ImPlot::SetupAxisTicks(ImAxis_X1, 0, xmax, 3);
                ImPlot::SetupAxisTicks(ImAxis_Y1, 0, zmax, 2);
                ImPlot::SetupAxisFormat(ImAxis_X1, "%.3g");
                ImPlot::SetupAxisFormat(ImAxis_Y1, "%.3g");
            }
            const double boundsX[]{fitLeft - .02 * (fitRight - fitLeft),
                                   fitRight + .02 * (fitRight - fitLeft)},
                boundsZ[]{zmin - .02 * (fitBottom - zmin), fitBottom + .02 * (fitBottom - zmin)};
            ImPlot::SetNextLineStyle({0, 0, 0, 0});
            ImPlot::PlotLine("##modelBounds", boundsX, boundsZ, 2);
            const auto limits = ImPlot::GetPlotLimits();
            domainVisible = limits.X.Min <= fitLeft && limits.X.Max >= fitRight &&
                            limits.Y.Min <= zmin && limits.Y.Max >= fitBottom;
            auto *draw = ImPlot::GetPlotDrawList();
            ImPlot::PushPlotClipRect();
            const auto toPixel = [&](int i, int k) {
                const auto x = g.coordinates[g.modelIndex(i, k)];
                return ImPlot::PlotToPixels(x[0], x[1]);
            };
            const auto plotSize = ImPlot::GetPlotSize();
            const auto plotPosition = ImPlot::GetPlotPos();
            wavePlotRect = {plotPosition,
                            {plotPosition.x + plotSize.x, plotPosition.y + plotSize.y}};
            wavePlotLimits = limits;
            const int visibleNodesX =
                SeisWave::Ui::visibleNodeCount2D(limits.X.Max - limits.X.Min, p.spacing, p.nx - 1);
            const int visibleNodesZ =
                SeisWave::Ui::visibleNodeCount2D(limits.Y.Max - limits.Y.Min, p.spacing, p.nz - 1);
            renderStrideX = autoWaveRenderStride
                                ? std::max(1, static_cast<int>(std::ceil(
                                                  visibleNodesX / std::max(64.f, plotSize.x / 2))))
                                : std::min(requestedWaveStrideX, p.nx - 1);
            renderStrideZ = autoWaveRenderStride
                                ? std::max(1, static_cast<int>(std::ceil(
                                                  visibleNodesZ / std::max(64.f, plotSize.y / 2))))
                                : std::min(requestedWaveStrideZ, p.nz - 1);
            const auto colorAt = [&](int x, int z, bool absorberCell) {
                const auto q = g.modelIndex(x, z);
                const double model =
                    maxMaterial > minMaterial
                        ? std::clamp((material[q] - minMaterial) / (maxMaterial - minMaterial), 0.0,
                                     1.0)
                        : uniformColorPosition;
                auto base = showModel
                                ? ImGui::ColorConvertU32ToFloat4(materialColor(model))
                                : palette3D().background;
                base = blendWave(base, frame[frameIndex(x, z)], range);
                if (absorberCell)
                    base = SeisWave::Ui::tintAbsorber2D(base, absorberOpacity);
                if (sponge && p.absorbing && !p.externalAbsorption &&
                    (x < domain.widthX || x >= p.nx - domain.widthX || z >= p.nz - domain.widthZ)) {
                    base.x = base.x * (1 - absorberOpacity) + absorberOpacity;
                    base.y = base.y * (1 - absorberOpacity) + .5f * absorberOpacity;
                }
                return ImGui::ColorConvertFloat4ToU32(base);
            };
            const auto drawCell = [&](const ImVec2 *points, const ImU32 *colors,
                                      bool absorberCell) {
                quad(draw, points, colors);
                if (!absorberCell)
                    ++renderedTargetCells;
                else {
                    ++renderedAbsorberCells;
                    if (grid)
                        draw->AddPolyline(points, 4, IM_COL32(177, 106, 26, 90), ImDrawFlags_Closed,
                                          .5f);
                }
            };
            const auto renderCell = [&](int i, int k, int i1, int k1, bool absorberCell) {
                const ImVec2 points[4]{toPixel(i, k), toPixel(i1, k), toPixel(i1, k1),
                                       toPixel(i, k1)};
                const ImU32 colors[4]{colorAt(i, k, absorberCell), colorAt(i1, k, absorberCell),
                                      colorAt(i1, k1, absorberCell), colorAt(i, k1, absorberCell)};
                drawCell(points, colors, absorberCell);
            };
            const auto visible = [&](int x0, int x1, int z0, int z1, int stride) {
                return SeisWave::Ui::visibleVerticalGrid2D(
                    x0, x1, z0, z1, p.spacing, limits.X.Min, limits.X.Max, limits.Y.Min,
                    limits.Y.Max,
                    [&](int i, int k) { return g.coordinates[g.modelIndex(i, k)][1]; }, stride);
            };
            const auto drawRegion = [&](int slot, int x0, int x1, int z0, int z1, bool absorber) {
                const auto view = visible(x0, x1, z0, z1, renderStrideX);
                if (view.empty())
                    return;
                const int firstZ = SeisWave::Ui::alignedGridStart2D(view.z0, z0, renderStrideZ);
                const int lastZ =
                    std::min(z1, firstZ + ((view.z1 - firstZ + renderStrideZ - 1) / renderStrideZ) *
                                              renderStrideZ);
                auto &cache = waveColors[slot];
                if (cacheWaveColors &&
                    cache.update({view.x0, view.x1, firstZ, lastZ, renderStrideX, renderStrideZ},
                                 waveColorGeneration,
                                 [&](int i, int k) { return colorAt(i, k, absorber); })) {
                    const auto &xs = cache.x();
                    const auto &zs = cache.z();
                    const auto &colors = cache.colors();
                    if (verifyCachedColors) {
                        for (std::size_t z = 0; z < zs.size(); ++z)
                            for (std::size_t x = 0; x < xs.size(); ++x) {
                                ++cacheReferenceChecks;
                                cacheReferenceMismatches +=
                                    colors[z * xs.size() + x] != colorAt(xs[x], zs[z], absorber);
                            }
                    }
                    auto &pixels = wavePixels[slot];
                    pixels.resize(colors.size());
                    for (std::size_t z = 0; z < zs.size(); ++z)
                        for (std::size_t x = 0; x < xs.size(); ++x)
                            pixels[z * xs.size() + x] = toPixel(xs[x], zs[z]);
                    for (std::size_t z = 0; z + 1 < zs.size(); ++z)
                        for (std::size_t x = 0; x + 1 < xs.size(); ++x) {
                            const auto i = z * xs.size() + x;
                            const std::size_t corners[]{i, i + 1, i + 1 + xs.size(), i + xs.size()};
                            ImVec2 points[4];
                            ImU32 values[4];
                            for (int corner = 0; corner < 4; ++corner) {
                                points[corner] = pixels[corners[corner]];
                                values[corner] = colors[corners[corner]];
                            }
                            drawCell(points, values, absorber);
                        }
                } else {
                    for (int k = firstZ; k < view.z1; k += renderStrideZ)
                        for (int i = view.x0; i < view.x1; i += renderStrideX)
                            renderCell(i, k, std::min(x1, i + renderStrideX),
                                       std::min(z1, k + renderStrideZ), absorber);
                }
            };
            if (externalOverlay) {
                drawRegion(1, -domain.offsetX, 0, 0, p.nz - 1 + domain.widthZ, true);
                drawRegion(2, p.nx - 1, p.nx - 1 + domain.offsetX, 0, p.nz - 1 + domain.widthZ,
                           true);
                drawRegion(3, 0, p.nx - 1, p.nz - 1, p.nz - 1 + domain.widthZ, true);
            }
            drawRegion(0, 0, p.nx - 1, 0, p.nz - 1, false);
            const int gridStrideX = std::min(requestedRenderStrideX, p.nx - 1),
                      gridStrideZ = std::min(requestedRenderStrideZ, p.nz - 1);
            gridDisplayStride = std::max(gridStrideX, gridStrideZ);
            if (grid) {
                const auto view = visible(0, p.nx - 1, 0, p.nz - 1, gridStrideX);
                if (!view.empty()) {
                    const int firstZ = SeisWave::Ui::alignedGridStart2D(view.z0, 0, gridStrideZ);
                    for (int k = firstZ;; k = std::min(p.nz - 1, k + gridStrideZ)) {
                        for (int i = view.x0; i < view.x1; i += gridStrideX)
                            draw->AddLine(toPixel(i, k),
                                          toPixel(std::min(p.nx - 1, i + gridStrideX), k),
                                          color3D(palette3D().text, .25f));
                        if (k >= view.z1 || k == p.nz - 1)
                            break;
                    }
                    for (int i = view.x0;; i = std::min(p.nx - 1, i + gridStrideX)) {
                        for (int k = firstZ; k < view.z1; k += gridStrideZ)
                            draw->AddLine(toPixel(i, k),
                                          toPixel(i, std::min(p.nz - 1, k + gridStrideZ)),
                                          color3D(palette3D().text, .25f));
                        if (i >= view.x1 || i == p.nx - 1)
                            break;
                    }
                }
            }
            if (showSurfaceNormals) {
                // Grid normals point into the model (positive depth); draw the
                // opposite orientation so arrows point outward into the air.
                const int count = std::min(12, std::max(1, (p.nx - 1) / 8));
                for (int n = 1; n <= count; ++n) {
                    const int i = n * (p.nx - 1) / (count + 1);
                    const auto q = g.modelIndex(i, 0);
                    const auto position = g.coordinates[q], normal = g.normals[q];
                    const auto start = ImPlot::PlotToPixels(position[0], position[1]);
                    const auto tip = ImPlot::PlotToPixels(position[0] - normalLength * normal[0],
                                                          position[1] - normalLength * normal[1]);
                    const float dx = tip.x - start.x, dy = tip.y - start.y;
                    const float length = std::hypot(dx, dy);
                    if (length < 1.f || !std::isfinite(length))
                        continue;
                    const float ux = dx / length, uy = dy / length;
                    const float head = std::min(9.f, length * .38f), wing = head * .5f;
                    const ImVec2 left{tip.x - head * ux - wing * uy, tip.y - head * uy + wing * ux};
                    const ImVec2 right{tip.x - head * ux + wing * uy,
                                       tip.y - head * uy - wing * ux};
                    const ImU32 outline = IM_COL32(20, 28, 35, 255),
                                ink = IM_COL32(80, 245, 235, 255);
                    draw->AddLine(start, tip, outline, 4.f);
                    draw->AddLine(start, tip, ink, 2.f);
                    draw->AddTriangleFilled(tip, left, right, outline);
                    draw->AddTriangle(tip, left, right, ink, 1.4f);
                    ++renderedSurfaceNormals;
                }
            }
            for (const auto &r : simulation.receivers())
                draw->AddCircleFilled(toPixel(r.x, r.z), 2.4f, IM_COL32(43, 194, 165, 240));
            activeSourcePixel = toPixel(p.sourceX < 0 ? p.nx / 2 : p.sourceX, p.sourceZ);
            draw->AddCircleFilled(activeSourcePixel, 4.5f, IM_COL32(246, 147, 39, 255));
            if (sourceGeometryReady() &&
                (staged.sourceX != p.sourceX || staged.sourceZ != p.sourceZ)) {
                const int sx = staged.sourceX < 0 ? staged.nx / 2 : staged.sourceX;
                if (sx >= 0 && sx < p.nx && staged.sourceZ >= 0 && staged.sourceZ < p.nz) {
                    draw->AddCircle(toPixel(sx, staged.sourceZ), 7.f, color3D(palette3D().accent),
                                    0, 2.f);
                    pendingSourceMarker = true;
                }
            }
            if (sourcePickMode && wavePlotRect.Contains(ImGui::GetIO().MousePos) &&
                ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) {
                const auto mouse = ImPlot::GetPlotMousePos();
                const auto pixel = ImGui::GetIO().MousePos;
                draw->AddLine({pixel.x - 7, pixel.y}, {pixel.x + 7, pixel.y},
                              color3D(palette3D().accent), 1.5f);
                draw->AddLine({pixel.x, pixel.y - 7}, {pixel.x, pixel.y + 7},
                              color3D(palette3D().accent), 1.5f);
                ImGui::SetTooltip("%s\nX %.2f m | Z %.2f m",
                                  l("Click to stage the source; Esc to cancel.",
                                    "单击设置待应用震源；Esc 取消。"),
                                  mouse.x, mouse.y);
                if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
                    placeSourceAt({mouse.x, mouse.y});
            }
            ImPlot::PopPlotClipRect();
            ImPlot::EndPlot();
            fit = false;
        }
        ImPlot::GetInputMap() = previousInputMap;
        if (compactWaveWindow)
            SeisWave::Ui::drawCompactLegend2D(legends);
        else
            SeisWave::Ui::drawScalarLegendStrip("##2DFieldLegends", legends);
        ImGui::End();
    }
    // Visual-only candidate mapping: keep the active solver grid untouched.
    void previewNormalGrid() {
        if (!normalGridPreview)
            return;
        ImGui::SetNextWindowSize({1000, 720}, ImGuiCond_FirstUseEver);
        if (!ImGui::Begin(label("Normal-aligned grid preview", "近地表法向网格预览").c_str(),
                          &normalGridPreview)) {
            ImGui::End();
            return;
        }
        if (!simulation.initialized()) {
            ImGui::TextWrapped("%s",
                               l("Build the model before previewing its applied surface grid.",
                                 "请先构建模型，再预览生效地表的网格。"));
            ImGui::End();
            return;
        }
        normalGridStrength =
            std::isfinite(normalGridStrength) ? std::clamp(normalGridStrength, 0.f, 1.f) : 1.f;
        normalGridBendFraction = std::isfinite(normalGridBendFraction)
                                     ? std::clamp(normalGridBendFraction, .02f, .30f)
                                     : .10f;
        ImGui::TextWrapped("%s",
                           l("Preview only. Uses the applied terrain; the solver and exported "
                             "model remain unchanged.",
                             "仅预览候选网格，使用当前已应用地表；不参与计算，也不改变导出模型。"));
        ImGui::SetNextItemWidth(210);
        if (ImGui::SliderFloat(l("Normal alignment", "地表法向贴合程度"), &normalGridStrength, 0.f,
                               1.f, "%.2f", ImGuiSliderFlags_AlwaysClamp))
            previewGridFit = true;
        ImGui::SetNextItemWidth(210);
        if (ImGui::SliderFloat(l("Bend depth / flatten depth", "转向深度 / 展平深度"),
                               &normalGridBendFraction, .02f, .30f, "%.2f",
                               ImGuiSliderFlags_AlwaysClamp))
            previewGridFit = true;
        const char *densityChoices[]{l("Normal", "普通"), l("Dense", "较密"),
                                     l("Very dense", "更密")};
        ImGui::SetNextItemWidth(150);
        if (ImGui::Combo(l("Preview density", "预览网格密度"), &previewGridDensity, densityChoices,
                         3))
            previewGridFit = true;
        ImGui::SameLine();
        if (ImGui::Button(l("Fit grid", "适配网格")))
            previewGridFit = true;
        ImGui::TextWrapped("%s", l("At 1, surface grid lines follow the local normal; at 0, the "
                                   "current vertical mapping is shown.",
                                   "贴合程度为 1 时地表网格线沿局部法向；0 "
                                   "时为当前竖直映射。较小转向深度使网格提前转弯。"));
        const auto &p = simulation.parameters();
        const auto &g = simulation.grid();
        const auto &preview = normalGridCache.update(
            p, g, geometryRevision,
            {previewGridDensity, normalGridStrength, normalGridBendFraction});
        const int nx = preview.nx, nz = preview.nz, reductions = preview.reductions;
        const auto &xx = preview.x;
        const auto &zz = preview.z;
        const double bendDepth = preview.bendDepth;
        const bool finite = preview.finite;
        previewGridCells = preview.cells;
        previewMinJacobian = preview.minimumJacobian;
        ImGui::Text(l("Effective bend depth: %.2f m%s", "实际转向深度：%.2f m%s"), bendDepth,
                    reductions ? l(" (shortened automatically)", "（已自动缩短）") : "");
        if (bendDepth < p.spacing)
            ImGui::TextColored({1.f, .7f, .25f, 1.f}, "%s",
                               l("Bend depth is smaller than one solver grid step.",
                                 "转向深度小于一个计算网格间距，地表附近可能分辨不足。"));
        ImGui::SameLine();
        if (!finite || previewMinJacobian <= 0.)
            ImGui::TextColored(
                {1.f, .35f, .25f, 1.f}, "%s",
                l("Potential folded cells in sampled preview. Do not use for simulation.",
                  "预览采样发现可能的网格折叠，不能用于计算。"));
        else if (previewMinJacobian <= .1)
            ImGui::TextColored({1.f, .7f, .25f, 1.f},
                               l("Sampled cells are near collapse: %.3g", "采样单元接近退化：%.3g"),
                               previewMinJacobian);
        else
            ImGui::Text("%s %.3g", l("Sampled minimum cell orientation:", "采样单元最小方向指标："),
                        previewMinJacobian);
        ImGui::TextDisabled(l("Preview: %d x %d sampled nodes | Wheel: zoom | Right drag: box zoom "
                              "| Left drag: pan",
                              "预览：%d × %d 个抽样节点 | 滚轮缩放 | 右键框选放大 | 左键平移"),
                            nx, nz);
        ImGui::TextDisabled(
            "%s", l("Sampled check only; positive values do not prove full-grid validity.",
                    "仅检查抽样单元；指标为正不代表完整网格已通过验证。"));
        const auto background = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);
        const bool light =
            .2126f * background.x + .7152f * background.y + .0722f * background.z > .5f;
        const ImVec4 surfaceColor =
            light ? ImVec4{.02f, .38f, .36f, 1.f} : ImVec4{.12f, .9f, .85f, 1.f};
        const ImVec4 rowColor =
            light ? ImVec4{.08f, .34f, .58f, .82f} : ImVec4{.36f, .68f, .9f, .85f};
        const ImVec4 columnColor =
            light ? ImVec4{.67f, .29f, .08f, .8f} : ImVec4{1.f, .65f, .35f, .85f};
        ImGui::TextColored(surfaceColor, "%s", l("Surface", "地表"));
        ImGui::SameLine();
        ImGui::TextColored(rowColor, "%s", l("Depth lines", "水平向网格线"));
        ImGui::SameLine();
        ImGui::TextColored(columnColor, "%s", l("Normal-aligned lines", "纵向网格线"));
        if (finite && previewGridFit)
            ImPlot::SetNextAxesToFit();
        if (finite && ImPlot::BeginPlot("##normalGridPreview", {-1, -1},
                                        ImPlotFlags_NoLegend | ImPlotFlags_Equal)) {
            previewGridFit = false;
            ImPlot::SetupAxes("X (m)", l("Depth (m)", "深度 (m)"), 0, ImPlotAxisFlags_Invert);
            std::vector<double> xline(std::max(nx, nz)), zline(xline.size());
            for (int b = 0; b < nz; ++b) {
                for (int a = 0; a < nx; ++a) {
                    const auto i = static_cast<std::size_t>(b) * nx + a;
                    xline[a] = xx[i];
                    zline[a] = zz[i];
                }
                ImPlot::SetNextLineStyle(b == 0 ? surfaceColor : rowColor, b == 0 ? 2.5f : 1.f);
                ImGui::PushID(b);
                ImPlot::PlotLine("##row", xline.data(), zline.data(), nx);
                ImGui::PopID();
            }
            for (int a = 0; a < nx; ++a) {
                for (int b = 0; b < nz; ++b) {
                    const auto i = static_cast<std::size_t>(b) * nx + a;
                    xline[b] = xx[i];
                    zline[b] = zz[i];
                }
                ImPlot::SetNextLineStyle(columnColor, 1.f);
                ImGui::PushID(a);
                ImPlot::PlotLine("##column", xline.data(), zline.data(), nz);
                ImGui::PopID();
            }
            ImPlot::EndPlot();
        }
        ImGui::End();
    }
    void records() {
        if (!recordWindow)
            return;
        if (!ImGui::Begin(label("Receiver records", "接收记录").c_str(), &recordWindow)) {
            ImGui::End();
            return;
        }
        recordHeight = ImGui::GetWindowSize().y;
        if (!imported.traces.empty()) {
            bool source = useImported;
            if (ImGui::Checkbox(l("Imported SEG-Y (off: simulation)", "导入 SEG-Y（取消：当前模拟）"),
                                &useImported) &&
                source != useImported) {
                recordView.invalidate();
                selectedReceiver = 0;
            }
        }
        if (!simulation.initialized() && !useImported)
            ImGui::TextWrapped("%s", l("Receiver records appear after the model is built and advanced.", "模型构建并推进后，将在此显示接收记录。"));
        else recordView.drawContent(displayedRecords(), selectedReceiver);
        ImGui::End();
    }
    void shortcuts() {
        const auto &io = ImGui::GetIO();
        if (!io.WantTextInput && !ImGui::IsAnyItemActive() &&
            !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel) &&
            !io.KeyCtrl && !io.KeyAlt && !io.KeySuper) {
            if (ImGui::IsKeyPressed(ImGuiKey_F1))
                help = !help;
            if (!help) {
                if (ImGui::IsKeyPressed(ImGuiKey_Escape)) sourcePickMode = false;
                if (ImGui::IsKeyPressed(ImGuiKey_Space)) {
                    dispatch(SeisWave::Ui::WorkbenchAction::ToggleRun);
                }
                if (ImGui::IsKeyPressed(ImGuiKey_N)) {
                    dispatch(SeisWave::Ui::WorkbenchAction::SingleStep);
                }
                if (ImGui::IsKeyPressed(ImGuiKey_C)) {
                    dispatch(SeisWave::Ui::WorkbenchAction::ClearResults);
                }
                if (ImGui::IsKeyPressed(ImGuiKey_R))
                    fit = true;
                if (ImGui::IsKeyPressed(ImGuiKey_F)) {
                    chooseLayout(LayoutPreset::Balanced);
                }
                if (ImGui::IsKeyPressed(ImGuiKey_G))
                    grid = !grid;
                if (ImGui::IsKeyPressed(ImGuiKey_B))
                    sponge = !sponge;
                const int direction = io.KeyShift ? -1 : 1;
                if (ImGui::IsKeyPressed(ImGuiKey_Q))
                    wavePalette = (wavePalette + direction + 14) % 14;
                if (ImGui::IsKeyPressed(ImGuiKey_W))
                    component = (component + direction + 4) % 4;
                if (ImGui::IsKeyPressed(ImGuiKey_E)) {
                    grayBackdrop = false;
                    modelPalette = (modelPalette + direction + 14) % 14;
                }
            }
        }
        if (help) {
            const auto *vp = ImGui::GetMainViewport();
            ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Appearing, {.5f, .5f});
            ImGui::SetNextWindowSize(
                {std::min(1100.f, vp->WorkSize.x * .94f), std::min(350.f, vp->WorkSize.y * .72f)},
                ImGuiCond_Appearing);
            if (ImGui::Begin(l("Keyboard shortcuts###2DHelp", "快捷键说明###2DHelp"), &help,
                             ImGuiWindowFlags_NoDocking)) {
                if (ImGui::BeginTable("##2DHelpHorizontal", 3,
                                      ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_BordersInnerV)) {
                    ImGui::TableNextColumn();
                    ImGui::SeparatorText(l("Run", "计算"));
                    ImGui::TextWrapped(
                        "%s", l("Space: run / pause\nN: one step\nC: clear current fields\nEdited parameters "
                                "apply on Run or Reset / apply.",
                                "Space：运行/"
                                "暂停\nN：单步\nC：清空当前波场\n修改参数后，运行或重置并应用使之生效。"));
                    ImGui::TableNextColumn();
                    ImGui::SeparatorText(l("Display", "显示"));
                    ImGui::TextWrapped(
                        "%s", l("Q: wave palette\nW: component\nE: material palette\nShift: reverse\nG: grid "
                                "/ B: sponge",
                                "Q：波场色带\nW：显示分量\nE：模型配色\nShift：反向\nG：网格 / B：吸收区"));
                    ImGui::TableNextColumn();
                    ImGui::SeparatorText(l("Workspace", "工作区"));
                    ImGui::TextWrapped("%s",
                                       l("R: fit model\nF: restore layout\nF1 / Esc: close help\nAppearance: "
                                         "adjust font size\nExport: import / export SEG-Y",
                                         "R：适配模型\nF：恢复布局\nF1 / "
                                         "Esc：关闭帮助\n界面外观：调整字体\n导出页：SEG-Y 导入/导出"));
                    ImGui::EndTable();
                }
            }
            ImGui::End();
            if (ImGui::IsKeyPressed(ImGuiKey_Escape))
                help = false;
        }
    }
};
} // namespace
#include "WorkflowCapture2D.inc"
#include "ElasticUiUpgradeValidation2D.inc"
#include "ElasticDisplayBenchmark2D.inc"

int validatePrecisionWorkflow2D(){
    std::string error;SeisWave::Ui::AppRuntime runtime;
    if(!runtime.open("2D precision workflow",true,error))throw std::runtime_error(error);
    glfwSetWindowSize(runtime.window(),2560,1494);setLanguage3D(1);applyTheme3D(11);SeisWave::Ui::setParameterDisplayMode(2,0);
    Workbench app;app.staged.nx=96;app.staged.nz=80;app.staged.sourceZ=16;app.staged.receiverCount=20;app.staged.relief=2;app.staged.duration=.08;app.staged.maxSteps=0;app.staged.absorber=Absorber::CfsPml;app.staged.attenuation.enabled=true;
    if(app.staged.precision!=Precision::Float64||!app.apply())throw std::runtime_error("Default precision changed / build failed: "+app.error);
    const auto doubleBytes=app.simulation.diagnostics().modelArrayBytes;
    app.category=2;++app.groupEpoch;app.groupsExpanded=true;
    const auto draw=[&]{runtime.begin();app.toolbar();app.controls();app.activeParameters();app.wavefield();app.records();runtime.present();};
    auto& io=ImGui::GetIO();io.AddFocusEvent(true);for(int i=0;i<5;++i)draw();
    const auto click=[&](ImRect rect){const auto at=rect.GetCenter();io.AddMousePosEvent(at.x,at.y);draw();draw();io.AddMouseButtonEvent(0,true);draw();io.AddMouseButtonEvent(0,false);draw();draw();};
    click(app.precisionRect);click(app.precisionChoiceRects[1]);
    if(app.staged.precision!=Precision::Float32||app.simulation.parameters().precision!=Precision::Float64||!app.dirty())throw std::runtime_error("Precision combo failed to stage FP32");
    if(!app.apply()||app.simulation.step()!=0||app.simulation.grid().vp.precision()!=Precision::Float32||app.simulation.diagnostics().modelArrayBytes*2!=doubleBytes||!app.simulation.advance(60,error))throw std::runtime_error("FP32 GUI rebuild/model storage/advance failed: "+app.error+error);
    const auto folder=SeisWave::Ui::outputRoot()/"validation/precision-2d/ui";std::filesystem::create_directories(folder);
    const auto file=folder/"fp32_model.vts";if(!writeModelVts(app.simulation,file,app.activeSettings,error))throw std::runtime_error(error);
    const auto path=file.u8string();std::snprintf(app.modelPath.data(),app.modelPath.size(),"%s",reinterpret_cast<const char*>(path.c_str()));
    app.staged.precision=Precision::Float64;if(!app.loadModel()||app.dirty()||app.staged.precision!=Precision::Float32||app.simulation.step()!=0)throw std::runtime_error("GUI model load lost selected precision: "+app.error);
    if(!app.simulation.advance(60,error))throw std::runtime_error(error);
    io.AddMousePosEvent(-100,-100);app.fit=true;for(int i=0;i<5;++i)draw();int w{},h{};glfwGetFramebufferSize(runtime.window(),&w,&h);
    if(!SeisWave::Ui::capture(folder/"fp32-parameters.ppm",w,h)||!app.domainVisible||glGetError()!=GL_NO_ERROR)throw std::runtime_error("FP32 UI capture/render failed");
    click(app.precisionRect);click(app.precisionChoiceRects[0]);
    if(!app.dirty()||!app.apply()||app.simulation.step()!=0||app.simulation.grid().vp.precision()!=Precision::Float64||app.simulation.diagnostics().modelArrayBytes!=doubleBytes)throw std::runtime_error("FP64 switch back did not rebuild / clear old run: "+app.error);
    std::cout<<"Precision UI PASS: FP64 default, real FP32/FP64 combo, staged/apply, model storage halves, GSLS/PML advance, VTS reload, switch back clears run\n";return 0;
}

int validateCfsPmlWorkflow2D(){
    std::string error;SeisWave::Ui::AppRuntime runtime;
    if(!runtime.open("2D CFS-PML workflow",true,error))throw std::runtime_error(error);
    glfwSetWindowSize(runtime.window(),2560,1494);setLanguage3D(1);applyTheme3D(11);SeisWave::Ui::setParameterDisplayMode(2,0);
    Workbench app;
    if (app.staged.absorber != Absorber::CfsPml || !app.staged.externalAbsorption)
        throw std::runtime_error("Elastic workbench does not default to external CFS-PML");
    {
        Workbench viscoelastic(true);
        if (viscoelastic.staged.absorber != Absorber::CfsPml || !viscoelastic.staged.externalAbsorption)
            throw std::runtime_error("Viscoelastic workbench does not default to external CFS-PML");
        Parameters restored;
        restored.absorber = Absorber::Sponge;
        applyWorkbenchDefaults2D(restored);
        if (restored.absorber != Absorber::CfsPml || !restored.externalAbsorption)
            throw std::runtime_error("Restoring workbench defaults did not select external CFS-PML");
    }
    {
        const auto saved=app.staged;
        const bool clock=SeisWave::Ui::systemClockVisible(),fps=SeisWave::Ui::frameRateVisible();
        SeisWave::Ui::systemClockVisible()=SeisWave::Ui::frameRateVisible()=true;
        glfwSetWindowSize(runtime.window(),1600,1000);SeisWave::Ui::setInterfaceFontSize(22);
        if(!app.apply()||!app.simulation.advance(250,error))throw std::runtime_error(app.error+error);
        app.category=3;app.layout=true;
        const auto draw=[&]{runtime.begin();app.toolbar();app.controls();app.activeParameters();app.wavefield();app.records();runtime.present();};
        auto& io=ImGui::GetIO();io.AddFocusEvent(true);io.AddMousePosEvent(-100,-100);
        for(int i=0;i<5;++i)draw();
        const auto folder=SeisWave::Ui::outputRoot()/"screenshots/defaults-status";
        std::filesystem::create_directories(folder);
        if(app.staged.nx!=500||app.staged.nz!=200||app.staged.spacing!=2||app.staged.frequency!=30||app.staged.sourceZ!=0||app.staged.sourceX!=-1||app.wavePalette!=1||app.modelPalette!=1||app.requestedRenderStrideX!=5||app.requestedRenderStrideZ!=5||app.gridDisplayStride!=5)throw std::runtime_error("Initial elastic layout / source / grid / palette mismatch");
        int w{},h{};glfwGetFramebufferSize(runtime.window(),&w,&h);
        if(!SeisWave::Ui::capture(folder/"elastic.ppm",w,h))throw std::runtime_error("Default elastic capture failed");
        const auto clickStatus=[&](int field){const auto rect=app.runtimeOptionRects[field];io.AddMousePosEvent((rect.x+rect.z)*.5f,(rect.y+rect.w)*.5f);draw();io.AddMouseButtonEvent(0,true);draw();io.AddMouseButtonEvent(0,false);draw();};
        const auto step=app.simulation.step();
        clickStatus(0);if(SeisWave::Ui::systemClockVisible()||!SeisWave::Ui::frameRateVisible())throw std::runtime_error("Clock display checkbox failed");
        clickStatus(1);if(SeisWave::Ui::systemClockVisible()||SeisWave::Ui::frameRateVisible()||SeisWave::Ui::runtimeStatusWidth()!=0)throw std::runtime_error("FPS display checkbox failed");
        const auto file=SeisWave::Ui::outputRoot()/"validation/defaults-status-preferences.cfg";
        SeisWave::Ui::saveAppearancePreferences(file);
        SeisWave::Ui::systemClockVisible()=SeisWave::Ui::frameRateVisible()=true;
        if(!SeisWave::Ui::loadAppearancePreferences(file)||SeisWave::Ui::systemClockVisible()||SeisWave::Ui::frameRateVisible())throw std::runtime_error("Runtime display preferences roundtrip failed");
        clickStatus(0);clickStatus(1);
        if(!SeisWave::Ui::systemClockVisible()||!SeisWave::Ui::frameRateVisible()||app.simulation.step()!=step)throw std::runtime_error("Runtime display toggle changed simulation / failed to restore");
        std::ofstream(SeisWave::Ui::outputRoot()/"validation/defaults-status-ui.txt")<<"PASS: elastic default 500x200 / 2 m / 30 Hz / centered row-0 source / Coolwarm model+wave; native 2 m grid overlay; actual clock/FPS checkboxes, zero reserved width when hidden, preference roundtrip, unchanged simulation step\n";
        SeisWave::Ui::systemClockVisible()=clock;SeisWave::Ui::frameRateVisible()=fps;
        app.staged=saved;app.category=2;app.layout=true;
        glfwSetWindowSize(runtime.window(),2560,1494);
    }
    app.staged.nx=96;app.staged.nz=80;app.staged.sourceZ=16;app.staged.receiverCount=20;app.staged.receiverTargetCount=20;app.staged.relief=2;app.staged.duration=.08;app.staged.maxSteps=0;
    app.staged.absorber=Absorber::Sponge; // Exercise an explicit legacy-to-PML selection.
    if(!app.apply())throw std::runtime_error(app.error);
    app.category=2;++app.groupEpoch;app.groupsExpanded=true;
    const auto draw=[&]{runtime.begin();app.toolbar();app.controls();app.activeParameters();app.wavefield();app.records();runtime.present();};
    auto& io=ImGui::GetIO();io.AddFocusEvent(true);for(int i=0;i<5;++i)draw();
    const auto click=[&](ImRect rect){const auto at=rect.GetCenter();io.AddMousePosEvent(at.x,at.y);draw();draw();io.AddMouseButtonEvent(0,true);draw();io.AddMouseButtonEvent(0,false);draw();draw();};
    click(app.computeGroupRect);click(app.absorptionRect);click(app.absorptionChoiceRects[2]);
    if(app.staged.absorber!=Absorber::CfsPml||app.simulation.parameters().absorber!=Absorber::Sponge||!app.dirty()){
        int w{},h{};glfwGetFramebufferSize(runtime.window(),&w,&h);SeisWave::Ui::capture(SeisWave::Ui::outputRoot()/"validation/cfs-pml-2d/ui_failure.ppm",w,h);
        std::cout<<"PML rect "<<app.absorptionRect.Min.x<<","<<app.absorptionRect.Min.y<<" choice "<<app.absorptionChoiceRects[2].Min.x<<","<<app.absorptionChoiceRects[2].Min.y<<" stage "<<static_cast<int>(app.staged.absorber)<<" active "<<static_cast<int>(app.simulation.parameters().absorber)<<std::endl;
        throw std::runtime_error("PML dropdown failed to stage the actual selection");}

    if(!app.apply()||!app.simulation.advance(30,error)||app.simulation.diagnostics().cpmlScalars==0)throw std::runtime_error("PML GUI rebuild/advance failed: "+app.error+error);
    if(!app.simulation.parameters().externalAbsorption||app.simulation.grid().modelOffsetX!=16)throw std::runtime_error("New workbench did not enable external strips");
    click(app.externalAbsorptionRect);
    if(app.staged.externalAbsorption||!app.simulation.parameters().externalAbsorption||!app.dirty())throw std::runtime_error("External strip toggle staging failed");
    if(!app.apply()||app.simulation.grid().modelOffsetX!=0)throw std::runtime_error("Legacy internal strip rebuild failed");
    for(int i=0;i<3;++i)draw();click(app.externalAbsorptionRect);
    if(!app.apply()||!app.simulation.advance(30,error)||app.simulation.grid().modelOffsetX!=16)throw std::runtime_error("External strip rebuild failed");
    io.AddMousePosEvent(-100,-100);app.sponge=true;app.fit=true;for(int i=0;i<5;++i)draw();
    int ew{},eh{};glfwGetFramebufferSize(runtime.window(),&ew,&eh);
    if(!SeisWave::Ui::capture(SeisWave::Ui::outputRoot()/"validation/cfs-pml-2d/external-absorption.ppm",ew,eh)||!app.domainVisible)throw std::runtime_error("External absorber view did not retain complete model");
    app.sponge=false;app.fit=true;
    for(int i=0;i<5;++i)draw();
    const auto path=SeisWave::Ui::outputRoot()/"validation/cfs-pml-2d/parameters.ppm";
    int width{},height{};glfwGetFramebufferSize(runtime.window(),&width,&height);if(!SeisWave::Ui::capture(path,width,height)||glGetError()!=GL_NO_ERROR)throw std::runtime_error("PML UI capture failed");
    app.category=1;app.groupsExpanded=true;++app.groupEpoch;for(int i=0;i<3;++i)draw();
    app.staged.autoSurfaceReceivers=false;app.staged.receiverDepth=2;
    if(!app.apply())throw std::runtime_error(app.error);
    for(int i=0;i<3;++i)draw();
    const auto oldSurvey=app.simulation.parameters();click(app.surfaceReceiverRect);
    if(app.staged.receiverDepth!=0||app.simulation.parameters()!=oldSurvey||!app.dirty())
        throw std::runtime_error("Surface survey shortcut changed active data or missed surface row");
    if(!app.apply()||app.simulation.receivers().size()!=std::size_t(app.staged.receiverCount))throw std::runtime_error(app.error);
    for(const auto& r:app.simulation.receivers()){
        const auto q=app.simulation.grid().modelIndex(r.x,0);
        if(r.z!=0||r.position!=app.simulation.grid().coordinates[q])throw std::runtime_error("Elastic surface receiver did not follow terrain");
    }
    const auto requestedCount=app.staged.receiverTargetCount;
    const auto activeSurface=app.simulation.parameters();app.staged.nx+=40;
    for(int i=0;i<3;++i)draw();const auto aligned=app.staged;
    for(int i=0;i<5;++i)draw();
    if(app.staged!=aligned||app.staged.receiverTargetCount!=requestedCount||app.simulation.parameters()!=activeSurface)
        throw std::runtime_error("Elastic automatic line drifted or changed active data during resize");
    if(!app.apply()||!app.simulation.advance(30,error))throw std::runtime_error(app.error+error);
    for(const auto&r:app.simulation.receivers())if(r.z!=0||r.position!=app.simulation.grid().coordinates[app.simulation.grid().modelIndex(r.x,0)])
        throw std::runtime_error("Elastic automatic resized line missed terrain surface");
    if(!app.simulation.advance(100,error))throw std::runtime_error(error);
    glfwSetWindowSize(runtime.window(),1600,1000);app.layout=true;io.AddMousePosEvent(-100,-100);for(int i=0;i<4;++i)draw();
    int aw{},ah{};glfwGetFramebufferSize(runtime.window(),&aw,&ah);
    if(!SeisWave::Ui::capture(SeisWave::Ui::outputRoot()/"screenshots/auto-surface/elastic.ppm",aw,ah))throw std::runtime_error("Elastic auto capture failed");
    click(app.autoReceiverRect);if(app.staged.autoSurfaceReceivers)throw std::runtime_error("Elastic auto toggle did not disable");
    app.staged.receiverStart=3;app.staged.receiverCount=5;app.staged.receiverStride=4;app.staged.receiverDepth=3;
    if(!app.apply()||app.simulation.receivers().size()!=5||app.simulation.receivers()[0].z!=3)
        throw std::runtime_error("Elastic manual line was overwritten after disabling auto");
    std::filesystem::create_directories(SeisWave::Ui::outputRoot()/"validation/auto-surface-2026-10-31");
    std::ofstream(SeisWave::Ui::outputRoot()/"validation/auto-surface-2026-10-31/elastic-ui.txt")<<"PASS: actual surface preset / automatic resize / stable desired count / active data isolation / applied terrain coordinates / manual override\n";
    const auto captureFolder=SeisWave::Ui::outputRoot()/"screenshots/absorber-display";
    std::filesystem::create_directories(captureFolder);
    glfwSetWindowSize(runtime.window(),1600,1000);
    for(bool q:{false,true}){
        app.staged=Parameters{};app.staged.nx=161;app.staged.nz=121;app.staged.spacing=2;
        app.staged.vp=550;app.staged.vs=250;app.staged.density=1550;app.staged.relief=2;
        app.staged.wavelength=160;app.staged.flattenDepth=100;app.staged.frequency=20;
        app.staged.sourceX=12;app.staged.sourceZ=30;app.staged.receiverStart=10;
        app.staged.receiverCount=40;app.staged.receiverStride=3;app.staged.receiverDepth=2;
        app.staged.duration=.22;app.staged.maxSteps=0;app.staged.absorber=Absorber::CfsPml;
        app.staged.externalAbsorption=true;app.staged.precision=Precision::Float32;
        app.staged.attenuation.enabled=q;app.staged.attenuation.referenceFrequency=20;
        app.selectedBackend=0;app.settings.cpuThreads=1;
        if(!app.apply()||!app.simulation.advance(static_cast<int>(.18/app.simulation.dt()),error))throw std::runtime_error(app.error+error);
        app.category=3;app.component=0;app.showModel=true;app.showWave=true;
        app.sponge=false;app.fit=true;for(int i=0;i<4;++i)draw();
        const double targetRange=app.displayedWaveRange;
        const auto physicalFrame=app.frame;
        app.sponge=true;app.fit=true;for(int i=0;i<4;++i)draw();
        if(app.renderedAbsorberCells==0||!app.domainVisible||app.displayedWaveRange!=targetRange||app.frame!=physicalFrame)
            throw std::runtime_error("Elastic absorber wavefield or shared normalization failed");
        app.absorberOpacity=0;draw();
        if(app.frame!=physicalFrame||app.displayedWaveRange!=targetRange)throw std::runtime_error("Tint changed elastic field");
        app.absorberOpacity=SeisWave::Ui::defaultAbsorberOpacity2D;
        if (!q) {
            draw();
            int w{}, h{};
            glfwGetFramebufferSize(runtime.window(), &w, &h);
            if (!SeisWave::Ui::capture(captureFolder / "elastic-workbench.ppm", w, h))
                throw std::runtime_error("Elastic workbench capture failed");
        }
        // Publish the existing maximized wavefield view, without dense grid lines
        // obscuring the small pulse. This does not change normal workspace defaults.
        app.grid=false;app.workspace.focused=label("Curved X-Z wavefield", "曲面 X–Z 波场");
        app.workspace.focusNew=true;app.fit=true;for(int i=0;i<3;++i)draw();
        const auto* waveWindow=ImGui::FindWindowByName(app.workspace.focused.c_str());
        const auto* commands=ImGui::FindWindowByName("##2DCommands");
        if(!waveWindow||!commands||waveWindow->Pos.y<commands->Pos.y+commands->Size.y)
            throw std::runtime_error("Maximized wavefield covered run commands");
        int w{},h{};glfwGetFramebufferSize(runtime.window(),&w,&h);
        if(w!=1600||h!=1000||!SeisWave::Ui::capture(captureFolder/(q?"viscoelastic.ppm":"elastic.ppm"),w,h)||glGetError()!=GL_NO_ERROR)
            throw std::runtime_error("Tinted elastic absorber screenshot failed");
    }
    const auto folder=SeisWave::Ui::outputRoot()/"validation/absorber-display-2026-10-31";
    std::filesystem::create_directories(folder);
    std::ofstream(folder/"elastic-ui.txt")<<"PASS: elastic/GSLS external wavefield rendered; full-domain fit; target-only scale unchanged by B; original amber hue at 14% opacity; tint does not modify physical data\n";
    std::cout<<"CFS-PML UI PASS: real dropdown, staged selection, rebuild, advance, memory and dt diagnostics; external/internal toggle; elastic/GSLS real absorber wavefield with translucent amber\n";return 0;
}

int validateAttenuationWorkflow2D() {
    std::string error;SeisWave::Ui::AppRuntime runtime;
    if(!runtime.open("2D Qp/Qs workflow",true,error))throw std::runtime_error(error);
    setLanguage3D(1);SeisWave::Ui::setParameterDisplayMode(2,0);
    // Qp is edited in the scalar field first, then in the separate layer editor.
    Workbench app;
    app.staged.layered = false;
    app.staged.nx=128;app.staged.nz=96;app.staged.sourceZ=18;app.staged.receiverCount=20;app.staged.relief=3;app.staged.duration=.08;app.staged.maxSteps=40;
    if(!app.apply())throw std::runtime_error(app.error);
    const auto draw=[&]{runtime.begin();ImGui::SetNextWindowPos({20,30},ImGuiCond_Always);ImGui::SetNextWindowSize({590,700},ImGuiCond_Always);ImGui::Begin("Qp/Qs workflow controls");ImGui::SetNextItemOpen(true,ImGuiCond_Always);app.attenuationControls();ImGui::End();runtime.present();};
    auto& io=ImGui::GetIO();io.AddFocusEvent(true);draw();draw();
    const auto click=[&](ImRect rect){const auto at=rect.GetCenter();io.AddMousePosEvent(at.x,at.y);io.AddMouseButtonEvent(0,true);draw();io.AddMouseButtonEvent(0,false);draw();};
    click(app.attenuationToggleRect);
    if(!app.staged.attenuation.enabled||app.simulation.parameters().attenuation.enabled)throw std::runtime_error("Q checkbox did not stage a change");
    click(app.attenuationQpRect);io.AddKeyEvent(ImGuiMod_Ctrl,true);io.AddKeyEvent(ImGuiKey_A,true);draw();io.AddKeyEvent(ImGuiKey_A,false);io.AddKeyEvent(ImGuiMod_Ctrl,false);io.AddInputCharactersUTF8("80");draw();io.AddKeyEvent(ImGuiKey_Enter,true);draw();io.AddKeyEvent(ImGuiKey_Enter,false);draw();
    if(app.staged.attenuation.qp!=80||!app.apply()||!app.simulation.advance(30,error))throw std::runtime_error("Q input/apply failed: "+app.error+error);
    const auto snapshot=app.simulation.snapshot(true);if(snapshot.memory.size()!=12||snapshot.syy.empty())throw std::runtime_error("GUI did not run GSLS state");
    const auto folder=SeisWave::Ui::outputRoot()/"validation/viscoelastic/ui";std::filesystem::create_directories(folder);draw();int width=0,height=0;glfwGetFramebufferSize(runtime.window(),&width,&height);if(!SeisWave::Ui::capture(folder/"parameters.ppm",width,height))throw std::runtime_error("Q screenshot failed");
    app.staged.layered=true;app.openLayers=true;
    for(int frame=0;frame<4;++frame){runtime.begin();ImGui::Begin("Q layer workflow");app.modelDialogs();ImGui::End();runtime.present();}
    const auto* popup=ImGui::FindWindowByName(l("Layered material editor###2DLayerEditor","分层介质编辑###2DLayerEditor"));if(!popup||!popup->Active)throw std::runtime_error("Q layer table did not open");
    if(!SeisWave::Ui::capture(folder/"layers.ppm",width,height))throw std::runtime_error("Q layer screenshot failed");
    if(glGetError()!=GL_NO_ERROR)throw std::runtime_error("Q UI OpenGL error");
    std::cout<<"Q UI PASS: real enable checkbox, keyboard Qp edit, staged/apply, CUDA/CPU advance with Syy/memories and per-layer Q table\n";return 0;
}

int validateModelWorkflow2D() {
    std::string error;
    SeisWave::Ui::AppRuntime runtime;
    if (!runtime.open("2D model workflow validation", true, error))
        throw std::runtime_error(error);
    Workbench app;
    app.staged.nx = 160; app.staged.nz = 144;
    app.staged.spacing = 3; // Explicit fixture: later 2 m rebuild must change the CFL step.
    app.staged.relief = 5; app.staged.duration = .01; app.staged.maxSteps = 13;
    app.staged.sampleIntervalMs = .5;
    fitAcquisition(app.staged);
    if (!app.apply() || !app.simulation.advance(13, error))
        throw std::runtime_error(app.error + error);
    const auto saved = app.simulation.parameters();
    const double dt = app.simulation.dt();
    const auto out = SeisWave::Ui::outputRoot() / "validation/model-2d/ui";
    std::filesystem::create_directories(out);
    const auto path = out / std::filesystem::path(u8"可复现曲面模型.vts");
    const auto utf8 = path.u8string();
    std::snprintf(app.modelPath.data(), app.modelPath.size(), "%s", reinterpret_cast<const char *>(utf8.c_str()));
    if (!writeModelVts(app.simulation, path, app.activeSettings, error))
        throw std::runtime_error(error);
    app.staged.frequency = 45; app.staged.spacing = 2; app.staged.sampleIntervalMs = 1;
    if (!app.dirty() || !app.loadModel() || app.dirty() || app.simulation.step() != 0 ||
        app.simulation.parameters() != saved || app.simulation.dt() != dt || app.simulation.recordDt() != .0005)
        throw std::runtime_error("2D model load did not synchronize staged/active/dt/sample interval: " + app.error);
    app.staged.frequency = 50; app.staged.spacing = 2; app.staged.sampleIntervalMs = 1;
    if (!app.apply() || app.dirty() || app.simulation.dt() == dt || app.liveRecords().dt != .001)
        throw std::runtime_error("2D rebuild failed to synchronize dt / record interval / parameters");
    if(!app.simulation.advance(3,error))throw std::runtime_error(error);
    const double elapsedBeforeLayouts=app.simulation.diagnostics().totalStepMs;
    if(!(elapsedBeforeLayouts>0))throw std::runtime_error("2D elapsed timer did not advance");
    for (int i = 0; i < 6; ++i) {
        const int sizes[3][2]{{1600,1000},{1280,800},{960,640}};
        const int *size = sizes[i % 3];
        glfwSetWindowSize(runtime.window(), size[0], size[1]);
        setLanguage3D(i < 3 ? 1 : 0);
        applyTheme3D(i < 3 ? 9 : 4);
        SeisWave::Ui::setInterfaceFontSize(i < 3 ? 20.f : 26.f);
        app.category = i % 3 == 0 ? 0 : i % 3 == 1 ? 1 : 4;
        if (i >= 3) app.staged.frequency = 60; // Visible pending marker without modifying active dt.
        for (int frame = 0; frame < 4; ++frame) {
            runtime.begin();
            app.toolbar(); app.controls(); app.activeParameters(); app.wavefield(); app.records(); app.floatingControls();
            runtime.present();
        }
        const auto *parameters = ImGui::FindWindowByName(label("Parameters and run", "参数与运行").c_str());
        const auto *summary = ImGui::FindWindowByName(label("Active simulation parameters", "当前模拟参数").c_str());
        const auto* commands=ImGui::FindWindowByName("##2DCommands");
        if(!commands||!commands->InnerRect.Contains(app.elapsedRect)||app.elapsedRect.GetWidth()<=0||app.simulation.diagnostics().totalStepMs!=elapsedBeforeLayouts)
            throw std::runtime_error("2D timer clipped or counted paused presentation time");
        if (!parameters || !summary || !summary->Active ||
            !parameters->DockId || parameters->DockId != summary->DockId ||
            summary->Size.x < 150 || !app.domainVisible || app.liveRecords().dt != .001)
            throw std::runtime_error("2D active-parameter panel layout/data synchronization failed");
        int w, h;
        glfwGetFramebufferSize(runtime.window(), &w, &h);
        if (!SeisWave::Ui::capture(out / ("parameters-" + std::to_string(i) + ".ppm"), w, h))
            throw std::runtime_error("2D model workflow capture failed");
    }
    // Exercise the actual export controls and button, independently of parameter-pane scrolling.
    glfwSetWindowSize(runtime.window(), 1280, 800);
    setLanguage3D(1);
    SeisWave::Ui::setInterfaceFontSize(20);
    app.component = 3;
    const auto snapshotPath = out / "selected-wavefield.vts";
    const auto snapshotUtf8 = snapshotPath.u8string();
    std::snprintf(app.vts.data(), app.vts.size(), "%s", reinterpret_cast<const char *>(snapshotUtf8.c_str()));
    const auto drawExport = [&]() {
        runtime.begin();
        ImGui::SetNextWindowPos({20, 20});
        ImGui::SetNextWindowSize({460, 680});
        ImGui::Begin("Wavefield export controls");
        app.snapshotControls();
        ImGui::End();
        runtime.present();
    };
    const auto clickExport = [&](const ImRect &rect) {
        const auto point = rect.GetCenter();
        auto &io = ImGui::GetIO();
        io.AddMousePosEvent(point.x, point.y);
        io.AddMouseButtonEvent(0, true); drawExport();
        io.AddMouseButtonEvent(0, false); drawExport();
    };
    drawExport(); drawExport();
    clickExport(app.snapshotSaveRect);
    const auto snapshotText = [&]() {
        std::ifstream in(snapshotPath);
        return std::string(std::istreambuf_iterator<char>(in), {});
    };
    if (!app.error.empty() || snapshotText().find("<PointData Scalars=\"Pressure\">") == std::string::npos ||
        snapshotText().find("Name=\"Vz\"") != std::string::npos)
        throw std::runtime_error("2D snapshot button did not follow displayed pressure: " + app.error);
    clickExport(app.snapshotToggleRect);
    if (app.snapshotFollowDisplay || !app.snapshotComponents[3])
        throw std::runtime_error("2D snapshot manual toggle lost the displayed selection");
    clickExport(app.snapshotComponentRects[1]);
    clickExport(app.snapshotSaveRect);
    if (!app.snapshotComponents[1] || snapshotText().find("Name=\"Vz\"") == std::string::npos ||
        snapshotText().find("Name=\"Pressure\"") == std::string::npos)
        throw std::runtime_error("2D snapshot manual multi-component export failed");
    int captureWidth, captureHeight;
    glfwGetFramebufferSize(runtime.window(), &captureWidth, &captureHeight);
    SeisWave::Ui::capture(out / "snapshot-components.ppm", captureWidth, captureHeight);
    // UI export routing must pass compatibility, sampling and gain options together.
    const auto segyFile = out / "legacy-receivers.sgy";
    const auto segyUtf8 = segyFile.u8string();
    std::snprintf(app.segy.data(), app.segy.size(), "%s", reinterpret_cast<const char *>(segyUtf8.c_str()));
    app.useImported = false;
    app.segyProfile = 2; app.segyGain = 1e6; app.segyIntervalMs = .5;
    if (!app.simulation.advance(13, error)) throw std::runtime_error(error);
    app.exportSegy();
    SeisWave::ImportedRecords compatibleRecords;
    if (!app.error.empty() || !SeisWave::readSegy(segyFile, compatibleRecords, error) ||
        compatibleRecords.dt != .0005 || compatibleRecords.component != "Vz" || compatibleRecords.units != "scaled(m/s)")
        throw std::runtime_error("2D SEG-Y compatibility/gain/sampling controls were not applied: " + app.error + error);
    // A rejected edit must stop a running session without replacing its model
    // or discarding the receiver samples needed for export and analysis.
    const auto previousParameters = app.simulation.parameters();
    const auto previousSamples = app.simulation.receivers().front().vz;
    app.running = true;
    app.staged.autoSurfaceReceivers = false; // Test an invalid manual line, not automatic layout correction.
    app.staged.receiverStart = app.staged.nx;
    if (app.apply() || app.running || app.simulation.parameters() != previousParameters ||
        app.simulation.receivers().front().vz != previousSamples)
        throw std::runtime_error("Rejected acquisition edit changed active model/records or left the session running");
    app.staged = previousParameters;
    app.error.clear();
    app.segy[0] = '\0';
    app.exportSegy();
    if (app.error.empty()) throw std::runtime_error("Blank SEG-Y destination was accepted");
    // Exercise the shared analysis viewer with empty, mismatched and invalid-dt
    // data; these previously reached unchecked sample/time array access.
    for (int invalid = 0; invalid < 3; ++invalid) {
        auto data = app.liveRecords();
        if (invalid == 0) data.traces.front().channels[0] = {};
        if (invalid == 1) data.traces.front().channels[1] = data.traces.front().channels[1].first(1);
        if (invalid == 2) data.dt = 0;
        runtime.begin();
        ImGui::Begin("Invalid record validation");
        app.recordView.drawContent(data, app.selectedReceiver);
        ImGui::End();
        runtime.present();
    }
    std::cout << "PASS workflow guards: rejected survey edit pauses and preserves model/records; blank SEG-Y path rejected; empty/mismatched/invalid-dt analysis is safe\n";
    app.clear();
    if(app.simulation.diagnostics().totalStepMs!=0||!app.prepareRun(false)||!app.simulation.advance(1,error)||!(app.simulation.diagnostics().totalStepMs>0)||!app.apply()||app.simulation.diagnostics().totalStepMs!=0)
        throw std::runtime_error("2D elapsed timer clear / step / rebuild failed: "+app.error+error);
    std::cout<<"PASS 2D elapsed timer: visible at 960/1280/1600 px in both languages; paused time excluded; clear/step/rebuild\n";
    std::cout << "PASS 2D model UI: UTF-8 VTS restore, staged/active synchronization, recomputed dt, 0.5/1 ms records, "
                 "responsive summary in 6 bilingual/theme/size/font layouts; actual snapshot controls follow pressure / manual Vz+pressure export; legacy SEG-Y gain/sampling\n";
    return 0;
}
#include "ThemePanelValidation2D.inc"
int runWorkbench2D(bool smoke, bool homeTest, bool imagingRouteTest, bool viscoelastic) {
    // Enter the elastic workspace docked. Floating layouts remain available in-session.
    SeisWave::Ui::setParameterDisplayMode(2, 0);
    std::string error;
    SeisWave::Ui::AppRuntime runtime;
    if (!runtime.open("SeisWave Lab · Curvilinear | 2D P-SV | CPU / CUDA", smoke, error)) {
        std::cerr << error << '\n';
        return 1;
    }
    if (smoke)
        std::filesystem::create_directories(SeisWave::Ui::outputRoot() / "screenshots/two-d");
    std::filesystem::create_directories(SeisWave::Ui::outputRoot() / "validation/two-d");
    Workbench app(viscoelastic,!smoke);
    app.protectResults = !smoke;
    if (smoke && app.gain != 10.f)
        throw std::runtime_error("Incorrect default 2D wavefield gain");
    if (smoke && (app.staged.absorber != Absorber::CfsPml || !app.staged.externalAbsorption))
        throw std::runtime_error("Incorrect default 2D absorption");
    if (smoke) {
        Parameters restored;
        restored.absorber = Absorber::Sponge;
        applyWorkbenchDefaults2D(restored);
        if (restored.absorber != Absorber::CfsPml || !restored.externalAbsorption)
            throw std::runtime_error("Incorrect restored 2D absorption defaults");
    }
    if (smoke && !homeTest) {
        const auto savedDrafts = elasticDrafts2D;
        for (bool q : {false, true}) {
            Workbench isolated(q, true);
            if (isolated.staged.absorber != Absorber::CfsPml || !isolated.staged.externalAbsorption)
                throw std::runtime_error("Incorrect elastic/viscoelastic absorption defaults");
            isolated.staged.frequency = q ? 25 : 20;
        }
        for (bool q : {false, true}) {
            Workbench restored(q, true);
            if (restored.staged.frequency != (q ? 25 : 20) || restored.staged.attenuation.enabled != q)
                throw std::runtime_error("Elastic/viscoelastic drafts are not independent");
            restored.staged.attenuation.enabled = !q;
            if (restored.apply() || restored.simulation.initialized())
                throw std::runtime_error("Rebuild allocated a different physics module before routing");
            restored.staged.attenuation.enabled = q;
        }
        elasticDrafts2D = savedDrafts;
        std::cout << "2D mode isolation PASS: separate elastic/viscoelastic drafts; no foreign rebuild\n";
    }
    if (smoke) {
        // Keep the established homogeneous CFL/source-limit keyboard fixture;
        // interactive startup now uses a separate three-layer example.
        app.staged.layered=false;
        app.staged.vp=3000;app.staged.vs=1700;app.staged.density=2200;
        app.staged.nx = app.staged.nz = 160;
        app.staged.spacing = 2.5;
        app.staged.frequency = 30;
        app.staged.relief = 5;
        app.staged.sourceZ = 32;
        app.staged.duration = .1;
        app.staged.maxSteps = 0;
        fitAcquisition(app.staged);
    }
    if (smoke) {
        if (!app.apply()) { std::cerr << app.error << '\n'; return 2; }
    } else if (!app.requestApply()) {
        app.feedback.post(SeisWave::Ui::FeedbackSeverity::Error, l("Build model", "构建模型"), app.error);
    }
    if (smoke) {
        if (!app.simulation.advance(app.simulation.totalSteps(), app.error)) {
            std::cerr << app.error << '\n';
            return 3;
        }
        const auto step = app.simulation.step();
        auto invalid = app.staged;
        invalid.nx = 2;
        if (app.simulation.initialize(invalid, app.error) || app.simulation.step() != step)
            throw std::runtime_error("2D failed initialization changed the running session");
        app.error.clear();
        if (!writeSnapshot(app.simulation, SeisWave::Ui::outputRoot() / "validation/two-d/smoke-2d.vts",
                           app.error) ||
            !writeReceivers(app.simulation, SeisWave::Ui::outputRoot() / "validation/two-d/smoke-2d.csv",
                            app.error))
            throw std::runtime_error(app.error);
    }
    const auto stepBefore = app.simulation.step();
    const double dtBefore = app.simulation.dt();
    double receiverFingerprint = 0;
    for (const auto &r : app.simulation.receivers())
        receiverFingerprint += std::accumulate(r.vz.begin(), r.vz.end(), 0.0);
    for (int frame = 0; !app.approvedClose; ++frame) {
        if (glfwWindowShouldClose(runtime.window())) {
            if (!app.deferResultLoss(Workbench::Intent::Close)) break;
            glfwSetWindowShouldClose(runtime.window(), GLFW_FALSE);
        }
        if (smoke && !homeTest && frame % 10 == 0 && frame <= 50) {
            app.category = (frame / 10) % 5;
            const int sizes[3][2]{{1600, 1000}, {1280, 800}, {960, 640}};
            const int index = (frame / 10) % 3;
            glfwSetWindowSize(runtime.window(), sizes[index][0], sizes[index][1]);
            setLanguage3D(frame >= 30 ? 0 : 1);
            applyTheme3D(frame >= 30 ? 4 : 9);
            SeisWave::Ui::setInterfaceFontSize(frame == 0         ? 20.f
                                               : frame % 30 == 10 ? 22.f
                                               : frame % 30 == 20 ? 26.f
                                                                  : 18.f);
            app.layout = true;
            app.fit = true;
        }
        auto &io = ImGui::GetIO();
        if (smoke && !homeTest) {
            // Apply is asynchronous in production. Wait for its publication before
            // numerical assertions rather than assuming a fixed number of UI frames.
            if ((frame == 71 || frame == 132) && app.simulation.initializing()) {
                const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(15);
                while (app.simulation.initializing() && std::chrono::steady_clock::now() < end) {
                    app.pollModelBuild(); std::this_thread::yield();
                }
                if (app.simulation.initializing()) throw std::runtime_error("UI model build timed out");
            }
            if (frame == 53) {
                const auto at = app.recordView.optionsBounds;
                io.AddFocusEvent(true);
                io.AddMousePosEvent((at[0] + at[2]) * .5f, (at[1] + at[3]) * .5f);
            }
            if (frame == 54)
                io.AddMouseButtonEvent(0, true);
            if (frame == 55)
                io.AddMouseButtonEvent(0, false);
            if (frame == 58)
                io.AddKeyEvent(ImGuiKey_Escape, true);
            if (frame == 59)
                io.AddKeyEvent(ImGuiKey_Escape, false);
            if (frame == 60) {
                app.category = 1;
                app.layout = true;
                glfwSetWindowSize(runtime.window(), 1600, 1000);
                setLanguage3D(1);
                applyTheme3D(9);
                SeisWave::Ui::setInterfaceFontSize(24);
            }
            if (frame == 61)
                io.AddFocusEvent(true);
            if (frame == 62) {
                const auto at = app.frequencyRect;
                io.AddMousePosEvent(at.Min.x + 45, at.GetCenter().y);
                io.AddMouseButtonEvent(0, true);
            }
            if (frame == 63)
                io.AddMouseButtonEvent(0, false);
            if (frame == 64) {
                io.AddKeyEvent(ImGuiMod_Ctrl, true);
                io.AddKeyEvent(ImGuiKey_A, true);
            }
            if (frame == 65) {
                io.AddKeyEvent(ImGuiKey_A, false);
                io.AddKeyEvent(ImGuiMod_Ctrl, false);
                io.AddInputCharactersUTF8("45");
            }
            if (frame == 66)
                io.AddKeyEvent(ImGuiKey_Enter, true);
            if (frame == 67) {
                io.AddKeyEvent(ImGuiKey_Enter, false);
                const auto at = app.rebuildRect.GetCenter();
                io.AddMousePosEvent(at.x, at.y);
            }
            if (frame == 68) {
                const auto at = app.rebuildRect.GetCenter();
                io.AddMousePosEvent(at.x, at.y);
                io.AddMouseButtonEvent(0, true);
            }
            if (frame == 69)
                io.AddMouseButtonEvent(0, false);
            if (frame == 71) {
                if (app.simulation.parameters().frequency != 45 || app.simulation.step() != 0 ||
                    app.simulation.dt() >= dtBefore) {
                    std::cerr << "staged=" << app.staged.frequency
                              << " active=" << app.simulation.parameters().frequency
                              << " step=" << app.simulation.step() << " dt=" << app.simulation.dt()
                              << " error=" << app.error << " rect=" << app.frequencyRect.Min.x << ","
                              << app.frequencyRect.Min.y << " reset=" << app.rebuildRect.Min.x << ","
                              << app.rebuildRect.Min.y << '\n';
                    int w, h;
                    glfwGetFramebufferSize(runtime.window(), &w, &h);
                    SeisWave::Ui::capture(SeisWave::Ui::outputRoot() / "screenshots/two-d/edit-failure.ppm",
                                          w, h);
                    throw std::runtime_error("Edited frequency / bottom reset button did not rebuild dt");
                }
            }
            if (frame == 71)
                io.AddKeyEvent(ImGuiKey_N, true);
            if (frame == 72)
                io.AddKeyEvent(ImGuiKey_N, false);
            if (frame == 73 && app.simulation.step() != 1)
                throw std::runtime_error("N failed after parameter reset");
            if (frame == 74) {
                const auto path = SeisWave::Ui::outputRoot() / "validation/two-d/ui-vz.sgy";
                std::snprintf(app.segy.data(), app.segy.size(), "%s", Workbench::filePathText(path).c_str());
                app.exportSegy();
                std::snprintf(app.importPath.data(), app.importPath.size(), "%s", Workbench::filePathText(path).c_str());
                app.importSegy();
                if (!app.useImported || app.imported.traces.size() != app.simulation.receivers().size())
                    throw std::runtime_error("2D SEG-Y UI round trip failed: " + app.error);
                app.category = 4;
                app.recordView.settings.style = 2;
            }
            if (frame == 76)
                io.AddKeyEvent(ImGuiKey_C, true);
            if (frame == 77)
                io.AddKeyEvent(ImGuiKey_C, false);
            if (frame == 78 && (app.simulation.step() != 0 || app.simulation.parameters().frequency != 45 ||
                                app.imported.traces.empty()))
                throw std::runtime_error("Clear altered parameters or imported records");
            if (frame == 80)
                io.AddKeyEvent(ImGuiKey_F1, true);
            if (frame == 81)
                io.AddKeyEvent(ImGuiKey_F1, false);
            if (frame == 85)
                io.AddKeyEvent(ImGuiKey_Escape, true);
            if (frame == 86)
                io.AddKeyEvent(ImGuiKey_Escape, false);
            if (frame == 88) {
                app.staged.frequency = 50;
                if (!app.prepareRun(true) || app.simulation.parameters().frequency != 50)
                    throw std::runtime_error("Run failed to apply pending frequency");
                app.running = false;
            }
            if (frame == 91) {
                app.category = 0;
                app.openLayers = true;
            }
            if (frame == 94) {
                app.layerPreset = 2;
                app.layerDraft = materialPresets()[2].layers;
            }
            if (frame == 96) {
                const auto at = app.layerUseRect.GetCenter();
                io.AddMousePosEvent(at.x, at.y);
                io.AddMouseButtonEvent(0, true);
            }
            if (frame == 97)
                io.AddMouseButtonEvent(0, false);
            if (frame == 99) {
                if (!app.staged.layered || app.staged.layers.size() != 5 ||
                    app.simulation.parameters().layered)
                    throw std::runtime_error("Layer dialog failed to apply staged preset transactionally");
                if (!app.apply())
                    throw std::runtime_error(app.error);
            }
            if (frame == 101) {
                const auto path = SeisWave::Ui::outputRoot() / "validation/terrain-2d/ui-profile.csv";
                std::filesystem::create_directories(path.parent_path());
                {
                    std::ofstream out(path);
                    out << "x_m,elevation_m\n1000,200\n1200,203\n1400,200\n";
                }
                std::snprintf(app.surfacePath.data(), app.surfacePath.size(), "%s", Workbench::filePathText(path).c_str());
                if (!app.loadTerrain() || !app.apply())
                    throw std::runtime_error(app.error);
                app.openTerrain = true;
            }
            if (frame == 106) {
                const auto at = app.terrainDoneRect.GetCenter();
                io.AddMousePosEvent(at.x, at.y);
                io.AddMouseButtonEvent(0, true);
            }
            if (frame == 107)
                io.AddMouseButtonEvent(0, false);
            if (frame == 105) {
                glfwSetWindowSize(runtime.window(), 960, 640);
                SeisWave::Ui::setInterfaceFontSize(26);
            }
            if (frame == 109) {
                glfwSetWindowSize(runtime.window(), 1600, 1000);
                SeisWave::Ui::setInterfaceFontSize(24);
            }
            if (frame == 118) {
                app.category = 1;
                app.staged.nx = app.staged.nz = 200;
                app.staged.spacing = 2.5;
                app.staged.frequency = 30;
                app.staged.relief = 5;
                app.staged.duration = .1;
                app.staged.maxSteps = 0;
                fitAcquisition(app.staged);
                if (!app.apply())
                    throw std::runtime_error(app.error);
            }
            if (frame == 120) {
                const auto at = app.sourceKindRect.GetCenter();
                io.AddMousePosEvent(at.x, at.y);
                io.AddMouseButtonEvent(0, true);
            }
            if (frame == 121)
                io.AddMouseButtonEvent(0, false);
            if (frame == 123) {
                if (app.sourceMomentRect.GetWidth() <= 0)
                    throw std::runtime_error("Source mechanism popup did not open");
                const auto at = app.sourceMomentRect.GetCenter();
                io.AddMousePosEvent(at.x, at.y);
                io.AddMouseButtonEvent(0, true);
            }
            if (frame == 124)
                io.AddMouseButtonEvent(0, false);
            if (frame == 128 && app.staged.source.kind != SeisWave::SourceKind::IsotropicMoment)
                throw std::runtime_error("Source combo did not switch to isotropic moment");
            if (frame == 129) {
                const auto at = app.rebuildRect.GetCenter();
                io.AddMousePosEvent(at.x, at.y);
                io.AddMouseButtonEvent(0, true);
            }
            if (frame == 130)
                io.AddMouseButtonEvent(0, false);
            if (frame == 132) {
                if (app.simulation.parameters().source.kind != SeisWave::SourceKind::IsotropicMoment ||
                    !app.simulation.advance(app.simulation.totalSteps(), app.error))
                    throw std::runtime_error("Source type did not apply / propagate");
            }
            if (frame == 136) {
                for (const auto &example : elevationExamples) {
                    if (std::string_view(example.file) == "hill_valley_1km.csv") {
                        app.staged.nx = app.staged.nz = 401;
                        app.staged.spacing = 2.5;
                        app.staged.flattenDepth = 0;
                    }
                    const auto path = (SeisWave::Ui::elevationExampleRoot() / example.file).u8string();
                    std::snprintf(app.surfacePath.data(), app.surfacePath.size(), "%s",
                                  reinterpret_cast<const char *>(path.c_str()));
                    if (!app.loadTerrain() || !app.apply() || !app.simulation.advance(1, app.error))
                        throw std::runtime_error(app.error);
                }
                app.staged.nz = 96;
                app.staged.spacing = 10;
                app.staged.frequency = 5;
                app.staged.sourceZ = 20;
                app.staged.duration = .01;
                app.staged.maxSteps = 2;
                for (int i = 0; i < static_cast<int>(surfacePresets.size()); ++i) {
                    if (!app.chooseTerrainPreset(i))
                        throw std::runtime_error(app.error);
                    for (int km : {1, 2, 4}) {
                        if (!app.setTerrainPresetWidth(km * 1000.) || !app.apply() ||
                            !app.simulation.advance(1, app.error) ||
                            app.simulation.parameters().surfaceSamples.back()[0] != km * 1000.0 ||
                            app.simulation.parameters().surfaceDatum != 0 || app.staged.spacing != 10 ||
                            app.staged.nz != 96)
                            throw std::runtime_error("Terrain preset did not follow edited model width: " + app.error);
                    }
                    app.staged.nx = 301; // Also exercise direct geometry edits, without the width helper.
                    app.staged.surfaceDatum = 17;
                    if (!app.apply() || app.staged.surfaceSamples.back()[0] != 3000 ||
                        app.staged.surfaceDatum != 17)
                        throw std::runtime_error("Direct X edit lost preset coverage or user datum");
                }
                if (!app.setTerrainPresetWidth(4000) || !app.apply())
                    throw std::runtime_error(app.error);
                std::cout << "2D terrain presets UI PASS: all eight presets adapt from original data to 1/2/4 km\n";
                app.openTerrain = true;
            }
            if (frame == 112) {
                app.staged.nx = 1200;
                app.staged.nz = 1100;
                app.staged.spacing = 10;
                app.staged.relief = 0;
                app.staged.layered = false;
                app.staged.importedSurface = false;
                app.staged.maxSteps = 2;
                app.staged.duration = .01;
                app.grid = true;
                if (!app.apply() || !app.simulation.advance(2, app.error))
                    throw std::runtime_error(app.error);
            }
        }
        if (homeTest && frame == 2) {
            const auto at = imagingRouteTest?app.imagingRect.GetCenter():app.homeRect.GetCenter();
            io.AddMousePosEvent(at.x, at.y);
            io.AddMouseButtonEvent(0, true);
        }
        if (homeTest && frame == 3)
            io.AddMouseButtonEvent(0, false);
        if(homeTest&&imagingRouteTest){
            if(frame==4||frame==6){const auto point=(frame==4?app.navigation.acousticRect:app.navigation.rtmRect).GetCenter();io.AddMousePosEvent(point.x,point.y);io.AddMouseButtonEvent(0,true);}
            if(frame==5||frame==7)io.AddMouseButtonEvent(0,false);
        }
        app.pollModelBuild();
        if (!app.simulation.poll(app.error)) {
            app.running = false;
            app.feedback.post(SeisWave::Ui::FeedbackSeverity::Error, l("Background simulation", "后台模拟"), app.error);
        }
        if(app.running) {
            app.simulation.queue(8,16);
            if(app.simulation.completed())app.running=false;
        }else app.simulation.pause();
        runtime.begin();
        app.toolbar();
        app.controls();
        app.modelDialogs();
        app.syncSurfaceReceivers();
        app.activeParameters();
        if (app.dirty())
            app.running = false;
        if (smoke && !homeTest && frame == 1) app.gain = 0.f;
        if (smoke && !homeTest && frame == 2) app.gain = 100.f;
        if (smoke && !homeTest && frame == 3) { app.showSurfaceNormals = true; app.fit = true; }
        if (smoke && !homeTest && frame == 9) { app.showSurfaceNormals = false; app.fit = true; }
        if (smoke && !homeTest && frame == 4) {
            app.lockWaveScale = true;
            app.waveLimit() = 2.e-5;
            app.gain = 0;
        }
        app.wavefield();
        if (smoke && !homeTest && frame == 4) {
            if (app.displayedWaveRange != 2.e-5 || !(app.clippedPercent >= 0 && app.clippedPercent <= 100))
                throw std::runtime_error("Fixed wave limits or clipping invalid");
            app.lockWaveScale = false;
            app.gain = 10.f;
        }
        if (smoke && !homeTest && frame == 1 && app.displayedWaveRange != 0.)
            throw std::runtime_error("Zero wavefield gain did not mute the display");
        if (smoke && !homeTest && frame == 2) {
            if (!std::isfinite(app.displayedWaveRange) || app.displayedWaveRange <= 0.)
                throw std::runtime_error("Maximum wavefield gain produced an invalid display range");
            app.gain = 10.f;
        }
        app.records();
        if (smoke && !homeTest && frame == 11) app.normalGridPreview = true;
        if (smoke && !homeTest && frame == 12) { app.previewGridDensity = 2; app.previewGridFit = true; applyTheme3D(11); }
        if (smoke && !homeTest && frame == 15) applyTheme3D(9);
        if (smoke && !homeTest && frame == 14) { app.previewGridDensity = 0; app.previewGridFit = true; }
        if (smoke && !homeTest && frame == 16) { app.previewGridDensity = 1; app.previewGridFit = true; }
        if (smoke && !homeTest && frame == 18) app.normalGridPreview = false;
        app.previewNormalGrid();
        if (smoke && !homeTest && (frame == 12 || frame == 14 || frame == 16)) {
            const int limitsX[]{65, 121, 201}, limitsZ[]{45, 81, 129};
            const auto &p = app.simulation.parameters();
            const int expected = (std::min(p.nx, limitsX[app.previewGridDensity]) - 1) *
                                 (std::min(p.nz, limitsZ[app.previewGridDensity]) - 1);
            if (app.previewGridCells != expected)
                throw std::runtime_error("Candidate grid preview density did not update");
        }
        app.floatingControls();
        if(app.dirty())app.running=false;
        app.shortcuts();
        app.resultGuard();
        runtime.present();
        if (smoke && !homeTest && frame == 8) {
            if (app.renderedSurfaceNormals == 0 || app.simulation.step() != stepBefore || !app.domainVisible)
                throw std::runtime_error("Surface normal overlay failed or changed the simulation");
            const auto folder = SeisWave::Ui::outputRoot() / "validation/surface-normals-2d";
            std::filesystem::create_directories(folder);
            int width{}, height{}; glfwGetFramebufferSize(runtime.window(), &width, &height);
            if (!SeisWave::Ui::capture(folder / "elastic.ppm", width, height) || glGetError() != GL_NO_ERROR)
                throw std::runtime_error("Surface normal overlay capture failed");
        }
        if (smoke && !homeTest && frame == 9 && app.renderedSurfaceNormals != 0)
            throw std::runtime_error("Surface normal overlay failed to turn off");
        if (smoke && !homeTest && frame == 13) {
            const auto folder = SeisWave::Ui::outputRoot() / "validation/normal-grid-preview-2d";
            std::filesystem::create_directories(folder);
            int width{}, height{}; glfwGetFramebufferSize(runtime.window(), &width, &height);
            if (!SeisWave::Ui::capture(folder / "preview-light.ppm", width, height) || glGetError() != GL_NO_ERROR)
                throw std::runtime_error("Light-theme candidate grid preview capture failed");
        }
        if (smoke && !homeTest && frame == 16) {
            if (!app.normalGridPreview || app.previewGridCells == 0 || !(app.previewMinJacobian > 0.) ||
                app.simulation.step() != stepBefore)
                throw std::runtime_error("Candidate grid preview failed or changed the simulation");
            const auto folder = SeisWave::Ui::outputRoot() / "validation/normal-grid-preview-2d";
            std::filesystem::create_directories(folder);
            int width{}, height{}; glfwGetFramebufferSize(runtime.window(), &width, &height);
            if (!SeisWave::Ui::capture(folder / "preview.ppm", width, height) || glGetError() != GL_NO_ERROR)
                throw std::runtime_error("Candidate grid preview capture failed");
        }
        if(homeTest&&imagingRouteTest&&(frame==3||frame==5)){
            int w,h;glfwGetFramebufferSize(runtime.window(),&w,&h);
            SeisWave::Ui::capture(SeisWave::Ui::outputRoot()/(frame==3?"screenshots/module-ui/elastic-menu.ppm":"screenshots/module-ui/acoustic-submenu.ppm"),w,h);
        }
        if (app.home) {
            std::cout << "2D Home route PASS\n";
            return SeisWave::Ui::returnHome;
        }
        if(app.navigation.requested)return app.navigation.requested;
        if(!smoke&&app.staged.attenuation.enabled!=(app.navigation.current==SeisWave::Ui::Module2D::Viscoelastic)){
            const auto target=app.staged.attenuation.enabled?SeisWave::Ui::Module2D::Viscoelastic:SeisWave::Ui::Module2D::Elastic;
            SeisWave::Ui::modelMailbox2D().post(target,{app.navigation.current,app.staged,app.settings,static_cast<BackendKind3D>(app.selectedBackend)});
            return SeisWave::Ui::moduleRoute(target);
        }
        if (smoke && !homeTest && frame == 83) {
            const auto *help =
                ImGui::FindWindowByName(l("Keyboard shortcuts###2DHelp", "快捷键说明###2DHelp"));
            if (!app.help || !help || help->Size.x <= help->Size.y)
                throw std::runtime_error("F1 help is not horizontal");
            int w, h;
            glfwGetFramebufferSize(runtime.window(), &w, &h);
            SeisWave::Ui::capture(SeisWave::Ui::outputRoot() / "screenshots/two-d/help-2d.ppm", w, h);
        }
        if (smoke && !homeTest && frame == 90) {
            if (!app.error.empty())
                throw std::runtime_error(app.error);
            std::cout << "2D UI PASS: edited 45 Hz by keyboard, bottom reset recomputed dt, N/C, "
                         "live/imported SEG-Y, automatic apply on Run, horizontal F1, fonts 18..26\n";
        }
        if (smoke && !homeTest && (frame == 95 || frame == 104)) {
            int w, h;
            glfwGetFramebufferSize(runtime.window(), &w, &h);
            SeisWave::Ui::capture(SeisWave::Ui::outputRoot() / (frame == 95
                                                                    ? "screenshots/two-d/layers-2d.ppm"
                                                                    : "screenshots/two-d/terrain-2d.ppm"),
                                  w, h);
            if (ImGui::GetCurrentContext()->OpenPopupStack.empty())
                throw std::runtime_error("Model editor popup did not open");
        }
        if (smoke && !homeTest && frame == 110) {
            if (!ImGui::GetCurrentContext()->OpenPopupStack.empty() ||
                !app.simulation.parameters().importedSurface ||
                app.simulation.parameters().layers.size() != 5)
                throw std::runtime_error("Terrain / layer dialog workflow failed");
            std::cout << "2D model UI PASS: five-layer preset popup, external CSV terrain, datum, geometry / "
                         "dt rebuild\n";
        }
        if (smoke && !homeTest && frame == 116) {
            if (app.renderStrideX <= 1 || app.renderStrideZ <= 1 || !app.domainVisible ||
                app.simulation.parameters().nx != 1200 || app.simulation.parameters().nz != 1100)
                throw std::runtime_error("Large 2D view sampling / bounds failed");
            std::cout << "2D large model UI PASS: 1200x1100, full simulation / adaptive view stride\n";
        }
        if (smoke && !homeTest && (frame == 134 || frame == 140)) {
            int w, h;
            glfwGetFramebufferSize(runtime.window(), &w, &h);
            SeisWave::Ui::capture(SeisWave::Ui::outputRoot() /
                                      (frame == 134 ? "screenshots/two-d/source-explosion.ppm"
                                                    : "screenshots/two-d/elevation-examples.ppm"),
                                  w, h);
            if (frame == 140) {
                std::cout << "2D source / examples UI PASS: actual mechanism combo and rebuild, explosion "
                             "propagation, all deployed elevation files\n";
                return 0;
            }
        }
        if (smoke && !homeTest && frame % 10 == 7 && frame <= 57) {
            int width, height;
            glfwGetFramebufferSize(runtime.window(), &width, &height);
            if (!SeisWave::Ui::capture(SeisWave::Ui::outputRoot() /
                                           ("screenshots/two-d/2d-" + std::to_string(frame / 10) + ".ppm"),
                                       width, height))
                return 4;
            double check = 0;
            for (const auto &r : app.simulation.receivers())
                check += std::accumulate(r.vz.begin(), r.vz.end(), 0.0);
            if (!app.domainVisible || app.recordHeight < 140)
                throw std::runtime_error("2D layout cropped the physical model or receiver panel");
            if (app.simulation.step() != stepBefore || app.simulation.dt() != dtBefore ||
                check != receiverFingerprint || !app.error.empty())
                throw std::runtime_error("2D presentation modified the numerical session");
            if (frame == 57) {
                const auto &popups = ImGui::GetCurrentContext()->OpenPopupStack;
                if (popups.empty() || !popups.back().Window || !popups.back().Window->Active)
                    throw std::runtime_error("Record display parameters did not open");
                std::cout << "2D workspace PASS: CPU/CUDA session, failed rebuild, VTS/CSV, 6 layouts, "
                             "bilingual themes, raw records retained\n";
                // Continue with real widget edits, reset, SEG-Y and keyboard checks.
            }
        }
        if (homeTest && frame > (imagingRouteTest?12:8))
            throw std::runtime_error("2D Home button did not route back");
    }
    return 0;
}
} // namespace Seis2D::Curvilinear::Ui
