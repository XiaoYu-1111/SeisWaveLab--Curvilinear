#pragma once
#include "Seis2D/CurvilinearSolver2D.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

namespace Seis2D::Curvilinear {
// Horizontal comparison in physical Z. Never interpolate through air or
// extrapolate beyond the stored target column. No dependency on rendering.
struct MaterialProfile2D {
    struct Series {
        std::vector<double> x, surface, value;
        int stride{1};
        std::size_t solid{};
        double low{}, high{};
        void append(double position, double top, double v) {
            x.push_back(position);
            surface.push_back(top);
            value.push_back(v);
            if (std::isfinite(v)) {
                low = solid ? std::min(low, v) : v;
                high = solid ? std::max(high, v) : v;
                ++solid;
            }
        }
    };
    Series raw, target;
    double z{}, sourceZ{};
    int row{-1}, field{-1};
    std::uint64_t revision{};

    void update(const Parameters &p, const Grid &g, int sample, int property, std::uint64_t generation) {
        if (revision == generation && row == sample && field == property) return;
        const auto &m = *p.importedMaterial;
        row = sample;
        field = property;
        revision = generation;
        z = m.z0 + sample * m.dz;
        sourceZ = m.sourceZ0 + sample * m.dz;
        const auto &original = field == 0 ? m.vp : field == 1 ? m.vs : m.density;
        const auto &values = field == 0 ? g.vp : field == 1 ? g.vs : g.density;
        constexpr double gap = std::numeric_limits<double>::quiet_NaN();
        // Bound the display cache for exceptionally wide models.
        raw = {};
        target = {};
        raw.stride = 1 + (m.nx - 1) / 50000;
        target.stride = 1 + (p.nx - 1) / 50000;
        for (int i = 0; ; i = std::min(i + raw.stride, m.nx - 1)) {
            const auto q = std::size_t(sample) * m.nx + i;
            raw.append(m.x0 + i * m.dx, m.surfaceDepth[i], m.vp[q] > 0 ? original[q] : gap);
            if (i == m.nx - 1) break;
        }
        for (int i = 0; ; i = std::min(i + target.stride, p.nx - 1)) {
            const auto depth = [&](int k) { return g.coordinates[g.modelIndex(i, k)][1]; };
            const auto top = g.coordinates[g.modelIndex(i, 0)];
            int a = 0, b = p.nz - 1;
            double v = gap;
            // Permit only coordinate roundoff at the top and bottom nodes.
            const double tol = std::min(0.001 * std::min(g.h, m.dz),
                4. * std::numeric_limits<float>::epsilon() * std::max({1., std::abs(z), std::abs(m.z0)}));
            if (z >= top[1] - tol && z <= depth(b) + tol) {
                while (b - a > 1) {
                    const int k = (a + b) / 2;
                    if (depth(k) <= z) a = k;
                    else b = k;
                }
                const double dz = depth(b) - depth(a);
                if (dz > 0)
                    v = std::lerp(double(values[g.modelIndex(i, a)]), double(values[g.modelIndex(i, b)]),
                                  std::clamp((z - depth(a)) / dz, 0., 1.));
            }
            target.append(top[0], top[1], v);
            if (i == p.nx - 1) break;
        }
    }
};
} // namespace Seis2D::Curvilinear
