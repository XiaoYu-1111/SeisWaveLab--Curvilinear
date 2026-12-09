#include "ElasticSourcePicking2D.hpp"
#include <iostream>
#include <stdexcept>
using namespace Seis2D::Curvilinear;
namespace {
void check(bool okay, const std::string &message) {
    if (!okay)
        throw std::runtime_error(message);
}
} // namespace
int main() {
    try {
        std::string error;
        Parameters p;
        p.nx = 61;
        p.nz = 81;
        p.spacing = 2;
        p.relief = 12;
        p.wavelength = 90;
        p.frequency = 5;
        p.sourceX = 30;
        p.sourceZ = 15;
        p.receiverCount = 1;
        p.receiverStart = 30;
        p.maxSteps = 2;
        p.duration = .01;
        for (auto precision : {Precision::Float64, Precision::Float32}) {
            p.precision = precision;
            Simulation s;
            check(s.initialize(p, error, BackendKind3D::Cpu, {1, -1}), error);
            const auto &g = s.grid();
            for (bool moment : {false, true}) {
                auto source = p;
                source.source.kind = moment ? SeisWave::SourceKind::IsotropicMoment
                                            : SeisWave::SourceKind::DirectionalForce;
                const int margin = moment ? 5 : 2, top = moment ? 5 : 0;
                for (int i : {5, 17, 30, 55})
                    for (int k : {7, 21, 60}) {
                        auto position = g.coordinates[g.modelIndex(i, k)];
                        const std::array<double, 2> point{position[0] + .57, position[1] + .63};
                        auto pick = SeisWave::Ui::pickElasticSource(g, source, point);
                        check(bool(pick), "Valid solid point could not be selected");
                        double brute = std::numeric_limits<double>::infinity();
                        for (int x = margin; x < p.nx - margin; ++x)
                            for (int z = top; z < p.nz - margin; ++z) {
                                const auto node = g.coordinates[g.modelIndex(x, z)];
                                brute = std::min(
                                    brute, std::hypot(node[0] - point[0], node[1] - point[1]));
                            }
                        check(std::abs(std::hypot(pick.position[0] - point[0],
                                                  pick.position[1] - point[1]) -
                                       brute) < 1e-9,
                              "Source selection was not the closest permitted physical node");
                    }
                const auto surface = g.coordinates[g.modelIndex(30, 0)];
                check(!SeisWave::Ui::pickElasticSource(g, source, {surface[0], surface[1] - 1}),
                      "Air above terrain was selectable");
                check(!SeisWave::Ui::pickElasticSource(g, source, {-1, 20}),
                      "Point left of model was selectable");
                check(!SeisWave::Ui::pickElasticSource(g, source, {20, 1000}),
                      "Point below model was selectable");
                check(!SeisWave::Ui::pickElasticSource(
                          g, source, {std::numeric_limits<double>::quiet_NaN(), 20}),
                      "NaN point was selectable");
            }
            auto staged = p;
            staged.frequency += 1;
            check(SeisWave::Ui::sameElasticGeometry(p, staged),
                  "Frequency edit incorrectly blocked geometry selection");
            staged.spacing += 1;
            check(!SeisWave::Ui::sameElasticGeometry(p, staged),
                  "Pending grid change allowed stale geometry picking");
        }
        std::cout << "PASS elastic source picking: curved physical geometry, force/explosion "
                     "margins, exact nearest-node comparison, air/outside/NaN rejection, "
                     "FP32/FP64, geometry versus frequency edits\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
