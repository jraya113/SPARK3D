#include "convex_hull.hpp"

#include "vectors.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <set>
#include <utility>

namespace spark3d::connect {

using kernel::Triangles;

Triangles ConvexHull(const std::vector<Vec3>& points) {
    Vec3 low = points.empty() ? Vec3{} : points.front(), high = low;
    for (const auto& p : points) {
        low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
    }
    const double nearby = Length(high - low) * 1.0e-7;

    // Four points that span a space
    const auto farthest = [&](const auto& measure) {
        return static_cast<std::uint32_t>(std::max_element(points.begin(), points.end(), [&](const Vec3& a, const Vec3& b) { return measure(a) < measure(b); }) - points.begin());
    };
    if (points.size() < 4) {
        return {};
    }
    const std::uint32_t a = farthest([](const Vec3& p) { return -p.x - 1.0e-3 * p.y - 1.0e-6 * p.z; });
    const std::uint32_t b = farthest([&](const Vec3& p) { return Length(p - points[a]); });
    const Vec3 line = Unit(points[b] - points[a]);
    const std::uint32_t c = farthest([&](const Vec3& p) { return Length(Across(p - points[a], line)); });
    const Vec3 normal = Unit(Cross(line, points[c] - points[a]));
    const std::uint32_t d = farthest([&](const Vec3& p) { return std::abs(Dot(p - points[a], normal)); });
    if (std::abs(Dot(points[d] - points[a], normal)) <= nearby || Length(Across(points[c] - points[a], line)) <= nearby) {
        return {};
    }

    using Triangle = std::array<std::uint32_t, 3>;
    std::vector<Triangle> hull;
    const bool above = Dot(points[d] - points[a], normal) > 0.0;
    const std::uint32_t second = above ? c : b, third = above ? b : c;
    hull = {{a, second, third}, {a, third, d}, {third, second, d}, {second, a, d}};
    const auto height = [&](const Triangle& t, const Vec3& p) {
        return Dot(Unit(Cross(points[t[1]] - points[t[0]], points[t[2]] - points[t[0]])), p - points[t[0]]);
    };
    for (std::uint32_t i = 0; i < points.size(); ++i) {
        // Everything that the point can see gives way to a cone from its rim to the point.
        std::vector<Triangle> kept;
        std::set<std::pair<std::uint32_t, std::uint32_t>> rim;
        for (const auto& t : hull) {
            if (height(t, points[i]) <= nearby) {
                kept.push_back(t);
                continue;
            }
            for (std::size_t k = 0; k < 3; ++k) {
                const std::pair edge{t[k], t[(k + 1) % 3]};
                if (rim.erase({edge.second, edge.first}) == 0) {
                    rim.insert(edge);
                }
            }
        }
        if (rim.empty()) {
            continue;
        }
        for (const auto& [from, to] : rim) {
            kept.push_back({from, to, i});
        }
        hull = std::move(kept);
    }
    Triangles out;
    std::vector<std::int64_t> place(points.size(), -1);
    for (const auto& t : hull) {
        std::array<std::uint32_t, 3> corners{};
        for (std::size_t k = 0; k < 3; ++k) {
            auto& at = place[t[k]];
            if (at < 0) {
                at = static_cast<std::int64_t>(out.points.size());
                out.points.push_back(points[t[k]]);
            }
            corners[k] = static_cast<std::uint32_t>(at);
        }
        out.corners.push_back(corners);
    }
    return out;
}

std::vector<Vec2> ConvexOutline(std::vector<Vec2> points) {
    std::sort(points.begin(), points.end(), [](const Vec2& a, const Vec2& b) { return a.u < b.u || (a.u == b.u && a.v < b.v); });
    std::vector<Vec2> out;
    const auto run = [&](auto first, auto last) {
        const std::size_t start = out.size();
        for (auto it = first; it != last; ++it) {
            while (out.size() >= start + 2) {
                const Vec2 &p = out[out.size() - 2], &q = out.back();
                if ((q.u - p.u) * (it->v - p.v) - (q.v - p.v) * (it->u - p.u) > 1.0e-9) {
                    break;
                }
                out.pop_back();
            }
            out.push_back(*it);
        }
        out.pop_back();
    };
    if (points.size() > 2) {
        run(points.begin(), points.end());
        run(points.rbegin(), points.rend());
    }
    return out;
}

} // namespace spark3d::connect
