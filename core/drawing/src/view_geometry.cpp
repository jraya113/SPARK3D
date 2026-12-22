#include "spark3d/drawing/view_geometry.hpp"

#include "vec.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

namespace spark3d::drawing {

using namespace detail;

Curve Line(const Vec2& from, const Vec2& to) {
    Curve curve;
    curve.points = {from, to};
    return curve;
}

Curve Arc(const Vec2& center, double radius, double start, double sweep) {
    Curve curve;
    curve.kind = Curve::Kind::Arc;
    curve.center = center;
    curve.radius = radius;
    curve.start = start;
    curve.sweep = sweep;
    const int steps = std::max(4, static_cast<int>(std::ceil(sweep / (kPi / 36.0))));
    for (int i = 0; i <= steps; ++i) {
        curve.points.push_back(Polar(center, radius, start + sweep * i / steps));
    }
    return curve;
}

const SourceEdge* ViewGeometry::Find(const std::string& body, const std::string& edge) const {
    const auto it = std::find_if(edges.begin(), edges.end(),
                                 [&](const SourceEdge& e) { return e.edge == edge && e.body == body; });
    return it == edges.end() ? nullptr : &*it;
}

std::vector<std::pair<Vec2, Vec2>> Hatch(const ViewGeometry& geometry, const CutFace& face, double spacing) {
    struct Style {
        double degrees;
        double gap;
    };
    static constexpr std::array kStyles{Style{45.0, 1.0}, Style{135.0, 1.0}, Style{45.0, 0.6},
                                        Style{135.0, 0.6}, Style{30.0, 1.0}, Style{120.0, 1.0}};
    const Style& style = kStyles[static_cast<std::size_t>(face.body) % kStyles.size()];
    const double gap = spacing * style.gap;
    const double angle = style.degrees * kPi / 180.0;
    const Vec2 along{std::cos(angle), std::sin(angle)};
    const Vec2 across = Left(along);

    double low = std::numeric_limits<double>::max();
    double high = std::numeric_limits<double>::lowest();
    for (const auto& [from, to] : face.outline) {
        low = std::min({low, Dot(from, across), Dot(to, across)});
        high = std::max({high, Dot(from, across), Dot(to, across)});
    }
    std::vector<std::pair<Vec2, Vec2>> lines;
    constexpr double kMostLines = 5000.0; // A huge part at a tiny spacing would be black anyway.
    if (!(gap > 0.0) || low >= high || (high - low) / gap > kMostLines) {
        return lines;
    }
    for (double row = std::ceil(low / gap) * gap; row < high; row += gap) {
        // Half open, so that a corner on the row counts once.
        std::vector<double> crossings;
        for (const auto& [from, to] : face.outline) {
            const double a = Dot(from, across);
            const double b = Dot(to, across);
            if ((a <= row) != (b <= row)) {
                const double t = (row - a) / (b - a);
                crossings.push_back(Dot(Add(from, Mul(Sub(to, from), t)), along));
            }
        }
        std::sort(crossings.begin(), crossings.end());
        for (std::size_t i = 0; i + 1 < crossings.size(); i += 2) {
            double from = crossings[i];
            double to = crossings[i + 1];
            if (geometry.clipRadius > 0.0) {
                const double offset = row - Dot(geometry.clipCenter, across);
                const double half = geometry.clipRadius * geometry.clipRadius - offset * offset;
                if (half <= 0.0) {
                    continue;
                }
                const double middle = Dot(geometry.clipCenter, along);
                from = std::max(from, middle - std::sqrt(half));
                to = std::min(to, middle + std::sqrt(half));
            }
            if (to > from) {
                lines.emplace_back(Add(Mul(across, row), Mul(along, from)), Add(Mul(across, row), Mul(along, to)));
            }
        }
    }
    return lines;
}

} // namespace spark3d::drawing
