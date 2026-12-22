#include "spark3d/sketch/sketch_editor.hpp"

#include "sketch_geometry.hpp"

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

EditError SketchEditor::AddPolygon(const Vec2& center, const Vec2& corner, int sides) {
    const double radius = Distance(center, corner);
    if (sides < 3 || sides > 60 || radius < 1.0e-6) {
        return "A polygon has from 3 to 60 sides and a size";
    }
    return Edit([&]() -> EditError {
        const double start = std::atan2(corner.v - center.v, corner.u - center.u);
        std::vector<int> points;
        for (int i = 0; i < sides; ++i) {
            const double angle = start + 2.0 * std::numbers::pi * i / sides;
            points.push_back(AddPoint({center.u + radius * std::cos(angle), center.v + radius * std::sin(angle)}));
        }
        const int circle = AddCircle(AddPoint(center), radius, true);
        std::vector<int> lines;
        for (std::size_t i = 0; i < points.size(); ++i) {
            lines.push_back(AddLine(points[i], points[(i + 1) % points.size()]));
        }
        for (const int point : points) {
            TryConstrain({0, SketchConstraintKind::PointOnCurve, {point}, {circle}, 0.0, false});
        }
        for (std::size_t i = 1; i < lines.size(); ++i) {
            TryConstrain(Between(SketchConstraintKind::Equal, lines[0], lines[i]));
        }
        return {};
    });
}

EditError SketchEditor::AddSlot(const Vec2& a, const Vec2& b, double radius) {
    const double length = Distance(a, b);
    if (length < 1.0e-6 || radius < 1.0e-6) {
        return "A slot needs a length and a width";
    }
    return Edit([&]() -> EditError {
        const Vec2 side{-(b.v - a.v) / length * radius, (b.u - a.u) / length * radius};
        const int centerA = AddPoint(a);
        const int centerB = AddPoint(b);
        const int leftA = AddPoint({a.u + side.u, a.v + side.v});
        const int rightA = AddPoint({a.u - side.u, a.v - side.v});
        const int leftB = AddPoint({b.u + side.u, b.v + side.v});
        const int rightB = AddPoint({b.u - side.u, b.v - side.v});
        AddLine(centerA, centerB, true);
        const int arcA = AddArc(centerA, leftA, rightA);
        const int arcB = AddArc(centerB, rightB, leftB);
        const int left = AddLine(leftA, leftB);
        const int right = AddLine(rightA, rightB);
        for (const auto& [arc, line] : {std::pair(arcA, left), {arcA, right}, {arcB, left}, {arcB, right}}) {
            TryConstrain(Between(SketchConstraintKind::Tangent, arc, line));
        }
        TryConstrain(Between(SketchConstraintKind::Equal, arcA, arcB));
        return {};
    });
}

EditError SketchEditor::AddArcThrough(const Vec2& start, const Vec2& middle, const Vec2& end) {
    const Vec2 m{middle.u - start.u, middle.v - start.v};
    const Vec2 e{end.u - start.u, end.v - start.v};
    const double cross = 2.0 * (m.u * e.v - m.v * e.u);
    if (std::abs(cross) < 1.0e-9 * (1.0 + Distance(start, end) * Distance(start, middle))) {
        return "The three points lie on one line";
    }
    const double mm = m.u * m.u + m.v * m.v;
    const double ee = e.u * e.u + e.v * e.v;
    const Vec2 center{start.u + (e.v * mm - m.v * ee) / cross, start.v + (m.u * ee - e.u * mm) / cross};
    return Edit([&]() -> EditError {
        const int c = AddPoint(center);
        const int s = AddPoint(start);
        const int f = AddPoint(end);
        // Arcs run counter-clockwise.
        cross > 0.0 ? AddArc(c, s, f) : AddArc(c, f, s);
        return {};
    });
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
