#include "flat_curves.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::io::detail {

using kernel::ProfileCurve;
using kernel::SketchCurveKind;
using kernel::Vec2;

FlatMove FlatMove::After(const FlatMove& inner) const {
    return {a * inner.a + c * inner.b, b * inner.a + d * inner.b,         a * inner.c + c * inner.d,
            b * inner.c + d * inner.d, a * inner.e + c * inner.f + e, b * inner.e + d * inner.f + f};
}

ProfileCurve Moved(const ProfileCurve& curve, const FlatMove& move) {
    ProfileCurve out = curve;
    const double scale = std::hypot(move.a, move.b);
    const bool mirrors = move.a * move.d - move.b * move.c < 0.0;
    const bool keepsForm = std::abs(scale - std::hypot(move.c, move.d)) < 1.0e-9 * scale &&
                           std::abs(move.a * move.c + move.b * move.d) < 1.0e-9 * scale * scale;
    const bool isRound = curve.kind == SketchCurveKind::Circle || curve.kind == SketchCurveKind::Arc ||
                         curve.kind == SketchCurveKind::Ellipse;
    if (isRound && !keepsForm) {
        out = {SketchCurveKind::Spline, kernel::SampleCurve(curve, 48), 0.0};
    }
    for (auto& p : out.points) {
        p = move(p);
    }
    out.radius *= scale;
    if (out.kind == SketchCurveKind::Arc && mirrors) {
        std::swap(out.points[1], out.points[2]); // Arcs run counter-clockwise.
    }
    return out;
}

ProfileCurve EllipseArc(const Vec2& center, const Vec2& along, const Vec2& across, double from, double sweep) {
    const int pieces = std::max(8, static_cast<int>(std::ceil(std::abs(sweep) / (2.0 * std::numbers::pi) * 48.0)));
    ProfileCurve out{SketchCurveKind::Spline, {}, 0.0};
    for (int i = 0; i <= pieces; ++i) {
        const double t = from + sweep * i / pieces;
        out.points.push_back({center.u + along.u * std::cos(t) + across.u * std::sin(t),
                              center.v + along.v * std::cos(t) + across.v * std::sin(t)});
    }
    return out;
}

} // namespace spark3d::io::detail
