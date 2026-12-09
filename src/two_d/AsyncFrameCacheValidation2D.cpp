#include "Seis2D/AsyncSimulation2D.hpp"
#include <chrono>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <thread>
using namespace Seis2D::Curvilinear;
namespace {
void check(bool okay, const std::string &message) {
    if (!okay)
        throw std::runtime_error(message);
}
} // namespace
int main() {
    try {
        Parameters p;
        p.nx = 161;
        p.nz = 101;
        p.spacing = 5;
        p.frequency = 10;
        p.sourceX = 80;
        p.sourceZ = 10;
        p.receiverStart = 10;
        p.receiverCount = 5;
        p.receiverStride = 20;
        p.maxSteps = 100;
        p.duration = .1;
        p.relief = 0;
        AsyncSimulation s;
        std::string error;
        check(s.initialize(p, error, BackendKind3D::Cpu, {1, -1}), error);
        std::vector<float> frame, reference;
        std::uint64_t stamp = 0;
        check(s.readFrameIfChanged(0, frame, error, stamp), error);
        const auto initialStamp = stamp;
        const auto bytes = s.backgroundTiming().frameCopyBytes;
        for (int i = 0; i < 500; ++i)
            check(s.readFrameIfChanged(0, frame, error, stamp), error);
        check(stamp == initialStamp && s.backgroundTiming().frameCopyBytes == bytes &&
                  s.backgroundTiming().frameCacheHits == 500,
              "Unchanged UI frame was recopied");
        check(s.readFrame(0, reference, error) && frame == reference,
              "Cached frame differs from legacy API");
        check(s.advance(3, error), error);
        check(s.readFrameIfChanged(0, frame, error, stamp) && stamp != initialStamp,
              "Synchronous advance did not invalidate cache");
        check(s.readFrame(0, reference, error) && frame == reference,
              "Updated cached frame differs");
        auto previous = stamp;
        check(s.readFrameIfChanged(1, frame, error, stamp) && stamp != previous,
              "Component switch did not invalidate cache");
        previous = stamp;
        check(s.readFrameIfChanged(1, frame, error, stamp, true) && stamp != previous,
              "Domain switch did not invalidate cache");
        previous = stamp;
        check(s.reset(error) && s.readFrameIfChanged(1, frame, error, stamp, true) &&
                  stamp != previous,
              "Reset reused stale frame");
        check(s.queue(2, 100), "Could not enqueue background steps");
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (s.busy() && std::chrono::steady_clock::now() < deadline) {
            check(s.poll(error), error);
            std::this_thread::yield();
        }
        check(!s.busy() && s.step() > 0 && s.backgroundTiming().steps > 0,
              "Background advance did not finish");
        check(s.readFrameIfChanged(1, frame, error, stamp, true) && stamp != previous,
              "Background publication reused stale frame");
        check(s.readFrame(1, reference, error, true) && frame == reference,
              "Published cached frame differs from core");
        const auto timing = s.backgroundTiming();
        auto invalid = p;
        invalid.receiverStart = p.nx;
        check(!s.initialize(invalid, error) && s.parameters() == p &&
                  s.backgroundTiming().computeMs == timing.computeMs &&
                  s.backgroundTiming().steps == timing.steps,
              "Failed rebuild discarded the previous session timing");
        auto changed = p;
        changed.vp = 3200;
        check(s.initialize(changed, error) && s.readFrameIfChanged(0, frame, error, stamp), error);
        for (float value : frame)
            check(value == 0, "New session reused old wavefield");
        // A caller clearing its vector must be repopulated, even if its stamp is current.
        frame.clear();
        check(s.readFrameIfChanged(0, frame, error, stamp) && !frame.empty(),
              "Cleared UI cache was not repopulated");
        std::cout << "PASS async frame cache: 500 unchanged reads copied zero extra bytes; "
                     "synchronous/background advance, component/domain switches, reset/rebuild and "
                     "cleared caches; failed rebuild preserves session timing\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
