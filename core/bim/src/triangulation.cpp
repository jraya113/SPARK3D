#include "triangulation.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <utility>

namespace spark3d::bim {

namespace {

struct Triangle {
    std::array<std::uint32_t, 3> corners{};
    Point2 middle{}; // Of the circle through the corners
    double square = 0.0; // Of its radius
};

double Twice(const Point2& a, const Point2& b, const Point2& c) {
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

Triangle Make(const std::vector<Point2>& points, std::uint32_t i, std::uint32_t j, std::uint32_t k) {
    const Point2& a = points[i];
    const Point2 b{points[j].x - a.x, points[j].y - a.y};
    const Point2 c{points[k].x - a.x, points[k].y - a.y};
    const double d = 2.0 * (b.x * c.y - b.y * c.x);
    const double bb = b.x * b.x + b.y * b.y;
    const double cc = c.x * c.x + c.y * c.y;
    const Point2 to{(c.y * bb - b.y * cc) / d, (b.x * cc - c.x * bb) / d};
    return {{i, j, k}, {a.x + to.x, a.y + to.y}, to.x * to.x + to.y * to.y};
}

/// From 0 to 1, and the same on every computer
double Scatter(std::uint32_t& state) {
    state = state * 1664525U + 1013904223U;
    return static_cast<double>(state >> 8U) / 16777216.0;
}

} // namespace

std::vector<std::array<std::uint32_t, 3>> TrianglesBetween(const std::vector<Point2>& points) {
    if (points.size() < 3) {
        return {};
    }
    Point2 low = points.front();
    Point2 high = low;
    for (const auto& p : points) {
        low = {std::min(low.x, p.x), std::min(low.y, p.y)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y)};
    }
    const double size = std::max(high.x - low.x, high.y - low.y);
    if (!(size > 0.0) || !std::isfinite(size)) {
        return {};
    }
    // From 0 to 1, and moved by a hair, because points of a regular grid lie on one circle
    std::vector<Point2> at;
    std::uint32_t state = 7;
    for (const auto& p : points) {
        const double x = (p.x - low.x) / size + 1e-7 * Scatter(state);
        const double y = (p.y - low.y) / size + 1e-7 * Scatter(state);
        at.push_back({x, y});
    }
    const auto count = static_cast<std::uint32_t>(points.size());
    constexpr double kFar = 1.0e4;
    at.insert(at.end(), {{-kFar, -kFar}, {kFar, -kFar}, {0.5, kFar}});
    std::vector<Triangle> all{Make(at, count, count + 1, count + 2)};
    for (std::uint32_t i = 0; i < count; ++i) {
        std::map<std::pair<std::uint32_t, std::uint32_t>, bool> edges; // Of the triangles whose circle holds the point
        std::erase_if(all, [&](const Triangle& each) {
            if (std::pow(at[i].x - each.middle.x, 2) + std::pow(at[i].y - each.middle.y, 2) >= each.square) {
                return false;
            }
            for (std::size_t k = 0; k < 3; ++k) {
                edges[{each.corners[k], each.corners[(k + 1) % 3]}] = true;
            }
            return true;
        });
        for (const auto& [edge, unused] : edges) {
            if (!edges.contains({edge.second, edge.first}) && Twice(at[edge.first], at[edge.second], at[i]) > 0.0) {
                all.push_back(Make(at, edge.first, edge.second, i));
            }
        }
    }
    std::vector<std::array<std::uint32_t, 3>> out;
    for (const auto& each : all) {
        const auto& [a, b, c] = each.corners;
        // Slivers along a straight edge exist only because the points were moved.
        if (std::max({a, b, c}) < count && Twice(points[a], points[b], points[c]) > 1e-6 * size * size * 1e-3) {
            out.push_back(each.corners);
        }
    }
    return out;
}

} // namespace spark3d::bim
