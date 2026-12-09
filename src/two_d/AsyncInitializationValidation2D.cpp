#include "Seis2D/AsyncSimulation2D.hpp"
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <thread>
using namespace Seis2D::Curvilinear;
namespace {
void check(bool okay, const std::string &message) {
    if (!okay)
        throw std::runtime_error(message);
}
InitializationUpdate finish(AsyncSimulation &s, std::string &error) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    InitializationUpdate update = InitializationUpdate::Pending;
    while (update == InitializationUpdate::Pending && std::chrono::steady_clock::now() < end) {
        update = s.pollInitialization(error);
        std::this_thread::yield();
    }
    check(update != InitializationUpdate::Pending, "Background initialization timed out");
    return update;
}
Parameters model() {
    Parameters p;
    p.nx = 61;
    p.nz = 71;
    p.spacing = 3;
    p.relief = 5;
    p.wavelength = 100;
    p.frequency = 10;
    p.sourceX = 30;
    p.sourceZ = 15;
    p.receiverCount = 3;
    p.receiverStart = 10;
    p.receiverStride = 10;
    p.duration = .05;
    p.maxSteps = 20;
    p.absorber = Absorber::CfsPml;
    p.externalAbsorption = true;
    return p;
}
} // namespace
int main() {
    try {
        std::string error;
        const auto gpu = Seis3D::Curvilinear::queryBackend3D(BackendKind3D::Cuda);
        for (auto backend : {BackendKind3D::Cpu, BackendKind3D::Cuda}) {
            if (backend == BackendKind3D::Cuda && !gpu.available)
                continue;
            for (auto precision : {Precision::Float64, Precision::Float32}) {
                for (bool attenuation : {false, true}) {
                    AsyncSimulation s;
                    check(!s.initialized() && s.grid().coordinates.empty() && s.parameters().nx > 0,
                          "Unbuilt presentation snapshot was unsafe");
                    auto p = model();
                    p.precision = precision;
                    p.attenuation.enabled = attenuation;
                    p.attenuation.mechanisms = 3;
                    p.attenuation.minFrequency = 5;
                    p.attenuation.maxFrequency = 60;
                    p.attenuation.referenceFrequency = 10;
                    check(s.requestInitialize(p, error, backend, {1, -1}), error);
                    check(s.initializing() && !s.initialized(),
                          "Request synchronously replaced the empty model");
                    check(finish(s, error) == InitializationUpdate::Applied, error);
                    check(s.initialized() && !s.initializing() && s.parameters() == p &&
                              s.step() == 0,
                          "Completed initialization not committed");
                    check(s.advance(4, error), error);
                    Simulation reference;
                    check(reference.initialize(p, error, backend, {1, -1}) &&
                              reference.advance(4, error),
                          error);
                    const auto result = s.snapshot(true), expected = reference.snapshot(true);
                    check(result.fields == expected.fields && result.memory == expected.memory &&
                              result.boundaryMemory == expected.boundaryMemory &&
                              result.syy == expected.syy,
                          "Background model build changed physical/GSLS/PML state relative to "
                          "synchronous initialization");
                    for (std::size_t trace = 0; trace < s.receivers().size(); ++trace)
                        check(s.receivers()[trace].vx == reference.receivers()[trace].vx &&
                                  s.receivers()[trace].vz == reference.receivers()[trace].vz,
                              "Background model build changed physical receiver records");
                    const auto fields = result.fields;
                    const auto records = s.receivers().front().vz;
                    const auto active = s.parameters();
                    auto invalid = p;
                    invalid.receiverStart = p.nx;
                    check(s.requestInitialize(invalid, error, backend, {1, -1}), error);
                    check(s.parameters() == active && s.receivers().front().vz == records,
                          "Pending build modified active data");
                    check(finish(s, error) == InitializationUpdate::Failed && !error.empty(),
                          "Bad initialization was accepted");
                    check(s.parameters() == active && s.snapshot().fields == fields &&
                              s.receivers().front().vz == records,
                          "Failed initialization lost active results");
                    auto next = p;
                    next.nx = 81;
                    next.nz = 91;
                    next.frequency = 12;
                    check(s.requestInitialize(next, error, backend, {1, -1}), error);
                    check(!s.requestInitialize(p, error, backend, {1, -1}),
                          "Parallel initialization request accepted");
                    s.cancelInitialization();
                    check(s.initializationCancellationRequested(),
                          "Cancellation request was not visible");
                    check(finish(s, error) == InitializationUpdate::Cancelled,
                          "Cancelled build was committed");
                    check(s.parameters() == active && s.snapshot().fields == fields,
                          "Cancellation destroyed the old model");
                    // An outstanding propagation publication must be drained before commit.
                    check(s.queue(2, 100), "Could not enqueue old-model propagation");
                    check(s.requestInitialize(next, error, backend, {1, -1}), error);
                    check(finish(s, error) == InitializationUpdate::Applied, error);
                    check(s.parameters() == next && s.step() == 0 &&
                              s.grid().vp.precision() == precision,
                          "Rebuild committed wrong model or precision");
                    check(s.advance(3, error), error);
                    // Explicit synchronous initialization cancels any outstanding async candidate.
                    check(s.requestInitialize(p, error, backend, {1, -1}), error);
                    check(s.initialize(next, error, backend, {1, -1}) && !s.initializing() &&
                              s.parameters() == next,
                          "Synchronous/async lifecycle mismatch");
                }
            }
        }
        std::cout << "PASS CPU" << (gpu.available ? " / CUDA" : "")
                  << " background model initialization, FP32/FP64: empty/pending/success, "
                     "failed/cancelled rollback, duplicate requests, propagation drain and "
                     "synchronous interop; elastic/GSLS3 + external CFS-PML state and raw records "
                     "equal synchronous initialization\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
