#include "NormalGridPreview2D.hpp"
#include <iostream>
#include <stdexcept>
using namespace Seis2D::Curvilinear;
using namespace SeisWave::Ui;
namespace {
void check(bool okay, const char *message) {
    if (!okay)
        throw std::runtime_error(message);
}
} // namespace
int main() {
    try {
        Parameters p;
        p.nx = 201;
        p.nz = 161;
        p.spacing = 2;
        p.relief = 12;
        p.wavelength = 160;
        p.frequency = 10;
        p.sourceX = 100;
        p.sourceZ = 20;
        p.duration = .01;
        p.maxSteps = 2;
        p.receiverStart = 10;
        p.receiverCount = 4;
        p.receiverStride = 20;
        p.absorbing = false;
        std::string error;
        for (auto precision : {Precision::Float64, Precision::Float32}) {
            p.precision = precision;
            Simulation s;
            check(s.initialize(p, error, BackendKind3D::Cpu, {1, -1}), error.c_str());
            check(s.advance(2, error), error.c_str());
            const auto raw = s.snapshot().fields;
            const auto traces = s.receivers().front().vz;
            const auto &g = s.grid();
            for (int density = 0; density < 3; ++density)
                for (double strength : {0., 1.})
                    for (double bend : {.02, .1, .3}) {
                        const auto data = buildNormalGridPreview2D(p, g, {density, strength, bend});
                        check(data.finite && data.minimumJacobian > 0 &&
                                  data.cells == (data.nx - 1) * (data.nz - 1),
                              "Valid mapped terrain produced folded/nonfinite preview cells");
                        const double tolerance = precision == Precision::Float32 ? 1e-4 : 1e-9;
                        for (int a = 0; a < data.nx; ++a)
                            for (int b = 0; b < data.nz; ++b) {
                                const int x = a * (p.nx - 1) / (data.nx - 1),
                                          z = b * (p.nz - 1) / (data.nz - 1);
                                const auto applied = g.coordinates[g.modelIndex(x, z)];
                                const auto i = std::size_t(b) * data.nx + a;
                                if (b == 0 || b == data.nz - 1 || strength == 0)
                                    check(std::abs(data.x[i] - applied[0]) < tolerance,
                                          "Preview moved the top/bottom or zero-strength applied X "
                                          "mapping");
                                check(std::abs(data.z[i] - applied[1]) < tolerance,
                                      "Preview altered applied vertical mapping");
                            }
                    }
            NormalGridPreviewCache2D cache;
            const NormalGridPreviewSettings2D settings{1, 1, .1};
            const auto *buffer = cache.update(p, g, 1, settings).x.data();
            for (int frame = 0; frame < 1000; ++frame)
                check(cache.update(p, g, 1, settings).x.data() == buffer && cache.builds() == 1,
                      "Unchanged preview rebuilt or reallocated on every display frame");
            cache.update(p, g, 1, {2, 1, .1});
            check(cache.builds() == 2, "Changed preview density reused stale geometry");
            cache.update(p, g, 2, {2, 1, .1});
            check(cache.builds() == 3, "A new applied-grid generation reused stale geometry");
            check(s.step() == 2 && s.snapshot().fields == raw && s.receivers().front().vz == traces,
                  "Preview changed numerical fields/records");
            bool rejected = false;
            try {
                cache.update(p, g, 2, {1, std::numeric_limits<double>::quiet_NaN(), .1});
            } catch (const std::invalid_argument &) {
                rejected = true;
            }
            check(rejected && cache.builds() == 3,
                  "Invalid preview settings replaced the valid cache");
        }
        std::cout
            << "PASS normal-grid preview FP32/FP64: all density/strength/bend settings, "
               "applied top/bottom/Z geometry, positive sampled cells, 1000 unchanged frames "
               "without rebuilding, settings/generation invalidation, unchanged raw results\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
