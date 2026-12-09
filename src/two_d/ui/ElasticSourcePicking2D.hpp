#pragma once
#include "Seis2D/CurvilinearSolver2D.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace SeisWave::Ui {
inline bool sameElasticGeometry(const Seis2D::Curvilinear::Parameters &a,
                                const Seis2D::Curvilinear::Parameters &b) {
    return a.nx == b.nx && a.nz == b.nz && a.spacing == b.spacing &&
           a.flattenDepth == b.flattenDepth && a.importedSurface == b.importedSurface &&
           (a.importedSurface
                ? a.surfaceDatum == b.surfaceDatum && a.surfaceSamples == b.surfaceSamples
                : a.relief == b.relief && a.wavelength == b.wavelength);
}
enum class SourcePickFailure { None, InvalidGrid, OutsideModel };
struct ElasticSourcePick {
    SourcePickFailure failure{SourcePickFailure::InvalidGrid};
    int x{}, z{};
    std::array<double, 2> position{};
    explicit operator bool() const { return failure == SourcePickFailure::None; }
};
// Uses a validated solver grid. Finds the globally closest permitted node while
// retaining the two/five-cell source stencil margin and the real free surface.
inline ElasticSourcePick pickElasticSource(const Seis2D::Curvilinear::Grid &g,
                                           const Seis2D::Curvilinear::Parameters &p,
                                           std::array<double, 2> point) {
    using namespace Seis2D::Curvilinear;
    ElasticSourcePick result;
    if (p.nx < 8 || p.nz < 8 || p.nx > maxAxisNodes || p.nz > maxAxisNodes ||
        !std::isfinite(p.spacing) || p.spacing <= 0 || g.modelOffsetX < 0 ||
        g.nx < p.nx + 2 * ghost + g.modelOffsetX || g.nz < p.nz + 2 * ghost ||
        g.coordinates.size() <= g.modelIndex(p.nx - 1, p.nz - 1))
        return result;
    const bool moment = p.source.kind == SeisWave::SourceKind::IsotropicMoment;
    const int margin = moment ? 5 : 2;
    const int top = moment ? 5 : 0, bottom = p.nz - 1 - margin;
    if (p.nx <= 2 * margin || top > bottom)
        return result;
    result.failure = SourcePickFailure::OutsideModel;
    const double xmax = g.coordinates[g.modelIndex(p.nx - 1, 0)][0];
    if (!std::isfinite(point[0]) || !std::isfinite(point[1]) || point[0] < 0 || point[0] > xmax)
        return result;
    const double fx = std::clamp(point[0] / p.spacing, 0., double(p.nx - 1));
    const int left = int(fx), right = std::min(left + 1, p.nx - 1);
    const double surface = std::lerp(g.coordinates[g.modelIndex(left, 0)][1],
                                     g.coordinates[g.modelIndex(right, 0)][1], fx - left);
    const double base = std::lerp(g.coordinates[g.modelIndex(left, p.nz - 1)][1],
                                  g.coordinates[g.modelIndex(right, p.nz - 1)][1], fx - left);
    if (point[1] < surface || point[1] > base)
        return result;
    double distance = std::numeric_limits<double>::infinity();
    const auto column = [&](int x) {
        const double dx = g.coordinates[g.modelIndex(x, 0)][0] - point[0];
        if (std::abs(dx) > distance)
            return;
        int lo = top, hi = bottom;
        while (lo < hi) {
            const int mid = lo + (hi - lo) / 2;
            if (g.coordinates[g.modelIndex(x, mid)][1] < point[1])
                lo = mid + 1;
            else
                hi = mid;
        }
        for (int z : {lo, std::max(top, lo - 1)}) {
            const auto position = g.coordinates[g.modelIndex(x, z)];
            const double d = std::hypot(position[0] - point[0], position[1] - point[1]);
            if (d < distance) {
                distance = d;
                result.x = x;
                result.z = z;
                result.position = {position[0], position[1]};
                result.failure = SourcePickFailure::None;
            }
        }
    };
    column(std::clamp(int(std::llround(fx)), margin, p.nx - 1 - margin));
    for (int x = margin; x < p.nx - margin; ++x)
        column(x);
    return result;
}
} // namespace SeisWave::Ui
