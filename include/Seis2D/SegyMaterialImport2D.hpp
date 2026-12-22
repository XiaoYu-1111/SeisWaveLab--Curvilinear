#pragma once
#include "CurvilinearSolver2D.hpp"
#include <filesystem>
#include <atomic>
#include <cstdint>
#include <algorithm>
#include <cmath>

namespace Seis2D::Curvilinear {
// One reader owns the monitor for the duration of a load. The UI may cancel or poll.
struct SegyImportProgress {
    std::atomic<bool> cancel{};
    std::atomic<int> percent{};
    std::atomic<bool> readingVts{};
    std::uint64_t metadataBytes{}; // Worker only, retained while resolving referenced materials.
    std::atomic<std::uint64_t> bytes{};
    std::uint64_t limit{}; // Zero means available memory is unknown.
};
struct SegyMaterialImportOptions {
    double dx{5.0}, dz{5.0}, x0{}, z0{};
    bool densityInGPerCm3{true};
    SegyImportProgress *progress{};
};
bool readSegyMaterialGrid(const std::filesystem::path &vpPath, const std::filesystem::path &vsPath,
                          const std::filesystem::path &densityPath,
                          const SegyMaterialImportOptions &, ImportedMaterialGrid &, std::string &error);
bool readAcousticSegyMaterialGrid(const std::filesystem::path &vpPath,
                                  const std::filesystem::path &densityPath,
                                  const SegyMaterialImportOptions &, ImportedMaterialGrid &, std::string &error);
void validateImportedMaterialGrid(const ImportedMaterialGrid &, bool requireShear, SegyImportProgress *progress = nullptr);
void validateImportedMaterialExtent(const Parameters &, bool requireShear, SegyImportProgress *progress = nullptr);
// Transactional staging. Both solvers use the first trace as their local datum.
bool stageSegyMaterialGrid(ImportedMaterialGrid &&, const Parameters &, bool acoustic,
                          Parameters &destination, std::string &error, double computeSpacing = 0, SegyImportProgress *progress = nullptr);
// Change computation sampling while retaining source geometry/materials and target extent.
bool resampleImportedMaterialGrid(const Parameters &, double spacing, bool acoustic,
                                  Parameters &destination, std::string &error);
// Validated grids only. Z is physical depth on the shared axis, not depth below terrain.
inline std::array<double, 3> sampleImportedMaterial(const ImportedMaterialGrid &m, double x, double z) {
    const double fx = std::clamp((x - m.x0) / m.dx, 0.0, double(m.nx - 1));
    const double fz = std::clamp((z - m.z0) / m.dz, 0.0, double(m.nz - 1));
    const int x0 = int(fx), x1 = std::min(x0 + 1, m.nx - 1);
    const auto column = [&](int ix) {
        // Invert float surface depths with rounding, not truncation: 2.9999999
        // must not select an air cell and blend zero material into the surface.
        const int first = std::clamp(int(std::llround((m.surfaceDepth[ix] - m.z0) / m.dz)), 0, m.nz - 1);
        const double zz = std::max(fz, double(first));
        const int k0 = int(zz), k1 = std::min(k0 + 1, m.nz - 1);
        const auto a = std::size_t(ix) + std::size_t(m.nx) * k0;
        const auto b = std::size_t(ix) + std::size_t(m.nx) * k1;
        return std::array<double, 3>{std::lerp(double(m.vp[a]), double(m.vp[b]), zz - k0),
                                     std::lerp(double(m.vs[a]), double(m.vs[b]), zz - k0),
                                     std::lerp(double(m.density[a]), double(m.density[b]), zz - k0)};
    };
    const auto a = column(x0), b = column(x1);
    return {std::lerp(a[0], b[0], fx - x0), std::lerp(a[1], b[1], fx - x0),
            std::lerp(a[2], b[2], fx - x0)};
}
} // namespace Seis2D::Curvilinear
