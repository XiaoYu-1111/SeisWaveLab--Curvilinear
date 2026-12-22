#include "Seis2D/CurvilinearSolver2D.hpp"
#include "PointKernels2D.hpp"
#include <algorithm>
#include <cmath>
#include <complex>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <numbers>
#include <stdexcept>

using namespace Seis2D::Curvilinear;
namespace {
void check(bool condition, const std::string &why) {
    if (!condition) throw std::runtime_error(why);
}

// Homogeneous half-space. A vertical plane pulse is invariant along X, so only
// one column needs integration. Replicate it across the horizontal stencil.
// The exact free-surface solution has even velocity and odd normal traction.
struct Errors { double incident{}, reflected{}, peak{}; };
Errors normalPulse(bool sv, double h, std::ostream &csv) {
    constexpr double vp = 2000, vs = 1000, rho = 2000, depth = 120;
    constexpr double mu = rho * vs * vs, lambda = rho * vp * vp - 2 * mu;
    const double c = sv ? vs : vp;
    const int nx = 7, nz = int(720 / h) + 1 + 6;
    const std::size_t count = std::size_t(nx) * nz;
    const int steps = int(std::lround(2 * depth / c / (.25 * h / vp)));
    const double dt = 2 * depth / (c * steps);
    std::vector<double> zero(count), one(count, 1), l(count, lambda), m(count, mu), r(count, rho);
    std::vector<double> normal(2 * count);
    for (std::size_t q = 0; q < count; ++q) normal[2 * q + 1] = 1;
    Point::Mesh mesh{nx, nz, count, h, zero.data(), one.data(), one.data(), normal.data(),
                     l.data(), m.data(), r.data(), zero.data(), zero.data()};
    using State = std::array<std::vector<double>, 5>;
    State wave, trial, rate[4];
    for (auto *s : {&wave, &trial, &rate[0], &rate[1], &rate[2], &rate[3]})
        for (auto &v : *s) v.resize(count);
    auto view = [](State &s) {
        Point::Fields f;
        for (int j = 0; j < 5; ++j) f.f[j] = s[j].data();
        return f;
    };
    const auto pulse = [](double u) {
        return std::exp(-.5 * u * u / (15 * 15)) * std::cos(2 * std::numbers::pi * u / 40);
    };
    for (int k = 3; k < nz - 3; ++k) {
        const auto q = Point::index(mesh, 3, k);
        const double z = (k - 3) * h, up = pulse(z - depth), down = pulse(z + depth);
        wave[sv ? 0 : 1][q] = up + down;
        wave[sv ? 4 : 3][q] = rho * c * (up - down);
        if (!sv) wave[2][q] = lambda / c * (up - down);
    }
    Errors result;
    for (int step = 0; step < steps; ++step) {
        for (int stage = 0; stage < 4; ++stage) {
            auto &input = stage ? trial : wave;
            for (int k = 3; k < nz - 3; ++k)
                for (auto &v : input)
                    std::fill_n(v.data() + k * nx, nx, v[k * nx + 3]);
            for (int k = 3; k < nz - 3; ++k)
                Point::rhs(view(input), view(rate[stage]), mesh, Point::index(mesh, 3, k), 0., step, stage);
            for (int k = 3; k < nz - 3; ++k) {
                const auto q = Point::index(mesh, 3, k);
                for (int f = 0; f < 5; ++f) {
                    if (stage < 3)
                        trial[f][q] = wave[f][q] + (stage == 2 ? dt : dt / 2) * rate[stage][f][q];
                    else
                        wave[f][q] += dt / 6 * (rate[0][f][q] + 2 * rate[1][f][q] +
                                                2 * rate[2][f][q] + rate[3][f][q]);
                }
            }
            Point::project(view(stage == 3 ? wave : trial), mesh, 3);
        }
        const int n = step + 1;
        if (n != steps / 4 && n != steps / 2 && n != steps) continue;
        const double time = n * dt;
        double diff = 0, norm = 0, maxAbs = 0;
        std::complex<double> measured{}, reference{};
        for (int k = 3; k < nz - 3; ++k) {
            const auto q = Point::index(mesh, 3, k);
            const double z = (k - 3) * h;
            const double exact = pulse(z + c * time - depth) + pulse(z - c * time + depth);
            const double delta = wave[sv ? 0 : 1][q] - exact, leakage = wave[sv ? 1 : 0][q];
            diff += delta * delta + leakage * leakage;
            norm += exact * exact;
            const auto carrier = std::polar(1., -2 * std::numbers::pi * z / 40);
            measured += wave[sv ? 0 : 1][q] * carrier;
            reference += exact * carrier;
            maxAbs = std::max(maxAbs, std::abs(delta));
        }
        const double relative = std::sqrt(diff / norm);
        const double surface = wave[sv ? 0 : 1][Point::index(mesh, 3, 3)];
        check(std::isfinite(relative), "Nonfinite plane pulse");
        const auto ratio = measured / reference;
        const double phaseDeg = std::arg(ratio) * 180 / std::numbers::pi;
        check(std::isfinite(phaseDeg) && std::isfinite(std::abs(ratio)), "Invalid carrier projection");
        csv << (sv ? "SV" : "P") << ',' << h << ',' << dt << ',' << time << ','
            << (n == steps ? "reflected" : n == steps / 2 ? "surface" : "incident")
            << ',' << relative << ',' << maxAbs << ',' << surface
            << ',' << std::abs(ratio) << ',' << phaseDeg << '\n';
        if (n == steps / 4) result.incident = relative;
        if (n == steps / 2) result.peak = std::abs(surface - 2.);
        if (n == steps) result.reflected = relative;
    }
    return result;
}
void verifyGrid() {
    Parameters p;
    p.nx = 61; p.nz = 81; p.spacing = 2; p.relief = 0;
    p.sourceZ = 8; p.receiverCount = 5; p.externalAbsorption = true;
    p.absorber = Absorber::CfsPml;
    Simulation sim;
    std::string error;
    check(sim.initialize(p, error, BackendKind3D::Cpu, {1}), error);
    const auto flat = sim.grid().quality;
    check(flat.minJacobian == 1 && flat.maxEdgeRatio == 1 && std::abs(flat.minAngleDeg - 90) < 1e-9,
          "Flat grid quality mismatch");
    p.importedSurface = true; p.surfaceDatum = 0;
    p.surfaceSamples = {{0, 0}, {120, -12}};
    p.flattenDepth = 100;
    check(sim.initialize(p, error, BackendKind3D::Cpu, {1}), error);
    const auto q = sim.grid().quality;
    const double expectedJ = 1 - 12. * 630 / (256 * 100);
    check(std::abs(q.minJacobian - expectedJ) < 1e-10 && q.minJacobianNode == std::array{60, 25} &&
          std::abs(q.minAngleDeg - std::atan(10.) * 180 / std::numbers::pi) < 1e-8 &&
          q.maxEdgeRatio > 1.4 && q.maxRatioCell[0] == 59, "Ramp grid quality / absorber exclusion failed");
}
}
int main() {
    try {
        const auto dir = std::filesystem::path(SEIS3D_OUTPUT_ROOT) / "validation/elastic-reference";
        std::filesystem::create_directories(dir);
        std::ofstream csv(dir / "normal-incidence.csv");
        csv.exceptions(std::ios::failbit | std::ios::badbit);
        csv << std::setprecision(15) << "mode,h_m,dt_s,time_s,stage,velocity_relative_l2,max_component_error_m_s,surface_velocity_m_s,carrier_amplitude_ratio,carrier_phase_error_deg\n";
        bool passed = true;
        for (bool sv : {false, true}) {
            const auto coarse = normalPulse(sv, 4, csv);
            const auto middle = normalPulse(sv, 2, csv);
            const auto fine = normalPulse(sv, 1, csv);
            passed &= fine.incident < .01 && fine.reflected < .01 && fine.peak < .02 &&
                      fine.reflected < middle.reflected && middle.reflected < coarse.reflected;
        }
        csv.close();
        check(passed, "Normal-incidence reference error or refinement failed");
        verifyGrid();
        return 0;
    } catch (const std::exception &e) { std::cerr << e.what() << '\n'; return 1; }
}
