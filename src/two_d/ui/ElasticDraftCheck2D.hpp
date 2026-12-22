#pragma once
#include "Seis2D/CurvilinearSolver2D.hpp"
#include <cmath>
#include <string_view>

namespace Seis2D::Curvilinear::Ui {
// One-frame view into the editor draft. No mutation, no solver allocation.
// The full initialization checks still decide whether a model can be applied.
struct DraftIssue2D {
    int page{};
    std::string_view group;
    const void *field{};
    const char *en{}, *zh{};
};

inline DraftIssue2D checkDraft2D(const Parameters &p) {
    const auto positive = [](double v) { return std::isfinite(v) && v > 0; };
    constexpr auto grid = "Curved grid", material = "Elastic material", source = "Source / dominant frequency",
                   receivers = "Receiver line", run = "Time / absorption";
    if (p.nx < 8 || p.nz < 8 || p.nx > maxAxisNodes || p.nz > maxAxisNodes)
        return {0, grid, &p.nx, "Nodes 8–16384", "节点数 8–16384"};
    if (!positive(p.spacing)) return {0, grid, &p.spacing, "Spacing > 0", "网格间距须大于 0"};
    if (!std::isfinite(p.flattenDepth) || p.flattenDepth < 0)
        return {0, grid, &p.flattenDepth, "Flatten depth >= 0", "展平深度不能为负"};
    if (!p.useImportedMaterial && !p.layered) {
        if (!positive(p.vp)) return {0, material, &p.vp, "Vp > 0", "Vp 须大于 0"};
        if (!positive(p.vs)) return {0, material, &p.vs, "Vs > 0", "Vs 须大于 0"};
        if (!positive(p.density)) return {0, material, &p.density, "Density > 0", "密度须大于 0"};
        if (!(p.vp*p.vp > 4*p.vs*p.vs/3))
            return {0, material, &p.vs, "Vp² > 4 Vs² / 3", "须满足 Vp² > 4 Vs² / 3"};
    }
    const bool moment = p.source.kind == SeisWave::SourceKind::IsotropicMoment;
    if (moment && (p.nx < 11 || p.nz < 11))
        return {0, grid, &p.nx, "Moment needs 11+ nodes", "矩源每轴至少 11 点"};
    const int x = p.sourceX < 0 ? p.nx / 2 : p.sourceX;
    const int margin = moment ? 5 : 2;
    if (p.sourceX < -1 || x < margin || x >= p.nx - margin || p.sourceZ < (moment ? 5 : 0) ||
        p.sourceZ >= p.nz - margin)
        return moment ? DraftIssue2D{1, source, &p.sourceX, "Moment margin: 5", "矩源四周需留 5 格"}
                      : DraftIssue2D{1, source, &p.sourceX, "Check source X / Z", "检查震源 X / Z 边距"};
    if (!positive(p.frequency) || p.frequency > 1e6)
        return {1, source, &p.frequency, "0 < f0 <= 1 MHz", "主频须在 (0, 1 MHz]"};
    if (p.autoSurfaceReceivers) {
        if (p.receiverTargetCount < 0 || p.receiverTargetCount > 1024)
            return {1, {}, &p.receiverTargetCount, "Target 0–1024", "期望道数 0–1024"};
    } else {
        if (p.receiverStart < 0 || p.receiverStart >= p.nx)
            return {1, receivers, &p.receiverStart, "Check first X", "接收起点越界"};
        if (p.receiverCount < 1 || p.receiverCount > 1024)
            return {1, receivers, &p.receiverCount, "Traces 1–1024", "接收道数 1–1024"};
        if (p.receiverStride < 1 || p.receiverStart + 1LL * (p.receiverCount - 1) * p.receiverStride >= p.nx)
            return {1, receivers, &p.receiverStride, "Check line extent", "检查道数和道间隔"};
        if (p.receiverDepth < 0 || p.receiverDepth >= p.nz)
            return {1, receivers, &p.receiverDepth, "Receiver depth", "接收深度越界"};
    }
    if (p.sampleIntervalMs != 0 && !(p.sampleIntervalMs >= .01 && p.sampleIntervalMs <= 1000))
        return {1, receivers, &p.sampleIntervalMs, "Invalid sample dt", "记录间隔超出范围"};
    if (!positive(p.duration) || p.duration > 10)
        return {2, run, &p.duration, "0 < duration <= 10 s", "时长须在 (0, 10] 秒"};
    if (p.maxSteps < 0 || p.maxSteps > maxTimeSteps)
        return {2, run, &p.maxSteps, "Steps 0–200000", "步数上限 0–200000"};
    if (!(p.cfl >= .02 && p.cfl <= .8))
        return {2, run, &p.cfl, "CFL 0.02–0.8", "CFL 范围 0.02–0.8"};
    if (p.spongeX < 1 || p.spongeX > maxSpongeCells)
        return {2, run, &p.spongeX, "X cells 1–512", "侧边吸收层 1–512 格"};
    if (p.spongeZ < 1 || p.spongeZ > maxSpongeCells)
        return {2, run, &p.spongeZ, "Z cells 1–512", "底部吸收层 1–512 格"};
    return {};
}
} // namespace Seis2D::Curvilinear::Ui
