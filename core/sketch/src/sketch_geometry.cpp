#include "sketch_geometry.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace spark3d::sketch {

namespace {

constexpr double kTurn = 2.0 * std::numbers::pi;
constexpr double kFar = 1.0e5;
constexpr double kTolerance = 1.0e-7;

double AngleAt(const Vec2& center, const Vec2& at) {
    return std::atan2(at.v - center.v, at.u - center.u);
}

/// `angle` moved by whole turns into [0, one turn).
double Wrapped(double angle) {
    const double rest = std::fmod(angle, kTurn);
    return rest < 0.0 ? rest + kTurn : rest;
}

double SweepOf(const ProfileCurve& arc) {
    const double sweep = Wrapped(AngleAt(arc.points[0], arc.points[2]) - AngleAt(arc.points[0], arc.points[1]));
    return sweep > 0.0 ? sweep : kTurn;
}

double RadiusOf(const ProfileCurve& c) {
    return c.kind == SketchCurveKind::Circle ? c.radius : Distance(c.points[0], c.points[1]);
}

Vec2 OnCircle(const Vec2& center, double radius, double angle) {
    return {center.u + radius * std::cos(angle), center.v + radius * std::sin(angle)};
}

double ToSegment(const Vec2& a, const Vec2& b, const Vec2& at) {
    const Vec2 d{b.u - a.u, b.v - a.v};
    const double length = d.u * d.u + d.v * d.v;
    const double t =
        length > 0.0 ? std::clamp(((at.u - a.u) * d.u + (at.v - a.v) * d.v) / length, 0.0, 1.0) : 0.0;
    return Distance(at, {a.u + t * d.u, a.v + t * d.v});
}

std::size_t StartIndex(const ProfileCurve& c, bool reversed) {
    const std::size_t first = c.kind == SketchCurveKind::Arc ? 1 : 0;
    return first + (reversed ? 1 : 0);
}
std::size_t EndIndex(const ProfileCurve& c, bool reversed) {
    return StartIndex(c, !reversed);
}

/// The whole line or circle that the curve is a part of.
ProfileCurve Support(const ProfileCurve& c) {
    if (c.kind == SketchCurveKind::Line) {
        const double length = Distance(c.points[0], c.points[1]);
        const double t = kFar / length;
        return {c.kind, {PointAt(c, -t), PointAt(c, 1.0 + t)}, 0.0};
    }
    return {SketchCurveKind::Circle, {c.points[0]}, RadiusOf(c)};
}

} // namespace

double Distance(const Vec2& a, const Vec2& b) {
    return std::hypot(a.u - b.u, a.v - b.v);
}

double DistanceTo(const ProfileCurve& c, const Vec2& at) {
    switch (c.kind) {
    case SketchCurveKind::Line: return ToSegment(c.points[0], c.points[1], at);
    case SketchCurveKind::Circle: return std::abs(Distance(c.points[0], at) - c.radius);
    case SketchCurveKind::Arc: {
        const double t = ParameterAt(c, at);
        return t >= 0.0 && t <= 1.0 ? std::abs(Distance(c.points[0], at) - RadiusOf(c))
                                    : std::min(Distance(c.points[1], at), Distance(c.points[2], at));
    }
    case SketchCurveKind::Spline:
    case SketchCurveKind::ControlSpline:
    case SketchCurveKind::Ellipse: break;
    }
    const auto samples = kernel::SampleCurve(c, 96);
    double nearest = std::numeric_limits<double>::max();
    for (std::size_t i = 1; i < samples.size(); ++i) {
        nearest = std::min(nearest, ToSegment(samples[i - 1], samples[i], at));
    }
    return nearest;
}

double ParameterAt(const ProfileCurve& c, const Vec2& at) {
    if (c.kind == SketchCurveKind::Line) {
        const Vec2 d{c.points[1].u - c.points[0].u, c.points[1].v - c.points[0].v};
        return ((at.u - c.points[0].u) * d.u + (at.v - c.points[0].v) * d.v) / (d.u * d.u + d.v * d.v);
    }
    if (c.kind == SketchCurveKind::Circle) {
        return Wrapped(AngleAt(c.points[0], at)) / kTurn;
    }
    const double sweep = SweepOf(c);
    const double along = Wrapped(AngleAt(c.points[0], at) - AngleAt(c.points[0], c.points[1]));
    // Outside the arc, count from whichever end is nearer.
    const double outside = kTurn - sweep;
    return along > sweep + 0.5 * outside ? (along - kTurn) / sweep : along / sweep;
}

Vec2 PointAt(const ProfileCurve& c, double t) {
    if (c.kind == SketchCurveKind::Line) {
        return {c.points[0].u + t * (c.points[1].u - c.points[0].u),
                c.points[0].v + t * (c.points[1].v - c.points[0].v)};
    }
    const double start = c.kind == SketchCurveKind::Circle ? 0.0 : AngleAt(c.points[0], c.points[1]);
    const double sweep = c.kind == SketchCurveKind::Circle ? kTurn : SweepOf(c);
    return OnCircle(c.points[0], RadiusOf(c), start + t * sweep);
}

ProfileCurve BeyondEnd(const ProfileCurve& c, bool atEnd) {
    if (c.kind == SketchCurveKind::Line) {
        const double t = kFar / Distance(c.points[0], c.points[1]);
        return {c.kind, {c.points[atEnd ? 1 : 0], PointAt(c, atEnd ? 1.0 + t : -t)}, 0.0};
    }
    return {SketchCurveKind::Arc, {c.points[0], c.points[2], c.points[1]}, 0.0};
}

std::optional<std::vector<ProfileCurve>> OffsetChain(
    const std::vector<ProfileCurve>& chain, const std::vector<bool>& reversed, bool closed,
    double distance) {
    std::vector<ProfileCurve> moved = chain;
    for (std::size_t i = 0; i < chain.size(); ++i) {
        auto& c = moved[i];
        const double left = reversed[i] ? -distance : distance;
        if (c.kind == SketchCurveKind::Line) {
            const double length = Distance(c.points[0], c.points[1]);
            const Vec2 normal{-(c.points[1].v - c.points[0].v) / length,
                              (c.points[1].u - c.points[0].u) / length};
            for (auto& p : c.points) {
                p = {p.u + normal.u * left, p.v + normal.v * left};
            }
            continue;
        }
        // The left of a counter-clockwise curve is its inside.
        const double radius = RadiusOf(c) - left;
        if (radius <= kTolerance) {
            return std::nullopt;
        }
        if (c.kind == SketchCurveKind::Circle) {
            c.radius = radius;
            continue;
        }
        const Vec2 center = c.points[0];
        c.points = {center, OnCircle(center, radius, AngleAt(center, c.points[1])),
                    OnCircle(center, radius, AngleAt(center, c.points[2]))};
    }
    const std::vector<ProfileCurve> shifted = moved;
    const std::size_t joints = closed ? chain.size() : chain.size() - 1;
    for (std::size_t i = 0; i < joints && chain.front().kind != SketchCurveKind::Circle; ++i) {
        const std::size_t next = (i + 1) % chain.size();
        const Vec2 end = shifted[i].points[EndIndex(shifted[i], reversed[i])];
        const Vec2 start = shifted[next].points[StartIndex(shifted[next], reversed[next])];
        Vec2 joint = end;
        if (Distance(end, start) > kTolerance) {
            const auto crossings = kernel::IntersectCurves(Support(shifted[i]), Support(shifted[next]));
            if (crossings.empty()) {
                return std::nullopt;
            }
            const Vec2 middle{0.5 * (end.u + start.u), 0.5 * (end.v + start.v)};
            joint = *std::min_element(crossings.begin(), crossings.end(), [&](const Vec2& a, const Vec2& b) {
                return Distance(a, middle) < Distance(b, middle);
            });
        }
        moved[i].points[EndIndex(moved[i], reversed[i])] = joint;
        moved[next].points[StartIndex(moved[next], reversed[next])] = joint;
    }
    for (std::size_t i = 0; i < chain.size(); ++i) {
        if (moved[i].kind == SketchCurveKind::Line) {
            // A line that turned around, or an arc that jumped past its other end, has vanished.
            const auto& p = moved[i].points;
            const auto& o = chain[i].points;
            const double same = (p[1].u - p[0].u) * (o[1].u - o[0].u) + (p[1].v - p[0].v) * (o[1].v - o[0].v);
            if (same <= kTolerance) {
                return std::nullopt;
            }
        } else if (moved[i].kind == SketchCurveKind::Arc &&
                   std::abs(SweepOf(moved[i]) - SweepOf(chain[i])) > 0.5 * std::numbers::pi) {
            return std::nullopt;
        }
    }
    return moved;
}

double SignedArea(const std::vector<ProfileCurve>& chain, const std::vector<bool>& reversed) {
    double twice = 0.0;
    for (std::size_t i = 0; i < chain.size(); ++i) {
        auto samples = kernel::SampleCurve(chain[i], 32);
        if (reversed[i]) {
            std::reverse(samples.begin(), samples.end());
        }
        for (std::size_t k = 1; k < samples.size(); ++k) {
            twice += samples[k - 1].u * samples[k].v - samples[k].u * samples[k - 1].v;
        }
    }
    return 0.5 * twice;
}

} // namespace spark3d::sketch
