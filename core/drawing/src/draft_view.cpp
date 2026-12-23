// A view without a model: the user draws in it, at a scale of its own.

#include "draft_view.hpp"

#include "painter.hpp"
#include "vec.hpp"

#include <algorithm>
#include <string>

namespace spark3d::drawing::detail {

namespace {

constexpr Vec2 kEmptySize{80.0, 50.0}; // mm on the sheet, to have a place to draw in

SourceEdge EdgeOf(const Curve& curve, std::string name) {
    SourceEdge edge;
    edge.body = kDraftBody;
    edge.edge = std::move(name);
    edge.points = curve.points;
    edge.start = curve.points.front();
    edge.end = curve.points.back();
    edge.middle = Middle(edge.start, edge.end);
    edge.visible = true;
    if (curve.kind == Curve::Kind::Line) {
        edge.kind = SourceEdge::Kind::Line;
        edge.points = {edge.start, edge.middle, edge.end};
    } else if (curve.kind == Curve::Kind::Arc) {
        edge.kind = SourceEdge::Kind::Circle;
        edge.middle = curve.points[curve.points.size() / 2];
        edge.center = curve.center;
        edge.radius = curve.radius;
        edge.sweep = curve.sweep;
    }
    return edge;
}

} // namespace

ViewGeometry DraftGeometry(const Sheet& sheet, const View& view) {
    ViewGeometry out;
    for (const auto& sketch : sheet.sketches) {
        if (sketch.view != view.id) {
            continue;
        }
        int number = 0;
        const auto add = [&](const Curve& curve) { out.edges.push_back(EdgeOf(curve, std::to_string(sketch.id) + "/" + std::to_string(++number))); };
        for (const auto& curve : CurvesOf(sketch.kind, sketch.points)) {
            if (curve.kind == Curve::Kind::Polyline) { // Each stretch is a line of its own.
                for (std::size_t i = 0; i + 1 < curve.points.size(); ++i) {
                    add(Line(curve.points[i], curve.points[i + 1]));
                }
            } else {
                add(curve);
            }
        }
    }
    if (out.edges.empty()) {
        out.high = Mul(kEmptySize, 0.5 / view.scale);
        out.low = Mul(out.high, -1.0);
        return out;
    }
    out.low = out.high = out.edges.front().start;
    for (const auto& edge : out.edges) {
        for (const auto& p : edge.points) {
            out.low = {std::min(out.low.u, p.u), std::min(out.low.v, p.v)};
            out.high = {std::max(out.high.u, p.u), std::max(out.high.v, p.v)};
        }
    }
    return out;
}

} // namespace spark3d::drawing::detail
