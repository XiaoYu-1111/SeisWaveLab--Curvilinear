    // Included in Workbench. Keep pending navigation separate from the route
    // consumed by the event loop until the user has made a decision.
    enum class Intent { None, Command, Home, Route, Close, Load, ReplaceSegy, ReplaceCsv };
    using Action = SeisWave::Ui::WorkbenchAction;
    Intent pendingIntent{Intent::None};
    Action pendingCommand{Action::ClearResults};
    int pendingRoute{};
    bool protectResults{}, approvedClose{};
    std::uint64_t savedRevision{};
    std::filesystem::path importedRecordFile;
    std::vector<std::filesystem::path> replacements, savedRecords;
    std::string guardError;

    std::uint64_t recordRevision() const {
        return (recordGeneration << 32) + simulation.step() + 1;
    }
    bool hasUnsavedRecords() const {
        if (!protectResults || !simulation.initialized()) return false;
        if (simulation.busy()) return true;
        if (simulation.step() == 0) return false;
        if (savedRevision != recordRevision()) return true;
        std::error_code ec;
        for (const auto &file : savedRecords)
            if (!std::filesystem::is_regular_file(file, ec)) return true;
        return false;
    }
    bool deferResultLoss(Intent intent) {
        if (pendingIntent != Intent::None) return true;
        if (!hasUnsavedRecords()) return false;
        running = false;
        simulation.pause();
        pendingIntent = intent;
        guardError.clear();
        return true;
    }
    void cancelIntent() {
        if (pendingIntent == Intent::Route && navigation.copied) {
            using namespace SeisWave::Ui;
            for (auto m : {Module2D::Elastic, Module2D::Viscoelastic, Module2D::AcousticForward,
                           Module2D::AcousticRtm})
                if (moduleRoute(m) == pendingRoute) modelMailbox2D().take(m);
            navigation.copied = false;
        }
        pendingIntent = Intent::None;
        replacements.clear();
    }
    void confirmIntent() {
        switch (std::exchange(pendingIntent, Intent::None)) {
        case Intent::Command: dispatch(pendingCommand, true); break;
        case Intent::Home: home = true; break;
        case Intent::Route: navigation.requested = pendingRoute; break;
        case Intent::Close: approvedClose = true; break;
        case Intent::Load: beginModelRead(); break;
        case Intent::ReplaceSegy: exportSegy(true); break;
        case Intent::ReplaceCsv: exportCsv(true); break;
        case Intent::None: break;
        }
        replacements.clear();
    }
    bool protectInput(const std::filesystem::path &file) const {
        auto same = [&](const std::filesystem::path &other) {
            std::error_code ec;
            return !other.empty() && std::filesystem::equivalent(file, other, ec);
        };
        auto model = [&](const Parameters &p) {
            const auto &m = p.importedMaterial;
            auto matches = [&](const std::string &name) {
                if (name.empty()) return false;
                const auto input = SeisWave::Ui::parseFileInputPath(name.c_str());
                return input && same(input.value);
            };
            return m && (matches(m->sourceVp) || matches(m->sourceVs) || matches(m->sourceDensity));
        };
        return same(importedRecordFile) || model(staged) ||
               (simulation.initialized() && model(simulation.parameters()));
    }
    bool approveExport(const std::vector<std::filesystem::path> &files, Intent intent, bool confirmed) {
        std::vector<std::filesystem::path> existing;
        for (const auto &file : files) {
            std::error_code ec;
            auto type = std::filesystem::symlink_status(file, ec).type();
            if (type == std::filesystem::file_type::not_found) continue;
            if (type != std::filesystem::file_type::regular || protectInput(file)) {
                error = std::string(l("Protected input or invalid destination: ", "输入文件受保护或目标无效：")) + filePathText(file);
                return false;
            }
            existing.push_back(file);
        }
        if (!protectResults || existing.empty()) return true;
        if (confirmed) {
            if (existing == replacements) return true;
            error = l("Destinations changed. Retry the export.", "目标文件已变化，请重新导出。");
            return false;
        }
        running = false;
        simulation.pause();
        pendingIntent = intent;
        replacements = std::move(existing);
        return false;
    }
    void noteExport(const std::vector<std::filesystem::path> &files, bool complete) {
        if (complete) {
            savedRevision = recordRevision();
            savedRecords = files;
        } else {
            for (const auto &file : files)
                for (const auto &saved : savedRecords) {
                    std::error_code ec;
                    if (std::filesystem::equivalent(file, saved, ec)) savedRevision = 0;
                }
        }
    }
    void resultGuard() {
        if (pendingIntent == Intent::None) return;
        const bool replace = pendingIntent == Intent::ReplaceSegy || pendingIntent == Intent::ReplaceCsv;
        const char *id = replace ? l("Replace files?###RecordGuard", "确认覆盖文件###RecordGuard")
                                 : l("Unsaved records###RecordGuard", "接收记录尚未完整导出###RecordGuard");
        if (!ImGui::IsPopupOpen(id)) ImGui::OpenPopup(id);
        const float width = std::min(ImGui::GetIO().DisplaySize.x * .88f, 32 * ImGui::GetFontSize());
        ImGui::SetNextWindowSize({width, 0.f});
        if (!ImGui::BeginPopupModal(id, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings))
            return;
        if (replace) {
            ImGui::TextWrapped("%s", l("Export will replace these files:", "以下已有文件将被覆盖"));
            for (const auto &p : replacements) ImGui::TextWrapped("%s", filePathText(p).c_str());
        } else {
            ImGui::TextWrapped(l("Step %d. Continuing discards the wavefield and unsaved records. Save both velocity components to a new CSV first?",
                                 "当前第 %d 步。继续将清除波场和未保存的记录。可以先将 Vx、Vz 另存为新的 CSV 文件。"), int(simulation.step()));
            ImGui::SetNextItemWidth(-1);
            ImGui::InputText("##SaveBeforeLeaving", csv.data(), csv.size());
            if (!guardError.empty()) ImGui::TextWrapped("%s", guardError.c_str());
        }
        if (simulation.busy()) ImGui::TextUnformatted(l("Waiting for pause...", "正在等待计算暂停…"));
        ImGui::BeginDisabled(simulation.busy());
        bool proceed = false;
        if (!replace && button("Save new CSV and continue", "另存 CSV 并继续", FunctionRole3D::Export, {-1,0})) {
            const auto file = prepareOutputFile(csv.data(), ".csv");
            std::error_code ec;
            if (!file) guardError = error;
            else if (std::filesystem::symlink_status(*file, ec).type() != std::filesystem::file_type::not_found)
                guardError = l("Choose an unused filename.", "此处不会覆盖已有文件，请换一个新文件名。");
            else if (!(proceed = exportCsv())) guardError = error;
        }
        if (button(replace ? "Replace" : "Discard and continue", replace ? "确认覆盖" : "放弃结果并继续",
                   FunctionRole3D::Warning, {-1,0})) proceed = true;
        ImGui::EndDisabled();
        const bool cancel = button("Cancel", "取消", FunctionRole3D::Display, {-1,0}) ||
                            ImGui::IsKeyPressed(ImGuiKey_Escape);
        if (cancel || proceed) {
            ImGui::CloseCurrentPopup();
            if (cancel) cancelIntent();
            else confirmIntent();
        }
        ImGui::EndPopup();
    }
