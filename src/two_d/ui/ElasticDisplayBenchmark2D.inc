// A diagnostic entry point, without a product-menu entry or persisted preferences.
int benchmarkElasticDisplay2D() {
    SeisWave::Ui::AppRuntime runtime;
    std::string error;
    if (!runtime.open("Elastic display CPU-stage benchmark", true, error))
        throw std::runtime_error(error);
    glfwSetWindowSize(runtime.window(), 1600, 1000);
    SeisWave::Ui::setInterfaceFontSize(20);
    SeisWave::Ui::setParameterDisplayMode(2, 0);
    const auto file = SeisWave::Ui::outputRoot() / "validation/elastic-display-performance.csv";
    std::filesystem::create_directories(file.parent_path());
    std::ofstream csv(file);
    csv << "nx,nz,view_stride_x,view_stride_z,cells,mode,samples,median_cpu_wave_window_ms,vertex_"
           "color_evaluations\n";
    for (bool large : {false, true}) {
        Workbench app;
        app.staged.nx = large ? 1200 : 500;
        app.staged.nz = large ? 600 : 200;
        app.staged.precision = Precision::Float32;
        app.staged.duration = .01;
        app.staged.maxSteps = 2;
        app.selectedBackend = 0;
        app.settings.cpuThreads = 1;
        fitAcquisition(app.staged);
        if (!app.apply() || !app.simulation.advance(2, error))
            throw std::runtime_error(app.error + error);
        app.autoWaveRenderStride = large;
        app.requestedWaveStrideX = app.requestedWaveStrideZ = 1;
        ImGui::GetIO().AddMousePosEvent(-100, -100);
        const auto draw = [&] {
            runtime.begin();
            app.toolbar();
            app.controls();
            app.activeParameters();
            const auto start = std::chrono::steady_clock::now();
            app.wavefield();
            const double ms =
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start)
                    .count();
            app.records();
            runtime.present();
            if (ImGui::GetCurrentContext()->ErrorCountCurrentFrame)
                throw std::runtime_error("Benchmark UI scope error");
            return ms;
        };
        const auto evaluations = [&] {
            std::uint64_t count = 0;
            for (const auto &c : app.waveColors)
                count += c.evaluations();
            return count;
        };
        for (int warm = 0; warm < 5; ++warm)
            draw();
        for (int mode = 0; mode < 3; ++mode) {
            app.cacheWaveColors = mode != 0;
            for (int warm = 0; warm < 5; ++warm) {
                if (mode == 2)
                    app.waveColorStyle.reset();
                draw();
            }
            const auto before = evaluations();
            std::vector<double> times;
            for (int sample = 0; sample < 31; ++sample) {
                if (mode == 2)
                    app.waveColorStyle.reset();
                times.push_back(draw());
            }
            std::sort(times.begin(), times.end());
            const auto colors = mode ? evaluations() - before
                                     : std::uint64_t(4) *
                                           (app.renderedTargetCells + app.renderedAbsorberCells) *
                                           times.size();
            const char *name = mode == 0   ? "direct_cells"
                               : mode == 1 ? "cached_paused"
                                           : "recolor_each_draw";
            csv << app.staged.nx << ',' << app.staged.nz << ',' << app.renderStrideX << ','
                << app.renderStrideZ << ',' << app.renderedTargetCells << ',' << name << ','
                << times.size() << ',' << times[times.size() / 2] << ',' << colors << '\n';
            std::cout << app.staged.nx << 'x' << app.staged.nz << ' ' << name << ": "
                      << times[times.size() / 2]
                      << " ms CPU wave-window stage; color evaluations=" << colors << '\n';
        }
    }
    std::cout << "CPU display-stage timings only: excludes simulation and GPU presentation. "
                 "recolor_each_draw invalidates display colors over a fixed physical frame.\n";
    return csv.good() ? 0 : 1;
}
