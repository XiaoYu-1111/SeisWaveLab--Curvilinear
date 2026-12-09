#include "Seis2D/AsyncSimulation2D.hpp"
#include "SeisCommon/BackgroundRunner.hpp"
#include <algorithm>
#include <chrono>
namespace Seis2D::Curvilinear {
namespace {
using Clock = std::chrono::steady_clock;
double elapsed(Clock::time_point begin) {
    return std::chrono::duration<double, std::milli>(Clock::now() - begin).count();
}
struct Publication {
    Diagnostics diagnostics;
    int step{};
    std::vector<Receiver> delta;
    std::vector<float> frame;
    int component{-1};
    bool includeAbsorber{};
    double computeMs{}, transferMs{};
    int advanced{};
    std::string error;
};
struct InitializationPublication {
    std::unique_ptr<Simulation> model;
    bool cancelled{};
    std::string error;
};
} // namespace
struct AsyncSimulation::Impl {
    std::unique_ptr<Simulation> core{std::make_unique<Simulation>()};
    mutable SeisWave::BackgroundRunner<Publication> worker;
    SeisWave::BackgroundRunner<InitializationPublication> builder;
    std::optional<InitializationPublication> candidate;
    bool cancelBuild{};
    Diagnostics diagnostics;
    BackendInfo3D backend;
    int step{}, total{};
    double dt{}, recordDt{};
    bool initialized{};
    std::vector<Receiver> receivers;
    mutable std::vector<float> frame;
    mutable int requested{-1}, component{-1}, frameStep{-1};
    mutable bool requestedAbsorber{}, frameAbsorber{};
    BackgroundTiming timing;
    std::string workerError;
    mutable std::uint64_t frameRevision{1};
    void refresh() {
        initialized = core->initialized();
        if (!initialized)
            return;
        diagnostics = core->diagnostics();
        backend = core->backend();
        step = core->step();
        total = core->totalSteps();
        dt = core->dt();
        recordDt = core->recordDt();
        receivers = core->receivers();
        frameStep = -1;
    }
    void apply(Publication &&p) {
        diagnostics = p.diagnostics;
        step = p.step;
        for (std::size_t i = 0; i < receivers.size(); ++i) {
            auto &out = receivers[i];
            const auto &d = p.delta[i];
            out.vx.insert(out.vx.end(), d.vx.begin(), d.vx.end());
            out.vz.insert(out.vz.end(), d.vz.begin(), d.vz.end());
        }
        if (p.component >= 0) {
            frame = std::move(p.frame);
            component = p.component;
            frameAbsorber = p.includeAbsorber;
            frameStep = step;
            ++frameRevision;
        }
        timing.computeMs += p.computeMs;
        timing.transferMs += p.transferMs;
        ++timing.batches;
        timing.steps += p.advanced;
        workerError = std::move(p.error);
    }
};
AsyncSimulation::AsyncSimulation() : impl_(std::make_unique<Impl>()) {}
AsyncSimulation::~AsyncSimulation() {
    try {
        cancelInitialization();
        impl_->builder.wait();
        impl_->candidate.reset();
        synchronize();
    } catch (...) {
    }
}
void AsyncSimulation::synchronize() {
    if (auto p = impl_->worker.wait())
        impl_->apply(std::move(*p));
}
void AsyncSimulation::pause() { impl_->worker.cancel(); }
bool AsyncSimulation::busy() const { return impl_->worker.busy(); }
bool AsyncSimulation::poll(std::string &e) {
    auto &s = *impl_;
    try {
        if (auto p = s.worker.poll())
            s.apply(std::move(*p));
    } catch (const std::exception &exception) {
        e = exception.what();
        return false;
    }
    if (!s.workerError.empty()) {
        e = std::exchange(s.workerError, {});
        return false;
    }
    return true;
}
BackgroundTiming AsyncSimulation::backgroundTiming() const { return impl_->timing; }
bool AsyncSimulation::queue(int count, double budget) {
    auto &s = *impl_;
    if (!s.initialized || completed() || s.worker.busy() || initializing())
        return false;
    std::vector<std::size_t> counts;
    for (const auto &r : s.receivers)
        counts.push_back(r.vx.size());
    const int requested = s.requested;
    const bool includeAbsorber = s.requestedAbsorber;
    return s.worker.submit([&s, counts = std::move(counts), requested, includeAbsorber,
                            count = std::clamp(count, 1, 8),
                            budget](const std::atomic_bool &cancel) {
        Publication p;
        auto begin = Clock::now();
        const int before = s.core->step();
        for (int i = 0; i < count && !cancel && !s.core->completed(); ++i) {
            if (!s.core->advance(1, p.error))
                break;
            if (elapsed(begin) >= budget)
                break;
        }
        p.computeMs = elapsed(begin);
        p.advanced = s.core->step() - before;
        begin = Clock::now();
        p.step = s.core->step();
        p.diagnostics = s.core->diagnostics();
        const auto &source = s.core->receivers();
        p.delta.resize(source.size());
        for (std::size_t i = 0; i < source.size(); ++i) {
            p.delta[i].vx.assign(source[i].vx.begin() + counts[i], source[i].vx.end());
            p.delta[i].vz.assign(source[i].vz.begin() + counts[i], source[i].vz.end());
        }
        if (requested >= 0) {
            std::string error;
            if (s.core->readFrame(requested, p.frame, error, includeAbsorber)) {
                p.component = requested;
                p.includeAbsorber = includeAbsorber;
            } else if (p.error.empty())
                p.error = error;
        }
        p.transferMs = elapsed(begin);
        return p;
    });
}
bool AsyncSimulation::initialize(const Parameters &p, std::string &e, BackendKind3D b,
                                 const ComputeSettings3D &c) {
    cancelInitialization();
    impl_->builder.wait();
    impl_->candidate.reset();
    impl_->cancelBuild = false;
    synchronize();
    const bool okay = impl_->core->initialize(p, e, b, c);
    impl_->refresh();
    if (okay) {
        impl_->requested = -1;
        impl_->timing = {};
        impl_->workerError.clear();
    }
    return okay;
}
bool AsyncSimulation::requestInitialize(const Parameters &p, std::string &error,
                                        BackendKind3D backend, const ComputeSettings3D &compute) {
    auto &s = *impl_;
    if (initializing()) {
        error = "A model initialization is already in progress.";
        return false;
    }
    s.worker.cancel();
    s.cancelBuild = false;
    const bool submitted =
        s.builder.submit([p, backend, compute](const std::atomic_bool &cancelled) {
            InitializationPublication result;
            if (cancelled) {
                result.cancelled = true;
                return result;
            }
            auto model = std::make_unique<Simulation>();
            if (model->initialize(p, result.error, backend, compute))
                result.model = std::move(model);
            if (cancelled) {
                result.model.reset();
                result.error.clear();
                result.cancelled = true;
            }
            return result;
        });
    if (!submitted) {
        error = "Could not enqueue model initialization.";
        return false;
    }
    error.clear();
    return true;
}
bool AsyncSimulation::initializing() const {
    return impl_->builder.busy() || impl_->candidate.has_value();
}
bool AsyncSimulation::initializationCancellationRequested() const {
    return initializing() && impl_->cancelBuild;
}
void AsyncSimulation::cancelInitialization() {
    if (!initializing())
        return;
    impl_->cancelBuild = true;
    impl_->builder.cancel();
}
InitializationUpdate AsyncSimulation::pollInitialization(std::string &error) {
    auto &s = *impl_;
    error.clear();
    if (!initializing())
        return InitializationUpdate::Idle;
    try {
        if (!s.candidate) {
            if (auto value = s.builder.poll())
                s.candidate = std::move(*value);
            else
                return InitializationUpdate::Pending;
        }
        if (s.cancelBuild || s.candidate->cancelled) {
            s.candidate.reset();
            s.cancelBuild = false;
            return InitializationUpdate::Cancelled;
        }
        if (!s.candidate->model) {
            error =
                s.candidate->error.empty() ? "Model initialization failed." : s.candidate->error;
            s.candidate.reset();
            s.cancelBuild = false;
            return InitializationUpdate::Failed;
        }
        // The propagation worker can still be publishing its last accepted step.
        // Drain that publication before changing the core pointer it references.
        if (s.worker.busy()) {
            s.worker.cancel();
            if (auto value = s.worker.poll())
                s.apply(std::move(*value));
            if (s.worker.busy())
                return InitializationUpdate::Pending;
        }
        s.core = std::move(s.candidate->model);
        s.candidate.reset();
        s.cancelBuild = false;
        s.refresh();
        s.requested = -1;
        s.timing = {};
        s.workerError.clear();
        return InitializationUpdate::Applied;
    } catch (const std::exception &e) {
        error = e.what();
        s.candidate.reset();
        s.cancelBuild = false;
        return InitializationUpdate::Failed;
    }
}
bool AsyncSimulation::advance(int n, std::string &e) {
    if (initializing()) {
        e = "Wait for model initialization or cancel it before stepping.";
        return false;
    }
    synchronize();
    const bool okay = impl_->core->advance(n, e);
    impl_->refresh();
    return okay;
}
bool AsyncSimulation::reset(std::string &e) {
    if (initializing()) {
        e = "Wait for model initialization or cancel it before resetting.";
        return false;
    }
    synchronize();
    const bool okay = impl_->core->reset(e);
    impl_->refresh();
    impl_->timing = {};
    impl_->workerError.clear();
    return okay;
}
bool AsyncSimulation::initialized() const { return impl_->initialized; }
bool AsyncSimulation::completed() const {
    return impl_->initialized && impl_->step >= impl_->total;
}
int AsyncSimulation::step() const { return impl_->step; }
int AsyncSimulation::totalSteps() const { return impl_->total; }
double AsyncSimulation::dt() const { return impl_->dt; }
double AsyncSimulation::recordDt() const { return impl_->recordDt; }
const Parameters &AsyncSimulation::parameters() const {
    static const Parameters unbuilt;
    return impl_->initialized ? impl_->core->parameters() : unbuilt;
}
const Grid &AsyncSimulation::grid() const {
    static const Grid unbuilt;
    return impl_->initialized ? impl_->core->grid() : unbuilt;
}
const Diagnostics &AsyncSimulation::diagnostics() const { return impl_->diagnostics; }
const std::vector<Receiver> &AsyncSimulation::receivers() const { return impl_->receivers; }
BackendInfo3D AsyncSimulation::backend() const { return impl_->backend; }
bool AsyncSimulation::readFrameIfChanged(int c, std::vector<float> &out, std::string &e,
                                         std::uint64_t &revision, bool includeAbsorber) const {
    auto &s = *impl_;
    s.requested = c;
    s.requestedAbsorber = includeAbsorber;
    if (s.frameStep != s.step || s.component != c || s.frameAbsorber != includeAbsorber) {
        if (s.worker.busy()) {
            e.clear();
            return false;
        }
        if (!s.core->readFrame(c, s.frame, e, includeAbsorber))
            return false;
        s.component = c;
        s.frameAbsorber = includeAbsorber;
        s.frameStep = s.step;
        ++s.frameRevision;
    }
    e.clear();
    if (revision == s.frameRevision && out.size() == s.frame.size()) {
        ++s.timing.frameCacheHits;
        return true;
    }
    out = s.frame;
    revision = s.frameRevision;
    ++s.timing.frameCopies;
    s.timing.frameCopyBytes += s.frame.size() * sizeof(float);
    return true;
}
bool AsyncSimulation::readFrame(int c, std::vector<float> &out, std::string &e,
                                bool includeAbsorber) const {
    std::uint64_t revision = 0;
    return readFrameIfChanged(c, out, e, revision, includeAbsorber);
}
Snapshot AsyncSimulation::snapshot(bool includeMemories) const {
    const_cast<AsyncSimulation *>(this)->synchronize();
    return impl_->core->snapshot(includeMemories);
}
AsyncSimulation::operator const Simulation &() const {
    const_cast<AsyncSimulation *>(this)->synchronize();
    return *impl_->core;
}
} // namespace Seis2D::Curvilinear
