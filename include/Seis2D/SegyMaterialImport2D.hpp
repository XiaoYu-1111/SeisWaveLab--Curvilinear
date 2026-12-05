#pragma once
#include "CurvilinearSolver2D.hpp"
#include <filesystem>

namespace Seis2D::Curvilinear {
struct SegyMaterialImportOptions {
    double dx{5.0}, dz{5.0}, x0{}, z0{};
    bool densityInGPerCm3{true};
};
bool readSegyMaterialGrid(const std::filesystem::path &vpPath, const std::filesystem::path &vsPath,
                          const std::filesystem::path &densityPath,
                          const SegyMaterialImportOptions &, ImportedMaterialGrid &, std::string &error);
} // namespace Seis2D::Curvilinear
