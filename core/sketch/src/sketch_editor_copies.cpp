// Moving, copying, patterns and mirroring.
#include "spark3d/sketch/sketch_editor.hpp"

#include "sketch_editor_parts.hpp"
#include "sketch_geometry.hpp"
#include "sketch_solve.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <utility>

namespace spark3d::sketch {

using namespace detail;
using document::SketchConstraint;
using document::SketchConstraintKind;
using document::SketchCurve;

namespace {

Vec2 Apply(const SketchTransform& t, const Vec2& p) {
    const double angle = t.angleDegrees * std::numbers::pi / 180.0;
    const double u = (p.u - t.center.u) * t.scale;
    const double v = (p.v - t.center.v) * t.scale;
    return {t.center.u + u * std::cos(angle) - v * std::sin(angle) + t.shift.u,
            t.center.v + u * std::sin(angle) + v * std::cos(angle) + t.shift.v};
}

/// The text without its anchor turned and scaled.
document::SketchText Moved(document::SketchText text, const SketchTransform& t) {
    text.angleDegrees = std::remainder(text.angleDegrees + t.angleDegrees, 360.0);
    text.height *= t.scale;
    for (auto& curve : text.outlines) {
        for (auto& p : curve.points) {
            p = {p.u * t.scale, p.v * t.scale};
        }
    }
    return text;
}

/// Whether the constraint would still hold for geometry that is moved as a whole.
bool Survives(const SketchConstraint& c, const SketchTransform& t) {
    const bool turned = std::abs(std::remainder(t.angleDegrees, 360.0)) > 1.0e-9;
    const bool scaled = std::abs(t.scale - 1.0) > 1.0e-12;
    switch (c.kind) {
    case SketchConstraintKind::Horizontal:
    case SketchConstraintKind::Vertical:
        return !turned;
    case SketchConstraintKind::HorizontalDistance:
    case SketchConstraintKind::VerticalDistance:
        return !turned && !scaled;
    case SketchConstraintKind::Distance:
    case SketchConstraintKind::PointLineDistance:
    case SketchConstraintKind::Diameter:
    case SketchConstraintKind::Radius:
    case SketchConstraintKind::LineDiameter:
        return !scaled;
    default:
        return true;
    }
}

} // namespace

EditError SketchEditor::Transform(
    const SketchSelection& selection, const SketchTransform& transform, bool copy) {
    if (transform.scale <= 0.0) {
        return "The scale must be positive";
    }
    if (copy) {
        return Edit([&] { return Copy(selection, transform); });
    }
    return Edit([&]() -> EditError {
        const auto moving = PointsOf(selection);
        if (moving.empty()) {
            return "Select what to move first";
        }
        for (const int id : moving) {
            if (PointRef(id).fixed) {
                return kProjected;
            }
        }
        std::erase_if(data_.constraints, [&](const SketchConstraint& c) {
            const bool inside =
                std::all_of(c.points.begin(), c.points.end(), [&](int id) { return Contains(moving, id); }) &&
                std::all_of(c.curves.begin(), c.curves.end(),
                            [&](int id) { return Contains(selection.curves, id); });
            return inside && !Survives(c, transform);
        });
        std::map<int, Vec2> wanted;
        for (const int id : moving) {
            wanted[id] = PointRef(id).at = Apply(transform, PointRef(id).at);
        }
        for (const int id : selection.curves) {
            CurveRef(id).radius *= transform.scale;
        }
        for (auto& text : data_.texts) {
            if (Contains(moving, text.anchor)) {
                text = Moved(text, transform);
            }
        }
        if (!SolveSketch(data_, moving).Ok() ||
            std::any_of(wanted.begin(), wanted.end(), [&](const auto& entry) {
                return Distance(PointRef(entry.first).at, entry.second) > 1.0e-3;
            })) {
            return "The constraints hold this in place. Remove some of them first";
        }
        return {};
    });
}

EditError SketchEditor::Copy(const SketchSelection& selection, const SketchTransform& transform) {
    const auto sources = PointsOf(selection);
    if (sources.empty()) {
        return "Select what to copy first";
    }
    std::map<int, int> ids;
    for (const int id : sources) {
        const int copy = AddPoint(Apply(transform, PointRef(id).at));
        ids[id] = copy;
    }
    for (const int id : selection.curves) {
        SketchCurve copy = CurveRef(id);
        copy.construction = copy.construction && !copy.fixed;
        copy.fixed = false;
        copy.equation = {};
        copy.sourceBodyId.clear();
        copy.sourceEdgeId.clear();
        copy.radius *= transform.scale;
        for (int& point : copy.points) {
            point = ids.at(point);
        }
        ids[id] = AddCurve(copy);
    }
    const auto texts = data_.texts;
    for (const auto& text : texts) {
        if (ids.contains(text.anchor)) {
            data_.texts.push_back(Moved(text, transform));
            data_.texts.back().anchor = ids.at(text.anchor);
            data_.texts.back().id = data_.nextId++;
        }
    }
    const auto constraints = data_.constraints;
    for (SketchConstraint c : constraints) {
        const auto isCopied = [&](int id) { return ids.contains(id); };
        if (!Survives(c, transform) || !std::all_of(c.points.begin(), c.points.end(), isCopied) ||
            !std::all_of(c.curves.begin(), c.curves.end(), isCopied)) {
            continue;
        }
        for (int& id : c.points) {
            id = ids.at(id);
        }
        for (int& id : c.curves) {
            id = ids.at(id);
        }
        c.id = data_.nextId++;
        data_.constraints.push_back(std::move(c));
    }
    return {};
}

EditError SketchEditor::PatternRectangular(
    const SketchSelection& selection, int columns, int rows, double spacingU, double spacingV) {
    if (columns < 1 || rows < 1 || columns * rows < 2) {
        return "A pattern needs at least two copies";
    }
    return Edit([&]() -> EditError {
        for (int row = 0; row < rows; ++row) {
            for (int column = 0; column < columns; ++column) {
                if (row == 0 && column == 0) {
                    continue;
                }
                SketchTransform t;
                t.shift = {column * spacingU, row * spacingV};
                if (auto error = Copy(selection, t); !error.empty()) {
                    return error;
                }
            }
        }
        return {};
    });
}

EditError SketchEditor::PatternCircular(
    const SketchSelection& selection, const Vec2& center, int count, double totalAngleDegrees) {
    if (count < 2) {
        return "A pattern needs at least two copies";
    }
    const bool full = std::abs(std::abs(totalAngleDegrees) - 360.0) < 1.0e-9;
    const double step = totalAngleDegrees / (full ? count : count - 1);
    return Edit([&]() -> EditError {
        for (int i = 1; i < count; ++i) {
            SketchTransform t;
            t.center = center;
            t.angleDegrees = step * i;
            if (auto error = Copy(selection, t); !error.empty()) {
                return error;
            }
        }
        return {};
    });
}

EditError SketchEditor::Mirror(const SketchSelection& selection) {
    return Edit([&]() -> EditError {
        const char* request = "Select what to mirror, and then the mirror line";
        if (selection.curves.empty() || !IsLine(CurveRef(selection.curves.back()))) {
            return request;
        }
        const int axisId = selection.curves.back();
        SketchSelection sources = selection;
        sources.curves.pop_back();
        const auto points = PointsOf(sources);
        if (points.empty()) {
            return request;
        }
        const auto axis = Geometry(axisId);
        std::map<int, int> ids;
        std::vector<SketchConstraint> symmetric;
        for (const int id : points) {
            const Vec2 at = PointRef(id).at;
            const Vec2 foot = PointAt(axis, ParameterAt(axis, at));
            if (Distance(at, foot) < kTolerance) {
                ids[id] = id; // On the mirror line, so both halves meet here.
                if (!Contains(CurveRef(axisId).points, id)) {
                    TryConstrain({0, SketchConstraintKind::PointOnCurve, {id}, {axisId}, 0.0, false});
                }
                continue;
            }
            ids[id] = AddPoint({2.0 * foot.u - at.u, 2.0 * foot.v - at.v});
            symmetric.push_back({0, SketchConstraintKind::Symmetric, {id, ids[id]}, {axisId}, 0.0, false});
        }
        for (const int id : sources.curves) {
            SketchCurve copy = CurveRef(id);
            copy.construction = copy.construction && !copy.fixed;
            copy.fixed = false;
            copy.equation = {};
            copy.sourceBodyId.clear();
            copy.sourceEdgeId.clear();
            for (int& point : copy.points) {
                point = ids.at(point);
            }
            if (copy.kind == SketchCurveKind::Arc) {
                std::swap(copy.points[1], copy.points[2]); // The mirror turns its direction around.
            }
            if (copy.kind == SketchCurveKind::Circle && copy.points == CurveRef(id).points) {
                continue; // A circle centered on the line is its own mirror image.
            }
            const int copyId = AddCurve(copy);
            if (copy.kind == SketchCurveKind::Circle) {
                symmetric.push_back({0, SketchConstraintKind::Equal, {}, {id, copyId}, 0.0, false});
            }
        }
        for (const auto& constraint : symmetric) {
            TryConstrain(constraint);
        }
        return {};
    });
}

} // namespace spark3d::sketch
