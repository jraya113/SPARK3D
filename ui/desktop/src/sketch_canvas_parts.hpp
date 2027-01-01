#pragma once

// What the files of the sketch canvas share.

#include "sketch_canvas.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace spark3d::ui::desktop::detail {

using kernel::ProfileCurve;
using kernel::SketchCurveKind;
using kernel::Vec2;

inline constexpr double kPointReach = 9.0; // Pixels
inline constexpr double kNearest = 0.5;     // Depth in millimetres. Closer points count as behind the camera.

[[nodiscard]] inline double Distance(const Vec2& a, const Vec2& b) {
    return std::hypot(a.u - b.u, a.v - b.v);
}

[[nodiscard]] inline double Distance(const QPointF& a, const QPointF& b) {
    return std::hypot(a.x() - b.x(), a.y() - b.y());
}

[[nodiscard]] inline Vec2 Middle(const Vec2& a, const Vec2& b) {
    return {0.5 * (a.u + b.u), 0.5 * (a.v + b.v)};
}

[[nodiscard]] inline Vec2 FootOnLine(const Vec2& a, const Vec2& b, const Vec2& p) {
    const double du = b.u - a.u;
    const double dv = b.v - a.v;
    const double t = ((p.u - a.u) * du + (p.v - a.v) * dv) / std::max(du * du + dv * dv, 1.0e-12);
    return {a.u + t * du, a.v + t * dv};
}

/// The nearest place on a polyline through `samples`.
[[nodiscard]] inline Vec2 NearestOn(const std::vector<Vec2>& samples, const Vec2& at) {
    Vec2 best = samples.front();
    for (std::size_t i = 1; i < samples.size(); ++i) {
        const Vec2& a = samples[i - 1];
        const Vec2& b = samples[i];
        Vec2 foot = FootOnLine(a, b, at);
        const double along = (foot.u - a.u) * (b.u - a.u) + (foot.v - a.v) * (b.v - a.v);
        const double length = Distance(a, b);
        if (along < 0.0) {
            foot = a;
        } else if (along > length * length) {
            foot = b;
        }
        if (Distance(foot, at) < Distance(best, at)) {
            best = foot;
        }
    }
    return best;
}

[[nodiscard]] inline ProfileCurve CurveOf(const sketch::ProjectedEdge2D& edge) {
    switch (edge.kind) {
    case sketch::ProjectedCurveKind::Line: return {SketchCurveKind::Line, {edge.start, edge.end}, 0.0};
    case sketch::ProjectedCurveKind::Arc: return {SketchCurveKind::Arc, {edge.center, edge.start, edge.end}, 0.0};
    case sketch::ProjectedCurveKind::Circle: return {SketchCurveKind::Circle, {edge.center}, edge.radius};
    case sketch::ProjectedCurveKind::Polyline: return {SketchCurveKind::Spline, edge.points, 0.0};
    case sketch::ProjectedCurveKind::Point: break;
    }
    return {SketchCurveKind::Line, {}, 0.0};
}

[[nodiscard]] inline bool Contains(const std::vector<int>& ids, int id) {
    return std::find(ids.begin(), ids.end(), id) != ids.end();
}

inline void Toggle(std::vector<int>& ids, int id) {
    if (std::erase(ids, id) == 0) {
        ids.push_back(id);
    }
}

} // namespace spark3d::ui::desktop::detail
