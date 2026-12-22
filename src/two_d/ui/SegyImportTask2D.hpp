#pragma once
#include "ModelReadTask2D.hpp"

namespace SeisWave::Ui {
struct SegyDraft2D {
    Seis2D::Curvilinear::Parameters model;
    std::array<double, 2> range{};
};
class SegyImportTask2D : public ModelReadTask2D<SegyDraft2D> {
    using Parameters = Seis2D::Curvilinear::Parameters;
public:
    struct Request {
        std::filesystem::path vp, vs, density;
        Seis2D::Curvilinear::SegyMaterialImportOptions options;
        double spacing;
        bool acoustic;
    };
    bool start(Request request, const Parameters &draft, std::string &error) {
        return ModelReadTask2D::start([req = std::move(request), draft](
            auto &state, SegyDraft2D &result, std::string &message) mutable {
            using namespace Seis2D::Curvilinear;
            req.options.progress = &state;
            ImportedMaterialGrid grid;
            const bool read = req.acoustic
                ? readAcousticSegyMaterialGrid(req.vp, req.density, req.options, grid, message)
                : readSegyMaterialGrid(req.vp, req.vs, req.density, req.options, grid, message);
            if (!read || state.cancel.load() ||
                !stageSegyMaterialGrid(std::move(grid), draft, req.acoustic, result.model,
                                       message, req.spacing, &state)) return false;
            return req.acoustic || importedVpBounds(result.model, state, result.range);
        }, error, false);
    }
    bool take(Parameters &destination, std::string &error, std::array<double, 2> *range = nullptr) {
        SegyDraft2D result;
        if (!ModelReadTask2D::take(result, error)) return false;
        destination = std::move(result.model);
        if (range) *range = result.range;
        return true;
    }
};
} // namespace SeisWave::Ui
