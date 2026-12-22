// Windows standalone profile: use a fresh process per backend/model.
#include "Seis2D/CurvilinearSolver2D.hpp"
#include "Seis2D/SegyMaterialImport2D.hpp"
#include "../src/two_d/MemoryBudget2D.hpp"
#include <windows.h>
#include <psapi.h>
#include <dxgi1_4.h>
#include <wrl/client.h>
#ifdef SEIS3D_HAS_CUDA
#include <cuda_runtime_api.h>
#endif
#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace {
using namespace Seis2D::Curvilinear;
using Clock = std::chrono::steady_clock;
using Microsoft::WRL::ComPtr;
double elapsed(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now()-start).count();
}
void check(bool ok, const std::string &message) {
    if (!ok) throw std::runtime_error(message);
}
struct Sample {
    std::uint64_t working{}, privateBytes{}, local{}, lifetimePeak{}, samples{}, gpuSamples{};
};
class Monitor {
    ComPtr<IDXGIAdapter3> adapter;
    UINT node{};
    Sample peak;
    void sample() {
        PROCESS_MEMORY_COUNTERS_EX mem{};
        if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&mem), sizeof(mem))) {
            peak.working = (std::max)(peak.working, std::uint64_t(mem.WorkingSetSize));
            peak.privateBytes = (std::max)(peak.privateBytes, std::uint64_t(mem.PrivateUsage));
            peak.lifetimePeak = mem.PeakWorkingSetSize;
            ++peak.samples;
        }
        DXGI_QUERY_VIDEO_MEMORY_INFO info{};
        if (adapter && SUCCEEDED(adapter->QueryVideoMemoryInfo(node, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info))) {
            peak.local = (std::max)(peak.local, info.CurrentUsage);
            ++peak.gpuSamples;
        }
    }
public:
    explicit Monitor(int device) {
#ifdef SEIS3D_HAS_CUDA
        if (device < 0) return;
        cudaDeviceProp prop{};
        if (cudaGetDeviceProperties(&prop, device) != cudaSuccess || !prop.luidDeviceNodeMask) return;
        ComPtr<IDXGIFactory4> factory;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return;
        LUID luid{};
        std::memcpy(&luid, prop.luid, sizeof(luid));
        if (FAILED(factory->EnumAdapterByLuid(luid, IID_PPV_ARGS(&adapter)))) return;
        while (!(prop.luidDeviceNodeMask & (1u << node))) ++node;
#else
        (void)device;
#endif
    }
    template<class Action>
    double measure(std::ostream &out, const char *name, int steps, Action action) {
        peak = {};
        sample();
        std::jthread sampler([&](std::stop_token stop) {
            while (!stop.stop_requested()) {
                sample();
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
        });
        const auto start = Clock::now();
        action();
        const double ms = elapsed(start);
        sampler.request_stop();
        sampler.join();
        sample();
        check(peak.samples > 0, "Process counters unavailable");
        out << name << ',' << ms << ',' << steps << ',' << peak.working << ',' << peak.privateBytes
            << ',' << peak.lifetimePeak << ',' << peak.samples << ',';
        if (peak.gpuSamples) out << peak.local;
        out << ',' << peak.gpuSamples << '\n';
        return ms;
    }
};
} // namespace

int wmain(int argc, wchar_t **argv) try {
    check(argc == 2 || argc == 5, "Usage: seis2d_session_profile CPU|CUDA [Vp.sgy Vs.sgy density_g_cc.sgy] (5 m)");
    const bool gpu = std::wstring(argv[1]) == L"CUDA";
    check(gpu || std::wstring(argv[1]) == L"CPU", "Expected CPU or CUDA");
    const auto kind = gpu ? BackendKind3D::Cuda : BackendKind3D::Cpu;
    const auto available = Seis3D::Curvilinear::queryBackend3D(kind);
    check(available.available, available.description);
    Monitor monitor(gpu ? available.cudaDevice : -1);
    const auto folder = std::filesystem::path(SEIS3D_OUTPUT_ROOT) / "validation/session-profile" /
                        (argc == 5 ? "external" : "synthetic") / (gpu ? "CUDA" : "CPU");
    std::filesystem::create_directories(folder);
    std::ofstream out(folder / "stages.csv");
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out << std::setprecision(12) << "stage,ms,steps,working_set_max_B,private_commit_max_B,process_working_set_peak_B,samples,local_gpu_max_B,gpu_samples\n";
    Parameters p;
    std::string error;
    p.nx = 2048; p.nz = 1024; p.spacing = 5;
    p.relief = 15; p.wavelength = 600;
    if (argc == 5) monitor.measure(out, "import", 0, [&] {
        ImportedMaterialGrid grid;
        SegyImportProgress progress;
        const auto free = Seis3D::Curvilinear::queryBackendMemory3D(BackendKind3D::Cpu).hostAvailableBytes;
        progress.limit = free - free/5;
        check(readSegyMaterialGrid(argv[2], argv[3], argv[4], {5,5,0,0,true,&progress}, grid, error), error);
        Parameters next;
        check(stageSegyMaterialGrid(std::move(grid), p, false, next, error, 5, &progress), error);
        p = std::move(next);
    });
    p.precision = Precision::Float32;
    p.absorber = Absorber::CfsPml;
    p.externalAbsorption = true;
    p.spongeX = p.spongeZ = 24;
    p.frequency = 30; p.cfl = .45; p.maxSteps = 40; p.duration = 1;
    p.sourceX = p.nx/2; p.sourceZ = 20; p.receiverStart = 0;
    p.receiverCount = (std::min)(516, p.nx);
    p.receiverStride = (p.nx-1)/(p.receiverCount-1);
    p.receiverDepth = 0;
    const ComputeSettings3D settings{int((std::min)(8u,(std::max)(1u,std::thread::hardware_concurrency()))),
                                     gpu ? available.cudaDevice : -1};
    Simulation sim;
    const auto initialize = [&] { check(sim.initialize(p, error, kind, settings), error); };
    monitor.measure(out, "initialize", 0, initialize);
    check(sim.backend().kind == kind, "Backend changed");
    monitor.measure(out, "warmup", 4, [&] { check(sim.advance(4, error), error); });
    std::array<double,3> batches{};
    for (auto &ms : batches)
        ms = monitor.measure(out, "advance", 12, [&] { check(sim.advance(12, error),error); });
    check(sim.step() == 40 && sim.diagnostics().finite, "Incomplete or nonfinite simulation");
    std::sort(batches.begin(),batches.end());
    const double stepMs = batches[1]/12;
    const auto budget = Detail::rebuildBudget(p, kind, &sim.parameters(), kind);
    const auto nodes = sim.grid().coordinates.size();
    const auto diagnostics = sim.diagnostics();
    monitor.measure(out, "reset_same", 0, initialize);
    check(sim.step() == 0 && sim.initialized(), "Reuse failed");
    // The interactive background rebuild holds the active solver until a fresh
    // candidate succeeds. Re-initializing sim alone may only clear its arrays.
    Simulation candidate;
    monitor.measure(out, "rebuild_overlap", 0, [&] {
        check(candidate.initialize(p, error, kind, settings), error);
    });
    check(candidate.initialized() && candidate.step() == 0 && sim.initialized() &&
          sim.grid().coordinates.data() != candidate.grid().coordinates.data(),
          "Expected two independent grids during rebuild");
    out.close();
    std::ofstream info(folder / "summary.csv");
    info.exceptions(std::ios::badbit | std::ios::failbit);
    info << "nx,nz,h_m,backend,precision,workers,device,receivers,grid_nodes,dt_s,median_ms_step,Mnodes_s,host_arrays_B,device_arrays_B,rebuild_host_budget_B,rebuild_device_budget_B\n"
         << std::setprecision(12) << p.nx << ',' << p.nz << ',' << p.spacing << ',' << (gpu?"CUDA":"CPU")
         << ",FP32," << sim.backend().workerThreads << ',' << settings.cudaDevice << ',' << p.receiverCount
         << ',' << nodes << ',' << sim.dt() << ',' << stepMs << ',' << nodes/(stepMs*1000) << ','
         << diagnostics.residentHostArrayBytes << ',' << diagnostics.residentDeviceBytes << ','
         << budget.hostBytes << ',' << budget.deviceBytes << '\n';
    info.close();
    std::cout << (gpu?"CUDA":"CPU") << " " << p.nx << "x" << p.nz << " median " << stepMs << " ms/step\n";
    return 0;
} catch(const std::exception &e) { std::cerr << e.what() << '\n'; return 1; }
