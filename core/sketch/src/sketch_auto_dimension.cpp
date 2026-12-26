#include "spark3d/sketch/sketch_editor.hpp"

#include "sketch_solve.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <utility>

namespace spark3d::sketch {

namespace {

using document::SketchConstraint;
using document::SketchConstraintKind;
using document::SketchCurve;
using kernel::SketchCurveKind;
using kernel::Vec2;

constexpr double kStraight = 1.7e-3; // The sine of a tenth of a degree
constexpr double kNothing = 1.0e-6;

double Length(const Vec2& a) {
    return std::hypot(a.u, a.v);
}

bool IsRound(const SketchCurve& c) {
    return c.kind == SketchCurveKind::Circle || c.kind == SketchCurveKind::Arc;
}

} // namespace

EditError SketchEditor::AutoDimension(const SketchSelection& selection, const AutoDimensions& wanted, int* added) {
    constexpr std::size_t kMostCurves = 400; // Every size is tried on its own.
    std::vector<SketchCurve> curves;
    std::set<int> pointIds(selection.points.begin(), selection.points.end());
    const bool all = selection.points.empty() && selection.curves.empty();
    for (const auto& curve : data_.curves) {
        const bool isChosen = all || std::find(selection.curves.begin(), selection.curves.end(), curve.id) != selection.curves.end();
        if (isChosen && !curve.fixed && !IsAxisLine(curve)) {
            curves.push_back(curve);
            pointIds.insert(curve.points.begin(), curve.points.end());
        }
    }
    if (all) {
        for (const auto& point : data_.points) {
            pointIds.insert(point.id);
        }
    }
    std::erase_if(pointIds, [&](int id) { return PointRef(id).fixed; });
    if (pointIds.empty()) {
        return "There is nothing here that needs a size";
    }
    if (curves.size() > kMostCurves) {
        return "This is too much at once. Select a part of the sketch first";
    }
    const std::size_t before = data_.constraints.size();
    const EditError error = Edit([&]() -> EditError {
        if (wanted.constraints) {
            AddObviousConstraints(curves);
        }
        if (wanted.dimensions) {
            AddMissingSizes(curves, {pointIds.begin(), pointIds.end()}, wanted.fromCenter);
        }
        return data_.constraints.size() == before ? "The sketch already has all the sizes it needs" : "";
    });
    if (added) {
        *added = error.empty() ? static_cast<int>(data_.constraints.size() - before) : 0;
    }
    return error;
}

void SketchEditor::AddObviousConstraints(const std::vector<SketchCurve>& curves) {
    const auto at = [&](int id) { return document::FindPoint(data_, id)->at; };
    std::vector<SketchConstraint> found;
    for (const auto& curve : curves) {
        if (curve.kind != SketchCurveKind::Line) {
            continue;
        }
        const Vec2 a = at(curve.points[0]);
        const Vec2 b = at(curve.points[1]);
        const double length = std::max(std::hypot(b.u - a.u, b.v - a.v), kNothing);
        if (std::abs(b.v - a.v) < kStraight * length) {
            found.push_back({0, SketchConstraintKind::Horizontal, {}, {curve.id}, 0.0, false});
        } else if (std::abs(b.u - a.u) < kStraight * length) {
            found.push_back({0, SketchConstraintKind::Vertical, {}, {curve.id}, 0.0, false});
        }
    }
    // The direction in which a line or an arc runs at one of its ends
    const auto along = [&](const SketchCurve& c, int end) {
        const Vec2 from = c.kind == SketchCurveKind::Line ? at(c.points[c.points[0] == end ? 1 : 0]) : at(c.points[0]);
        const Vec2 way{at(end).u - from.u, at(end).v - from.v};
        const double length = std::max(Length(way), kNothing);
        const Vec2 unit{way.u / length, way.v / length};
        return c.kind == SketchCurveKind::Line ? unit : Vec2{-unit.v, unit.u};
    };
    for (std::size_t i = 0; i < curves.size(); ++i) {
        const auto& a = curves[i];
        for (std::size_t k = i + 1; k < curves.size(); ++k) {
            const auto& b = curves[k];
            const bool isLinePair = a.kind == SketchCurveKind::Line && b.kind == SketchCurveKind::Line;
            const auto hasEnds = [](const SketchCurve& c) { return c.kind == SketchCurveKind::Line || c.kind == SketchCurveKind::Arc; };
            if (!hasEnds(a) || !hasEnds(b)) {
                continue;
            }
            for (std::size_t end = a.kind == SketchCurveKind::Arc ? 1 : 0; end < a.points.size(); ++end) {
                const auto first = b.points.begin() + (b.kind == SketchCurveKind::Arc ? 1 : 0);
                if (std::find(first, b.points.end(), a.points[end]) == b.points.end()) {
                    continue;
                }
                const Vec2 p = along(a, a.points[end]);
                const Vec2 q = along(b, a.points[end]);
                if (isLinePair && std::abs(p.u * q.u + p.v * q.v) < kStraight) {
                    found.push_back({0, SketchConstraintKind::Perpendicular, {}, {a.id, b.id}, 0.0, false});
                } else if (!isLinePair && std::abs(p.u * q.v - p.v * q.u) < kStraight) {
                    found.push_back({0, SketchConstraintKind::Tangent, {}, {a.id, b.id}, 0.0, false});
                }
            }
        }
    }
    TryConstrainAll(found);
}

void SketchEditor::AddMissingSizes(const std::vector<SketchCurve>& curves, const std::vector<int>& points, bool fromCenter) {
    const auto at = [&](int id) { return document::FindPoint(data_, id)->at; };
    Vec2 low = at(points.front());
    Vec2 high = low;
    for (const int id : points) {
        low = {std::min(low.u, at(id).u), std::min(low.v, at(id).v)};
        high = {std::max(high.u, at(id).u), std::max(high.v, at(id).v)};
    }
    const double step = std::max(0.06 * std::max(high.u - low.u, high.v - low.v), 1.0); // Between two rows of sizes
    // The solver takes some constraints that only repeat others, and then counts too few ways to move.
    const auto waysToMove = [&]() {
        if (const auto freedom = FreedomOf(data_); freedom.isKnown) {
            return freedom.ways;
        }
        document::SketchData trial = data_;
        const auto solved = SolveSketch(trial);
        return solved.Ok() ? solved.dof : -1;
    };
    const auto isDone = [&]() { return waysToMove() == 0; };
    const auto add = [&](const SketchConstraint& c) {
        const document::SketchData before = data_;
        const int ways = waysToMove();
        if (ways == 0 || !TryConstrain(c)) {
            return false;
        }
        if (waysToMove() >= ways) {
            data_ = before;
            return false;
        }
        return true;
    };
    const auto hasSize = [&](const SketchSelection& of) {
        if (const auto dimension = DimensionOf(of); dimension && dimension->constraint.value > kNothing) {
            add(dimension->constraint);
        }
    };
    for (const auto& curve : curves) {
        if (IsRound(curve)) {
            hasSize({{}, {curve.id}, {}});
        }
    }
    for (const auto& curve : curves) {
        if (curve.kind == SketchCurveKind::Line) {
            hasSize({{}, {curve.id}, {}});
        }
    }
    // The corners between slanted lines
    for (std::size_t i = 0; i < curves.size(); ++i) {
        for (std::size_t k = i + 1; k < curves.size(); ++k) {
            const auto& a = curves[i];
            const auto& b = curves[k];
            if (a.kind == SketchCurveKind::Line && b.kind == SketchCurveKind::Line &&
                std::find_first_of(a.points.begin(), a.points.end(), b.points.begin(), b.points.end()) != a.points.end()) {
                hasSize({{}, {a.id, b.id}, {}});
            }
        }
    }
    int rows = 0;
    int columns = 0;
    const auto place = [&](int from, int to) {
        for (const bool level : {true, false}) {
            const Vec2 a = at(from);
            const Vec2 b = at(to);
            const double size = std::abs(level ? a.u - b.u : a.v - b.v);
            SketchConstraint c;
            c.points = {from, to};
            if (size < kNothing) { // One above the other, or beside
                c.kind = level ? SketchConstraintKind::Vertical : SketchConstraintKind::Horizontal;
            } else {
                c.kind = level ? SketchConstraintKind::HorizontalDistance : SketchConstraintKind::VerticalDistance;
                c.value = size;
                c.placed = true;
                c.place = level ? Vec2{0.0, low.v - step * (rows + 1) - 0.5 * (a.v + b.v)}
                                : Vec2{low.u - step * (columns + 1) - 0.5 * (a.u + b.u), 0.0};
            }
            if (add(c) && c.placed) {
                ++(level ? rows : columns);
            }
        }
    };
    // Everything else is measured from the corner at the lower left.
    const int corner = *std::min_element(points.begin(), points.end(), [&](int a, int b) {
        return at(a).u + at(a).v < at(b).u + at(b).v;
    });
    if (fromCenter && !isDone()) {
        place(OriginPoint(), corner);
    }
    for (const int id : points) {
        if (isDone()) {
            return;
        }
        if (id != corner) {
            place(corner, id);
        }
    }
}

EditError SketchEditor::Stretch(const SketchSelection& selection, const Vec2& shift) {
    const auto moving = PointsOf(selection);
    if (moving.empty()) {
        return "Select the part that moves first";
    }
    const auto moves = [&](int id) { return std::find(moving.begin(), moving.end(), id) != moving.end(); };
    return Edit([&]() -> EditError {
        for (const int id : moving) {
            auto& point = PointRef(id);
            if (point.fixed) {
                return "Projected edges cannot be stretched";
            }
            point.at = {point.at.u + shift.u, point.at.v + shift.v};
        }
        // Sizes between what moves and what stays follow.
        for (auto& c : data_.constraints) {
            if (!document::IsDimension(c.kind) || c.driven) {
                continue;
            }
            std::vector<int> on = c.points;
            for (const int curve : c.curves) {
                const auto& points = CurveRef(curve).points;
                on.insert(on.end(), points.begin(), points.end());
            }
            const auto count = std::count_if(on.begin(), on.end(), moves);
            if (count == 0 || count == static_cast<std::ptrdiff_t>(on.size())) {
                continue;
            }
            const double size = MeasuredSize(data_, c);
            if (std::abs(size - c.value) > kNothing) {
                if (size < kNothing) {
                    return "This would leave nothing between two things that have a size";
                }
                c.value = size;
                c.formula.clear();
            }
        }
        const auto wanted = data_.points;
        if (!SolveSketch(data_, moving).Ok() || std::any_of(wanted.begin(), wanted.end(), [&](const auto& point) {
                const Vec2 now = PointRef(point.id).at;
                return moves(point.id) && Length({now.u - point.at.u, now.v - point.at.v}) > 1.0e-3;
            })) {
            return "The constraints hold this in place. Remove some of them first";
        }
        return {};
    });
}

} // namespace spark3d::sketch
