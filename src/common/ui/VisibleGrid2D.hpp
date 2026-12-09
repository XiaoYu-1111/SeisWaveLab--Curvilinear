#pragma once
#include <algorithm>
#include <cmath>

namespace SeisWave::Ui {
struct VisibleGridRange2D {
    int x0{}, x1{}, z0{}, z1{}; // Inclusive node bounds; cells end before x1/z1.
    bool empty() const { return x0 >= x1 || z0 >= z1; }
};

// Display-only culling for x=i*h and strictly increasing depth down each column.
// Every cell touching the physical viewport is retained. A bent/normal-aligned
// mapping with a depth-dependent X coordinate needs a different visibility query.
template <class DepthAt>
VisibleGridRange2D visibleVerticalGrid2D(int x0, int x1, int z0, int z1, double spacing,
                                         double left, double right, double top, double bottom,
                                         DepthAt depthAt, int strideX = 1) {
    if (x0 >= x1 || z0 >= z1 || !std::isfinite(spacing) || spacing <= 0 || !std::isfinite(left) ||
        !std::isfinite(right) || !std::isfinite(top) || !std::isfinite(bottom) || left > right ||
        top > bottom || right < x0 * spacing || left > x1 * spacing)
        return {};
    strideX = std::max(1, strideX);
    const int rawBegin =
        static_cast<int>(std::clamp(std::floor(left / spacing) - 1, double(x0), double(x1)));
    const int rawEnd =
        static_cast<int>(std::clamp(std::ceil(right / spacing) + 1, double(x0), double(x1)));
    const int begin = x0 + ((rawBegin - x0) / strideX) * strideX;
    const int end = std::min(x1, x0 + ((rawEnd - x0 + strideX - 1) / strideX) * strideX);
    int first = z1, last = z0;
    for (int x = begin; x <= end; ++x) {
        const auto lowerBound = [&](double depth) {
            int low = z0, high = z1;
            while (low < high) {
                const int middle = low + (high - low) / 2;
                if (depthAt(x, middle) < depth)
                    low = middle + 1;
                else
                    high = middle;
            }
            return low;
        };
        first = std::min(first, std::max(z0, lowerBound(top) - 1));
        last = std::max(last, std::min(z1, lowerBound(bottom) + 1));
    }
    return {begin, end, first, last};
}

inline int alignedGridStart2D(int node, int base, int stride) {
    stride = std::max(1, stride);
    return base + ((node - base) / stride) * stride;
}
inline int visibleNodeCount2D(double extent, double spacing, int maximum) {
    if (!std::isfinite(extent) || extent < 0 || !std::isfinite(spacing) || spacing <= 0)
        return maximum;
    return static_cast<int>(std::clamp(std::ceil(extent / spacing), 1., double(maximum)));
}
} // namespace SeisWave::Ui
