#pragma once
#include "Seis2D/CurvilinearSolver2D.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <vector>

namespace SeisWave::Ui {
struct NormalGridPreviewSettings2D {
    int density{1};
    double strength{1}, bendFraction{.1};
    bool operator==(const NormalGridPreviewSettings2D &) const = default;
};
struct NormalGridPreviewData2D {
    int nx{}, nz{}, cells{}, reductions{};
    double bendDepth{}, minimumJacobian{};
    bool finite{};
    std::vector<double> x, z;
};
// Pure preview geometry. Never modifies the applied grid, materials, fields or parameters.
inline NormalGridPreviewData2D
buildNormalGridPreview2D(const Seis2D::Curvilinear::Parameters &p,
                         const Seis2D::Curvilinear::Grid &g,
                         const NormalGridPreviewSettings2D &options) {
    using namespace Seis2D::Curvilinear;
    if (p.nx < 2 || p.nz < 2 || p.nx > maxAxisNodes || p.nz > maxAxisNodes ||
        !std::isfinite(p.spacing) || p.spacing <= 0 || !std::isfinite(g.flattenDepth) ||
        g.flattenDepth <= 0 || g.nx < p.nx + 2 * ghost || g.nz < p.nz + 2 * ghost ||
        g.coordinates.size() <= g.modelIndex(p.nx - 1, p.nz - 1) ||
        g.normals.size() != g.coordinates.size() || !std::isfinite(options.strength) ||
        options.strength < 0 || options.strength > 1 || !std::isfinite(options.bendFraction) ||
        options.bendFraction <= 0 || options.bendFraction > .3)
        throw std::invalid_argument(
            "Normal-grid preview needs an applied grid and finite settings.");
    int cells{};
    double minimumJacobian{};
    const int columnLimits[]{65, 121, 201}, rowLimits[]{45, 81, 129};
    const int density = std::clamp(options.density, 0, 2);
    const int nx = std::min(p.nx, columnLimits[density]), nz = std::min(p.nz, rowLimits[density]);
    std::vector<double> xx(static_cast<std::size_t>(nx) * nz), zz(xx.size()), xi(nx), eta(nz);
    const double requestedBendDepth = options.bendFraction * g.flattenDepth;
    double bendDepth = requestedBendDepth;
    bool finite = true;
    int reductions = 0;
    // The initial tangent is unchanged, while lateral drift saturates early.
    // Back off the bend depth if the sampled quadrilaterals fold or approach collapse.
    for (int attempt = 0; attempt < 9; ++attempt) {
        finite = true;
        for (int a = 0; a < nx; ++a) {
            const int i = a * (p.nx - 1) / (nx - 1);
            const auto q = g.modelIndex(i, 0);
            const auto pos = g.coordinates[q], normal = g.normals[q];
            xi[a] = pos[0];
            const double slope = -normal[0] / normal[1];
            for (int b = 0; b < nz; ++b) {
                const int k = b * (p.nz - 1) / (nz - 1);
                const double depth = k * p.spacing, t = std::clamp(depth / g.flattenDepth, 0., 1.);
                const double fade =
                    1 - std::pow(t, 5) * (126 + t * (-420 + t * (540 + t * (-315 + 70 * t))));
                const double lateral = bendDepth * (-std::expm1(-depth / bendDepth)) * fade;
                const auto index = static_cast<std::size_t>(b) * nx + a;
                eta[b] = depth;
                xx[index] = pos[0] - options.strength * slope * lateral;
                zz[index] = depth + pos[1] * fade;
                finite = finite && std::isfinite(xx[index]) && std::isfinite(zz[index]);
            }
        }
        cells = 0;
        minimumJacobian = std::numeric_limits<double>::infinity();
        if (finite)
            for (int b = 0; b < nz - 1; ++b)
                for (int a = 0; a < nx - 1; ++a) {
                    const auto i = static_cast<std::size_t>(b) * nx + a;
                    const double cellScale = (xi[a + 1] - xi[a]) * (eta[b + 1] - eta[b]);
                    const auto cross = [&](std::size_t origin, std::size_t u, std::size_t v) {
                        return ((xx[u] - xx[origin]) * (zz[v] - zz[origin]) -
                                (zz[u] - zz[origin]) * (xx[v] - xx[origin])) /
                               cellScale;
                    };
                    minimumJacobian = std::min(
                        {minimumJacobian, cross(i, i + 1, i + nx), cross(i + 1, i + nx + 1, i),
                         cross(i + nx, i, i + nx + 1), cross(i + nx + 1, i + nx, i + 1)});
                    ++cells;
                }
        if (!finite || minimumJacobian > .1 || options.strength == 0.f || attempt == 8)
            break;
        bendDepth *= .5;
        ++reductions;
    }
    return {nx,           nz, cells, reductions, bendDepth, minimumJacobian, finite, std::move(xx),
            std::move(zz)};
}
// Caller supplies an applied-geometry generation, independent of time-step/frame revisions.
class NormalGridPreviewCache2D {
    std::uint64_t generation_{}, builds_{};
    std::optional<NormalGridPreviewSettings2D> options_;
    NormalGridPreviewData2D data_;

  public:
    const NormalGridPreviewData2D &update(const Seis2D::Curvilinear::Parameters &p,
                                          const Seis2D::Curvilinear::Grid &g,
                                          std::uint64_t generation,
                                          const NormalGridPreviewSettings2D &options) {
        if (!options_ || generation_ != generation || *options_ != options) {
            auto next = buildNormalGridPreview2D(p, g, options);
            data_ = std::move(next);
            generation_ = generation;
            options_ = options;
            ++builds_;
        }
        return data_;
    }
    std::uint64_t builds() const { return builds_; }
};
} // namespace SeisWave::Ui
