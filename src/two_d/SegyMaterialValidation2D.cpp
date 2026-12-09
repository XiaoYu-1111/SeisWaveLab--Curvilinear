#include "Seis2D/SegyMaterialImport2D.hpp"
#include "Seis2D/AcousticSolver2D.hpp"
#include "Seis2D/ModelIo2D.hpp"
#include <bit>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
using namespace Seis2D;
using namespace Seis2D::Curvilinear;
namespace {
void check(bool ok, const std::string &message) { if (!ok) throw std::runtime_error(message); }
void put16(unsigned char *p, int n) { p[0] = static_cast<unsigned char>(n >> 8); p[1] = static_cast<unsigned char>(n); }
void put32(unsigned char *p, std::uint32_t n) { for (int b = 0; b < 4; ++b) p[b] = static_cast<unsigned char>(n >> (24 - b * 8)); }
constexpr int nx = 41, nz = 81;
int first(int x) { return 5 + int(std::llround(2 * std::sin(x * .15))); }
void writeSegy(const std::filesystem::path &p, int kind, bool hole = false, bool ibm = false, bool extended = false) {
    std::ofstream f(p, std::ios::binary);
    std::array<unsigned char, 3600> header{};
    put16(header.data() + 3220, nz); put16(header.data() + 3224, ibm ? 1 : 5);
    put16(header.data() + 3504, extended ? 1 : 0);
    f.write(reinterpret_cast<char *>(header.data()), header.size());
    if (extended) { std::array<char, 3200> text{}; f.write(text.data(), text.size()); }
    for (int x = 0; x < nx; ++x) {
        std::array<unsigned char, 240 + nz * 4> trace{};
        put16(trace.data() + 114, nz);
        for (int z = 0; z < nz; ++z) {
            float value = z < first(x) ? 0.f : kind == 0 ? (z < 30 ? 1800.f : 3000.f) : kind == 1 ? 900.f : 2.f;
            if (hole && x == 20 && z == 40) value = 0;
            auto bits = std::bit_cast<std::uint32_t>(value);
            if (ibm) {
                double v = value; int exponent = 64;
                if (v != 0) { while (v >= 1) { v /= 16; ++exponent; } while (v < .0625) { v *= 16; --exponent; } }
                bits = value == 0 ? 0 : (std::uint32_t(exponent) << 24) | std::uint32_t(v * 16777216.);
            }
            put32(trace.data() + 240 + z * 4, bits);
        }
        f.write(reinterpret_cast<char *>(trace.data()), trace.size());
    }
}
void finiteField(const std::vector<double> &field) {
    double peak = 0;
    for (double v : field) { check(std::isfinite(v), "Nonfinite acoustic field"); peak = std::max(peak, std::abs(v)); }
    check(peak > 0, "Acoustic source produced no field");
}
}
int main(int argc, char **argv) {
    try {
        const auto folder = std::filesystem::path(SEIS3D_OUTPUT_ROOT) / "validation/segy-air-mask";
        std::filesystem::create_directories(folder);
        std::string error;
        if (argc == 4) {
            ImportedMaterialGrid m; Parameters p;
            check(readSegyMaterialGrid(argv[1], argv[2], argv[3], {}, m, error), error);
            ImportedMaterialGrid a;
            check(readAcousticSegyMaterialGrid(argv[1], argv[3], {}, a, error), error);
            check(a.vp == m.vp && a.density == m.density && a.surfaceDepth == m.surfaceDepth, "Real acoustic/elastic inputs differ");
            check(stageSegyMaterialGrid(std::move(m), Parameters{}, false, p, error), error);
            std::cout << "PASS real model: " << p.nx << " x " << p.nz << "; spacing " << p.spacing << '\n';
            return 0;
        }
        const auto vp = folder / "vp.sgy", vs = folder / "vs.sgy", rho = folder / "density.sgy";
        writeSegy(vp, 0, false, false, true); writeSegy(vs, 1, false, true); writeSegy(rho, 2);
        ImportedMaterialGrid elastic, acoustic;
        SegyMaterialImportOptions config{2, 2, 0, 0, true};
        check(readSegyMaterialGrid(vp, vs, rho, config, elastic, error), error);
        check(readAcousticSegyMaterialGrid(vp, rho, config, acoustic, error), error);
        check(elastic.vp == acoustic.vp && elastic.density == acoustic.density, "Acoustic/elastic inputs differ");
        check(elastic.density[nx * 10] == 2000 && elastic.vs[nx * 10] == 900, "Density units or IBM decoding wrong");
        Parameters initial, ep, ap;
        initial.frequency = 5; initial.duration = .02; initial.maxSteps = 12;
        initial.sourceX = 20; initial.sourceZ = 15; initial.receiverStart = 5;
        initial.receiverCount = 4; initial.receiverStride = 5; initial.receiverDepth = 1;
        check(stageSegyMaterialGrid(std::move(elastic), initial, false, ep, error), error);
        check(stageSegyMaterialGrid(std::move(acoustic), initial, true, ap, error), error);
        check(ep.surfaceSamples == ap.surfaceSamples && ep.nz == ap.nz, "Staged terrain / depth differs");
        // Physical horizontal horizon stays at absolute z=60, local z=50 on every trace.
        for (int x = 0; x < nx; ++x) {
            check(sampleImportedMaterial(*ep.importedMaterial, x * 2., 48)[0] == 1800, "Horizon shifted above");
            check(sampleImportedMaterial(*ep.importedMaterial, x * 2., 50)[0] == 3000, "Horizon shifted below");
        }
        ImportedMaterialGrid rounding = *ep.importedMaterial;
        rounding.dx = rounding.dz = .1; rounding.z0 = 0;
        for (int x = 0; x < nx; ++x) rounding.surfaceDepth[x] = float(first(x) * .1);
        for (int x = 0; x < nx; ++x)
            check(sampleImportedMaterial(rounding, x * .1, rounding.surfaceDepth[x])[0] == 1800, "Surface blended air due to float rounding");
        ImportedMaterialGrid failed = *ep.importedMaterial;
        writeSegy(folder / "hole.sgy", 0, true);
        check(!readAcousticSegyMaterialGrid(folder / "hole.sgy", rho, config, failed, error), "Interior air hole accepted");
        check(failed.vp == ep.importedMaterial->vp, "Failed read changed destination");
        auto bad = *ep.importedMaterial; bad.density[0] = 1;
        bool rejected = false; try { validateImportedMaterialGrid(bad, true); } catch (...) { rejected = true; }
        check(rejected, "Mismatched air mask accepted");
        bad = *ep.importedMaterial; bad.vp[nx * 20] = std::numeric_limits<float>::quiet_NaN();
        rejected = false; try { validateImportedMaterialGrid(bad, true); } catch (...) { rejected = true; }
        check(rejected, "NaN accepted");
        auto before = ep; bad = *ep.importedMaterial; bad.dx = 1000;
        check(!stageSegyMaterialGrid(std::move(bad), ep, false, ep, error) && ep == before, "Staging is not transactional");
        rejected = false; try { validateImportedMaterialExtent(ap, true); } catch (...) { rejected = true; }
        check(rejected, "Acoustic-only grid accepted as elastic without Vs");
        // Source sampling and computation spacing must remain independent.
        for (const auto step : {std::array{1., 1.}, std::array{2.5, 5.},
                                std::array{5., 2.5}, std::array{.75, 1.25}}) {
            ImportedMaterialGrid source;
            const SegyMaterialImportOptions sourceOptions{step[0], step[1], 0, 0, true};
            check(readAcousticSegyMaterialGrid(vp, rho, sourceOptions, source, error), error);
            for (double h : {0., step[0] / 2, step[0] * 1.25}) {
                auto copy = source;
                Parameters staged;
                check(stageSegyMaterialGrid(std::move(copy), initial, true, staged, error, h), error);
                const double expectedH = h > 0 ? h : step[0];
                const double width = (nx - 1) * step[0], bottom = (nz - 1 - first(0)) * step[1];
                check(staged.spacing == expectedH && staged.nx == int(std::floor(width / expectedH + 1e-9)) + 1 &&
                      staged.nz == int(std::floor(bottom / expectedH + 1e-9)) + 1, "Import reset computation spacing or physical dimensions");
                check(staged.importedMaterial->dx == step[0] && staged.importedMaterial->dz == step[1], "Resampling changed source dx/dz");
                const double horizon = (30 - first(0)) * step[1];
                check(sampleImportedMaterial(*staged.importedMaterial, 20 * step[0], horizon)[0] == 3000,
                      "Custom computation spacing moved the physical horizon");
            }
        }
        Parameters resampled;
        check(resampleImportedMaterialGrid(ap, 1., true, resampled, error), error);
        check(resampled.nx == 81 && resampled.nz == 151 && resampled.spacing == 1 &&
              resampled.importedMaterial == ap.importedMaterial && resampled.surfaceSamples == ap.surfaceSamples &&
              resampled.sourceX == ap.sourceX * 2 && resampled.sourceZ == ap.sourceZ * 2 &&
              resampled.receiverStart == ap.receiverStart * 2 && resampled.receiverStride == ap.receiverStride * 2,
              "Spacing edit changed model extent, source grid, terrain or acquisition distances");
        auto unchanged = resampled;
        for (double h : {0., -1., 100., 1e-12, std::numeric_limits<double>::infinity()})
            check(!resampleImportedMaterialGrid(resampled, h, true, resampled, error) && resampled == unchanged,
                  "Invalid resampling changed destination");
        for (const auto method : {Acoustic::Propagator::P1, Acoustic::Propagator::CurvilinearDrp}) {
            auto custom = Acoustic::defaultOptions(); custom.model = resampled;
            custom.propagator = method; custom.absorberCells = 8; custom.compute.cpuThreads = 1;
            Acoustic::Simulation simulation;
            check(simulation.initialize(custom, error) && simulation.advance(12, error), error);
            check(simulation.options().model.spacing == 1 && simulation.grid().nx == 81 && simulation.grid().nz == 151,
                  "Solver reset non-5m computation spacing");
            finiteField(simulation.pressureSnapshot());
        }
        std::cout << "PASS source dx/dz 1 / 2.5 / 5 / .75 m, unequal dx/dz, independent compute h, extent / acquisition remap, invalid resize rollback, non-5m P1 & DRP\n";
        const auto cuda = Seis3D::Curvilinear::queryBackend3D(BackendKind3D::Cuda);
        for (auto backend : {BackendKind3D::Cpu, BackendKind3D::Cuda}) {
        if (backend == BackendKind3D::Cuda && !cuda.available) {
            std::cout << "SKIP optional CUDA: no available device\n";
            continue;
        }
        for (auto precision : {Precision::Float64, Precision::Float32}) {
            auto p = ep; p.precision = precision;
            Curvilinear::Simulation e;
            check(e.initialize(p, error, backend), "Elastic initialization: " + error);
            auto a = Acoustic::defaultOptions(); a.model = ap; a.model.precision = precision;
            a.backend = backend;
            a.absorberCells = 8; a.compute.cpuThreads = 1;
            for (auto method : {Acoustic::Propagator::P1, Acoustic::Propagator::CurvilinearDrp}) {
                a.propagator = method;
                Acoustic::Simulation s;
                check(s.initialize(a, error), "Acoustic initialization: " + error);
                const auto &ag = s.grid(); const auto &eg = e.grid();
                const double tolerance = precision == Precision::Float32 ? .001 : 1e-8;
                for (int z = 0; z < p.nz; ++z) for (int x = 0; x < p.nx; ++x) {
                    const auto q = std::size_t(x) + std::size_t(p.nx) * z, r = eg.modelIndex(x, z);
                    check(std::abs(ag.z[q] - eg.coordinates[r][1]) < tolerance, "Terrain geometry differs between solvers");
                    check(std::abs(ag.vp[q] - eg.vp[r]) < tolerance && std::abs(ag.density[q] - eg.density[r]) < tolerance,
                          "Physical material sampling differs between solvers");
                    check(ag.vp[q] >= 1800 && ag.density[q] >= 2000, "Air entered acoustic computational grid");
                }
                check(s.advance(12, error), error); finiteField(s.pressureSnapshot());
                const auto vts = folder / "external-acoustic.vts";
                check(Acoustic::writeModelVts(s, vts, error), error);
                auto target = a;
                check(!Acoustic::readModelVts(vts, target, error) && target == a, "VTS silently restored a homogeneous model");
            }
            const auto elasticVts = folder / "external-elastic.vts";
            check(Curvilinear::writeModelVts(e, elasticVts, {}, error), error);
            ModelDocument document;
            check(!Curvilinear::readModelVts(elasticVts, document, error), "Elastic VTS discarded imported material");
            check(e.advance(12, error), error);
            check(std::isfinite(e.diagnostics().maxVelocity) && e.diagnostics().maxVelocity > 0, "Invalid elastic field");
        }
        }
        std::cout << "PASS CPU" << (cuda.available ? " / CUDA" : "") << " SEG-Y air mask / density / IBM / extended header / physical horizons / transactional errors / shared geometry & materials / P1 & DRP / FP32 & FP64 / VTS guard\n";
        return 0;
    } catch (const std::exception &e) { std::cerr << "FAIL: " << e.what() << '\n'; return 1; }
}
