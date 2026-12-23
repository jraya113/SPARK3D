#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <algorithm>
#include <cmath>

namespace spark3d::viewport {

/// Calls `visit(x, y, z)` for every pixel of a square picture whose middle is inside a triangle, with the
/// z that the triangle has there. X and Y of the corners are in pixels.
template <typename Visit>
void ForEachPixel(const kernel::Vec3& a, const kernel::Vec3& b, const kernel::Vec3& c, int size, Visit visit) {
    const double area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    if (std::abs(area) < 1.0e-9) {
        return;
    }
    const int x0 = std::max(0, static_cast<int>(std::ceil(std::min({a.x, b.x, c.x}) - 0.5)));
    const int x1 = std::min(size - 1, static_cast<int>(std::floor(std::max({a.x, b.x, c.x}) - 0.5)));
    const int y0 = std::max(0, static_cast<int>(std::ceil(std::min({a.y, b.y, c.y}) - 0.5)));
    const int y1 = std::min(size - 1, static_cast<int>(std::floor(std::max({a.y, b.y, c.y}) - 0.5)));
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            const double px = x + 0.5 - a.x;
            const double py = y + 0.5 - a.y;
            const double u = (px * (c.y - a.y) - py * (c.x - a.x)) / area;
            const double v = ((b.x - a.x) * py - (b.y - a.y) * px) / area;
            if (u >= 0.0 && v >= 0.0 && u + v <= 1.0) {
                visit(x, y, a.z + u * (b.z - a.z) + v * (c.z - a.z));
            }
        }
    }
}

} // namespace spark3d::viewport
