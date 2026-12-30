#include "polyline.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace spark3d::machining {

namespace {

double SquaredFrom(const kernel::Vec3& p, const kernel::Vec3& a, const kernel::Vec3& b) {
    const kernel::Vec3 way{b.x - a.x, b.y - a.y, b.z - a.z};
    const kernel::Vec3 to{p.x - a.x, p.y - a.y, p.z - a.z};
    const double length = way.x * way.x + way.y * way.y + way.z * way.z;
    const double part = length > 0.0 ? std::clamp((to.x * way.x + to.y * way.y + to.z * way.z) / length, 0.0, 1.0) : 0.0;
    const double dx = to.x - way.x * part;
    const double dy = to.y - way.y * part;
    const double dz = to.z - way.z * part;
    return dx * dx + dy * dy + dz * dz;
}

} // namespace

Points Simplified(const Points& points, double tolerance) {
    if (points.size() < 3) {
        return points;
    }
    std::vector<bool> isKept(points.size(), false);
    isKept.front() = isKept.back() = true;
    constexpr std::size_t kAtOnce = 500; // Keeps long ways fast
    std::vector<std::pair<std::size_t, std::size_t>> open;
    for (std::size_t i = 0; i + 1 < points.size(); i += kAtOnce) {
        const std::size_t end = std::min(i + kAtOnce, points.size() - 1);
        isKept[end] = true;
        open.emplace_back(i, end);
    }
    while (!open.empty()) {
        const auto [first, last] = open.back();
        open.pop_back();
        double most = tolerance * tolerance;
        std::size_t split = first;
        for (std::size_t i = first + 1; i < last; ++i) {
            const double off = SquaredFrom(points[i], points[first], points[last]);
            if (off > most) {
                most = off;
                split = i;
            }
        }
        if (split != first) {
            isKept[split] = true;
            open.emplace_back(first, split);
            open.emplace_back(split, last);
        }
    }
    Points out;
    for (std::size_t i = 0; i < points.size(); ++i) {
        if (isKept[i]) {
            out.push_back(points[i]);
        }
    }
    return out;
}

Points StartingNear(const Points& loop, const kernel::Vec3& start) {
    const auto away = [&](const kernel::Vec3& p) { return std::hypot(p.x - start.x, p.y - start.y); };
    const auto nearest = std::min_element(loop.begin(), loop.end() - 1, [&](const auto& a, const auto& b) { return away(a) < away(b); });
    Points out(nearest, loop.end() - 1);
    out.insert(out.end(), loop.begin(), nearest);
    out.push_back(out.front());
    return out;
}

} // namespace spark3d::machining
