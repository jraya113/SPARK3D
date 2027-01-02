// Adding constraints to what is selected.
#include "spark3d/sketch/sketch_editor.hpp"

#include "sketch_editor_parts.hpp"
#include "sketch_geometry.hpp"
#include "sketch_solve.hpp"

#include <algorithm>
#include <iterator>
#include <utility>

namespace spark3d::sketch {

using namespace detail;
using document::SketchConstraint;
using document::SketchConstraintKind;
using document::SketchCurve;
using document::SketchData;

namespace {

constexpr const char* kOnlyPoints = "Splines and ellipses cannot be constrained. Constrain their points instead";

} // namespace

EditError SketchEditor::Constrain(SketchConstraint constraint) {
    return Edit([&]() -> EditError {
        for (const int id : constraint.curves) {
            const auto* curve = document::FindCurve(data_, id);
            if (curve && !IsLine(*curve) && !IsRound(*curve)) {
                return kOnlyPoints;
            }
        }
        SketchData trial = data_;
        const auto without = SolveSketch(trial);
        constraint.id = data_.nextId++;
        data_.constraints.push_back(constraint);
        const auto with = SolveSketch(data_);
        if (!with.Ok()) {
            return "This contradicts the other constraints, or there is no shape that fits";
        }
        if (with.status == SolveStatus::RedundantOkay && without.status != SolveStatus::RedundantOkay) {
            return "The other constraints already ensure this";
        }
        return {};
    });
}

bool SketchEditor::TryConstrain(SketchConstraint constraint) {
    if (preview_) {
        return false;
    }
    const SketchData before = data_;
    if (Constrain(std::move(constraint)).empty()) {
        return true;
    }
    data_ = before;
    return false;
}

void SketchEditor::TryConstrainAll(const std::vector<SketchConstraint>& wanted) {
    if (preview_) {
        return;
    }
    // The solver does not notice every constraint that is there twice, and then counts too few ways to move.
    const auto isThere = [this](const SketchConstraint& c) {
        return std::any_of(data_.constraints.begin(), data_.constraints.end(), [&](const SketchConstraint& each) {
            return each.kind == c.kind && !each.driven && !IsDimension(c.kind) &&
                   std::is_permutation(each.points.begin(), each.points.end(), c.points.begin(), c.points.end()) &&
                   std::is_permutation(each.curves.begin(), each.curves.end(), c.curves.begin(), c.curves.end());
        });
    };
    std::vector<SketchConstraint> constraints;
    std::copy_if(wanted.begin(), wanted.end(), std::back_inserter(constraints), [&](const auto& c) { return !isThere(c); });
    if (constraints.empty()) {
        return;
    }
    // Mostly all of them fit, and then solving once is enough.
    SketchData trial = data_;
    const bool wasRedundant = SolveSketch(trial).status == SolveStatus::RedundantOkay;
    trial = data_;
    for (SketchConstraint c : constraints) {
        c.id = trial.nextId++;
        trial.constraints.push_back(std::move(c));
    }
    const auto solved = SolveSketch(trial);
    if (solved.Ok() && !wasRedundant && solved.status != SolveStatus::RedundantOkay) {
        data_ = std::move(trial);
        return;
    }
    for (const auto& c : constraints) {
        TryConstrain(c);
    }
}

EditError SketchEditor::MakeSymmetric(const std::vector<int>& lines, const SketchSelection& selection,
                                      const std::vector<int>& points, std::size_t curveCount) {
    const char* request = "Select two points, lines or circles, and then the line between them";
    if (lines.empty()) {
        return request;
    }
    const int axis = selection.curves.back();
    if (!Contains(lines, axis)) {
        return request;
    }
    const auto mirrorPair = [&](int a, int b) {
        return Constrain({0, SketchConstraintKind::Symmetric, {a, b}, {axis}, 0.0, false});
    };
    if (points.size() == 2 && curveCount == 1) {
        return mirrorPair(points[0], points[1]);
    }
    if (!points.empty() || curveCount != 3) {
        return request;
    }
    const SketchCurve a = CurveRef(selection.curves[0]);
    const SketchCurve b = CurveRef(selection.curves[1]);
    if (a.kind != b.kind || a.kind == SketchCurveKind::Arc) {
        return request;
    }
    return Edit([&]() -> EditError {
        if (a.kind == SketchCurveKind::Circle) {
            auto error = mirrorPair(a.points[0], b.points[0]);
            return error.empty()
                       ? Constrain({0, SketchConstraintKind::Equal, {}, {a.id, b.id}, 0.0, false})
                       : error;
        }
        // Pair the ends that already lie across from each other.
        const auto mid = Geometry(axis);
        const auto across = [&](int point) {
            const Vec2 at = PointRef(point).at;
            const Vec2 foot = PointAt(mid, ParameterAt(mid, at));
            return Vec2{2.0 * foot.u - at.u, 2.0 * foot.v - at.v};
        };
        const Vec2 start = across(a.points[0]);
        const bool swapped = Distance(start, PointRef(b.points[1]).at) <
                             Distance(start, PointRef(b.points[0]).at);
        for (std::size_t i = 0; i < 2; ++i) {
            const int other = b.points[swapped ? 1 - i : i];
            if (other == a.points[i]) {
                // The lines share this corner, so it can only lie on the mirror line.
                if (!TryConstrain({0, SketchConstraintKind::PointOnCurve, {other}, {axis}, 0.0, false}) &&
                    Distance(across(other), PointRef(other).at) > kTolerance) {
                    return "The corner between the lines cannot move onto the mirror line";
                }
            } else if (auto error = mirrorPair(a.points[i], other); !error.empty()) {
                return error;
            }
        }
        return {};
    });
}

EditError SketchEditor::ConstrainSelection(SketchConstraintKind kind, const SketchSelection& selection) {
    std::vector<int> lines;
    std::vector<int> round;
    for (const int id : selection.curves) {
        const auto* curve = document::FindCurve(data_, id);
        if (curve && IsLine(*curve)) {
            lines.push_back(id);
        } else if (curve && IsRound(*curve)) {
            round.push_back(id);
        } else {
            return kOnlyPoints;
        }
    }
    const auto& points = selection.points;
    const std::size_t curveCount = selection.curves.size();
    SketchConstraint c;
    c.kind = kind;
    c.curves = selection.curves;
    c.points = points;
    switch (kind) {
    case SketchConstraintKind::Coincident:
        if (points.size() == 1 && curveCount == 1) {
            c.kind = SketchConstraintKind::PointOnCurve;
            return Constrain(c);
        }
        return points.size() == 2 && curveCount == 0 ? Constrain(c)
                                                     : "Select two points, or a point and a curve";
    case SketchConstraintKind::Horizontal:
    case SketchConstraintKind::Vertical:
        if (points.size() == 2 && curveCount == 0) {
            return Constrain(c);
        }
        if (lines.empty() || !points.empty() || !round.empty()) {
            return "Select one or more lines, or two points";
        }
        return Edit([&]() -> EditError {
            for (const int line : lines) {
                c.curves = {line};
                if (auto error = Constrain(c); !error.empty()) {
                    return error;
                }
            }
            return {};
        });
    case SketchConstraintKind::Parallel:
    case SketchConstraintKind::Perpendicular:
        return lines.size() == 2 && round.empty() && points.empty() ? Constrain(c) : "Select two lines";
    case SketchConstraintKind::Tangent:
        return curveCount == 2 && !round.empty() && points.empty()
                   ? Constrain(c)
                   : "Select a circle or an arc, and a line or another circle or arc";
    case SketchConstraintKind::Concentric:
        return round.size() == 2 && lines.empty() && points.empty() ? Constrain(c)
                                                                    : "Select two circles or arcs";
    case SketchConstraintKind::Equal:
        return points.empty() && curveCount == 2 && (lines.size() == 2 || round.size() == 2)
                   ? Constrain(c)
                   : "Select two lines, or two circles or arcs";
    case SketchConstraintKind::Symmetric: {
        return MakeSymmetric(lines, selection, points, curveCount);
    }
    case SketchConstraintKind::Midpoint:
        return points.size() == 1 && curveCount == 1 && lines.size() == 1 ? Constrain(c) : "Select a point and a line";
    case SketchConstraintKind::Fixed:
        if (selection.Empty()) {
            return "Select what to fix first";
        }
        return Edit([&]() -> EditError {
            bool isNew = false;
            for (const int id : PointsOf(selection)) {
                isNew |= !PointRef(id).fixed && TryConstrain({0, kind, {id}, {}, 0.0, false});
            }
            for (const int id : round) {
                isNew |= CurveRef(id).kind == SketchCurveKind::Circle && TryConstrain({0, kind, {}, {id}, 0.0, false});
            }
            return isNew ? "" : "This cannot move already";
        });
    case SketchConstraintKind::PointOnCurve:
    case SketchConstraintKind::Distance:
    case SketchConstraintKind::HorizontalDistance:
    case SketchConstraintKind::VerticalDistance:
    case SketchConstraintKind::PointLineDistance:
    case SketchConstraintKind::Angle:
    case SketchConstraintKind::Diameter:
    case SketchConstraintKind::Radius:
    case SketchConstraintKind::LineDiameter:
        break;
    }
    return "Use Dimension for sizes";
}

EditError SketchEditor::MakeCollinear(const SketchSelection& selection) {
    const auto isLine = [&](int id) { return IsLine(CurveRef(id)); };
    if (!selection.points.empty() || selection.curves.size() < 2 ||
        !std::all_of(selection.curves.begin(), selection.curves.end(), isLine)) {
        return "Select two or more lines";
    }
    return Edit([&]() -> EditError {
        const int first = selection.curves.front();
        bool isNew = false;
        for (std::size_t i = 1; i < selection.curves.size(); ++i) {
            for (const int point : std::vector<int>(CurveRef(selection.curves[i]).points)) {
                if (Contains(CurveRef(first).points, point)) {
                    continue; // The corner that both share
                }
                const SketchConstraint onLine{0, SketchConstraintKind::PointOnCurve, {point}, {first}, 0.0, false};
                if (TryConstrain(onLine)) {
                    isNew = true;
                } else if (const auto line = Geometry(first); Distance(PointAt(line, ParameterAt(line, PointRef(point).at)),
                                                                        PointRef(point).at) > kTolerance) {
                    return "This contradicts the other constraints";
                }
            }
        }
        return isNew ? "" : "The other constraints already ensure this";
    });
}

} // namespace spark3d::sketch
