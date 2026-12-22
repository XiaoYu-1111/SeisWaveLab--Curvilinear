#pragma once
#include "Seis2D/SegyMaterialImport2D.hpp"
#include "SeisCommon/VtsModelIo.hpp"

namespace Seis2D::Curvilinear {
void storeSegyReference(SeisWave::VtsModel::Arrays &, const Parameters &, bool shear);
void restoreSegyReference(const SeisWave::VtsModel::Arrays &, const std::filesystem::path &model,
                          Parameters &, bool shear, SegyImportProgress *progress = nullptr);

// Point fields are streamed, while metadata remains resident during reference resolution.
class VtsReadTracker {
    SegyImportProgress *state;
    std::uint64_t total{}, offset{};
public:
    explicit VtsReadTracker(SegyImportProgress *progress) : state(progress) {
        if (!state) return;
        state->metadataBytes = 0;
        state->bytes.store(0);
        state->percent.store(0);
        state->readingVts.store(true);
        check();
    }
    void check() const {
        if (state && state->cancel.load()) throw std::runtime_error("VTS load cancelled.");
    }
    std::function<void(std::size_t)> metadata(std::size_t count) {
        if (!state) return {};
        check();
        state->metadataBytes += count * sizeof(double);
        state->bytes.store(state->metadataBytes);
        if (state->limit && state->metadataBytes > state->limit)
            throw std::runtime_error("VTS metadata exceeds the import memory budget.");
        return [this](std::size_t) { check(); };
    }
    void points(std::size_t count) { total = count; }
    std::function<void(std::size_t)> block(std::size_t count) {
        if (!state) return {};
        const auto base = offset;
        offset += count;
        return [this, base](std::size_t n) {
            check();
            state->percent.store(int(100 * (base + n) / total));
        };
    }
};
}
