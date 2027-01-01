#include "spark3d/sketch/sketch_editor.hpp"

#include "sketch_geometry.hpp"
#include "spark3d/sketch/sketch_shapes.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace spark3d::sketch {

using document::SketchConstraint;
using document::SketchConstraintKind;
using document::SketchCurve;

namespace {

SketchConstraint Between(SketchConstraintKind kind, int a, int b) {
    return {0, kind, {}, {a, b}, 0.0, false};
}

} // namespace

int SketchEditor::AddEllipse(int center, int along, double other, bool construction) {
    return AddCurve({0, SketchCurveKind::Ellipse, {center, along}, other, construction, false, {}, {}});
}

int SketchEditor::PointOnEdge(const SketchClick& click) {
    if (!Project(*click.edge).empty()) {
        return 0;
    }
    // The edge was there already, or it is the newest curve.
    const auto& all = data_.curves;
    const auto known = std::find_if(all.begin(), all.end(), [&](const auto& c) {
        return !click.edge->edgeId.empty() && c.sourceBodyId == click.edge->bodyId && c.sourceEdgeId == click.edge->edgeId;
    });
    const SketchCurve curve = known == all.end() ? all.back() : *known;
    if (click.middle) {
        const int point = AddPoint(click.at);
        TryConstrain({0, SketchConstraintKind::Midpoint, {point}, {curve.id}, 0.0, false});
        return point;
    }
    for (const int id : curve.points) {
        const Vec2 at = document::FindPoint(data_, id)->at;
        if (std::hypot(at.u - click.at.u, at.v - click.at.v) < 1.0e-6) {
            return id;
        }
    }
    return 0;
}

int SketchEditor::PointFor(const SketchClick& click) {
    if (click.point != 0) {
        return click.point;
    }
    if (click.edge) {
        if (const int point = PointOnEdge(click); point != 0) {
            return point;
        }
    }
    if (click.origin) {
        return OriginPoint();
    }
    const int point = AddPoint(click.at);
    if (click.curve != 0) {
        const auto kind = click.middle ? SketchConstraintKind::Midpoint : SketchConstraintKind::PointOnCurve;
        TryConstrain({0, kind, {point}, {click.curve}, 0.0, false});
        if (click.crossing != 0) {
            TryConstrain({0, SketchConstraintKind::PointOnCurve, {point}, {click.crossing}, 0.0, false});
        }
        if (click.level || click.upright) {
            const int center = document::FindCurve(data_, click.curve)->points[0];
            TryConstrain({0, click.level ? SketchConstraintKind::Horizontal : SketchConstraintKind::Vertical, {point, center}, {}, 0.0, false});
        }
    }
    return point;
}

int SketchEditor::OriginPoint() {
    const auto there = std::find_if(data_.points.begin(), data_.points.end(),
                                    [](const auto& p) { return p.fixed && p.source.empty() && p.at.u == 0.0 && p.at.v == 0.0; });
    if (there != data_.points.end()) {
        return there->id;
    }
    const int point = AddPoint({});
    data_.points.back().fixed = true;
    return point;
}

int SketchEditor::AxisLine(bool second) {
    const auto isAlong = [&](const SketchCurve& curve) {
        const Vec2 end = document::FindPoint(data_, curve.points[1])->at;
        return (second ? end.u : end.v) == 0.0;
    };
    for (const auto& curve : data_.curves) {
        if (IsAxisLine(curve) && isAlong(curve)) {
            return curve.id;
        }
    }
    const int start = OriginPoint();
    const int end = AddPoint(second ? Vec2{0.0, 1.0} : Vec2{1.0, 0.0});
    data_.points.back().fixed = true;
    return AddCurve({0, SketchCurveKind::Line, {start, end}, 0.0, true, true, {}, {}});
}

bool SketchEditor::IsAxisLine(const SketchCurve& curve) {
    return curve.fixed && curve.construction && curve.sourceEdgeId.empty() && curve.kind == SketchCurveKind::Line;
}

EditError SketchEditor::AddPolygon(const Vec2& center, const Vec2& corner, int sides) {
    return DrawShape(*this, Shape::Polygon, {{center}, {corner}}, {sides});
}

EditError SketchEditor::AddSlot(const Vec2& a, const Vec2& b, double radius) {
    const double length = std::max(Distance(a, b), 1.0e-12);
    return DrawShape(*this, Shape::SlotCenters,
                     {{a}, {b}, {{a.u - (b.v - a.v) / length * radius, a.v + (b.u - a.u) / length * radius}}});
}

EditError SketchEditor::AddArcThrough(const Vec2& start, const Vec2& middle, const Vec2& end) {
    return DrawShape(*this, Shape::ArcThreePoint, {{start}, {end}, {middle}});
}

SlotSides SketchEditor::AddSlotAround(int centerA, int centerB, double radius) {
    const Vec2 a = PointRef(centerA).at;
    const Vec2 b = PointRef(centerB).at;
    const double length = Distance(a, b);
    const Vec2 side{-(b.v - a.v) / length * radius, (b.u - a.u) / length * radius};
    const int leftA = AddPoint({a.u + side.u, a.v + side.v});
    const int rightA = AddPoint({a.u - side.u, a.v - side.v});
    const int leftB = AddPoint({b.u + side.u, b.v + side.v});
    const int rightB = AddPoint({b.u - side.u, b.v - side.v});
    const int middle = AddLine(centerA, centerB, true);
    const int capA = AddArc(centerA, leftA, rightA);
    const int capB = AddArc(centerB, rightB, leftB);
    const int left = AddLine(leftA, leftB);
    const int right = AddLine(rightA, rightB);
    TryConstrainAll({Between(SketchConstraintKind::Tangent, capA, left), Between(SketchConstraintKind::Tangent, capA, right),
                     Between(SketchConstraintKind::Tangent, capB, left), Between(SketchConstraintKind::Tangent, capB, right),
                     Between(SketchConstraintKind::Equal, capA, capB)});
    return {middle, capA, capB};
}

EditError SketchEditor::FindCorner(int point, Corner& corner) const {
    const auto users = CurvesAt(point);
    if (users.size() != 2) {
        return "Select a corner where exactly two lines meet";
    }
    for (std::size_t i = 0; i < 2; ++i) {
        const SketchCurve& line = *document::FindCurve(data_, users[i]);
        if (line.kind != SketchCurveKind::Line || line.fixed) {
            return "Select a corner where exactly two lines meet";
        }
        const Vec2 at = document::FindPoint(data_, point)->at;
        const int otherId = line.points[0] == point ? line.points[1] : line.points[0];
        const Vec2 other = document::FindPoint(data_, otherId)->at;
        corner.lines[i] = users[i];
        corner.lengths[i] = Distance(at, other);
        corner.away[i] = {(other.u - at.u) / corner.lengths[i], (other.v - at.v) / corner.lengths[i]};
    }
    const double cross = corner.away[0].u * corner.away[1].v - corner.away[0].v * corner.away[1].u;
    return std::abs(cross) < 1.0e-6 ? "The two lines run in the same direction" : EditError();
}

EditError SketchEditor::CutCorner(int point, const Corner& corner, double back, int (&ends)[2]) {
    if (back <= 0.0 || back > corner.lengths[0] - 1.0e-6 || back > corner.lengths[1] - 1.0e-6) {
        return "This is too large for the lines at this corner";
    }
    const Vec2 at = PointRef(point).at;
    // A dimension that goes to the corner stays. The corner is then where both lines would meet.
    const bool stays = std::any_of(data_.constraints.begin(), data_.constraints.end(), [&](const auto& c) {
        return std::find(c.points.begin(), c.points.end(), point) != c.points.end();
    });
    for (std::size_t i = 0; i < 2; ++i) {
        ends[i] = AddPoint({at.u + back * corner.away[i].u, at.v + back * corner.away[i].v});
        for (int& p : CurveRef(corner.lines[i]).points) {
            p = p == point ? ends[i] : p;
        }
    }
    if (stays) {
        for (const int line : corner.lines) {
            TryConstrain({0, SketchConstraintKind::PointOnCurve, {point}, {line}, 0.0, false});
        }
    } else {
        DropDangling({point});
    }
    return {};
}

EditError SketchEditor::FilletCorner(int point, double radius) {
    return Edit([&]() -> EditError {
        Corner corner;
        if (auto error = FindCorner(point, corner); !error.empty()) {
            return error;
        }
        const Vec2 at = PointRef(point).at;
        const Vec2& a = corner.away[0];
        const Vec2& b = corner.away[1];
        const double half = 0.5 * std::acos(std::clamp(a.u * b.u + a.v * b.v, -1.0, 1.0));
        int ends[2] = {0, 0};
        if (auto error = CutCorner(point, corner, radius / std::tan(half), ends); !error.empty()) {
            return error;
        }
        const Vec2 middle{a.u + b.u, a.v + b.v};
        const double reach = radius / std::sin(half) / std::hypot(middle.u, middle.v);
        const int center = AddPoint({at.u + middle.u * reach, at.v + middle.v * reach});
        const bool turnsLeft = a.u * b.v - a.v * b.u < 0.0;
        const int arc = turnsLeft ? AddArc(center, ends[0], ends[1]) : AddArc(center, ends[1], ends[0]);
        TryConstrain(Between(SketchConstraintKind::Tangent, arc, corner.lines[0]));
        TryConstrain(Between(SketchConstraintKind::Tangent, arc, corner.lines[1]));
        TryConstrain({0, SketchConstraintKind::Diameter, {}, {arc}, 2.0 * radius, false});
        return {};
    });
}

EditError SketchEditor::ChamferCorner(int point, double distance) {
    return Edit([&]() -> EditError {
        Corner corner;
        if (auto error = FindCorner(point, corner); !error.empty()) {
            return error;
        }
        int ends[2] = {0, 0};
        if (auto error = CutCorner(point, corner, distance, ends); !error.empty()) {
            return error;
        }
        AddLine(ends[0], ends[1]);
        return {};
    });
}

EditError SketchEditor::SetText(document::SketchText text) {
    if (text.text.empty() || text.outlines.empty() || text.height <= 0.0) {
        return "Enter a text and a height";
    }
    return Edit([&]() -> EditError {
        for (auto& existing : data_.texts) {
            if (existing.id == text.id) {
                text.anchor = existing.anchor;
                existing = std::move(text);
                return {};
            }
        }
        if (!document::FindPoint(data_, text.anchor)) {
            return "The text has no place in the sketch";
        }
        text.id = data_.nextId++;
        data_.texts.push_back(std::move(text));
        return {};
    });
}

EditError SketchEditor::RemoveText(int id) {
    return Edit([&]() -> EditError {
        const auto it = std::find_if(data_.texts.begin(), data_.texts.end(), [&](const auto& t) { return t.id == id; });
        if (it == data_.texts.end()) {
            return "This text no longer exists";
        }
        const int anchor = it->anchor;
        data_.texts.erase(it);
        DropDangling({anchor});
        return {};
    });
}

} // namespace spark3d::sketch
