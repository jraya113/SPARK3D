// What is under a click in the open sketch, and selecting it.
#include "sketch_canvas.hpp"

#include "sketch_canvas_parts.hpp"

#include <QPainterPath>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::ui::desktop {

using namespace detail;
using kernel::SketchCurveKind;
using kernel::Vec2;

namespace {

constexpr double kCurveReach = 7.0;
constexpr double kStraightDegrees = 3.0;

} // namespace

std::vector<Vec2> SketchCanvas::WholeAxis(const document::SketchCurve& axis) const {
    const auto line = document::GeometryOf(editor_.Data(), axis).points;
    const Vec2 middle = FootOnLine(line[0], line[1], {});
    const Vec2 way{line[1].u - line[0].u, line[1].v - line[0].v}; // 1 or 2 long
    const double reach = AxisReach();
    return {{middle.u - reach * way.u, middle.v - reach * way.v}, {middle.u + reach * way.u, middle.v + reach * way.v}};
}

bool SketchCanvas::IsAxisEnd(int point) const {
    const auto& curves = editor_.Data().curves;
    return std::any_of(curves.begin(), curves.end(), [&](const auto& curve) {
        return IsEndless(curve) && (curve.points[1] == point || (curve.points[0] == point && sketch::SketchEditor::IsDatumLine(curve)));
    });
}

int SketchCanvas::CurveAt(const QPointF& screen) const {
    int nearest = 0;
    double reach = reach_ * kCurveReach;
    for (const auto& curve : editor_.Data().curves) {
        const auto samples = IsEndless(curve)
                                 ? WholeAxis(curve)
                                 : kernel::SampleCurve(document::GeometryOf(editor_.Data(), curve), 96);
        const double distance = PixelsTo(samples, screen);
        // An axis runs through much, so anything else at the same place comes first.
        if (distance + (IsEndless(curve) ? 1.0 : 0.0) < reach) {
            reach = distance;
            nearest = curve.id;
        }
    }
    return nearest;
}

SketchCanvas::Snap SketchCanvas::PickAt(const QPointF& screen) const {
    Snap snap;
    snap.at = ToSketch(screen).value_or(Vec2{});
    double reach = reach_ * kPointReach;
    const auto hidden = document::HiddenPointsOf(editor_.Data());
    for (const auto& point : editor_.Data().points) {
        const double distance = Distance(ToScreen(point.at), screen);
        if (distance < reach && !IsAxisEnd(point.id) && !Contains(hidden, point.id)) {
            reach = distance;
            snap = {point.at, point.id};
        }
    }
    if (snap.point != 0) {
        return snap;
    }
    if (Distance(ToScreen({}), screen) < reach_ * kPointReach) {
        snap.at = {};
        snap.origin = true;
        return snap;
    }
    if (const int id = CurveAt(screen); id != 0) {
        const auto& curve = *document::FindCurve(editor_.Data(), id);
        const auto shape = document::GeometryOf(editor_.Data(), curve);
        snap.curve = id;
        if (IsEndless(curve)) {
            snap.at = FootOnLine(shape.points[0], shape.points[1], snap.at);
            return snap;
        }
        if (shape.kind == SketchCurveKind::Line) {
            const Vec2 middle = Middle(shape.points[0], shape.points[1]);
            if (Distance(ToScreen(middle), screen) < reach_ * kPointReach) {
                snap.at = middle;
                snap.middle = true;
                return snap;
            }
        }
        if (shape.kind == SketchCurveKind::Circle || shape.kind == SketchCurveKind::Arc) {
            const double radius = shape.kind == SketchCurveKind::Circle
                                      ? shape.radius
                                      : Distance(shape.points[0], shape.points[1]);
            const double angle = std::atan2(snap.at.v - shape.points[0].v, snap.at.u - shape.points[0].u);
            snap.at = {shape.points[0].u + radius * std::cos(angle), shape.points[0].v + radius * std::sin(angle)};
        } else {
            snap.at = NearestOn(kernel::SampleCurve(shape, 400), snap.at);
        }
    }
    return snap;
}

SketchCanvas::Snap SketchCanvas::Straightened(const Snap& end) const {
    Snap out = end;
    if (clicks_.empty() || end.point != 0 || end.curve != 0 || end.origin || end.edge) {
        return out;
    }
    const Vec2& start = clicks_.back().at;
    const double limit = std::tan(kStraightDegrees * std::numbers::pi / 180.0);
    const double du = std::abs(end.at.u - start.u);
    const double dv = std::abs(end.at.v - start.v);
    if (dv < du * limit) {
        out.at.v = start.v;
    } else if (du < dv * limit) {
        out.at.u = start.u;
    }
    return out;
}

QPainterPath SketchCanvas::PathOf(const document::SketchText& text) const {
    QPainterPath path;
    for (const auto& curve : document::OutlinesOf(editor_.Data(), text)) {
        const auto samples = kernel::SampleCurve(curve, 8);
        const QPointF start = ToScreen(samples.front());
        if (path.elementCount() == 0 || Distance(path.currentPosition(), start) > 1.0e-3) {
            path.moveTo(start);
        }
        for (std::size_t i = 1; i < samples.size(); ++i) {
            path.lineTo(ToScreen(samples[i]));
        }
    }
    return path;
}

const document::SketchText* SketchCanvas::TextAt(const QPointF& screen) const {
    for (const auto& text : editor_.Data().texts) {
        if (PathOf(text).boundingRect().contains(screen)) {
            return &text;
        }
    }
    return nullptr;
}

std::vector<Vec2> SketchCanvas::SamplesOf(const sketch::ProjectedEdge2D& edge) const {
    return kernel::SampleCurve(CurveOf(edge), 96);
}

void SketchCanvas::ClickSelect(const QPointF& screen) {
    for (const auto& label : Labels()) {
        if (label.box.contains(screen)) {
            Toggle(selection_.constraints, label.constraint);
            update();
            return;
        }
    }
    const Snap snap = PickAt(screen);
    if (snap.point != 0) {
        Toggle(selection_.points, snap.point);
    } else if (snap.curve != 0) {
        Toggle(selection_.curves, snap.curve);
    } else if (const auto* text = TextAt(screen)) {
        Toggle(selection_.points, text->anchor);
    } else {
        selection_ = {};
    }
    update();
}

void SketchCanvas::SelectWithin(const QRectF& box) {
    selection_ = {};
    const auto& drawn = editor_.Data();
    for (const auto& curve : drawn.curves) {
        if (sketch::SketchEditor::IsDatumLine(curve)) {
            continue; // No box holds all of it.
        }
        const auto samples = kernel::SampleCurve(document::GeometryOf(drawn, curve), 24);
        if (std::all_of(samples.begin(), samples.end(), [&](const auto& p) { return box.contains(ToScreen(p)); })) {
            selection_.curves.push_back(curve.id);
        }
    }
    update();
}

} // namespace spark3d::ui::desktop
