#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace SeisWave::Ui {
struct GridColorShape2D {
    int x0{}, x1{}, z0{}, z1{}, strideX{1}, strideZ{1};
    bool operator==(const GridColorShape2D &) const = default;
};
// Bounded display-only lattice. Each shared vertex is colored once per published
// field/style generation. Large manual lattices use the caller's original renderer.
class GridColorCache2D {
    GridColorShape2D shape_;
    std::uint64_t generation_{};
    bool valid_{};
    std::vector<int> x_, z_;
    std::vector<std::uint32_t> colors_;
    std::uint64_t evaluations_{};

  public:
    static constexpr std::size_t maxNodes = 512 * 1024;
    template <class ColorAt>
    bool update(GridColorShape2D shape, std::uint64_t generation, ColorAt colorAt) {
        if (shape.x0 >= shape.x1 || shape.z0 >= shape.z1 || shape.strideX < 1 || shape.strideZ < 1)
            return false;
        const auto columns =
            (std::int64_t(shape.x1) - shape.x0 + shape.strideX - 1) / shape.strideX + 1;
        const auto rows =
            (std::int64_t(shape.z1) - shape.z0 + shape.strideZ - 1) / shape.strideZ + 1;
        if (columns > maxNodes || rows > maxNodes || std::uint64_t(columns) * rows > maxNodes)
            return false;
        const bool geometryChanged = !valid_ || shape_ != shape;
        if (geometryChanged) {
            valid_ = false;
            x_.resize(std::size_t(columns));
            z_.resize(std::size_t(rows));
            for (std::size_t x = 0; x < x_.size(); ++x)
                x_[x] = int(std::min<std::int64_t>(shape.x1, std::int64_t(shape.x0) +
                                                                 std::int64_t(x) * shape.strideX));
            for (std::size_t z = 0; z < z_.size(); ++z)
                z_[z] = int(std::min<std::int64_t>(shape.z1, std::int64_t(shape.z0) +
                                                                 std::int64_t(z) * shape.strideZ));
            colors_.resize(x_.size() * z_.size());
        }
        if (geometryChanged || generation_ != generation) {
            valid_ = false;
            for (std::size_t z = 0; z < z_.size(); ++z)
                for (std::size_t x = 0; x < x_.size(); ++x) {
                    colors_[z * x_.size() + x] = colorAt(x_[x], z_[z]);
                    ++evaluations_;
                }
        }
        shape_ = shape;
        generation_ = generation;
        valid_ = true;
        return true;
    }
    const std::vector<int> &x() const { return x_; }
    const std::vector<int> &z() const { return z_; }
    const std::vector<std::uint32_t> &colors() const { return colors_; }
    std::uint64_t evaluations() const { return evaluations_; }
};
} // namespace SeisWave::Ui
