    // Parameter view providers. Included inside Workbench; commands go through its controller entry
    // points.
    // Align short labels only if the value, units and step buttons remain readable.
    void fieldLabel(const char *caption, float minEditor) {
        const float available = ImGui::GetContentRegionAvail().x;
        const float column = std::floor(std::min(available * .45f, 10.f * ImGui::GetFontSize()));
        const float gap = ImGui::GetStyle().ItemInnerSpacing.x;
        if (ImGui::CalcTextSize(caption).x + gap <= column && available - column >= minEditor) {
            const float x = ImGui::GetCursorPosX();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(caption);
            ImGui::SameLine(x + column);
        } else {
            ImGui::TextWrapped("%s", caption);
        }
        ImGui::SetNextItemWidth(-1);
    }
    float numberEditorWidth() const {
        return ImGui::CalcTextSize("-00000.000").x + 2 * (ImGui::GetFrameHeight() +
            ImGui::GetStyle().FramePadding.x + ImGui::GetStyle().ItemInnerSpacing.x);
    }
    void inputField(const char *name, const char *chinese, double &value, double increment = 1,
                    const char *format = "%.3f") {
        fieldLabel(l(name, chinese), numberEditorWidth());
        const auto id = std::string("##") + name;
        double edited = value;
        if (ImGui::InputDouble(id.c_str(), &edited, increment, increment * 10, format)) {
            if (std::string_view(name) == "Spacing (m)")
                setComputeSpacing(edited);
            else
                value = edited;
        }
        if (std::string(name) == "Dominant frequency (Hz)")
            frequencyRect = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
        checkField(&value);
    }
    void integerField(const char *en, const char *zh, int &value, int step = 1, int fast = 100) {
        fieldLabel(l(en, zh), numberEditorWidth());
        const auto id = std::string("##int") + en;
        ImGui::InputInt(id.c_str(), &value, step, fast);
        checkField(&value);
    }
    void drawModelPanels() {
        materialSourceControls();
        materialImportControls();
        if (parameterGroup("Curved grid", "曲网格与尺寸", ImGuiTreeNodeFlags_DefaultOpen)) {

            fieldLabel(l("Preset (X × Z)", "预设（X × Z）"),
                       ImGui::CalcTextSize("4000 x 2000").x + ImGui::GetFrameHeight() + 24);
            int preset = -1;
            const int sizes[7][2]{{200, 200},   {400, 200},   {600, 300},  {1000, 1000},
                                  {2000, 1000}, {2000, 2000}, {4000, 2000}};
            for (int i = 0; i < 7; ++i)
                if (staged.nx == sizes[i][0] && staged.nz == sizes[i][1])
                    preset = i;
            const char *names[]{"200 x 200",   "400 x 200",   "600 x 300",  "1000 x 1000",
                                "2000 x 1000", "2000 x 2000", "4000 x 2000"};
            if (ImGui::BeginCombo("##2Dpreset",
                                  preset < 0 ? l("Custom", "自定义") : names[preset])) {
                for (int i = 0; i < 7; ++i)
                    if (ImGui::Selectable(names[i], preset == i)) {
                        staged.nx = sizes[i][0];
                        staged.nz = sizes[i][1];
                        fitAcquisition(staged);
                    }
                ImGui::EndCombo();
            }
            int dims[]{staged.nx, staged.nz};
            fieldLabel(l("Nodes X / Z", "物理节点 X / Z"), 2 * ImGui::CalcTextSize("16384").x + 48);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", l("8–16384 nodes per axis", "每轴允许 8–16384 个物理节点"));
            if (ImGui::InputInt2("##2Ddims", dims)) {
                staged.nx = dims[0];
                staged.nz = dims[1];
                if (staged.nx >= 8 && staged.nz >= 8 && staged.nx <= maxAxisNodes &&
                    staged.nz <= maxAxisNodes)
                    fitAcquisition(staged);
            }
            checkField(&staged.nx);
            inputField("Spacing (m)", "网格间距 (m)", staged.spacing, .5);
            ImGui::TextWrapped("%s: %.2f x %.2f m", l("Staged span", "待应用尺寸"),
                               (double(staged.nx) - 1) * staged.spacing,
                               (double(staged.nz) - 1) * staged.spacing);
            if (!staged.useImportedMaterial) terrainPresetControls();
            if (validPhysicalDimensions(staged)) {
                const auto domain = Detail::domainLayout(staged);
                ImGui::Text("%s %d x %d",
                            l("Computational nodes (incl. absorber)", "实际计算节点（含吸收带）"),
                            domain.nx, domain.nz);
                const auto kind = static_cast<BackendKind3D>(selectedBackend);
                const auto budget = Detail::memoryBudget(staged, kind);
                if (std::isfinite(budget.hostBytes) && std::isfinite(budget.deviceBytes)) {
                    constexpr double mib = 1024. * 1024.;
                    ImGui::TextWrapped("%s  %s  %.1f MiB RAM | %.1f MiB VRAM",
                        l("New session", "新会话"), kind == BackendKind3D::Cuda ? "CUDA" : "CPU",
                        budget.hostBytes / mib, budget.deviceBytes / mib);
                    if (ImGui::TreeNode(l("Rebuild memory estimate", "重建内存估算"))) {
                        const auto *active = simulation.initialized() ? &simulation.parameters() : nullptr;
                        const auto overlap = Detail::rebuildBudget(staged, kind, active,
                            active ? simulation.backend().kind : BackendKind3D::Cpu);
                        ImGui::TextWrapped("%s %.1f MiB", l("Draft material arrays", "草稿物性数组"),
                                           Detail::materialStorage(staged) / mib);
                        ImGui::TextWrapped("%s %.1f MiB RAM | %.1f MiB VRAM",
                            l("Combined budget", "合计预算"), overlap.hostBytes / mib, overlap.deviceBytes / mib);
                        ImGui::TextWrapped("%s", l("Includes current and new sessions. Shared SEG-Y arrays count once. "
                            "Excludes UI caches. VRAM is summed across devices.",
                            "计入生效会话与新会话，共用的 SEG-Y 数组只计一次。未计界面缓存，显存跨设备求和。"));
                        ImGui::TreePop();
                    }
                }
                else
                    ImGui::TextWrapped("%s", l("Memory estimate unavailable: correct time, "
                                               "receiver and attenuation inputs.",
                                               "内存预算暂不可用：请检查时间、接收数和衰减参数。"));
            } else
                ImGui::TextColored(functionColor3D(FunctionRole3D::Warning), "%s",
                                   l("Set 8..16384 nodes on each axis before estimating the grid.",
                                     "请将每轴节点数设为8..16384，再计算网格预算。"));
            ImGui::TextWrapped("%s",
                               l("Limits also depend on available RAM/VRAM; rebuilding keeps the "
                                 "old session until success.",
                                 "实际容量取决于可用内存/显存，重建成功前保留原会话。"));
            if (!staged.useImportedMaterial) {
                if (button("External elevation profile", "外部地表高程…", FunctionRole3D::Model,
                           {-1, 0}))
                    openTerrain = true;
                if (!staged.surfaceSamples.empty())
                    ImGui::Checkbox(l("Imported surface enabled", "启用外部高程"),
                                    &staged.importedSurface);
                ImGui::BeginDisabled(staged.importedSurface);
                inputField("Relief amplitude (m)", "地表起伏振幅（m）", staged.relief);
                inputField("Terrain wavelength (m)", "地形波长（m）", staged.wavelength, 10);
                ImGui::EndDisabled();
            }
            inputField("Flatten depth (0=auto)", "展平深度（0=自动）", staged.flattenDepth, 10);
            if (!staged.useImportedMaterial) {
                if (button("Flat", "平地", FunctionRole3D::Model)) {
                    staged.importedSurface = false;
                    staged.relief = 0;
                }
                ImGui::SameLine();
                if (button("Curved", "曲面", FunctionRole3D::Model)) {
                    staged.importedSurface = false;
                    staged.relief = 10;
                    staged.flattenDepth = 0;
                }
            }
        }
        if (!staged.useImportedMaterial && parameterGroup("Elastic material", "弹性介质", 0)) {
            ImGui::Checkbox(l("Layered material", "分层介质"), &staged.layered);
            if (!staged.layered) {
                inputField("Vp (m/s)", "Vp（m/s）", staged.vp, 100);
                inputField("Vs (m/s)", "Vs（m/s）", staged.vs, 100);
                inputField("Density (kg/m3)", "密度（kg/m³）", staged.density, 50);
                if (button("Material presets / layers", "介质预设与层表…", FunctionRole3D::Model,
                           {-1, 0}))
                    openLayers = true;
            } else {
                ImGui::TextWrapped(
                    "%s", l("Layers follow computational depth; final layer fills the remainder.",
                            "地层按计算深度对齐；末层填充剩余深度。"));
                double vs = 1e100;
                for (const auto &v : staged.layers)
                    vs = std::min(vs, v.vs);
                ImGui::Text("%zu %s | Vs min %.0f m/s", staged.layers.size(), l("layers", "层"),
                            vs);
                if (button("Edit layers / presets", "编辑层表与预设…", FunctionRole3D::Model,
                           {-1, 0}))
                    openLayers = true;
                layerEditRect = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
            }
        }
        if (!staged.useImportedMaterial) attenuationControls();
        modelFiles();
    }
    void drawSurveyPanels() {
        if (button("Uniform surface receivers", "地表均匀布设", FunctionRole3D::Model, {-1, 0})) {
            const int margin =
                validPhysicalDimensions(staged) && staged.absorbing && !staged.externalAbsorption
                    ? Detail::domainLayout(staged).widthX
                    : 0;
            if (!staged.autoSurfaceReceivers)
                staged.receiverTargetCount = staged.receiverCount;
            staged.autoSurfaceReceivers = true;
            if (synchronizeSurfaceReceivers(staged, false, 1024, margin))
                status = l("Surface receiver line staged; count adjusted for uniform node spacing. "
                           "Reset / apply.",
                           "地表均匀检波器已设置；道数按整数节点间距就近调整，重置并应用后生效。");
            else
                error = l("Set valid model dimensions first.", "请先设置有效的模型尺寸。");
        }
        surfaceReceiverRect = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip(
                "%s",
                l("Uniform X spacing along the surface; uses current count as a target. Internal "
                  "absorbers are excluded. Does not change the source.",
                  "按当前道数沿X等间距铺设，贴合地表；内部吸收模式自动避开侧吸收带，不改变震源。"));
        if (ImGui::Checkbox(l("Auto surface receivers", "自动沿地表均匀布设"),
                            &staged.autoSurfaceReceivers) &&
            staged.autoSurfaceReceivers)
            staged.receiverTargetCount = staged.receiverCount;
        autoReceiverRect = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
        syncSurfaceReceivers();
        if (staged.autoSurfaceReceivers) {
            integerField("Requested count (max 1024)", "期望道数（最多1024）",
                         staged.receiverTargetCount);
            ImGui::Text("%s %d", l("Actual receivers", "实际道数"), staged.receiverCount);
        }
        if (parameterGroup("Source / dominant frequency", "震源与激发主频",
                           ImGuiTreeNodeFlags_DefaultOpen)) {

            const bool canPick = sourceGeometryReady() && !running && !simulation.busy() &&
                                 !simulation.initializing();
            ImGui::BeginDisabled(!canPick);
            if (button(sourcePickMode ? "Cancel source picking" : "Pick source in model",
                       sourcePickMode ? "取消震源定位" : "在模型中定位震源", FunctionRole3D::Model,
                       {-1, 0}))
                sourcePickMode = !sourcePickMode;
            sourcePickRect = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
            if (!canPick && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("%s",
                                  l("Pause and apply geometry changes before selecting a source.",
                                    "请先暂停并应用几何修改，再进行震源定位。"));
            ImGui::EndDisabled();
            if (sourcePickMode)
                ImGui::TextWrapped("%s", l("Click inside the solid model. An outline marks the "
                                           "pending source; Esc cancels.",
                                           "在固体模型内单击，空心标记表示待应用震源；Esc 取消。"));
            ImGui::TextUnformatted(
                l("Source index X / Z (-1 centers X)", "震源索引 X / Z（X=-1 居中）"));
            int source[]{staged.sourceX, staged.sourceZ};
            ImGui::SetNextItemWidth(-1);
            if (ImGui::InputInt2("##source2D", source)) {
                staged.sourceX = source[0];
                staged.sourceZ = source[1];
            }
            checkField(&staged.sourceX);
            inputField("Dominant frequency (Hz)", "激发主频（Hz）", staged.frequency);
            if (SeisWave::Ui::sourceControls(staged.source, staged.forcePerLength,
                                             staged.momentPerLength, true, &sourceKindRect,
                                             &sourceMomentRect))
                fitAcquisition(staged);
        }
        if (parameterGroup("Receiver line", "接收测线", 0)) {
            ImGui::BeginDisabled(staged.autoSurfaceReceivers);
            integerField("Start X", "起点 X", staged.receiverStart);
            integerField("Count (max 1024)", "接收数（最多 1024）", staged.receiverCount);
            integerField("Index stride", "节点间隔", staged.receiverStride);
            integerField("Depth index", "深度索引", staged.receiverDepth);
            ImGui::EndDisabled();
            if (button("Fit source / receivers", "适配震源/接收位置", FunctionRole3D::Model,
                       {-1, 0}))
                fitAcquisition(staged);
            samplingControls();
            ImGui::TextWrapped("%s",
                               l("Vx and Vz share the same output axis; time zero is included.",
                                 "Vx、Vz 共用输出时间轴，记录包含零时刻。"));
        }
    }
    void drawRunPanels() {
        const bool computeOpen =
            parameterGroup("Compute backend", "计算核心", ImGuiTreeNodeFlags_DefaultOpen);
        computeGroupRect = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
        if (computeOpen) {
            const char *precisionChoices[]{
                l("FP64 (validation / default)", "FP64（验证／默认）"),
                l("FP32 (fields and model)", "FP32（波场与模型单精度）")};
            ImGui::TextUnformatted(l("Calculation precision", "计算精度"));
            ImGui::SetNextItemWidth(-1);
            const bool precisionOpen = ImGui::BeginCombo(
                "##2Dprecision", precisionChoices[static_cast<int>(staged.precision)]);
            precisionRect = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
            if (precisionOpen) {
                for (int option = 0; option < 2; ++option) {
                    if (ImGui::Selectable(precisionChoices[option],
                                          static_cast<int>(staged.precision) == option))
                        staged.precision = static_cast<Precision>(option);
                    precisionChoiceRects[option] = {ImGui::GetItemRectMin(),
                                                    ImGui::GetItemRectMax()};
                }
                ImGui::EndCombo();
            }
            ImGui::TextDisabled("%s",
                                l("Precision changes apply on rebuild.", "精度修改在重建后生效。"));
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip(
                    "%s", l("Precision applies to fields, model coefficients and boundary "
                            "memories. Changing it rebuilds from t=0.",
                            "精度同时作用于波场、模型系数及边界记忆；修改后从零时刻重建。"));
            ImGui::TextUnformatted(l("Compute backend", "计算后端"));
            ImGui::SetNextItemWidth(-1);
            const auto availability = Seis3D::Curvilinear::selectCudaDevice3D(inventory);
            if (ImGui::BeginCombo("##2Dbackend", selectedBackend ? "CUDA" : "CPU / OpenMP")) {
                if (ImGui::Selectable("CPU / OpenMP", selectedBackend == 0))
                    selectedBackend = 0;
                ImGui::BeginDisabled(!availability.available);
                if (ImGui::Selectable("CUDA", selectedBackend == 1))
                    selectedBackend = 1;
                ImGui::EndDisabled();
                ImGui::EndCombo();
            }
        }
        if (parameterGroup("Device / workers (advanced)", "设备与线程（高级）", 0)) {
            const auto selected =
                Seis3D::Curvilinear::selectCudaDevice3D(inventory, settings.cudaDevice);
            ImGui::SetNextItemWidth(-1);
            ImGui::TextUnformatted(l("CUDA device", "CUDA 设备"));
            ImGui::BeginDisabled(selectedBackend == 0);
            if (ImGui::BeginCombo("##2Ddevice",
                                  settings.cudaDevice < 0
                                      ? l("Auto (largest usable VRAM)", "自动（可用总显存最大）")
                                      : selected.description.c_str())) {
                if (ImGui::Selectable(l("Auto", "自动"), settings.cudaDevice < 0))
                    settings.cudaDevice = -1;
                for (const auto &device : inventory.devices) {
                    ImGui::BeginDisabled(!device.available);
                    const auto name = "GPU " + std::to_string(device.index) + " | " + device.name;
                    if (ImGui::Selectable(name.c_str(), settings.cudaDevice == device.index))
                        settings.cudaDevice = device.index;
                    ImGui::EndDisabled();
                }
                ImGui::EndCombo();
            }
            if (selectedBackend == 0 && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("%s", l("CUDA device selection applies only to the GPU backend.",
                                          "CUDA 设备选择仅用于 GPU 后端。"));
            ImGui::EndDisabled();
            if (button("Refresh devices", "重新检测显卡", FunctionRole3D::Model))
                inventory = Seis3D::Curvilinear::queryCudaDevices3D();
            ImGui::TextWrapped("%s", selectedBackend
                                         ? selected.description.c_str()
                                         : l("CPU / OpenMP selected", "已选择 CPU / OpenMP"));
            integerField("CPU workers (0=auto)", "CPU 线程（0=自动）", settings.cpuThreads);
        }
        if (parameterGroup("Time / absorption", "时间与吸收层", ImGuiTreeNodeFlags_DefaultOpen)) {
            inputField("Duration (s)", "模拟时长（s）", staged.duration, .1);
            int absorption = staged.absorbing ? (staged.absorber == Absorber::CfsPml ? 2 : 1) : 0;
            ImGui::TextUnformatted(l("Absorbing boundary", "吸收边界"));
            ImGui::SetNextItemWidth(-1);
            const char *choices[]{l("Off", "关闭"), l("Sponge (legacy)", "海绵（原有）"),
                                  "CFS-PML (ADE)"};
            const bool opened = ImGui::BeginCombo("##2Dabsorption", choices[absorption]);
            absorptionRect = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
            if (opened) {
                for (int option = 0; option < 3; ++option) {
                    if (ImGui::Selectable(choices[option], absorption == option)) {
                        staged.absorbing = option != 0;
                        if (option)
                            staged.absorber = option == 2 ? Absorber::CfsPml : Absorber::Sponge;
                    }
                    absorptionChoiceRects[option] = {ImGui::GetItemRectMin(),
                                                     ImGui::GetItemRectMax()};
                }
                ImGui::EndCombo();
            }
            ImGui::Checkbox(
                l("Extend absorbing strips outside model", "吸收带向模型外扩展（推荐）"),
                &staged.externalAbsorption);
            externalAbsorptionRect = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip(
                    "%s",
                    l("Adds left/right and bottom strips. Target model, terrain and acquisition "
                      "coordinates stay unchanged. Costs additional RAM/VRAM; rebuild required.",
                      "左右、底部额外增加吸收网格；目标模型、地形及采集坐标不变。会增加内存/"
                      "显存，重建后生效。"));
            if (validPhysicalDimensions(staged)) {
                const auto domain = Detail::domainLayout(staged);
                ImGui::TextWrapped("%s %d x %d | %s %d x %d", l("Target model", "目标模型"),
                                   staged.nx, staged.nz, l("Actual computation", "实际计算"),
                                   domain.nx, domain.nz);
                if (staged.receiverCount > 0 && staged.receiverCount <= 1024 &&
                    staged.receiverStride > 0 && staged.sourceX >= -1 &&
                    staged.sourceX < staged.nx && staged.sourceZ >= 0 &&
                    staged.sourceZ < staged.nz && Detail::acquisitionInAbsorber(staged)) {
                    ImGui::PushStyleColor(ImGuiCol_Text, functionColor3D(FunctionRole3D::Warning));
                    ImGui::TextWrapped("%s",
                                       l("Source support / receivers enter the absorber. Enable "
                                         "external strips or adjust acquisition.",
                                         "震源支撑或检波器进入吸收区：建议启用外扩或调整布设。"));
                    ImGui::PopStyleColor();
                }
            }
            integerField("X sponge cells", "X 方向吸收格数", staged.spongeX);
            integerField("Bottom sponge cells", "底部吸收格数", staged.spongeZ);
            ImGui::TextDisabled("%s: 1..%d", l("Input cells", "可输入格数"), maxSpongeCells);
            ImGui::TextWrapped(
                "%s: X %.3f m / Z %.3f m (%s)", l("Effective sponge width", "实际吸收宽度"),
                std::clamp(staged.spongeX, 1, std::max(1, staged.nx / 3)) * staged.spacing,
                std::clamp(staged.spongeZ, 1, std::max(1, staged.nz / 3)) * staged.spacing,
                l("each axis <= nodes / 3; applied after rebuild",
                  "每方向不超过节点数1/3，重建后生效"));
            if (staged.absorber == Absorber::Sponge)
                inputField("Sponge strength", "海绵强度", staged.spongeStrength, .1);
            else {
                inputField("Target R (1e-8..0.1)", "PML目标R（1e-8..0.1）",
                           staged.cpml.targetReflection, 0, "%.3e");
                inputField("Kappa max (1..20)", "PML κ最大值（1..20）", staged.cpml.kappaMax, .5);
                inputField("PML reference Hz (0=source)", "PML参考频率Hz（0=随震源）",
                           staged.cpml.frequency, 1);
                ImGui::TextWrapped(
                    "%s",
                    l("Target R specifies the profile, not a measured reflection guarantee. Top "
                      "remains traction-free; changes require rebuild.",
                      "目标R仅用于生成轮廓，不是实测反射率保证。顶面保持自由表面，修改后需重建。"));
            }

            if (locating && (draftIssue.field == &staged.cfl || draftIssue.field == &staged.maxSteps))
                ImGui::SetNextItemOpen(true);
            if (ImGui::TreeNode(l("Advanced time step###ElasticTimeStepAdvanced",
                                  "高级时间步设置###ElasticTimeStepAdvanced"))) {
                integerField("Maximum steps (0=duration)", "最大步数（0=按时长）", staged.maxSteps,
                             100, 1000);
                ImGui::TextDisabled("%s: %d", l("2D accepted-step limit", "二维单次推进上限"),
                                    maxTimeSteps);
                inputField("DRP CFL (0.02..0.8)", "DRP CFL（0.02..0.8）", staged.cfl, .02);
                ImGui::TreePop();
            }
        }
    }
    void strideFields(const char *id, int &x, int &z) {
        ImGui::PushID(id);
        ImGui::TextUnformatted(l("Stride X / Z (1–256)", "步长 X / Z（1–256）"));
        const float half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) / 2;
        ImGui::SetNextItemWidth(half);
        ImGui::InputInt("##X", &x, 0, 0);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-1);
        ImGui::InputInt("##Z", &z, 0, 0);
        x = std::clamp(x, 1, 256);
        z = std::clamp(z, 1, 256);
        ImGui::PopID();
    }
    void waveLayerControls() {
        const char *components[]{"Vz", "Vx", "|V|", l("Pressure (Pa)", "压力（Pa）")};
        ImGui::SetNextItemWidth(-1);
        ImGui::Combo("##2Dcomponent", &component, components, 4);
        ImGui::Checkbox(l("Wavefield", "波场图层"), &showWave);
        ImGui::Checkbox(l("Material model", "介质图层"), &showModel);
        ImGui::BeginDisabled(!showModel);
        ImGui::Checkbox(l("Gray underlay", "灰度底图"), &grayBackdrop);
        grayBackdropRect = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_DelayNormal))
            ImGui::SetTooltip("%s", !showModel ? l("Enable the material layer first.", "请先开启介质图层。")
                : l("Gray material underlay for signed waves.\nTurn off to restore the material palette.",
                    "灰度底图便于识别波场正负振幅。\n关闭后恢复原模型配色。"));
        ImGui::EndDisabled();
        ImGui::Checkbox(l("Actual grid [G]", "真实节点网格 [G]"), &grid);
        ImGui::Checkbox(l("Fixed physical range", "固定物理色标"), &lockWaveScale);
        if (lockWaveScale) {
            ImGui::TextUnformatted(component == 3 ? l("Limit (Pa)", "振幅上限 (Pa)") : l("Limit (m/s)", "振幅上限 (m/s)"));
            double proposed = waveLimit();
            ImGui::SetNextItemWidth(-1);
            if (ImGui::InputDouble("##WaveLimit", &proposed, 0., 0., "%.6g", ImGuiInputTextFlags_EnterReturnsTrue)) {
                if (std::isfinite(proposed) && proposed > 0)
                    waveLimit() = proposed;
                else
                    feedback.post(SeisWave::Ui::FeedbackSeverity::Error, l("Range","色标"),
                                  l("Enter a finite positive value.", "上限必须是有限正数。"));
            }
            ImGui::TextWrapped(l("Enter to set · clipped %.3f%%", "回车确认 · 超限 %.3f%%"), clippedPercent);
            ImGui::BeginDisabled(!(framePeak > 1.e-25) || !std::isfinite(framePeak) ||
                                 !waveColorStyle || waveColorStyle->component != component);
            if (button("Use frame peak", "使用当前帧峰值", FunctionRole3D::Display))
                waveLimit() = framePeak;
            ImGui::EndDisabled();
            return;
        }
        fieldLabel(l("Gain", "显示增益"), 7 * ImGui::GetFontSize());
        ImGui::SliderFloat("##2DGain", &gain, 0.f, 100.f, "%.2fx",
                           ImGuiSliderFlags_AlwaysClamp);
    }
    void drawDisplayPanels() {
        if (parameterGroup("Layers / palettes", "图层与独立色标", ImGuiTreeNodeFlags_DefaultOpen)) {
            waveLayerControls();
            if (!lockWaveScale) {
                ImGui::Checkbox(l("Relative labels", "相对刻度"), &normalized);
                ImGui::TextWrapped("%s", l("Auto range changes with the frame peak.", "自动范围随本帧峰值变化。"));
            }
            runtimeOptionRects = SeisWave::Ui::runtimeDisplayOptions();
            if (ImGui::Checkbox(l("Absorber overlay [B]", "吸收区显示 [B]"), &sponge))
                fit = true;
            if (sponge) {
                ImGui::TextUnformatted(l("Boundary tint opacity", "边界着色不透明度"));
                ImGui::SetNextItemWidth(-1);
                ImGui::SliderFloat("##elasticAbsorberOpacity", &absorberOpacity, 0.f, .5f, "%.2f",
                                   ImGuiSliderFlags_AlwaysClamp);
            }
            ImGui::TextUnformatted(l("Wave palette [Q]", "波场色带 [Q]"));
            ImGui::SetNextItemWidth(-1);
            ImGui::Combo("##2DwavePalette", &wavePalette,
                         Seis3D::Curvilinear::RecordPalettes::wavePaletteNames);
            ImGui::BeginDisabled(grayBackdrop);
            ImGui::TextUnformatted(l("Model palette [E]", "模型配色 [E]"));
            ImGui::SetNextItemWidth(-1);
            ImGui::Combo("##2DmodelPalette", &modelPalette,
                         Seis3D::Curvilinear::RecordPalettes::wavePaletteNames);
            ImGui::EndDisabled();
            ImGui::TextUnformatted(l("Model property", "模型物性"));
            ImGui::SetNextItemWidth(-1);
            ImGui::Combo("##2DModelProperty", &modelComponent, "Vp\0Vs\0Density\0");
        }
        if (parameterGroup("Display sampling / grid lines", "显示采样与网格线", 0)) {
            ImGui::SeparatorText(l("Wave sampling", "波场绘制采样"));
            ImGui::Checkbox(l("Automatic sampling", "自动采样"), &autoWaveRenderStride);
            if (!autoWaveRenderStride)
                strideFields("waveStride", requestedWaveStrideX, requestedWaveStrideZ);
            ImGui::TextWrapped(l("Rendered stride X / Z   %d × %d", "当前绘制步长 X / Z   %d × %d"),
                               renderStrideX, renderStrideZ);
            ImGui::SeparatorText(l("Grid lines", "网格线密度"));
            strideFields("gridStride", requestedRenderStrideX, requestedRenderStrideZ);
            ImGui::TextWrapped("%s", l("These strides affect display only; calculation nodes and "
                                       "exported raw records are unchanged.",
                                       "这些步长仅影响显示，不改变计算节点和导出的原始记录。"));
        }
        if (parameterGroup("Surface normals / grid preview", "地表法向与网格预览", 0)) {
            if (ImGui::Checkbox(l("Free-surface normals", "自由表面法向箭头"), &showSurfaceNormals))
                fit = true;
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip(
                    "%s", l("Outward physical normal used by the traction-free boundary; not "
                            "ghost-point locations.",
                            "箭头指向介质外侧，表示零牵引边界的真实地表法向，并非镜像点位置。"));
            if (button("Preview normal-aligned grid", "预览近地表法向网格",
                       FunctionRole3D::Display)) {
                normalGridPreview = true;
                previewGridFit = true;
            }
        }
    }
    void drawExportPanels() {
        modelFiles();
        if (parameterGroup("SEG-Y import", "SEG-Y 导入", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::SetNextItemWidth(-1);
            ImGui::InputText("##2DimportPath", importPath.data(), importPath.size());
            if (button("Browse input", "选择文件", FunctionRole3D::Model))
                browse(importPath, false);
            SeisWave::Ui::continueButtonRow2D(l("Import SEG-Y", "载入 SEG-Y"));
            if (button("Import SEG-Y", "载入 SEG-Y", FunctionRole3D::Model))
                importSegy();
            if (!imported.traces.empty()) {
                ImGui::Checkbox(l("Show imported records", "显示导入记录"), &useImported);
                ImGui::TextWrapped("%s", imported.description.c_str());
            }
        }
        if (parameterGroup("SEG-Y export", "SEG-Y 导出", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::TextWrapped(
                "%s",
                l("Export the selected record source. Multiple components produce separate files.",
                  "导出当前记录来源；多分量分别保存为独立文件。"));
            const auto data = displayedRecords();
            for (std::size_t c = 0; c < data.components.size(); ++c) {
                if (c)
                    ImGui::SameLine();
                ImGui::Checkbox(data.components[c].c_str(), &exportComponents[c]);
            }
            ImGui::TextUnformatted(l("SEG-Y compatibility profile", "SEG-Y 兼容格式"));
            ImGui::SetNextItemWidth(-1);
            ImGui::Combo("##2DSegyProfile", &segyProfile,
                         l("Exact dt / rev2 IEEE32\0Exact dt / rev2 IEEE64\0Legacy / rev1 IBM32 "
                           "(EBCDIC)\0Compatible / rev1 IEEE32 (ASCII)\0",
                           "精确时间步 / rev2 IEEE32\0精确时间步 / rev2 IEEE64\0旧软件兼容 / rev1 "
                           "IBM32（EBCDIC）\0兼容 / rev1 IEEE32（ASCII）\0"));
            if (segyProfile >= 2) {
                ImGui::TextWrapped("%s",
                                   l("Big endian, 240-byte headers, live trace ID=1, channel/CDP "
                                     "1..N. Choose the same data format in the target importer.",
                                     "大端、240 字节道头、有效道标识 1，通道/CDP 按 1..N "
                                     "编号；导入时匹配 IBM 或 IEEE 格式。"));
                ImGui::TextUnformatted(l("Export sampling interval (ms)", "导出采样间隔（ms）"));
                ImGui::SetNextItemWidth(-1);
                ImGui::InputDouble("##2DSegyInterval", &segyIntervalMs, .5, 1, "%.4f");
                ImGui::TextWrapped(
                    "%s",
                    l("0 keeps the original whole-microsecond interval. Linear interpolation by default.",
                      "0 保留原间隔（须为整微秒）。默认采用线性插值。"));
                if (segyIntervalMs > 0 && std::isfinite(segyIntervalMs)) {
                    const double nyquist = 500. / segyIntervalMs;
                    ImGui::Text(l("Output Nyquist %.4g Hz", "导出奈奎斯特频率 %.4g Hz"), nyquist);
                    if (data.dt > 0 && segyIntervalMs * .001 > data.dt) {
                        ImGui::Checkbox(l("Anti-alias low-pass", "降采样抗混叠低通"), &segyAntiAlias);
                        if (segyAntiAlias)
                            ImGui::TextWrapped(l("Centered filter · %.4g Hz cutoff. Pick on original records.",
                                                "对称滤波 · 截止 %.4g Hz。初至拾取请用原始道集。"), .8 * nyquist);
                        ImGui::PushStyleColor(ImGuiCol_Text, functionColor3D(FunctionRole3D::Warning));
                        if (!segyAntiAlias)
                            ImGui::TextWrapped("%s", l("Downsampling without a low-pass filter can alias the record.",
                                                      "降采样未做低通，可能引入混叠。"));
                        if (!useImported && simulation.initialized() && nyquist <= 2.5 * simulation.parameters().frequency)
                            ImGui::TextWrapped(l("At or below 2.5 f0 (%.4g Hz). Reduce the interval.",
                                                "未超过 2.5 倍主频 (%.4g Hz)，建议缩短间隔。"), 2.5 * simulation.parameters().frequency);
                        ImGui::PopStyleColor();
                    }
                }
            }
            ImGui::TextUnformatted(l("Export amplitude multiplier", "导出振幅倍率"));
            ImGui::SetNextItemWidth(-1);
            ImGui::InputDouble("##2DSegyGain", &segyGain, 0, 0, "%.8g");
            if (button("Physical amplitude x1", "原始振幅 ×1", FunctionRole3D::Display))
                segyGain = 1;
            SeisWave::Ui::continueButtonRow2D(l("Display copy x1e6", "显示副本 ×1e6"));
            if (button("Display copy x1e6", "显示副本 ×1e6", FunctionRole3D::Display))
                segyGain = 1e6;
            ImGui::TextWrapped(
                "%s",
                l("One constant for every trace/component; written to the textual header. Scaling "
                  "changes exported units, not the simulation. Display AGC is excluded.",
                  "所有道和分量共用一个固定倍率，文本头记录倍率。放大只影响导出副本并标记 scaled "
                  "单位，不改变模拟；不导出显示 AGC。"));
            ImGui::SetNextItemWidth(-1);
            ImGui::InputText("##2Dsegy", segy.data(), segy.size());
            if (button("Save as", "选择位置", FunctionRole3D::Export))
                browse(segy, true);
            SeisWave::Ui::continueButtonRow2D(l("Export SEG-Y", "导出 SEG-Y"));
            if (button("Export SEG-Y", "导出 SEG-Y", FunctionRole3D::Export))
                exportSegy();
        }
        if (parameterGroup("Wavefield snapshot / CSV", "波场快照与 CSV")) {
            ImGui::TextWrapped("%s", l("Wavefield VTS is for analysis, not model restore. Use the "
                                       "model module to reproduce a run.",
                                       "波场快照用于分析；复现模拟请使用上方的模型保存模块。"));
            snapshotControls();
            ImGui::SetNextItemWidth(-1);
            ImGui::InputText("##2Dcsv", csv.data(), csv.size());
            ImGui::TextDisabled("%s", l("CSV exports the active simulation (Vx/Vz).",
                                        "CSV 导出当前模拟的 Vx/Vz 记录。"));
            ImGui::BeginDisabled(useImported || !simulation.initialized());
            if (button("Export Vx / Vz CSV", "导出 Vx/Vz 记录 CSV", FunctionRole3D::Export,
                       {-1, 0}))
                exportCsv();
            ImGui::EndDisabled();
            if (useImported)
                ImGui::TextWrapped(
                    "%s", l("Switch records to the simulation before exporting CSV; imported "
                            "records can be exported as SEG-Y.",
                            "导出 CSV 前请将记录源切回当前模拟；导入记录可导出为 SEG-Y。"));
        }
    }
