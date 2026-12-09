#include "FeedbackLog.hpp"
#include "FileInputPath.hpp"
#include "PanelRegistry2D.hpp"
#include "WorkspaceUiState.hpp"
#include "VisibleGrid2D.hpp"
#include "GridColorCache2D.hpp"
#include <array>
#include <limits>
#include <iostream>
#include <stdexcept>
#include <vector>
namespace {
void check(bool okay, const char *message) {
    if (!okay)
        throw std::runtime_error(message);
}
} // namespace
int main() {
    try {
        using namespace SeisWave::Ui;
        check(!parseFileInputPath(" \t\r\n") && !parseFileInputPath("\"\""), "Blank path accepted");
        check(!parseFileInputPath("\"unfinished.sgy"), "Unbalanced copied path accepted");
        check(!parseFileInputPath(std::string("bad\0file", 8)),
              "Embedded NUL truncated a file path");
#ifdef _WIN32
        check(!parseFileInputPath("D:/bad\nfile.sgy") && !parseFileInputPath("D:/bad\"file.sgy"),
              "Invalid Windows path characters were accepted");
        for (const char *name : {"NUL.sgy", "con.vts", "PrN.csv", "COM1.sgy", "lpt9", "CONIN$"})
            check(outputFileInputPath(name, std::filesystem::temp_directory_path(), ".sgy").issue ==
                      FilePathIssue::ReservedName,
                  "Windows device name was treated as a regular output file");
        check(bool(outputFileInputPath("console-data.sgy", std::filesystem::temp_directory_path(),
                                       ".sgy")),
              "Ordinary output filename falsely rejected as a Windows device");
#endif
        const auto unicode = std::u8string(u8"  \"D:/Data file/模型数据/密度.sgy\"  ");
        const auto path = parseFileInputPath(
            std::string(reinterpret_cast<const char *>(unicode.data()), unicode.size()));
        check(bool(path) && path.value.filename().u8string() == u8"密度.sgy",
              "Quoted Unicode path was corrupted");
        const auto folder = std::filesystem::temp_directory_path() / "seis-ui-output";
        const auto trailingFolder =
            std::filesystem::path(folder.native() + std::filesystem::path::preferred_separator);
        check(bool(outputFileInputPath("trailing-folder-test", trailingFolder, ".vts")),
              "Trailing output-directory separator rejected an ordinary filename");
        auto output = outputFileInputPath("model", folder, ".vts");
        check(bool(output) && output.value == (folder / "model.vts").lexically_normal(),
              "Relative output did not resolve under output folder");
        check(!outputFileInputPath("../outside.vts", folder, ".vts"),
              "Relative output escaped default output root");
        check(!outputFileInputPath("sub/", folder, ".vts"), "Directory-only output accepted");
        auto full = outputFileInputPath((folder / "explicit.vts").string(), folder, ".vts");
        check(bool(full) && full.value == folder / "explicit.vts",
              "Explicit absolute output was rewritten");
        FeedbackLog log;
        for (int i = 0; i < 105; ++i)
            log.post(i == 104 ? FeedbackSeverity::Error : FeedbackSeverity::Info, "operation",
                     std::to_string(i));
        check(log.entries().size() == 100 && log.entries().front().message == "5" &&
                  log.entries().back().message == "104",
              "Feedback history did not bound entries or retain chronological order");
        check(log.text().find("[ERROR] operation: 104") != std::string::npos,
              "Copied log lost error details");
        WorkspaceUiState state;
        check(state.phase() == SessionPhase::Unbuilt && state.progress() == 0,
              "Unbuilt workspace reported ready");
        state.ready = true;
        state.totalSteps = 100;
        state.step = 10;
        check(state.phase() == SessionPhase::Paused && state.progress() == .1f,
              "Paused progress invalid");
        state.running = state.dirty = true;
        check(state.phase() == SessionPhase::Running,
              "Pending draft changed the active session phase");
        state.running = false;
        state.busy = true;
        check(state.phase() == SessionPhase::Pausing,
              "Pending cancellation reported already paused");
        state.busy = false;
        state.step = 101;
        check(state.phase() == SessionPhase::Completed && state.progress() == 1.f,
              "Completed progress escaped range");
        state.building = true;
        check(state.phase() == SessionPhase::Building && state.hasResults(),
              "Pending build hid existing results");
        state.cancellingBuild = true;
        check(state.phase() == SessionPhase::CancellingBuild,
              "Cancellation request was presented as already complete");
        state.building = state.cancellingBuild = false;
        log.clear();
        check(log.entries().empty() && state.step == 101,
              "Presentation log clearing changed session state");
        const auto depth = [](int x, int z) {
            return z * 2. + 20 * std::sin(x * .17) * std::pow(1. - z / 100., 3);
        };
        for (int strideX : {1, 7, 15}) {
            constexpr int sx0 = -12, sx1 = 92, sz0 = 0, sz1 = 112, strideZ = 5;
            for (const auto bounds :
                 {std::array<double, 4>{-1000, 1000, -1000, 1000},
                  std::array<double, 4>{41, 47, 35, 49}, std::array<double, 4>{-20, 19, -12, 8},
                  std::array<double, 4>{75, 113, -15, 12},
                  std::array<double, 4>{170, 205, 160, 180}}) {
                const auto v = visibleVerticalGrid2D(sx0, sx1, sz0, sz1, 2, bounds[0], bounds[1],
                                                     bounds[2], bounds[3], depth, strideX);
                const int firstZ = alignedGridStart2D(v.z0, sz0, strideZ);
                for (int x = sx0; x < sx1; x += strideX)
                    for (int z = sz0; z < sz1; z += strideZ) {
                        const int xx = std::min(sx1, x + strideX), zz = std::min(sz1, z + strideZ);
                        const auto corners =
                            std::array{depth(x, z), depth(xx, z), depth(x, zz), depth(xx, zz)};
                        const auto [low, high] =
                            std::minmax_element(corners.begin(), corners.end());
                        const bool intersects = x * 2. <= bounds[1] && xx * 2. >= bounds[0] &&
                                                *low <= bounds[3] && *high >= bounds[2];
                        check(!intersects ||
                                  (!v.empty() && x >= v.x0 && x < v.x1 && z >= firstZ && z < v.z1),
                              "Viewport culling omitted a curved/coarse/absorber cell touching the "
                              "view");
                    }
            }
        }
        const auto zoom = visibleVerticalGrid2D(0, 80, 0, 100, 2, 60, 80, 70, 90, depth);
        check(!zoom.empty() && (zoom.x1 - zoom.x0) * (zoom.z1 - zoom.z0) < 800,
              "A small viewport still visits the full grid");
        check(visibleVerticalGrid2D(0, 80, 0, 100, 2, 200, 300, 0, 100, depth).empty(),
              "A viewport outside the model was not culled");
        check(visibleVerticalGrid2D(0, 80, 0, 100, 2, 0, std::numeric_limits<double>::quiet_NaN(),
                                    0, 100, depth)
                  .empty(),
              "NaN viewport entered an integer conversion");
        check(visibleNodeCount2D(1e300, 2, 80) == 80 &&
                  visibleNodeCount2D(std::numeric_limits<double>::infinity(), 2, 80) == 80,
              "Oversized viewport overflowed sampling stride calculation");
        GridColorCache2D colors;
        const GridColorShape2D colorShape{-7, 20, 3, 30, 5, 8};
        const auto colorAt = [](int x, int z) { return std::uint32_t((x + 100) * 1000 + z); };
        check(colors.update(colorShape, 7, colorAt), "Valid display lattice rejected");
        check(colors.x() == std::vector<int>{-7, -2, 3, 8, 13, 18, 20} &&
                  colors.z() == std::vector<int>{3, 11, 19, 27, 30},
              "Partial cells/absorber lattice shifted");
        const auto count = colors.evaluations();
        for (int draw = 0; draw < 500; ++draw)
            check(colors.update(colorShape, 7, colorAt), "Cached lattice rejected");
        check(colors.evaluations() == count && count == 35,
              "Paused view recolored shared vertices");
        for (std::size_t z = 0; z < colors.z().size(); ++z)
            for (std::size_t x = 0; x < colors.x().size(); ++x)
                check(colors.colors()[z * colors.x().size() + x] ==
                          colorAt(colors.x()[x], colors.z()[z]),
                      "Cached color differs from direct vertex evaluation");
        colors.update(colorShape, 8, colorAt);
        check(colors.evaluations() == 2 * count, "New field/style retained stale vertex colors");
        check(!colors.update(
                  {std::numeric_limits<int>::min(), std::numeric_limits<int>::max(), 0, 100, 1, 1},
                  9, colorAt),
              "Unbounded manual lattice allocated a viewport cache");
        bool failedColor = false;
        try {
            colors.update(colorShape, 9,
                          [](int, int) -> std::uint32_t { throw std::runtime_error("fixture"); });
        } catch (const std::runtime_error &) {
            failedColor = true;
        }
        check(failedColor && colors.update(colorShape, 8, colorAt) &&
                  colors.evaluations() == 3 * count,
              "Interrupted recoloring left a falsely valid cache");
        PanelRegistry2D registry;
        std::vector<WorkbenchAction> actions;
        registry.add({"elastic.export", ParameterCategory2D::Export, 10, "Export", "导出",
                      [&] { actions.push_back(WorkbenchAction::ClearResults); }});
        registry.add({"elastic.model", ParameterCategory2D::Model, 10, "Model", "建模",
                      [&] { actions.push_back(WorkbenchAction::ApplyParameters); }});
        bool duplicate = false;
        try {
            registry.add({"elastic.model", ParameterCategory2D::Run, 0, "Other", "其他", [] {}});
        } catch (const std::invalid_argument &) {
            duplicate = true;
        }
        check(duplicate, "Duplicate panel id was accepted");
        registry.seal();
        for (const auto &panel : registry.panels())
            panel.draw();
        check(actions ==
                  std::vector{WorkbenchAction::ApplyParameters, WorkbenchAction::ClearResults},
              "Panel providers lost category order or action bindings");
        bool sealed = false;
        try {
            registry.add({"later", ParameterCategory2D::Run, 0, "Later", "后续", [] {}});
        } catch (const std::logic_error &) {
            sealed = true;
        }
        check(sealed, "Frame-time registration could mutate a live panel collection");
        std::cout << "PASS UI components: quoted Unicode/blank/invalid paths, separate output "
                     "root, bounded error history, independent active/draft phases, progress, "
                     "registered provider order & duplicate/frozen identity\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
