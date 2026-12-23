#include "vectors.hpp"

#include "spark3d/meshedit/mesh_edit.hpp"

#include <algorithm>
#include <map>
#include <numbers>
#include <optional>
#include <unordered_map>

namespace spark3d::meshedit {
namespace {

double Apart(const Vec2& a, const Vec2& b) {
    return std::hypot(a.u - b.u, a.v - b.v);
}

double DistanceToLine(const Vec2& p, const Vec2& a, const Vec2& b) {
    const double du = b.u - a.u, dv = b.v - a.v, length = du * du + dv * dv;
    const double t = length > 0.0 ? std::clamp(((p.u - a.u) * du + (p.v - a.v) * dv) / length, 0.0, 1.0) : 0.0;
    return Apart(p, {a.u + du * t, a.v + dv * t});
}

struct Round {
    Vec2 center{};
    double radius = 0.0;
};
std::optional<Round> Through(const Vec2& a, const Vec2& b, const Vec2& c) {
    const double bu = b.u - a.u, bv = b.v - a.v, cu = c.u - a.u, cv = c.v - a.v;
    const double d = 2.0 * (bu * cv - bv * cu);
    const double longest = std::max({Apart(a, b), Apart(b, c), Apart(a, c)});
    if (std::abs(d) <= 1.0e-9 * longest * longest) {
        return std::nullopt;
    }
    const double bb = bu * bu + bv * bv, cc = cu * cu + cv * cv;
    const Vec2 center{a.u + (cv * bb - bv * cc) / d, a.v + (bu * cc - cu * bb) / d};
    return Round{center, Apart(center, a)};
}

/// The points `first` to `last` of a line that can run around its end.
struct Stretch {
    const std::vector<Vec2>& points;
    std::size_t first, last;
    [[nodiscard]] const Vec2& At(std::size_t i) const { return points[i % points.size()]; }
};

bool IsLine(const Stretch& s, double tolerance) {
    for (std::size_t i = s.first + 1; i < s.last; ++i) {
        if (DistanceToLine(s.At(i), s.At(s.first), s.At(s.last)) > tolerance) {
            return false;
        }
    }
    return true;
}

/// An arc needs at least four points, or every bend of a line would become one.
std::optional<FittedCurve> AsArc(const Stretch& s, double tolerance) {
    if (s.last - s.first < 3) {
        return std::nullopt;
    }
    const auto round = Through(s.At(s.first), s.At((s.first + s.last) / 2), s.At(s.last));
    if (!round) {
        return std::nullopt;
    }
    double turned = 0.0;
    for (std::size_t i = s.first; i < s.last; ++i) {
        const Vec2 a = s.At(i), b = s.At(i + 1);
        const Vec2 middle{(a.u + b.u) / 2, (a.v + b.v) / 2};
        // A facet lies a little inside of the circle, at most as much as its length allows.
        if (std::abs(Apart(b, round->center) - round->radius) > tolerance ||
            std::abs(Apart(middle, round->center) - round->radius) > tolerance * 4.0) {
            return std::nullopt;
        }
        const double before = std::atan2(a.v - round->center.v, a.u - round->center.u);
        const double step = std::remainder(std::atan2(b.v - round->center.v, b.u - round->center.u) - before,
                                           2.0 * std::numbers::pi);
        if (turned * step < 0.0 || std::abs(step) > 0.8) {
            return std::nullopt;
        }
        turned += step;
    }
    if (std::abs(turned) > 1.95 * std::numbers::pi) {
        return std::nullopt;
    }
    FittedCurve arc;
    arc.kind = FittedCurve::Kind::Arc;
    arc.center = round->center;
    arc.radius = round->radius;
    arc.start = s.At(turned > 0.0 ? s.first : s.last);
    arc.end = s.At(turned > 0.0 ? s.last : s.first);
    return arc;
}

std::optional<FittedCurve> AsCircle(const std::vector<Vec2>& points, double tolerance) {
    if (points.size() < 6) {
        return std::nullopt;
    }
    const auto round = Through(points[0], points[points.size() / 3], points[2 * points.size() / 3]);
    if (!round) {
        return std::nullopt;
    }
    for (std::size_t i = 0; i < points.size(); ++i) {
        const Vec2 a = points[i], b = points[(i + 1) % points.size()];
        if (std::abs(Apart(a, round->center) - round->radius) > tolerance ||
            Apart(a, b) > round->radius * 1.1) {
            return std::nullopt;
        }
    }
    FittedCurve circle;
    circle.kind = FittedCurve::Kind::Circle;
    circle.center = round->center;
    circle.radius = round->radius;
    return circle;
}

} // namespace

std::vector<SectionLine> SectionOf(const Triangles& mesh, const Plane3& plane) {
    const Vec3 normal = Unit(plane.normal);
    const Vec3 x = Unit(plane.xDir - normal * Dot(plane.xDir, normal)), y = Cross(normal, x);
    std::vector<bool> above;
    std::vector<double> height;
    for (const auto& p : mesh.points) {
        height.push_back(Dot(p - plane.origin, normal));
        // A corner in the plane counts as above it, so that every line stays closed.
        above.push_back(height.back() >= 0.0);
    }
    std::vector<Vec2> points;
    std::unordered_map<std::uint64_t, std::size_t> places;
    const auto crossing = [&](std::uint32_t a, std::uint32_t b) {
        const auto [entry, fresh] = places.try_emplace(EdgeKey(a, b), points.size());
        if (fresh) {
            const auto low = std::min(a, b), high = std::max(a, b);
            const double t = height[low] / (height[low] - height[high]);
            const Vec3 p = mesh.points[low] + (mesh.points[high] - mesh.points[low]) * t - plane.origin;
            points.push_back({Dot(p, x), Dot(p, y)});
        }
        return entry->second;
    };
    std::multimap<std::size_t, std::size_t> next;
    std::vector<int> arrivals;
    for (const auto& c : mesh.corners) {
        std::optional<std::size_t> up, down;
        for (std::size_t i = 0; i < 3; ++i) {
            const auto a = c[i], b = c[(i + 1) % 3];
            if (above[a] != above[b]) {
                (above[b] ? up : down) = crossing(a, b);
            }
        }
        if (up && down) {
            next.emplace(*down, *up);
        }
    }
    arrivals.assign(points.size(), 0);
    for (const auto& [from, to] : next) {
        ++arrivals[to];
    }
    std::vector<SectionLine> lines;
    const auto follow = [&](std::size_t start) {
        SectionLine line;
        std::size_t at = start;
        while (true) {
            // Corners in the plane give the same place several times.
            if (line.points.empty() || Apart(line.points.back(), points[at]) > 1.0e-9) {
                line.points.push_back(points[at]);
            }
            const auto step = next.find(at);
            if (step == next.end()) {
                break;
            }
            at = step->second;
            next.erase(step);
            if (at == start) {
                line.closed = true;
                break;
            }
        }
        if (line.closed && line.points.size() > 1 && Apart(line.points.front(), line.points.back()) <= 1.0e-9) {
            line.points.pop_back();
        }
        if (line.points.size() >= (line.closed ? 3u : 2u)) {
            lines.push_back(std::move(line));
        }
    };
    std::vector<std::size_t> starts;
    for (const auto& [from, to] : next) {
        if (arrivals[from] == 0) {
            starts.push_back(from); // An open line starts here
        }
    }
    for (const auto start : starts) {
        follow(start);
    }
    while (!next.empty()) {
        follow(next.begin()->first);
    }
    return lines;
}

std::vector<FittedCurve> FitCurves(const SectionLine& line, double tolerance) {
    std::vector<FittedCurve> out;
    const std::size_t n = line.points.size();
    if (n < 2) {
        return out;
    }
    std::size_t start = 0;
    if (line.closed) {
        if (const auto circle = AsCircle(line.points, tolerance)) {
            return {*circle};
        }
        // Begin at the sharpest corner, so that no curve is cut in two there.
        double sharpest = -1.0;
        for (std::size_t i = 0; i < n; ++i) {
            const Vec2 a = line.points[(i + n - 1) % n], b = line.points[i], c = line.points[(i + 1) % n];
            const double turn = std::abs(std::remainder(
                std::atan2(c.v - b.v, c.u - b.u) - std::atan2(b.v - a.v, b.u - a.u), 2.0 * std::numbers::pi));
            if (turn > sharpest + 1.0e-9) {
                sharpest = turn;
                start = i;
            }
        }
    }
    const std::size_t end = line.closed ? start + n : n - 1;
    std::size_t at = start;
    while (at < end) {
        // Longer and longer stretches while they fit, then the exact end between the last two.
        const auto farthest = [&](const auto& fits, std::size_t least) {
            std::size_t good = at, step = least;
            while (at + step <= end && fits(at + step)) {
                good = at + step;
                if (good == end) {
                    return good;
                }
                step = std::min(step * 2, end - at);
            }
            std::size_t low = good, high = std::min(at + step, end);
            while (low > at && high > low + 1) {
                const std::size_t middle = (low + high) / 2;
                (fits(middle) ? low : high) = middle;
            }
            return low;
        };
        const std::size_t straight =
            std::max(at + 1, farthest([&](std::size_t to) { return IsLine({line.points, at, to}, tolerance); }, 1));
        const std::size_t round =
            farthest([&](std::size_t to) { return AsArc({line.points, at, to}, tolerance).has_value(); }, 3);
        // A line that is as long says the same more simply.
        if (round > straight + 1) {
            out.push_back(*AsArc({line.points, at, round}, tolerance));
            at = round;
            continue;
        }
        FittedCurve segment;
        segment.start = line.points[at % n];
        segment.end = line.points[straight % n];
        out.push_back(segment);
        at = straight;
    }
    return out;
}

} // namespace spark3d::meshedit
