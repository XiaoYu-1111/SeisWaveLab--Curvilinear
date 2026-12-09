#pragma once
#include <algorithm>

namespace SeisWave::Ui {
// Immutable presentation snapshot. No ImGui, solver, thread or GPU ownership.
enum class SessionPhase {
    Unbuilt,
    Ready,
    Running,
    Pausing,
    Paused,
    Completed,
    Building,
    CancellingBuild
};
enum class WorkbenchAction {
    ToggleRun,
    SingleStep,
    ClearResults,
    ApplyParameters,
    UndoEdits,
    Defaults,
    CancelBuild
};
struct WorkspaceUiState {
    bool ready{}, dirty{}, running{}, busy{};
    int step{}, totalSteps{};
    bool building{}, cancellingBuild{};
    SessionPhase phase() const {
        if (building)
            return cancellingBuild ? SessionPhase::CancellingBuild : SessionPhase::Building;
        if (!ready)
            return SessionPhase::Unbuilt;
        if (running)
            return SessionPhase::Running;
        if (busy)
            return SessionPhase::Pausing;
        if (totalSteps > 0 && step >= totalSteps)
            return SessionPhase::Completed;
        return step > 0 ? SessionPhase::Paused : SessionPhase::Ready;
    }
    float progress() const {
        return ready && totalSteps > 0 ? std::clamp(float(step) / float(totalSteps), 0.f, 1.f)
                                       : 0.f;
    }
    bool hasResults() const { return ready && step > 0; }
};
inline const char *sessionPhaseText(SessionPhase phase, bool chinese) {
    switch (phase) {
    case SessionPhase::Building:
        return chinese ? "后台构建中" : "Building model";
    case SessionPhase::CancellingBuild:
        return chinese ? "正在取消构建" : "Cancelling build";
    case SessionPhase::Unbuilt:
        return chinese ? "尚未构建" : "Not built";
    case SessionPhase::Ready:
        return chinese ? "就绪" : "Ready";
    case SessionPhase::Running:
        return chinese ? "运行中" : "Running";
    case SessionPhase::Pausing:
        return chinese ? "正在暂停" : "Pausing";
    case SessionPhase::Paused:
        return chinese ? "已暂停" : "Paused";
    case SessionPhase::Completed:
        return chinese ? "已完成" : "Completed";
    }
    return "";
}
} // namespace SeisWave::Ui
