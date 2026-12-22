// CPU FP64 plane-wave tests. The production point operator, including the
// traction image, advances both quadratures. No analytic boundary forcing.
#include "PointKernels2D.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <numbers>
#include <stdexcept>
#include <vector>

namespace {
namespace P = Seis2D::Curvilinear::Point;
using Complex = std::complex<double>;
using State = std::array<std::vector<double>, 5>;
constexpr double pi = std::numbers::pi;
struct Medium {
    double vp, vs, rho;
    double speed(bool sv) const { return sv ? vs : vp; }
    double mu() const { return rho * vs * vs; }
    double lambda() const { return rho * vp * vp - 2 * mu(); }
};
constexpr Medium host{2000, 1000, 2000}, fast{2800, 1400, 2400}, slow{1500, 750, 1800};
void require(bool condition, const char *why) {
    if (!condition) throw std::runtime_error(why);
}

struct Plane {
    const int parts, nx, nz;
    const double h;
    const std::size_t count;
    std::vector<double> zero, one, normals, lambda, mu, density;
    P::Mesh mesh;
    State wave, trial, rate[4];
    std::array<Complex, 7> shift;
    Plane(double spacing, double bottom, double kx)
        : parts(kx == 0 ? 1 : 2), nx(parts * 7), nz(int(bottom / spacing) + 7),
          h(spacing), count(std::size_t(nx) * nz), zero(count), one(count, 1),
          normals(2 * count), lambda(count), mu(count), density(count),
          mesh{nx, nz, count, h, zero.data(), one.data(), one.data(), normals.data(),
               lambda.data(), mu.data(), density.data(), zero.data(), zero.data()} {
        for (int j = 0; j < 7; ++j) shift[j] = std::polar(1., kx * (j - 3) * h);
        for (std::size_t q = 0; q < count; ++q) normals[2 * q + 1] = 1;
        for (auto *s : {&wave, &trial, &rate[0], &rate[1], &rate[2], &rate[3]})
            for (auto &v : *s) v.resize(count);
    }
    void material(int k, Medium m) {
        std::fill_n(lambda.data() + k * nx, nx, m.lambda());
        std::fill_n(mu.data() + k * nx, nx, m.mu());
        std::fill_n(density.data() + k * nx, nx, m.rho);
    }
    static P::Fields view(State &s) {
        P::Fields f;
        for (int j = 0; j < 5; ++j) f.f[j] = s[j].data();
        return f;
    }
    Complex value(int k, int field) const {
        return {wave[field][k * nx + 3], parts == 2 ? wave[field][k * nx + 10] : 0};
    }
    void advance(int n, double dt) {
        for (int stage = 0; stage < 4; ++stage) {
            auto &input = stage ? trial : wave;
            // Linear, horizontally invariant problem: reconstruct the exact X
            // phase shifts of the CURRENT numerical state for the DRP stencil.
            for (int k = 3; k < nz - 3; ++k) for (auto &v : input) {
                auto *row = v.data() + k * nx;
                if (parts == 1) std::fill_n(row, nx, row[3]);
                else {
                    const Complex a(row[3], row[10]);
                    for (int j = 0; j < 7; ++j) {
                        const auto b = shift[j] * a;
                        row[j] = b.real();
                        row[7 + j] = b.imag();
                    }
                }
            }
            auto in = view(input), out = view(rate[stage]);
            for (int k = 3; k < nz - 3; ++k) for (int i = 3; i < nx; i += 7) {
                const auto q = P::index(mesh, i, k);
                P::rhs(in, out, mesh, q, 0., n, stage);
            }
            // Complete every stencil before reusing trial for the next RK substep.
            for (int k = 3; k < nz - 3; ++k) for (int i = 3; i < nx; i += 7) {
                const auto q = P::index(mesh, i, k);
                for (int f = 0; f < 5; ++f) {
                    if (stage < 3)
                        trial[f][q] = wave[f][q] + (stage == 2 ? dt : dt / 2) * rate[stage][f][q];
                    else
                        wave[f][q] += dt / 6 * (rate[0][f][q] + 2 * rate[1][f][q] +
                                                2 * rate[2][f][q] + rate[3][f][q]);
                }
            }
            for (int i = 3; i < nx; i += 7) P::project(view(stage == 3 ? wave : trial), mesh, i);
        }
    }
};

struct Mode {
    double kz;
    std::array<double, 5> field;
};
Mode mode(bool sv, int sign, double omega, double kx) {
    const double c = host.speed(sv), x = kx * c / omega, z = sign * std::sqrt(1 - x*x);
    const double vx = sv ? z : x, vz = sv ? -x : z;
    const double bulk = host.lambda() * (x*vx + z*vz);
    return {omega*z/c, {vx, vz, -(bulk + 2*host.mu()*x*vx)/c,
                         -(bulk + 2*host.mu()*z*vz)/c, -host.mu()*(z*vx + x*vz)/c}};
}
template <class T>
std::array<T, 2> solve(const Mode &p, const Mode &s, int i, int j, T a, T b) {
    const auto &u = p.field, &v = s.field;
    const double det = u[i]*v[j] - u[j]*v[i];
    require(std::abs(det) > 1e-9, "Degenerate polarization or traction basis");
    return {(a*v[j] - b*v[i])/det, (b*u[i] - a*u[j])/det};
}
double oblique(bool sv, double degrees, double h, std::ostream &csv) {
    constexpr double omega = 2*pi*25, receiver = 40;
    const double kx = omega * std::sin(degrees*pi/180) / host.speed(sv);
    const auto incident = mode(sv, -1, omega, kx), p = mode(false, 1, omega, kx),
               s = mode(true, 1, omega, kx);
    // Solve the two zero-traction equations independently of the FD operator.
    const auto exact = solve(p, s, 3, 4, -incident.field[3], -incident.field[4]);
    const double flux = (exact[0]*exact[0]*p.kz*host.vp*host.vp +
                         exact[1]*exact[1]*s.kz*host.vs*host.vs) /
                        (-incident.kz*host.speed(sv)*host.speed(sv));
    require(std::abs(flux - 1) < 1e-12, "Reference flux mismatch");
    Plane plane(h, 800, kx);
    for (int k = 3; k < plane.nz - 3; ++k) {
        plane.material(k, host);
        const double z = (k-3)*h;
        for (int f = 0; f < 5; ++f) {
            // Manufactured initial condition, no later injection of reflected values.
            const auto y = std::polar(1., incident.kz*z)*incident.field[f] +
                           std::polar(1., p.kz*z)*exact[0]*p.field[f] +
                           std::polar(1., s.kz*z)*exact[1]*s.field[f];
            plane.wave[f][k*plane.nx+3] = y.real();
            plane.wave[f][k*plane.nx+10] = y.imag();
        }
    }
    const int steps = int(std::lround(.20 / (.25*h/host.vp)));
    const double dt = .20 / steps;
    std::array<Complex, 2> v{};
    for (int n = 0; n < steps; ++n) {
        plane.advance(n, dt);
        if (n < steps*3/5) continue;
        for (int f = 0; f < 2; ++f)
            v[f] += plane.value(3 + int(receiver/h), f) * std::polar(1., omega*(n+1)*dt);
    }
    for (int f = 0; f < 2; ++f)
        v[f] = v[f] / double(steps - steps*3/5) -
               std::polar(1., incident.kz*receiver)*incident.field[f];
    const auto observed = solve(p, s, 0, 1, v[0], v[1]);
    double worst = 0;
    for (int j = 0; j < 2; ++j) {
        const auto coefficient = observed[j] * std::polar(1., -(j ? s : p).kz * receiver);
        const double err = std::abs(coefficient - exact[j]);
        require(std::isfinite(err), "Nonfinite oblique solution");
        worst = std::max(worst, err);
        csv << (sv ? "SV" : "P") << ',' << degrees << ',' << h << ',' << (j ? "SV" : "P")
            << ',' << exact[j] << ',' << coefficient.real() << ',' << coefficient.imag() << ','
            << err << ',' << std::arg(coefficient/exact[j])*180/pi << '\n';
    }
    return worst;
}

struct Peak {
    double amplitude{}, time{};
    void observe(double t, double v, double expected, double window) {
        if (std::abs(t-expected) <= window && std::abs(v) > std::abs(amplitude)) {
            amplitude = v;
            time = t;
        }
    }
};
double layered(bool sv, bool slab, double h, std::ostream &csv) {
    constexpr double z0 = 300, top = 480, base = 600;
    const auto second = slab ? slow : fast;
    const double c1 = host.speed(sv), c2 = second.speed(sv);
    const double z1 = host.rho*c1, z2 = second.rho*c2;
    const double reflection = (z1-z2)/(z1+z2), transmission = 1+reflection;
    const double dt = .25*h/fast.vp;
    Plane plane(h, 1400, 0);
    const int velocity = sv ? 0 : 1, stress = sv ? 4 : 3;
    // Interfaces lie midway between adjacent nodes at every resolution.
    for (int k = 3; k < plane.nz - 3; ++k) {
        const double z = (k-3+.5)*h;
        plane.material(k, z < top || (slab && z >= base) ? host : second);
        const double u = z-z0, pulse = std::exp(-.5*u*u/(14*14))*std::cos(2*pi*u/68);
        plane.wave[velocity][k*7+3] = pulse;
        plane.wave[stress][k*7+3] = -z1*pulse;
        if (!sv) plane.wave[2][k*7+3] = -host.lambda()/c1*pulse;
    }
    const double a = 400+h/2, b = 680+h/2;
    const double tr = (2*top-z0-a)/c1;
    const double tt = (top-z0)/c1 + (slab ? (base-top)/c2+(b-base)/c1 : (b-top)/c2);
    const double target = slab ? transmission*(1-reflection) : transmission;
    const double window = 25/c1;
    Peak up, down;
    for (int n = 0; n*dt < tt + window; ++n) {
        plane.advance(n, dt);
        up.observe((n+1)*dt, plane.value(3+int(400/h),velocity).real(), tr, window);
        down.observe((n+1)*dt, plane.value(3+int(680/h),velocity).real(), tt, window);
    }
    double worst = 0;
    for (bool transmitted : {false, true}) {
        const auto peak = transmitted ? down : up;
        const double time = transmitted ? tt : tr, coefficient = transmitted ? target : reflection;
        const double err = std::abs(peak.amplitude - coefficient);
        require(std::isfinite(err) && peak.time > 0, "Missing primary pulse");
        worst = std::max(worst, err);
        csv << (slab ? "slow_slab" : "fast_halfspace") << ',' << (sv ? "SV" : "P")
            << ',' << h << ',' << (transmitted ? "T" : "R") << ',' << coefficient << ','
            << peak.amplitude << ',' << err << ',' << time*1000 << ',' << peak.time*1000
            << ',' << (peak.time-time)*1000 << '\n';
        if (h == 1) require(std::abs(peak.time-time) < .00025, "Primary peak timing error >= 0.25 ms");
    }
    return worst;
}
} // namespace

int main() try {
    auto folder = std::filesystem::path(SEIS3D_OUTPUT_ROOT) / "validation/elastic-reference";
    std::filesystem::create_directories(folder);
    std::ofstream angles(folder/"oblique.csv"), layers(folder/"layers.csv");
    for (auto *file : {&angles, &layers}) {
        file->exceptions(std::ios::badbit | std::ios::failbit);
        *file << std::setprecision(12);
    }
    angles << "incident,angle_deg,h_m,reflected,exact,real,imag,abs_error,phase_error_deg\n";
    layers << "case,incident,h_m,branch,exact,peak,abs_error,exact_ms,peak_ms,error_ms\n";
    bool pass = true;
    for (bool sv : {false, true}) {
        for (double angle : {15., sv ? 24. : 40.}) {
            const double coarse = oblique(sv, angle, 4, angles);
            const double middle = oblique(sv, angle, 2, angles);
            const double fine = oblique(sv, angle, 1, angles);
            std::cout << "Oblique SV=" << sv << " angle=" << angle << ": " << coarse << ' ' << middle << ' ' << fine << '\n';
            pass &= fine < .005 && fine < middle && middle < coarse;
        }
        for (bool slab : {false, true}) {
            const double coarse = layered(sv, slab, 4, layers);
            const double middle = layered(sv, slab, 2, layers);
            const double fine = layered(sv, slab, 1, layers);
            std::cout << "Layers SV=" << sv << " slab=" << slab << ": " << coarse << ' ' << middle << ' ' << fine << '\n';
            pass &= fine < .002 && fine < middle && middle < coarse;
        }
    }
    angles.close();
    layers.close();
    require(pass, "Scattering error or grid refinement failed");
    return 0;
} catch (const std::exception &e) { std::cerr << e.what() << '\n'; return 1; }
