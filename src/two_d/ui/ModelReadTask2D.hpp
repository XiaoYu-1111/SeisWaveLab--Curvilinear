#pragma once
#include "Seis2D/SegyMaterialImport2D.hpp"
#include "SeisCommon/ComputeDevices.hpp"
#include "imgui.h"
#include <array>
#include <chrono>
#include <future>
#include <limits>
#include <utility>

namespace SeisWave::Ui {
// The worker receives only value snapshots and a monitor. Destruction joins it
// before the monitor is released. Only the workbench may commit the result.
template <class Payload>
class ModelReadTask2D {
    using Monitor = Seis2D::Curvilinear::SegyImportProgress;
    struct Result {
        Payload value;
        std::string error;
        bool ok{};
    };
    Monitor monitor;
    std::future<Result> job;
    bool vts{};
public:
    ~ModelReadTask2D() { cancel(); }
    bool busy() const { return job.valid(); }
    void cancel() { monitor.cancel.store(true); }
    bool cancelled() const { return monitor.cancel.load(); }

    template <class Reader>
    bool start(Reader reader, std::string &error, bool modelFile = true) {
        if (busy()) { error = "Model import already in progress."; return false; }
        monitor.cancel.store(false);
        monitor.readingVts.store(modelFile);
        monitor.percent.store(0);
        monitor.bytes.store(0);
        monitor.metadataBytes = 0;
        vts = modelFile;
        error.clear();
        try {
            job = std::async(std::launch::async, [read = std::move(reader), &state = monitor]() mutable {
                Result result;
                const auto available = Seis3D::Curvilinear::queryBackendMemory3D(
                    Seis3D::Curvilinear::BackendKind3D::Cpu).hostAvailableBytes;
                state.limit = available - available / 5;
                if (!state.cancel.load()) result.ok = read(state, result.value, result.error);
                if (result.ok) state.percent.store(100);
                return result;
            });
            return true;
        } catch (const std::exception &e) { error = e.what(); return false; }
    }
    bool take(Payload &destination, std::string &error) {
        if (!busy()) return false;
        try {
            auto result = job.get();
            if (cancelled()) { error.clear(); return false; }
            if (!result.ok) { error = std::move(result.error); return false; }
            destination = std::move(result.value);
            error.clear();
            return true;
        } catch (const std::exception &e) { error = cancelled() ? "" : e.what(); return false; }
    }
    bool draw(bool zh) {
        if (!busy()) return false;
        const char *title = vts ? (zh ? "载入 VTS 模型###VtsTask" : "Load VTS model###VtsTask")
                                : zh ? "导入 SEG-Y 物性模型###SegyTask" : "Import SEG-Y materials###SegyTask";
        if (!ImGui::IsPopupOpen(title)) ImGui::OpenPopup(title);
        ImGui::SetNextWindowSize({std::min(ImGui::GetFontSize() * 22, ImGui::GetIO().DisplaySize.x * .9f), 0});
        if (!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return false;
        const int percent = monitor.percent.load();
        ImGui::TextUnformatted(cancelled() ? (zh ? "正在取消…" : "Cancelling...")
            : monitor.readingVts.load() ? (zh ? "读取并校验 VTS" : "Reading and checking VTS")
            : vts ? (zh ? "校验关联 SEG-Y 与 SHA-256" : "Checking linked SEG-Y and SHA-256")
            : percent == 0 ? (zh ? "检查文件与内存" : "Checking files and memory")
            : percent < 85 ? (zh ? "读取物性数据" : "Reading material traces")
            : (zh ? "校验空气掩码与网格" : "Checking air mask and grid"));
        ImGui::ProgressBar(percent / 100.f);
        ImGui::Text(zh ? "导入数组估算  %.2f MiB" : "Import arrays  %.2f MiB",
                    monitor.bytes.load() / 1048576.0);
        ImGui::BeginDisabled(cancelled());
        if (ImGui::Button(zh ? "取消导入" : "Cancel import", {-1, 0})) cancel();
        ImGui::EndDisabled();
        const bool ready = job.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
        if (ready) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return ready;
    }
};
inline bool importedVpBounds(const Seis2D::Curvilinear::Parameters &p,
                             const Seis2D::Curvilinear::SegyImportProgress &state,
                             std::array<double, 2> &range) {
    if (!p.useImportedMaterial || !p.importedMaterial) return true;
    range = {std::numeric_limits<double>::infinity(), 0};
    const auto &vp = p.importedMaterial->vp;
    for (std::size_t i = 0; i < vp.size(); ++i) {
        if (i % 65536 == 0 && state.cancel.load()) return false;
        if (vp[i] <= 0) continue;
        range[0] = std::min(range[0], double(vp[i]));
        range[1] = std::max(range[1], double(vp[i]));
    }
    return true;
}
} // namespace SeisWave::Ui
