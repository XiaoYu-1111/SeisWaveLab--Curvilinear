// Runs inside the elastic workbench translation unit, exercising real UI/controller paths.
int validateElasticUiUpgrade2D() {
    using SeisWave::Ui::SessionPhase;
    using SeisWave::Ui::WorkbenchAction;
    const auto require = [](bool okay, const std::string &message) {
        if (!okay)
            throw std::runtime_error(message);
    };
    SeisWave::Ui::AppRuntime runtime;
    std::string error;
    require(runtime.open("Elastic UI upgrade validation", true, error), error);
    const auto originalDrafts = elasticDrafts2D;
    struct RestoreDrafts {
        decltype(elasticDrafts2D) saved;
        ~RestoreDrafts() { elasticDrafts2D = std::move(saved); }
    } restore{originalDrafts};
    elasticDrafts2D = {};
    const auto folder = SeisWave::Ui::outputRoot() / "validation/elastic-ui-upgrade";
    std::filesystem::create_directories(folder);
    std::ofstream report(folder / "validation.txt");
    const auto note = [&](const char *message) {
        std::cout << message << '\n';
        report << message << '\n';
    };
    const auto setPath = [](auto &field, const auto &file) {
        const auto text = file.u8string();
        std::snprintf(field.data(), field.size(), "%s",
                      reinterpret_cast<const char *>(text.c_str()));
    };
    // Initial entry and all rebuild outcomes must stay responsive and transactional.
    {
        Workbench app(false, false);
        app.staged.nx = app.staged.nz = 81;
        app.staged.spacing = 2;
        app.staged.frequency = 5;
        app.staged.duration = .05;
        app.staged.maxSteps = 30;
        app.staged.layered = false;
        app.staged.relief = 0;
        app.staged.sourceX = 20;
        app.staged.sourceZ = 15;
        app.selectedBackend = 0;
        app.settings.cpuThreads = 1;
        fitAcquisition(app.staged);
        SeisWave::Ui::setParameterDisplayMode(2, 0);
        glfwSetWindowSize(runtime.window(), 1280, 800);
        const auto draw = [&](bool pollBuild) {
            runtime.begin();
            if (pollBuild)
                app.pollModelBuild();
            app.toolbar();
            app.controls();
            app.activeParameters();
            app.wavefield();
            app.records();
            app.previewNormalGrid();
            app.floatingControls();
            app.resultGuard();
            runtime.present();
            require(ImGui::GetCurrentContext()->ErrorCountCurrentFrame == 0,
                    "Async model UI has an unbalanced ImGui scope");
        };
        const auto complete = [&] {
            const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(15);
            while (app.simulation.initializing() && std::chrono::steady_clock::now() < end) {
                draw(true);
                std::this_thread::yield();
            }
            require(!app.simulation.initializing(), "Async UI build did not settle");
        };
        app.normalGridPreview = true;
        draw(true);
        draw(true); // Empty wave/record/summary/preview views must be safe.
        app.normalGridPreview = false;
        require(app.requestApply() && app.uiState().phase() == SessionPhase::Building &&
                    !app.simulation.initialized(),
                "First model did not enter background build");
        draw(false); // Render the pending state before consuming the completed publication.
        const auto *panel =
            ImGui::FindWindowByName(label("Parameters and run", "参数与运行").c_str());
        require(panel && panel->InnerRect.Contains(app.rebuildRect),
                "Building footer clipped its fixed actions");
        int w{}, h{};
        glfwGetFramebufferSize(runtime.window(), &w, &h);
        require(SeisWave::Ui::capture(folder / "background-build.ppm", w, h),
                "Build capture failed");
        complete();
        require(app.simulation.initialized() && !app.dirty() && app.error.empty(),
                "Initial background model was not committed");
        require(app.simulation.advance(4, error), error);
        const auto active = app.simulation.parameters();
        const auto traces = app.simulation.receivers().front().vz;
        const auto oldStep = app.simulation.step();
        std::array<Parameters, 5> invalidDrafts;
        invalidDrafts.fill(active);
        invalidDrafts[0].nx = invalidDrafts[0].nz = std::numeric_limits<int>::min();
        invalidDrafts[1].nx = invalidDrafts[1].nz = std::numeric_limits<int>::max();
        invalidDrafts[2].maxSteps = std::numeric_limits<int>::max();
        invalidDrafts[3].receiverCount = std::numeric_limits<int>::max();
        invalidDrafts[3].receiverStride = 0;
        invalidDrafts[3].externalAbsorption = false;
        invalidDrafts[4].attenuation.enabled = true;
        invalidDrafts[4].attenuation.mechanisms = std::numeric_limits<int>::max();
        for (const auto &bad : invalidDrafts) {
            app.staged = bad;
            require(std::isnan(Detail::memoryBudget(bad, BackendKind3D::Cpu).hostBytes),
                    "Invalid draft entered memory arithmetic");
            for (int category : {0, 1, 2}) {
                app.category = category;
                draw(true);
            }
            require(app.simulation.parameters() == active &&
                        app.simulation.receivers().front().vz == traces,
                    "Invalid editor draft changed active data");
        }
        app.staged = active;
        app.category = 0;
        note("PASS malformed drafts: INT_MIN/MAX dimensions, excessive step/receiver/mechanism "
             "counts render safely and retain active results");
        app.staged.frequency += 1;
        app.dispatch(WorkbenchAction::ApplyParameters);
        require(app.simulation.initializing() && app.simulation.parameters() == active &&
                    app.simulation.receivers().front().vz == traces,
                "Pending background build modified the active session");
        app.dispatch(WorkbenchAction::CancelBuild);
        require(app.uiState().phase() == SessionPhase::CancellingBuild,
                "Cancellation was falsely presented as completed");
        draw(false);
        complete();
        require(app.simulation.parameters() == active && app.simulation.step() == oldStep &&
                    app.simulation.receivers().front().vz == traces && app.dirty(),
                "Cancelled background build discarded old results or pending edits");
        app.dispatch(WorkbenchAction::UndoEdits);
        app.staged.nx = 2;
        app.dispatch(WorkbenchAction::ApplyParameters);
        require(app.simulation.initializing(), "Invalid model was not enqueued");
        complete();
        require(!app.error.empty() && app.simulation.parameters() == active &&
                    app.simulation.receivers().front().vz == traces,
                "Background failure did not retain the active model/records");
        app.dispatch(WorkbenchAction::UndoEdits);
        app.staged.frequency += 1;
        app.dispatch(WorkbenchAction::SingleStep);
        require(app.simulation.initializing(), "Apply plus step request failed");
        complete();
        require(!app.dirty() && app.simulation.step() == 1 && !app.running,
                "Background apply plus step lost its continuation");
        app.staged.frequency += 1;
        app.dispatch(WorkbenchAction::ToggleRun);
        require(app.simulation.initializing(), "Apply plus run request failed");
        complete();
        require(!app.dirty() && app.running && app.simulation.step() == 0,
                "Background apply plus run lost its continuation");
        app.running = false;
        note("PASS async UI: empty startup, pending render, cancellation, failed rebuild retain "
             "records; apply+step/run commit correctly");
    }
    SeisWave::ImportedRecords data;
    data.dt = .001;
    for (int x = 0; x < 41; ++x) {
        SeisWave::ImportedTrace trace;
        trace.position[0] = 2 * x;
        for (int z = 0; z < 81; ++z)
            trace.samples.push_back(z < 5 + int(std::llround(2 * std::sin(x * .15))) ? 0
                                    : z < 30                                         ? 1800
                                                                                     : 3000);
        data.traces.push_back(std::move(trace));
    }
    const auto vpFile = folder / std::filesystem::path(u8"纵波模型.sgy");
    const auto vsFile = folder / std::filesystem::path(u8"横波模型.sgy");
    const auto rhoFile = folder / std::filesystem::path(u8"密度_kg每立方米.sgy");
    require(SeisWave::writeSegy(data.view(1), 0, vpFile, error), error);
    for (auto &trace : data.traces)
        for (auto &v : trace.samples)
            if (v > 0)
                v = 900;
    require(SeisWave::writeSegy(data.view(2), 0, vsFile, error), error);
    for (auto &trace : data.traces)
        for (auto &v : trace.samples)
            if (v > 0)
                v = 2000;
    require(SeisWave::writeSegy(data.view(3), 0, rhoFile, error), error);
    Parameters builtin, importedParameters;
    {
        Workbench app(false, true);
        app.staged.nx = app.staged.nz = 81;
        app.staged.spacing = 2;
        app.staged.frequency = 5;
        app.staged.duration = .05;
        app.staged.maxSteps = 100;
        app.staged.precision = Precision::Float32;
        app.staged.autoSurfaceReceivers = false;
        app.staged.receiverStart = 5;
        app.staged.receiverCount = 4;
        app.staged.receiverStride = 5;
        app.staged.receiverDepth = 1;
        app.staged.sourceX = 20;
        app.staged.sourceZ = 15;
        app.staged.layered = false;
        app.staged.relief = 0;
        app.selectedBackend = 0;
        app.settings.cpuThreads = 1;
        require(app.uiState().phase() == SessionPhase::Unbuilt && app.dirty(),
                "Unbuilt model reported applied");
        require(app.apply(), app.error);
        builtin = app.staged;
        const auto savedBuiltin = folder / "active-builtin.vts";
        setPath(app.modelSavePath, savedBuiltin);
        app.staged.frequency += 1;
        require(app.saveActiveModel() && app.dirty() && app.simulation.parameters() == builtin,
                "Saving active model applied the pending draft");
        ModelDocument activeDocument;
        require(readModelVts(savedBuiltin, activeDocument, error) &&
                    activeDocument.parameters == builtin,
                "Saved VTS contained pending parameters instead of active ones");
        const auto savedOutput = std::string(app.modelSavePath.data());
        setPath(app.modelPath, savedBuiltin);
        const auto quotedModel = std::string("  \"") + app.modelPath.data() + "\"  ";
        std::snprintf(app.modelPath.data(), app.modelPath.size(), "%s", quotedModel.c_str());
        require(app.loadModel() && std::string(app.modelSavePath.data()) == savedOutput,
                "Quoted model load failed or rewrote the output path");
        app.modelSavePath[0] = 0;
        require(!app.saveActiveModel() && app.simulation.parameters() == builtin,
                "Blank model destination was accepted or changed active data");
        app.dispatch(WorkbenchAction::UndoEdits);
        setPath(app.vpModelPath, vpFile);
        setPath(app.vsModelPath, vsFile);
        setPath(app.densityModelPath, rhoFile);
        const auto quotedVp = std::string("\"") + app.vpModelPath.data() + "\"";
        std::snprintf(app.vpModelPath.data(), app.vpModelPath.size(), "%s", quotedVp.c_str());
        app.importedModelDx = app.importedModelDz = 2;
        app.importedDensityGcc = false;
        require(app.importMaterialModel(), app.error);
        require(!app.staged.importedMaterial->sourceDensityInGPerCm3 && app.staged.density == 2000,
                "kg/m3 source density was converted twice");
        require(app.simulation.parameters() == builtin && app.dirty(),
                "Import changed active model before Apply");
        importedParameters = app.staged;
        require(app.apply() && app.simulation.advance(4, error), app.error + error);
        app.protectResults = true;
        app.dispatch(Workbench::Action::ClearResults);
        require(app.pendingIntent == Workbench::Intent::Command && app.simulation.step() == 4,
                "Clear discarded unsaved receiver records");
        auto drawGuard = [&] {
            runtime.begin();
            app.resultGuard();
            runtime.present();
            require(ImGui::GetCurrentContext()->ErrorCountCurrentFrame == 0, "Unbalanced record guard");
        };
        drawGuard();
        ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
        drawGuard();
        ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
        drawGuard();
        require(app.pendingIntent == Workbench::Intent::None && app.hasUnsavedRecords() &&
                app.simulation.step() == 4, "Escape should cancel without losing the simulation");
        app.dispatch(Workbench::Action::ApplyParameters);
        require(app.pendingIntent == Workbench::Intent::Command && !app.simulation.initializing(),
                "Rebuilding bypassed the unsaved-record guard");
        app.cancelIntent();
        for (auto intent : {Workbench::Intent::Home, Workbench::Intent::Route, Workbench::Intent::Close,
                            Workbench::Intent::Load}) {
            require(app.deferResultLoss(intent), "Navigation bypassed unsaved records");
            app.cancelIntent();
        }
        {
            Workbench colors;
            colors.lockWaveScale = colors.showWave = true;
            colors.waveLimit() = .002;
            const ImVec4 base{.6f,.6f,.6f,1.f};
            const auto pixel = [&] {
                return ImGui::ColorConvertFloat4ToU32(colors.blendWave(base, .0004, colors.waveRange()));
            };
            const auto expected = pixel();
            for (double peak : {.0005, .01, 1.}) {
                colors.framePeak = peak;
                colors.gain = 0;
                require(pixel() == expected && pixel() != ImGui::ColorConvertFloat4ToU32(base),
                        "Same amplitude changed color across peaks at a fixed range");
            }
            colors.component = 3;
            colors.waveLimit() = 12.;
            colors.component = 1;
            require(colors.waveRange() == .002, "Pressure limit leaked into velocity");
        }
        app.protectResults = false;
        const auto exportModel = app.simulation.parameters();
        const auto exportRecords = app.simulation.receivers().front().vz;
        const auto exportFolder = folder / std::filesystem::path(u8"中文导出路径");
        const auto quotedPath = [&](auto &field, const auto &path) {
            setPath(field, path);
            const std::string value = std::string("  \"") + field.data() + "\"  ";
            std::snprintf(field.data(), field.size(), "%s", value.c_str());
        };
        quotedPath(app.csv, exportFolder / "records.csv");
        require(app.exportCsv() && std::filesystem::exists(exportFolder / "records.csv"),
                "Quoted Unicode CSV export did not create its destination folder");
        app.protectResults = true;
        require(!app.hasUnsavedRecords(), "Complete CSV export was not tracked");
        require(!app.exportCsv() && app.pendingIntent == Workbench::Intent::ReplaceCsv,
                "Overwriting CSV did not require confirmation");
        app.cancelIntent();
        app.protectResults = false;
        quotedPath(app.vts, exportFolder / "wave.vts");
        require(app.exportWavefield() && std::filesystem::exists(exportFolder / "wave.vts"),
                "Quoted Unicode snapshot export failed");
        quotedPath(app.segy, exportFolder / "pair.sgy");
        app.exportComponents = {true,true,false};
        app.exportSegy();
        require(app.error.empty() && std::filesystem::exists(exportFolder / "pair_Vz.sgy") &&
                std::filesystem::exists(exportFolder / "pair_Vx.sgy"), "Dual-component publish failed");
        app.protectResults = true;
        app.exportSegy();
        require(app.pendingIntent == Workbench::Intent::ReplaceSegy && app.replacements.size() == 2,
                "Missing confirmation for two derived output paths");
        app.confirmIntent();
        require(app.error.empty() && !app.hasUnsavedRecords(), "Confirmed dual-component publish failed");
        app.protectResults = false;
        app.exportComponents = {true,false,false};
        quotedPath(app.segy, exportFolder / "vz.sgy");
        app.exportSegy();
        require(app.error.empty() && std::filesystem::exists(exportFolder / "vz.sgy"),
                "Quoted Unicode SEG-Y export failed");
        quotedPath(app.importPath, exportFolder / "vz.sgy");
        app.importSegy();
        require(app.error.empty() && app.useImported &&
                    app.imported.traces.size() == app.simulation.receivers().size(),
                "Quoted record reimport failed");
        app.exportSegy();
        require(!app.error.empty(), "Imported SEG-Y was allowed to overwrite its source");
        app.useImported = false;
        app.imported.traces.clear();
        const auto a = exportFolder / "guard_Vz.sgy", b = exportFolder / "guard_Vx.sgy";
        const std::vector<std::filesystem::path> pair{a,b};
        const auto put = [](const auto &path, char id) { return bool(std::ofstream(path).put(id)); };
        const auto intact = [&] { return std::ifstream(a).get() == 'a' && std::ifstream(b).get() == 'b'; };
        require(put(a, 'a') && put(b, 'b'), "Could not create rollback fixtures");
        std::string batchError;
        require(!SeisWave::Ui::publishRecords(pair, true, [&](auto i, auto path) {
                    return i == 0 && put(path, 'x');
                }, batchError) && intact(), "Failed second writer damaged prior files");
        // Missing second temporary file forces a failure after the first replacement.
        require(!SeisWave::Ui::publishRecords(pair, true, [&](auto i, auto path) {
                    return i == 1 || put(path, 'x');
                }, batchError) && intact(), "Failed second rename did not roll back both files");
        app.recordView.invalidate();
        app.csv[0] = app.vts[0] = app.segy[0] = 0;
        require(!app.exportCsv() && !app.exportWavefield(),
                "Blank CSV or snapshot destination was accepted");
        app.exportSegy();
        require(!app.error.empty(), "Blank SEG-Y destination was accepted");
        require(app.simulation.parameters() == exportModel &&
                    app.simulation.receivers().front().vz == exportRecords,
                "File operations applied parameters or changed raw records");
        app.error.clear();
        note("PASS quoted Unicode SEG-Y record roundtrip / CSV / VTS export folders, blank path "
             "rejection, raw session isolation");
        const auto draw = [&] {
            runtime.begin();
            app.toolbar();
            app.controls();
            app.activeParameters();
            app.wavefield();
            app.records();
            app.previewNormalGrid();
            app.floatingControls();
            app.shortcuts();
            runtime.present();
            require(ImGui::GetCurrentContext()->ErrorCountCurrentFrame == 0,
                    "ImGui scope/font stack error");
        };
        glfwSetWindowSize(runtime.window(), 1280, 800);
        SeisWave::Ui::setParameterDisplayMode(2, 0);
        app.category = 0;
        draw();
        draw();
        for (int property = 0; property < 3; ++property) {
            runtime.begin();
            ImGui::SetNextWindowSize({460, 700});
            ImGui::Begin("Profile validation");
            app.profileField = property;
            app.materialComparison(app.simulation.parameters(), app.simulation.grid());
            ImGui::End();
            runtime.present();
            require(ImGui::GetCurrentContext()->ErrorCountCurrentFrame == 0 &&
                        app.section.target.solid > 0 && app.section.field == property,
                    "Failed to display SEG-Y depth comparison");
        }
        note("PASS: SEG-Y physical depth comparison for Vp, Vs and density");
        // Source options must describe the loaded grid, even after editing unrelated fields.
        app.importedModelDx = 5;
        app.importedModelDz = 5;
        app.importedDensityGcc = true;
        app.restoreMaterialImportControls();
        require(app.importedModelDx == 2 && app.importedModelDz == 2 && !app.importedDensityGcc,
                "Loaded source spacing or density units reverted to defaults");
        const auto finishImport = [&] {
            const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(10);
            while (app.materialTask.busy() && std::chrono::steady_clock::now() < end) draw();
            require(!app.materialTask.busy(), "Background SEG-Y import stalled");
        };
        require(app.importMaterialModel(true), app.error);
        finishImport();
        require(app.error.empty() && app.staged.density == 2000, "Reimport doubled kg/m3 density");
        require(app.apply(), app.error);
        std::vector<float> field;
        require(app.simulation.readFrame(0, field, error), error);
        require(app.simulation.queue(2, 100), "Could not enqueue elastic validation steps");
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (app.simulation.busy() && std::chrono::steady_clock::now() < deadline) {
            require(app.simulation.poll(error), error);
            std::this_thread::yield();
        }
        require(!app.simulation.busy() && app.simulation.backgroundTiming().steps > 0,
                "Elastic background fixture stalled");
        const auto timing = app.simulation.backgroundTiming();
        const auto active = app.simulation.parameters();
        const auto records = app.simulation.receivers().front().vz;
        const auto previous = app.staged;
        const auto cpu = BackendKind3D::Cpu;
        const auto overlap = Detail::rebuildBudget(previous, cpu, &active, cpu);
        const auto extra = Detail::materialStorage(previous);
        require(extra > 0 && previous.importedMaterial == active.importedMaterial &&
                    overlap.hostBytes == Detail::memoryBudget(previous, cpu).hostBytes +
                        Detail::memoryBudget(active, cpu).hostBytes + extra && overlap.deviceBytes == 0,
                "Rebuild estimate double counted shared material or assigned VRAM to CPU");
        const auto readVts = [&](bool cancel) {
            require(app.beginModelRead(), app.error);
            if (cancel) app.modelTask.cancel();
            const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(10);
            while (app.modelTask.busy() && std::chrono::steady_clock::now() < end) draw();
            require(!app.modelTask.busy(), "Elastic VTS import stalled");
        };
        setPath(app.modelPath, savedBuiltin);
        readVts(true);
        require(app.error.empty() && !app.simulation.initializing() && app.staged == previous &&
                    app.simulation.receivers().front().vz == records, "Cancelled VTS lost previous data");
        setPath(app.modelPath, folder / "nonexistent-fixture.vts");
        readVts(false);
        require(!app.error.empty() && !app.simulation.initializing() && app.staged == previous &&
                    app.simulation.receivers().front().vz == records, "Failed VTS lost previous data");
        setPath(app.modelPath, savedBuiltin);
        readVts(false);
        require(app.simulation.initializing() && app.staged == previous, "VTS committed before rebuild");
        app.simulation.cancelInitialization();
        const auto buildDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (app.simulation.initializing() && std::chrono::steady_clock::now() < buildDeadline) {
            app.pollModelBuild();
            std::this_thread::yield();
        }
        require(!app.simulation.initializing() && !app.pendingBuild && app.staged == previous &&
                    app.simulation.parameters() == active && app.simulation.receivers().front().vz == records,
                "Cancelling VTS initialization lost the draft, model or records");
        note("PASS VTS read failure, read/build cancellation, preserved draft and Vz, shared storage budget");
        require(app.importMaterialModel(true), app.error);
        app.materialTask.cancel();
        finishImport();
        require(app.staged.importedMaterial == previous.importedMaterial && app.staged == previous &&
                    app.simulation.receivers().front().vz == records && app.error.empty(),
                "Cancelled import discarded the model or records");
        const auto savedPath = app.vpModelPath;
        std::snprintf(app.vpModelPath.data(), app.vpModelPath.size(), "nonexistent-import-fixture.sgy");
        require(app.importMaterialModel(true), app.error);
        finishImport();
        require(!app.error.empty() && app.staged == previous && app.simulation.receivers().front().vz == records,
                "Failed background import discarded the model or records");
        app.vpModelPath = savedPath;
        app.error.clear();
        note("PASS background SEG-Y import, cancellation and failure preserve draft and records");
        app.staged.receiverStart = app.staged.nx;
        require(!app.apply() && app.simulation.parameters() == active &&
                    app.simulation.receivers().front().vz == records &&
                    app.simulation.backgroundTiming().steps == timing.steps &&
                    app.simulation.backgroundTiming().computeMs == timing.computeMs,
                "Failed rebuild discarded active results or background timing");
        draw();
        draw();
        int width{}, height{};
        glfwGetFramebufferSize(runtime.window(), &width, &height);
        require(SeisWave::Ui::capture(folder / "rejected-edit.ppm", width, height),
                "Could not capture rejected edit");
        const auto rejectedError = app.error;
        app.error.clear();
        for (int row = 0; row < 60; ++row)
            app.error += "Detailed import/parameter failure row " + std::to_string(row) + "\n";
        draw();
        draw();
        auto &popupInput = ImGui::GetIO();
        const auto detailsAt = app.errorDetailsRect.GetCenter();
        popupInput.AddMousePosEvent(detailsAt.x, detailsAt.y);
        draw();
        popupInput.AddMouseButtonEvent(0, true);
        draw();
        popupInput.AddMouseButtonEvent(0, false);
        draw();
        draw();
        draw(); // ImGui measures a newly opened auto-sized popup before positioning it.
        const auto &popups = ImGui::GetCurrentContext()->OpenPopupStack;
        if (popups.empty() || !popups.back().Window ||
            !popups.back().Window->Rect().Contains(app.copyErrorRect) ||
            popups.back().Window->Size.y >= ImGui::GetMainViewport()->WorkSize.y * .8f) {
            int ew{}, eh{};
            glfwGetFramebufferSize(runtime.window(), &ew, &eh);
            SeisWave::Ui::capture(folder / "long-error-failure.ppm", ew, eh);
            throw std::runtime_error(
                "Long error popup: count=" + std::to_string(popups.Size) + " height=" +
                std::to_string(
                    popups.empty() || !popups.back().Window ? 0 : popups.back().Window->Size.y) +
                " details=" + std::to_string(detailsAt.x) + "," + std::to_string(detailsAt.y) +
                " copy=" + std::to_string(app.copyErrorRect.Min.x) + "," +
                std::to_string(app.copyErrorRect.Min.y) + "/" +
                std::to_string(app.copyErrorRect.Max.x) + "," +
                std::to_string(app.copyErrorRect.Max.y));
        }
        int detailsWidth{}, detailsHeight{};
        glfwGetFramebufferSize(runtime.window(), &detailsWidth, &detailsHeight);
        require(
            SeisWave::Ui::capture(folder / "long-error-details.ppm", detailsWidth, detailsHeight),
            "Could not capture scrollable error details");
        popupInput.AddKeyEvent(ImGuiKey_Escape, true);
        draw();
        popupInput.AddKeyEvent(ImGuiKey_Escape, false);
        draw();
        app.error = rejectedError;
        app.dispatch(WorkbenchAction::UndoEdits);
        require(!app.dirty() && app.error.empty() &&
                    app.simulation.receivers().front().vz == records,
                "Undo lost active data");
        // Ctrl+C, Alt+N and Super+Space must not issue unmodified simulation shortcuts.
        auto &io = ImGui::GetIO();
        const auto step = app.simulation.step();
        for (auto keys : {std::pair{ImGuiMod_Ctrl, ImGuiKey_C}, std::pair{ImGuiMod_Alt, ImGuiKey_N},
                          std::pair{ImGuiMod_Super, ImGuiKey_Space}}) {
            io.AddKeyEvent(static_cast<ImGuiKey>(keys.first), true);
            io.AddKeyEvent(keys.second, true);
            draw();
            io.AddKeyEvent(keys.second, false);
            io.AddKeyEvent(static_cast<ImGuiKey>(keys.first), false);
            draw();
            require(app.simulation.step() == step && !app.running,
                    "Modified shortcut issued simulation command");
        }
        // Text/control identities persist across locale changes. Register all five categories.
        require(app.panels.panels().size() == 5, "Elastic panel registration lost a category");
        SeisWave::Ui::setElasticDockFontOverride(0);
        for (int pass = 0; pass < 6; ++pass) {
            setLanguage3D(pass % 2);
            applyTheme3D(pass % 2 ? 9 : 4);
            SeisWave::Ui::setInterfaceFontSize(pass < 3 ? 20.f : 28.f);
            const int sizes[3][2]{{1600, 1000}, {1280, 800}, {960, 640}};
            glfwSetWindowSize(runtime.window(), sizes[pass % 3][0], sizes[pass % 3][1]);
            app.category = pass % 5;
            // Dock sizes and scroll limits use the preceding frame after font changes.
            for (int frame = 0; frame < 4; ++frame) draw();
            const auto *panel =
                ImGui::FindWindowByName(label("Parameters and run", "参数与运行").c_str());
            require(panel && panel->Active && panel->DockIsActive &&
                        panel->InnerRect.Contains(app.rebuildRect) && panel->InnerRect.Contains(app.defaultsRect),
                    "Fixed elastic actions were clipped");
            const float expectedFont = pass < 3 ? 23.f : 28.f;
            require(SeisWave::Ui::elasticDockFontSize() == expectedFont &&
                        app.rebuildRect.GetHeight() >= expectedFont + 2 * ImGui::GetStyle().FramePadding.y - 1,
                    "Docked action text shrank below automatic font size");
            require(panel->Size.x <= ImGui::GetMainViewport()->WorkSize.x * .43f,
                    "Elastic sidebar did not shrink on viewport resize");
            require(app.recordView.plotVisible &&
                        app.recordView.plotBounds[3] - app.recordView.plotBounds[1] >= 55,
                    "Large-font / small-window controls hid the receiver chart");
            const auto *wavePane = ImGui::FindWindowByName(label("Curved X-Z wavefield", "曲面 X–Z 波场").c_str());
            report << "Layout " << sizes[pass % 3][0] << " pass=" << pass << " fields=" << app.parameterFieldsRect.GetHeight()
                   << " wave=" << app.wavePlotRect.GetHeight() << " scroll=" << (wavePane ? wavePane->ScrollMax.y : -1)
                   << " records=" << app.recordView.plotBounds[3] - app.recordView.plotBounds[1] << std::endl;
            require(app.parameterFieldsRect.GetHeight() >= 150 && app.wavePlotRect.GetHeight() >= 60 &&
                        wavePane && wavePane->ScrollMax.y <= 1 && panel->InnerRect.Contains(app.diagnosticsButtonRect),
                    "Parameter area, diagnostics shortcut or wavefield legend clipped");
            if (pass == 5) {
                app.recordView.settings.agc.enabled = true;
                draw();
                draw();
                draw();
                require(app.recordView.plotVisible &&
                            app.recordView.plotBounds[3] - app.recordView.plotBounds[1] >= 55,
                        "AGC feedback hid the large-font receiver plot");
                app.recordView.settings.agc.enabled = false;
                draw();
                draw();
            }
            require(app.simulation.parameters() == active &&
                        app.simulation.receivers().front().vz == records,
                    "Presentation changed physical parameters or raw traces");
            glfwGetFramebufferSize(runtime.window(), &width, &height);
            require(SeisWave::Ui::capture(folder / ("layout-" + std::to_string(pass) + ".ppm"),
                                          width, height),
                    "Could not capture layout");
        }
        // Large local text on a small window must keep the last footer action accessible.
        setLanguage3D(0);
        SeisWave::Ui::setInterfaceFontSize(16);
        SeisWave::Ui::setElasticDockFontOverride(28);
        app.category = 4;
        for (int frame = 0; frame < 5; ++frame) draw();
        const auto *narrow = ImGui::FindWindowByName(app.panelTitle(false).c_str());
        require(narrow && narrow->InnerRect.Contains(app.defaultsRect) &&
                    narrow->InnerRect.Contains(app.rebuildRect) &&
                    app.rebuildRect.GetHeight() >= 28 + 2 * ImGui::GetStyle().FramePadding.y - 1 &&
                    SeisWave::Ui::interfaceFontSize() == 16 && app.parameterFieldsRect.GetHeight() >= 150 &&
                    app.simulation.parameters() == active && app.simulation.receivers().front().vz == records,
                "Manual dock font clipped actions, affected global text or changed the simulation");
        SeisWave::Ui::setElasticDockFontOverride(0);
        setLanguage3D(1);
        SeisWave::Ui::setInterfaceFontSize(28);
        app.category = 0;
        for (int frame = 0; frame < 5; ++frame) draw();
        note("PASS: independent dock sizing, fixed action visibility and automatic font cap");
        // Presets must change only the dock tree, not the active model or the draft.
        {
            const auto draft = app.staged;
            const auto resize = [&](Workbench::LayoutPreset preset, const char *file) {
                app.chooseLayout(preset);
                for (int frame = 0; frame < 6; ++frame) draw();
                require(app.simulation.parameters() == active && app.staged == draft &&
                        app.simulation.receivers().front().vz == records && app.simulation.step() == step,
                        "Workspace preset modified the experiment");
                require(SeisWave::Ui::capture(folder / file, width, height), "Preset capture failed");
            };
            const float baseWave = app.wavePlotRect.GetHeight();
            const float baseRecord = app.recordView.plotBounds[3] - app.recordView.plotBounds[1];
            resize(Workbench::LayoutPreset::Model, "preset-model.ppm");
            require(app.category == 0 && app.recordWindow, "Model preset lost the editor");
            resize(Workbench::LayoutPreset::Wave, "preset-wave.ppm");
            require(!app.recordWindow && app.category == 3 && app.wavePlotRect.GetHeight() > baseWave + 60,
                    "Wave preset failed to expand the plot");
            resize(Workbench::LayoutPreset::Records, "preset-records.ppm");
            require(ImGui::FindWindowByName(label("Curved X-Z wavefield", "曲面 X–Z 波场").c_str())->ScrollMax.y <= 1,
                    "Record preset clipped the wave legend");
            require(app.recordWindow && app.recordView.plotVisible &&
                    app.recordView.plotBounds[3] - app.recordView.plotBounds[1] > baseRecord + 10,
                    "Record preset did not enlarge the trace section");
            app.restoreBeforePreset();
            for (int frame = 0; frame < 6; ++frame) draw();
            require(app.category == 0 && app.recordWindow && !app.beforePreset &&
                    std::abs(app.wavePlotRect.GetHeight() - baseWave) < 10,
                    "Previous layout was not restored");
            note("PASS: model, wave and record presets and return to original split");
        }
        // The model page may be long. A switch to another category must not inherit its scroll.
        const auto fieldsWindow = [&]() -> ImGuiWindow * {
            for (auto *window : ImGui::GetCurrentContext()->Windows)
                if (window->Active && std::string_view(window->Name).find("##2DParameterFields") != std::string_view::npos)
                    return window;
            throw std::runtime_error("Parameter fields window missing");
        };
        ImGui::SetScrollY(fieldsWindow(), 96);
        draw();
        draw();
        require(fieldsWindow()->Scroll.y > 40, "Model scroll fixture did not move");
        app.category = 3;
        draw();
        draw();
        require(fieldsWindow()->Scroll.y < 1, "Display inherited the model scroll offset");
        app.category = 0;
        draw();
        draw();
        require(fieldsWindow()->Scroll.y > 40, "Lost model scroll offset");
        ImGui::SetScrollY(fieldsWindow(), 0);
        draw();
        const auto press = [&](const ImRect &rect) {
            const auto position = rect.GetCenter();
            io.AddMousePosEvent(position.x, position.y);
            draw();
            draw();
            io.AddMouseButtonEvent(0, true);
            draw();
            io.AddMouseButtonEvent(0, false);
            for (int settle = 0; settle < 5; ++settle) draw();
        };
        app.staged.cfl = 1;
        draw();
        draw();
        require(app.draftIssue.field == &app.staged.cfl, "Missing draft CFL warning");
        press(app.issueRect);
        require(app.category == 2 && app.parameterFieldsRect.Contains(app.invalidFieldRect),
                "Draft jump did not reveal the advanced CFL editor");
        require(SeisWave::Ui::capture(folder / "draft-check.ppm", width, height), "Draft capture failed");
        app.staged.cfl = active.cfl;
        app.category = 0;
        draw();
        draw();
        require(!app.draftIssue.field && !app.dirty(), "Corrected draft warning remained");
        note("PASS layout presets, restore, draft CFL jump and correction");
        press(app.layerButtonRect);
        require(!ImGui::GetCurrentContext()->OpenPopupStack.empty(), "Wave layer popup did not open");
        const auto oldPalette = app.modelPalette;
        const auto originalColor = app.materialColor(.2);
        const auto originalGeneration = app.waveColorGeneration;
        press(app.grayBackdropRect);
        draw();
        const auto gray = ImGui::ColorConvertU32ToFloat4(app.materialColor(.2));
        require(app.grayBackdrop && gray.x == gray.y && gray.y == gray.z &&
                    app.waveColorGeneration > originalGeneration && app.modelPalette == oldPalette,
                "Gray underlay did not invalidate display colors or changed the model palette");
        require(SeisWave::Ui::capture(folder / "layers.ppm", width, height), "Layer capture failed");
        press(app.grayBackdropRect);
        require(!app.grayBackdrop && app.materialColor(.2) == originalColor &&
                    app.simulation.parameters() == active && app.simulation.receivers().front().vz == records,
                "Gray underlay did not restore original color or mutated the session");
        note("PASS reversible gray material underlay and raw Vz isolation");
        io.AddKeyEvent(ImGuiKey_Escape, true);
        draw();
        io.AddKeyEvent(ImGuiKey_Escape, false);
        draw();
        require(ImGui::GetCurrentContext()->OpenPopupStack.empty(), "Layer popup did not close");
        press(app.diagnosticsButtonRect);
        const auto *checks = ImGui::FindWindowByName(app.panelTitle(true).c_str());
        if (checks) report << "Diagnostics active=" << checks->Active << " hidden=" << checks->Hidden
                           << " scroll=" << checks->Scroll.y << " max=" << checks->ScrollMax.y
                           << " jump=" << app.jumpToDiagnostics << " revision=" << app.section.revision
                           << "/" << app.geometryRevision << std::endl;
        require(SeisWave::Ui::capture(folder / "diagnostics.ppm", width, height), "Diagnostics capture failed");
        require(checks && checks->Active && !checks->Hidden && checks->Scroll.y > 0 &&
                    !app.jumpToDiagnostics && app.section.revision == app.geometryRevision,
                "Diagnostics shortcut failed to reveal the active SEG-Y profile");
        app.focusParameters = true;
        draw();
        draw();
        require(fieldsWindow()->Active, "Did not return to model controls");
        require(app.simulation.parameters() == active && app.simulation.receivers().front().vz == records,
                "View shortcuts modified parameters or samples");
        note("PASS: independent category scroll, layer popup, diagnostics jump and active profile");
        // Exercise the actual pick button and plot click without rebuilding or changing active
        // records.
        glfwSetWindowSize(runtime.window(), 1600, 1000);
        SeisWave::Ui::setInterfaceFontSize(20);
        app.category = 1;
        app.staged.frequency += .25; // Physics edit alone must not block the unchanged geometry.
        draw();
        draw();
        const auto clickAt = [&](ImVec2 at) {
            io.AddMousePosEvent(at.x, at.y);
            io.AddMouseButtonEvent(0, true);
            draw();
            io.AddMouseButtonEvent(0, false);
            draw();
        };
        require(!app.recordHeightConstrained &&
                    std::abs(app.lastRecordRatio - app.recordPreferredRatio) < .025f,
                "Temporary small-window minimum overwrote the preferred record split");
        clickAt(app.sourcePickRect.GetCenter());
        require(app.sourcePickMode, "Source pick button did not arm selection");
        const auto node =
            app.simulation.grid().coordinates[app.simulation.grid().modelIndex(28, 25)];
        const auto limits = app.wavePlotLimits;
        const auto rect = app.wavePlotRect;
        const ImVec2 target{
            rect.Min.x +
                float((node[0] - limits.X.Min) / (limits.X.Max - limits.X.Min)) * rect.GetWidth(),
            rect.Min.y +
                float((node[1] - limits.Y.Min) / (limits.Y.Max - limits.Y.Min)) * rect.GetHeight()};
        clickAt(target);
        if (app.sourcePickMode || app.staged.sourceX != 28 || app.staged.sourceZ != 25 ||
            !app.pendingSourceMarker) {
            glfwGetFramebufferSize(runtime.window(), &width, &height);
            SeisWave::Ui::capture(folder / "source-pick-failure.ppm", width, height);
            throw std::runtime_error(
                "Plot pick failed: node=" + std::to_string(app.staged.sourceX) + "," +
                std::to_string(app.staged.sourceZ) +
                " armed=" + std::to_string(app.sourcePickMode) +
                " pending=" + std::to_string(app.pendingSourceMarker) + " geometry=" +
                std::to_string(app.sourceGeometryReady()) + " target=" + std::to_string(target.x) +
                "," + std::to_string(target.y) + " error=" + app.error);
        }
        require(app.simulation.parameters() == active &&
                    app.simulation.receivers().front().vz == records,
                "Picking a pending source modified active solver data");
        app.dispatch(WorkbenchAction::UndoEdits);
        app.staged.spacing += .1;
        require(!app.sourceGeometryReady() && !app.placeSourceAt({node[0], node[1]}),
                "Pending grid changes allowed picking on obsolete geometry");
        app.dispatch(WorkbenchAction::UndoEdits);
        require(!app.pendingSourceMarker || !app.dirty(), "Undo left a pending source change");
        // A malformed display sample must never reach float-to-palette-index conversion.
        const auto validFrame = app.frame;
        const auto rawBeforeGuard = app.simulation.snapshot();
        app.frame[app.simulation.grid().modelOffsetX] = std::numeric_limits<float>::quiet_NaN();
        app.peakRevision = 0;
        app.running = true;
        draw();
        require(app.nonfiniteWaveSamples == 1 && !app.running && !app.error.empty(),
                "Nonfinite display sample was not guarded");
        const auto failures = app.feedback.entries().size();
        draw();
        require(app.feedback.entries().size() == failures,
                "Same invalid display frame flooded the operation log");
        app.frame = validFrame;
        app.peakRevision = 0;
        app.error.clear();
        draw();
        require(app.nonfiniteWaveSamples == 0 &&
                    app.simulation.snapshot().fields == rawBeforeGuard.fields,
                "Display guard changed the raw solver fields");
        const auto recordBeforeLog = app.simulation.receivers().front().vz;
        app.showOperationLog = true;
        draw();
        draw();
        require(!app.feedback.entries().empty(), "Operation history is empty");
        const auto copiedLog = app.feedback.text();
        require(copiedLog.find("ERROR") != std::string::npos,
                "Operation history lost the earlier failure");
        app.feedback.clear();
        require(app.simulation.receivers().front().vz == recordBeforeLog &&
                    app.feedback.entries().empty(),
                "Clearing operation history cleared numerical records");
        app.showOperationLog = false;
        app.gain = std::numeric_limits<float>::quiet_NaN();
        app.absorberOpacity = std::numeric_limits<float>::infinity();
        draw();
        require(app.gain == 10 && std::isfinite(app.absorberOpacity) &&
                    std::isfinite(app.displayedWaveRange),
                "Invalid display gain or opacity reached palette conversion");
        // Actual mouse-wheel zoom must draw visible cells, retaining raw data and
        // the requested sampling lattice instead of walking the whole model.
        app.autoWaveRenderStride = false;
        app.requestedWaveStrideX = app.requestedWaveStrideZ = 1;
        app.fit = true;
        draw();
        draw();
        const int fullCells = app.renderedTargetCells;
        require(fullCells == (active.nx - 1) * (active.nz - 1),
                "Full-model viewport omitted target cells");
        const auto wavePixels = [&] {
            int fw{}, fh{};
            glfwGetFramebufferSize(runtime.window(), &fw, &fh);
            const auto *vp = ImGui::GetMainViewport();
            const float sx = fw / vp->Size.x, sy = fh / vp->Size.y;
            const auto r = app.wavePlotRect;
            const int px = std::max(0, int((r.Min.x - vp->Pos.x) * sx) + 2);
            const int py = std::max(0, fh - int(std::ceil((r.Max.y - vp->Pos.y) * sy)) + 2);
            const int w = std::min(fw - px, std::max(1, int(r.GetWidth() * sx) - 4));
            const int h = std::min(fh - py, std::max(1, int(r.GetHeight() * sy) - 4));
            std::vector<unsigned char> pixels(std::size_t(w) * h * 3);
            GLint buffer{}, alignment{};
            glGetIntegerv(GL_READ_BUFFER, &buffer);
            glGetIntegerv(GL_PACK_ALIGNMENT, &alignment);
            glFinish();
            glReadBuffer(GL_FRONT);
            glPixelStorei(GL_PACK_ALIGNMENT, 1);
            glReadPixels(px, py, w, h, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
            glReadBuffer(buffer);
            glPixelStorei(GL_PACK_ALIGNMENT, alignment);
            return pixels;
        };
        const auto baseVisual = *app.waveColorStyle;
        app.verifyCachedColors = true;
        const auto restoreVisual = [&] {
            app.gain = baseVisual.gain;
            app.absorberOpacity = baseVisual.opacity;
            app.component = baseVisual.component;
            app.modelComponent = baseVisual.modelComponent;
            app.wavePalette = baseVisual.wavePalette;
            app.modelPalette = baseVisual.modelPalette;
            app.showModel = baseVisual.model;
            app.showWave = baseVisual.wave;
            app.sponge = baseVisual.absorber;
        };
        for (int variant = 0; variant < 8; ++variant) {
            restoreVisual();
            if (variant == 1)
                app.gain = 17;
            if (variant == 2) {
                app.wavePalette = 3;
                app.modelPalette = 2;
            }
            if (variant == 3)
                app.modelComponent = 2;
            if (variant == 4)
                app.component = 1;
            if (variant == 5)
                app.showModel = false;
            if (variant == 6)
                app.showWave = false;
            if (variant == 7) {
                app.sponge = true;
                app.absorberOpacity = .3f;
            }
            app.cacheWaveColors = true;
            app.fit = true;
            draw();
            draw();
            draw();
            const auto recolors = app.waveColors[0].evaluations();
            draw();
            draw();
            require(app.waveColors[0].evaluations() == recolors,
                    "Paused UI repeated vertex color evaluation");
            require(app.cacheReferenceMismatches == 0,
                    "Cached vertex colors differ from direct evaluation");
            const auto cachedPixels = wavePixels();
            const auto cachedLimits = app.wavePlotLimits;
            const auto cachedGeneration = app.waveColorGeneration;
            app.cacheWaveColors = false;
            draw();
            draw();
            const auto directPixels = wavePixels();
            // Vertex colors are checked exactly above. Front-buffer rasterization
            // may differ by one 8-bit quantization level in a few edge channels.
            std::size_t changedChannels = 0;
            int maxChannelError = 0;
            if (directPixels.size() == cachedPixels.size())
                for (std::size_t n = 0; n < directPixels.size(); ++n) {
                    const int delta = std::abs(int(directPixels[n]) - int(cachedPixels[n]));
                    changedChannels += delta != 0;
                    maxChannelError = std::max(maxChannelError, delta);
                }
            if (directPixels.size() != cachedPixels.size() || maxChannelError > 1 ||
                changedChannels > 16) {
                int w{}, h{};
                glfwGetFramebufferSize(runtime.window(), &w, &h);
                SeisWave::Ui::capture(folder / "color-direct.ppm", w, h);
                std::size_t different = 0;
                if (directPixels.size() == cachedPixels.size())
                    for (std::size_t n = 0; n < directPixels.size(); ++n)
                        different += directPixels[n] != cachedPixels[n];
                throw std::runtime_error("Color variant " + std::to_string(variant) +
                                         " mismatch bytes=" + std::to_string(different) +
                                         " size=" + std::to_string(cachedPixels.size()) + "," +
                                         std::to_string(directPixels.size()) +
                                         " generation=" + std::to_string(cachedGeneration) + "," +
                                         std::to_string(app.waveColorGeneration) +
                                         " limits=" + std::to_string(cachedLimits.X.Min) + "," +
                                         std::to_string(cachedLimits.X.Max) + " / " +
                                         std::to_string(cachedLimits.Y.Min) + "," +
                                         std::to_string(cachedLimits.Y.Max) + " -> " +
                                         std::to_string(app.wavePlotLimits.X.Min) + "," +
                                         std::to_string(app.wavePlotLimits.X.Max) + " / " +
                                         std::to_string(app.wavePlotLimits.Y.Min) + "," +
                                         std::to_string(app.wavePlotLimits.Y.Max));
            }
        }
        require(app.cacheReferenceChecks > 0 && app.cacheReferenceMismatches == 0,
                "Vertex color reference diagnostics did not run");
        app.verifyCachedColors = false;
        restoreVisual();
        app.cacheWaveColors = true;
        app.fit = true;
        draw();
        draw();
        note("PASS color cache: exact vertex colors, paused reuse and raster-equivalent pixels "
             "across gain, palettes, property, component, model/wave visibility and external "
             "absorber tint");
        io.AddMousePosEvent(app.wavePlotRect.GetCenter().x, app.wavePlotRect.GetCenter().y);
        draw();
        for (int tick = 0; tick < 12; ++tick) {
            io.AddMouseWheelEvent(0, 1);
            draw();
        }
        draw();
        require(
            app.renderedTargetCells > 0 && app.renderedTargetCells < fullCells * .6 &&
                app.renderStrideX == 1 && app.renderStrideZ == 1 &&
                app.simulation.receivers().front().vz == recordBeforeLog &&
                app.simulation.snapshot().fields == rawBeforeGuard.fields,
            std::string("Viewport zoom did not cull cells or changed physical/sampling data: ") +
                std::to_string(fullCells) + " -> " + std::to_string(app.renderedTargetCells) +
                " range=" + std::to_string(app.wavePlotLimits.X.Min) + "," +
                std::to_string(app.wavePlotLimits.X.Max) + " / " +
                std::to_string(app.wavePlotLimits.Y.Min) + "," +
                std::to_string(app.wavePlotLimits.Y.Max));
        note((std::string("PASS actual viewport culling: ") + std::to_string(fullCells) + " -> " +
              std::to_string(app.renderedTargetCells) +
              " cells, unchanged physical fields/traces and display strides")
                 .c_str());
        app.autoWaveRenderStride = true;
        app.fit = true;
        app.normalGridPreview = true;
        draw();
        draw();
        const auto previewBuilds = app.normalGridCache.builds();
        for (int repaint = 0; repaint < 5; ++repaint)
            draw();
        require(app.normalGridCache.builds() == previewBuilds && app.previewGridCells > 0,
                "Unchanged preview UI rebuilt its geometry on every repaint");
        app.previewGridDensity = (app.previewGridDensity + 1) % 3;
        draw();
        require(app.normalGridCache.builds() == previewBuilds + 1 &&
                    app.simulation.receivers().front().vz == recordBeforeLog,
                "Preview UI failed to update density or modified raw records");
        app.normalGridPreview = false;
        app.selectMaterialSource(false);
        require(app.staged == builtin && app.externalModelDraft.has_value(),
                "Internal model draft was not restored");
        note("PASS: kg/m3 source units / independent imported draft / failed rebuild retains "
             "records & timing / undo / Ctrl-Alt-Super guards / 5 registered categories / 6 "
             "locale-theme-font-size layouts");
    }
    {
        Workbench restored(false, true);
        require(!restored.staged.useImportedMaterial && restored.externalModelDraft.has_value(),
                "Navigation lost external model draft");
        restored.selectMaterialSource(true);
        require(restored.staged.useImportedMaterial && restored.importedModelDx == 2 &&
                    restored.importedModelDz == 2 && !restored.importedDensityGcc &&
                    restored.staged.density == 2000 && restored.internalModelDraft == builtin,
                "Navigation lost source options / density units / internal draft");
        require(restored.importMaterialModel() && restored.staged.density == 2000,
                "Navigation/reimport doubled density");
        const auto linked = folder / std::filesystem::path(u8"外部模型.vts");
        setPath(restored.modelSavePath, linked);
        require(restored.apply() && restored.saveActiveModel(), restored.error);
        const auto vpPath = std::string(restored.vpModelPath.data());
        restored.selectMaterialSource(false);
        restored.staged.frequency *= 1.1;
        const auto internal = restored.staged;
        restored.importedDensityGcc = true;
        restored.importedModelDx = 5;
        restored.vpModelPath[0] = 0;
        setPath(restored.modelPath, linked);
        require(restored.loadModel() && restored.simulation.step() == 0 && restored.staged.useImportedMaterial &&
                    restored.importedModelDx == 2 && !restored.importedDensityGcc && restored.staged.density == 2000 &&
                    std::string(restored.vpModelPath.data()) == vpPath,
                "External VTS lost paths, spacing or units: " + restored.error);
        restored.selectMaterialSource(false);
        require(restored.staged == internal, "Opening an external VTS discarded the internal draft");
        note("PASS: external SEG-Y VTS reload and internal draft switching");
        note("PASS: elastic module navigation restores internal/external source drafts, source "
             "paths, spacing, density units and reimport semantics");
    }
    SeisWave::Ui::TerrainEditorState2D originalTerrain;
    {
        Workbench preset(false, true);
        preset.selectMaterialSource(false);
        preset.staged.nx = preset.staged.nz = 81;
        preset.staged.spacing = 2;
        require(preset.chooseTerrainPreset(0), preset.error);
        originalTerrain = preset.modelEditor.terrainState();
        setPath(preset.vpModelPath, vpFile);
        setPath(preset.vsModelPath, vsFile);
        setPath(preset.densityModelPath, rhoFile);
        preset.importedModelDx = preset.importedModelDz = 2;
        preset.importedDensityGcc = false;
        require(preset.importMaterialModel(), preset.error);
        preset.selectMaterialSource(false);
        require(preset.terrainPreset == originalTerrain.preset &&
                    preset.terrainPresetSource == originalTerrain.source,
                "External/internal switch lost the terrain preset identity or source samples");
        preset.staged.nx += 11;
        require(preset.syncTerrainPreset() && preset.staged.surfaceSamples.back()[0] ==
                                                  (preset.staged.nx - 1) * preset.staged.spacing,
                "Restored internal preset no longer followed grid width edits");
    }
    {
        Workbench preset(false, true);
        require(preset.terrainPreset == originalTerrain.preset &&
                    preset.terrainPresetSource == originalTerrain.source,
                "Module navigation lost terrain preset editing metadata");
        preset.staged.nx += 10;
        require(preset.syncTerrainPreset() && preset.staged.surfaceSamples.back()[0] ==
                                                  (preset.staged.nx - 1) * preset.staged.spacing,
                "Reopened terrain preset did not resample to the new width");
        note("PASS: internal terrain preset identity, original samples and resize linkage survive "
             "external-model switches and module navigation");
    }
    {
        Workbench viscoelastic(true, true);
        const auto before = viscoelastic.staged;
        require(!viscoelastic.externalMaterialSupported() && !viscoelastic.importMaterialModel() &&
                    viscoelastic.staged == before,
                "Unsupported external Q import changed the viscoelastic workspace");
        note("PASS: unsupported external-Q model import is gated without changing the viscoelastic "
             "draft");
    }
    return 0;
}
