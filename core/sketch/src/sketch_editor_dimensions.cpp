// Dimensions of a sketch, and the open ends of its curves.
#include "spark3d/sketch/sketch_editor.hpp"

#include "sketch_editor_parts.hpp"
#include "sketch_geometry.hpp"
#include "sketch_solve.hpp"

#include <optional>

namespace spark3d::sketch {

using namespace detail;
using document::SketchConstraint;
using document::SketchConstraintKind;
using document::SketchCurve;
using document::SketchData;

std::vector<Vec2> SketchEditor::OpenEnds() const {
    constexpr double kMeets = 1.0e-4;
    std::vector<ProfileCurve> shapes;
    for (const auto& curve : data_.curves) {
        if (!curve.construction && !curve.centerline) {
            shapes.push_back(Geometry(curve.id));
        }
    }
    std::vector<Vec2> open;
    for (std::size_t i = 0; i < shapes.size(); ++i) {
        const auto& shape = shapes[i];
        if (shape.kind == SketchCurveKind::Circle || shape.kind == SketchCurveKind::Ellipse) {
            continue;
        }
        const Vec2 start = shape.points[shape.kind == SketchCurveKind::Arc ? 1 : 0];
        const Vec2 end = shape.points.back();
        if (Distance(start, end) < kMeets) {
            continue; // A closed spline
        }
        for (const Vec2& at : {start, end}) {
            bool meets = false;
            for (std::size_t k = 0; k < shapes.size() && !meets; ++k) {
                meets = k != i && DistanceTo(shapes[k], at) < kMeets;
            }
            if (!meets) {
                open.push_back(at);
            }
        }
    }
    return open;
}

std::optional<SketchEditor::Dimension> SketchEditor::DimensionOf(const SketchSelection& selection) const {
    std::vector<const SketchCurve*> curves;
    std::vector<int> points = selection.points;
    const bool isPair = selection.points.size() + selection.curves.size() == 2;
    for (const int id : selection.curves) {
        const auto* curve = document::FindCurve(data_, id);
        if (isPair && IsRound(*curve)) {
            points.push_back(curve->points[0]); // Distances to a circle are measured from its center.
        } else {
            curves.push_back(curve);
        }
    }
    if (points.size() == 2 && points[0] == points[1]) {
        return std::nullopt;
    }
    const auto at = [&](int id) { return document::FindPoint(data_, id)->at; };
    if (points.empty() && curves.size() == 1 && IsRound(*curves[0])) {
        const auto shape = Geometry(curves[0]->id);
        const double radius = curves[0]->kind == SketchCurveKind::Circle
                                  ? shape.radius
                                  : Distance(shape.points[0], shape.points[1]);
        if (curves[0]->kind == SketchCurveKind::Arc) {
            return Dimension{{0, SketchConstraintKind::Radius, {}, {curves[0]->id}, radius, false}, "Radius"};
        }
        return Dimension{{0, SketchConstraintKind::Diameter, {}, {curves[0]->id}, 2.0 * radius, false},
                         "Diameter"};
    }
    if (points.empty() && curves.size() == 1 && IsLine(*curves[0])) {
        const auto& ends = curves[0]->points;
        return Dimension{{0, SketchConstraintKind::Distance, ends, {}, Distance(at(ends[0]), at(ends[1])), false},
                         "Length"};
    }
    if (points.size() == 2 && curves.empty()) {
        return Dimension{
            {0, SketchConstraintKind::Distance, points, {}, Distance(at(points[0]), at(points[1])), false},
            "Distance"};
    }
    const auto toLine = [&](int point, int line) {
        const auto shape = Geometry(line);
        if (document::FindCurve(data_, line)->centerline) { // A part that is turned has its diameter there.
            return Dimension{{0, SketchConstraintKind::LineDiameter, {point}, {line},
                              2.0 * Distance(at(point), PointAt(shape, ParameterAt(shape, at(point)))), false},
                             "Diameter"};
        }
        return Dimension{{0, SketchConstraintKind::PointLineDistance, {point}, {line},
                          Distance(at(point), PointAt(shape, ParameterAt(shape, at(point)))), false},
                         "Distance"};
    };
    if (points.size() == 1 && curves.size() == 1 && IsLine(*curves[0])) {
        return toLine(points[0], curves[0]->id);
    }
    if (points.empty() && curves.size() == 2 && IsLine(*curves[0]) && IsLine(*curves[1])) {
        const int a = curves[0]->id;
        const int b = curves[1]->id;
        const double straight = MeasuredAngle(data_, a, b, false);
        if (straight < 0.5 || straight > 179.5) { // Meant to be parallel
            return curves[0]->centerline && !curves[1]->centerline ? toLine(curves[1]->points[0], a) : toLine(curves[0]->points[0], b);
        }
        // Measure the corner itself when the lines meet, and the smaller angle otherwise.
        const auto& p = curves[0]->points;
        const auto& q = curves[1]->points;
        bool flipped = straight > 90.0;
        if (p[0] == q[0] || p[1] == q[1]) {
            flipped = false;
        } else if (p[0] == q[1] || p[1] == q[0]) {
            flipped = true;
        }
        return Dimension{
            {0, SketchConstraintKind::Angle, {}, {a, b}, MeasuredAngle(data_, a, b, flipped), flipped}, "Angle"};
    }
    return std::nullopt;
}

EditError SketchEditor::SetDimension(int constraintId, double value, const std::string& formula) {
    return Edit([&]() -> EditError {
        for (auto& c : data_.constraints) {
            if (c.id == constraintId) {
                if (c.driven) {
                    return "This dimension is driven: the other constraints set its size";
                }
                c.value = value;
                c.formula = formula;
                return {};
            }
        }
        return "This dimension no longer exists";
    });
}

int SketchEditor::AddDimension(SketchConstraint dimension) {
    const int id = data_.nextId; // Constrain gives it this one.
    if (Constrain(dimension).empty()) {
        return id;
    }
    dimension.driven = true;
    dimension.formula.clear();
    return Constrain(dimension).empty() ? id : 0;
}

EditError SketchEditor::ToggleDriven(const std::vector<int>& constraints) {
    return Edit([&]() -> EditError {
        bool found = false;
        for (auto& c : data_.constraints) {
            if (!Contains(constraints, c.id) || !document::IsDimension(c.kind)) {
                continue;
            }
            found = true;
            c.driven = !c.driven;
            c.formula.clear();
            SketchData trial = data_;
            if (!c.driven && SolveSketch(trial).status != SolveStatus::Okay) {
                return "The other constraints already set this size";
            }
        }
        return found ? EditError() : "Select a dimension first";
    });
}

void SketchEditor::PlaceDimension(int constraintId, const Vec2& place) {
    for (auto& c : data_.constraints) {
        if (c.id == constraintId) {
            if (!moving_) {
                undo_.push_back(data_);
                redo_.clear();
                moving_ = true;
            }
            c.placed = true;
            c.place = place;
            return;
        }
    }
}

} // namespace spark3d::sketch
