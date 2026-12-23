#include "sketch_solve.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>

namespace spark3d::sketch {

namespace {

using document::SketchConstraint;
using document::SketchConstraintKind;
using document::SketchCurve;
using document::SketchData;
using kernel::SketchCurveKind;
using kernel::Vec2;

constexpr double kMinSize = 1.0e-3;
constexpr double kShrunk = 0.01; // Of its length: suspicious for a line that nobody made shorter

double Distance(const Vec2& a, const Vec2& b) {
    return std::hypot(a.u - b.u, a.v - b.v);
}

/// Hands a sketch to the solver and remembers which solver entity stands for what.
class Translation {
public:
    explicit Translation(const SketchData& sketch) : sketch_(sketch) {
        plane_ = solver_.AddWorkplane({}, {1.0, 0.0, 0.0}, {0.0, 1.0, 0.0});
        for (const auto& p : sketch.points) {
            solver_.AddFixedGeometry(p.fixed);
            points_[p.id] = solver_.AddPoint2D(plane_, p.at.u, p.at.v);
        }
        for (const auto& c : sketch.curves) {
            solver_.AddFixedGeometry(c.fixed);
            switch (c.kind) {
            case SketchCurveKind::Line:
                curves_[c.id] = solver_.AddLine2D(plane_, Point(c, 0), Point(c, 1), c.construction);
                break;
            case SketchCurveKind::Circle:
                curves_[c.id] = solver_.AddCircle2D(plane_, Point(c, 0), c.radius, c.construction);
                break;
            case SketchCurveKind::Arc:
                curves_[c.id] =
                    solver_.AddArc2D(plane_, Point(c, 0), Point(c, 1), Point(c, 2), c.construction);
                break;
            case SketchCurveKind::Spline:
            case SketchCurveKind::ControlSpline:
            case SketchCurveKind::Ellipse:
                break; // Only its points are solved for.
            }
        }
        solver_.AddFixedGeometry(false);
        for (const auto& c : sketch.constraints) {
            if (!c.driven) {
                Add(c);
            }
        }
    }

    SketchSolver& Solver() { return solver_; }
    EntityId PointEntity(int id) const { return points_.at(id); }
    EntityId CurveEntity(int id) const { return curves_.at(id); }

    void KeepLength(int lineId) {
        const SketchCurve& line = Curve(lineId);
        solver_.AddDistance(Point(line, 0), Point(line, 1), Distance(At(line.points[0]), At(line.points[1])), plane_);
    }

private:
    EntityId Point(const SketchCurve& c, std::size_t i) const { return points_.at(c.points.at(i)); }
    const SketchCurve& Curve(int id) const { return *document::FindCurve(sketch_, id); }
    Vec2 At(int pointId) const { return document::FindPoint(sketch_, pointId)->at; }

    /// Positive on the left of the line. The solver measures distances to a line with this sign.
    double Side(int pointId, const SketchCurve& line) const {
        const Vec2 a = At(line.points[0]);
        const Vec2 b = At(line.points[1]);
        const Vec2 p = At(pointId);
        return (b.u - a.u) * (p.v - a.v) - (b.v - a.v) * (p.u - a.u);
    }

    /// The end that both curves share, or 0.
    static int SharedEnd(const SketchCurve& a, const SketchCurve& b) {
        const std::size_t firstA = a.kind == SketchCurveKind::Arc ? 1 : 0;
        const std::size_t firstB = b.kind == SketchCurveKind::Arc ? 1 : 0;
        if (a.kind == SketchCurveKind::Circle || b.kind == SketchCurveKind::Circle) {
            return 0;
        }
        for (std::size_t i = firstA; i < a.points.size(); ++i) {
            for (std::size_t k = firstB; k < b.points.size(); ++k) {
                if (a.points[i] == b.points[k]) {
                    return a.points[i];
                }
            }
        }
        return 0;
    }

    double RadiusOf(const SketchCurve& c) const {
        return c.kind == SketchCurveKind::Circle ? c.radius : Distance(At(c.points[0]), At(c.points[1]));
    }

    void PutOn(EntityId point, const SketchCurve& curve) {
        if (curve.kind == SketchCurveKind::Line) {
            // The solver's own point-on-line relation starts from a poor guess and moves points
            // that already lie on the line. A distance of zero leaves them alone.
            solver_.AddPointLineDistance(point, curves_.at(curve.id), 0.0, plane_);
        } else {
            solver_.AddCoincident(point, curves_.at(curve.id), plane_);
        }
    }

    /// Keeps the distance of two points along one axis of the sketch, on the side where they are.
    void AddAlongAxis(const SketchConstraint& c, bool level) {
        const Vec2 a = At(c.points[0]);
        const Vec2 b = At(c.points[1]);
        // A helper line through the first point, across the direction that is measured
        const EntityId from = points_.at(c.points[0]);
        const EntityId to = solver_.AddPoint2D(plane_, a.u + (level ? 0.0 : 1.0), a.v + (level ? 1.0 : 0.0));
        level ? solver_.AddVertical(from, to, plane_) : solver_.AddHorizontal(from, to, plane_);
        solver_.AddDistance(from, to, 1.0, plane_);
        const EntityId line = solver_.AddLine2D(plane_, from, to, true);
        const double side = level ? a.u - b.u : b.v - a.v; // As in Side
        solver_.AddPointLineDistance(points_.at(c.points[1]), line, side > 0.0 ? -c.value : c.value, plane_);
    }

    void AddTangent(const SketchCurve& a, const SketchCurve& b) {
        if (b.kind == SketchCurveKind::Line) {
            AddTangent(b, a);
            return;
        }
        const EntityId centerB = Point(b, 0);
        const int shared = SharedEnd(a, b);
        // The point where they touch: a shared end, or a helper point that lies on both.
        EntityId touch = 0;
        if (shared != 0) {
            touch = points_.at(shared);
        } else {
            Vec2 guess;
            const Vec2 c = At(b.points[0]);
            if (a.kind == SketchCurveKind::Line) {
                const Vec2 p = At(a.points[0]);
                const Vec2 q = At(a.points[1]);
                const double length = std::max(Distance(p, q), kMinSize);
                const Vec2 d{(q.u - p.u) / length, (q.v - p.v) / length};
                const double along = (c.u - p.u) * d.u + (c.v - p.v) * d.v;
                guess = {p.u + d.u * along, p.v + d.v * along};
            } else {
                const Vec2 o = At(a.points[0]);
                const double gap = std::max(Distance(o, c), kMinSize);
                const double r = RadiusOf(a);
                // When `a` lies inside `b`, they touch on the side away from the center of `b`.
                const double sign = gap < RadiusOf(b) && r < RadiusOf(b) ? -1.0 : 1.0;
                guess = {o.u + sign * r * (c.u - o.u) / gap, o.v + sign * r * (c.v - o.v) / gap};
            }
            touch = solver_.AddPoint2D(plane_, guess.u, guess.v);
            PutOn(touch, a);
            PutOn(touch, b);
        }
        const EntityId spoke = solver_.AddLine2D(plane_, centerB, touch, true);
        if (a.kind == SketchCurveKind::Line) {
            solver_.AddPerpendicular(spoke, curves_.at(a.id), plane_);
        } else {
            solver_.AddPointLineDistance(Point(a, 0), spoke, 0.0, plane_);
        }
    }

    void Add(const SketchConstraint& c) {
        const auto point = [&](std::size_t i) { return points_.at(c.points[i]); };
        const auto curve = [&](std::size_t i) { return curves_.at(c.curves[i]); };
        switch (c.kind) {
        case SketchConstraintKind::Coincident:
            solver_.AddCoincident(point(0), point(1), plane_);
            break;
        case SketchConstraintKind::PointOnCurve:
            PutOn(point(0), Curve(c.curves[0]));
            break;
        case SketchConstraintKind::Horizontal:
            c.curves.empty() ? solver_.AddHorizontal(point(0), point(1), plane_)
                             : solver_.AddHorizontal(curve(0), plane_);
            break;
        case SketchConstraintKind::Vertical:
            c.curves.empty() ? solver_.AddVertical(point(0), point(1), plane_)
                             : solver_.AddVertical(curve(0), plane_);
            break;
        case SketchConstraintKind::Parallel:
            solver_.AddParallel(curve(0), curve(1), plane_);
            break;
        case SketchConstraintKind::Perpendicular:
            solver_.AddPerpendicular(curve(0), curve(1), plane_);
            break;
        case SketchConstraintKind::Tangent:
            AddTangent(Curve(c.curves[0]), Curve(c.curves[1]));
            break;
        case SketchConstraintKind::Concentric:
            solver_.AddCoincident(Point(Curve(c.curves[0]), 0), Point(Curve(c.curves[1]), 0), plane_);
            break;
        case SketchConstraintKind::Equal:
            Curve(c.curves[0]).kind == SketchCurveKind::Line
                ? solver_.AddEqualLength(curve(0), curve(1), plane_)
                : solver_.AddEqualRadius(curve(0), curve(1), plane_);
            break;
        case SketchConstraintKind::Symmetric:
            solver_.AddSymmetric(point(0), point(1), curve(0), plane_);
            break;
        case SketchConstraintKind::Distance:
            solver_.AddDistance(point(0), point(1), c.value, plane_);
            break;
        case SketchConstraintKind::HorizontalDistance:
        case SketchConstraintKind::VerticalDistance:
            AddAlongAxis(c, c.kind == SketchConstraintKind::HorizontalDistance);
            break;
        case SketchConstraintKind::PointLineDistance:
            // Measured by the solver with the opposite sign of Side.
            solver_.AddPointLineDistance(
                point(0), curve(0), Side(c.points[0], Curve(c.curves[0])) > 0.0 ? -c.value : c.value, plane_);
            break;
        case SketchConstraintKind::LineDiameter:
            solver_.AddPointLineDistance(
                point(0), curve(0), 0.5 * (Side(c.points[0], Curve(c.curves[0])) > 0.0 ? -c.value : c.value), plane_);
            break;
        case SketchConstraintKind::Angle:
            solver_.AddAngle(curve(0), curve(1), c.value, plane_, c.flipped);
            break;
        case SketchConstraintKind::Diameter:
            solver_.AddDiameter(curve(0), c.value, plane_);
            break;
        case SketchConstraintKind::Radius:
            solver_.AddDiameter(curve(0), 2.0 * c.value, plane_);
            break;
        case SketchConstraintKind::Midpoint:
            solver_.AddMidpoint(point(0), curve(0), plane_);
            break;
        case SketchConstraintKind::Fixed:
            c.curves.empty() ? solver_.AddFixedPoint(point(0), plane_)
                             : solver_.AddDiameter(curve(0), 2.0 * RadiusOf(Curve(c.curves[0])), plane_);
            break;
        }
    }

    const SketchData& sketch_;
    SketchSolver solver_;
    EntityId plane_ = 0;
    std::map<int, EntityId> points_;
    std::map<int, EntityId> curves_;
};

double LengthOf(const SketchData& sketch, const SketchCurve& line) {
    const auto p = document::GeometryOf(sketch, line).points;
    return Distance(p[0], p[1]);
}

/// Whether a curve shrank to nothing, which can satisfy constraints without being what was meant.
bool HasVanished(const SketchData& sketch, const SketchCurve& c) {
    const auto p = document::GeometryOf(sketch, c).points;
    switch (c.kind) {
    case SketchCurveKind::Line: return !(Distance(p[0], p[1]) > kMinSize);
    case SketchCurveKind::Circle: return !(c.radius > kMinSize);
    case SketchCurveKind::Arc: return !(Distance(p[0], p[1]) > kMinSize && Distance(p[1], p[2]) > kMinSize);
    case SketchCurveKind::Ellipse: return !(Distance(p[0], p[1]) > kMinSize && c.radius > kMinSize);
    case SketchCurveKind::ControlSpline:
    case SketchCurveKind::Spline: break;
    }
    return false;
}

/// Solves once and moves the geometry when that worked. `keepLength` names lines that must stay as
/// long as they are.
SolveResult SolveOnce(SketchData& sketch, const std::vector<int>& dragged, const std::vector<int>& keepLength) {
    Translation translation(sketch);
    auto& solver = translation.Solver();
    for (const int id : keepLength) {
        translation.KeepLength(id);
    }
    std::vector<EntityId> kept;
    for (const int id : dragged) {
        kept.push_back(translation.PointEntity(id));
    }
    solver.SetDragged(kept);
    SolveResult result = solver.Solve();
    if (!result.Ok()) {
        return result;
    }
    for (auto& p : sketch.points) {
        if (!p.fixed) {
            p.at = solver.GetPoint2D(translation.PointEntity(p.id));
        }
    }
    for (auto& c : sketch.curves) {
        if (c.kind == SketchCurveKind::Circle && !c.fixed) {
            c.radius = std::abs(solver.GetCircleRadius(translation.CurveEntity(c.id)));
        }
    }
    return result;
}

void MeasureDriven(SketchData& sketch) {
    for (auto& c : sketch.constraints) {
        if (c.driven) {
            c.value = MeasuredSize(sketch, c);
        }
    }
}

} // namespace

SolveResult SolveSketch(SketchData& sketch, const std::vector<int>& dragged) {
    const auto isFixed = [](const auto& item) { return item.fixed; };
    if (std::all_of(sketch.points.begin(), sketch.points.end(), isFixed) &&
        std::all_of(sketch.curves.begin(), sketch.curves.end(), isFixed)) {
        // Nothing can move, so a constraint can only repeat or contradict what is there.
        const bool isFree = std::all_of(sketch.constraints.begin(), sketch.constraints.end(), [](const auto& c) { return c.driven; });
        SolveResult result;
        result.dof = 0;
        result.status = isFree ? SolveStatus::Okay : SolveStatus::Inconsistent;
        result.dofStatus = isFree ? DofStatus::FullyConstrained : DofStatus::OverConstrained;
        MeasureDriven(sketch);
        return result;
    }
    // Two lines count as parallel or upright to each other when one of them has no length, and the
    // solver sometimes heads for that way out. Then another attempt keeps the length of those lines.
    SketchData shape;
    SolveResult best;
    std::vector<int> keepLength;
    for (int attempt = 0; attempt < 4; ++attempt) {
        SketchData solved = sketch;
        SolveResult result = SolveOnce(solved, dragged, keepLength);
        if (result.Ok() && !keepLength.empty()) {
            result = SolveOnce(solved, dragged, {}); // Already in place. This counts what can still move.
        }
        if (attempt == 0) {
            shape = solved;
            best = result;
        }
        if (!result.Ok()) {
            break;
        }
        const std::size_t before = keepLength.size();
        for (std::size_t i = 0; i < solved.curves.size(); ++i) {
            const SketchCurve& c = solved.curves[i];
            if (c.kind == SketchCurveKind::Line && LengthOf(solved, c) < kShrunk * LengthOf(sketch, c) &&
                std::find(keepLength.begin(), keepLength.end(), c.id) == keepLength.end()) {
                keepLength.push_back(c.id);
            }
        }
        if (keepLength.size() == before) {
            shape = std::move(solved);
            best = result;
            break;
        }
    }
    // Without a better answer the first one counts, because a line may have to become this short.
    if (!best.Ok()) {
        return best;
    }
    if (std::any_of(shape.curves.begin(), shape.curves.end(),
                    [&](const SketchCurve& c) { return HasVanished(shape, c); })) {
        best.status = SolveStatus::Inconsistent;
        best.message = "A line or arc would shrink to nothing";
        return best;
    }
    sketch = std::move(shape);
    MeasureDriven(sketch);
    return best;
}

double MeasuredAngle(const SketchData& sketch, int lineA, int lineB, bool flipped) {
    const auto direction = [&](int id) {
        const auto p = document::GeometryOf(sketch, *document::FindCurve(sketch, id)).points;
        return Vec2{p[1].u - p[0].u, p[1].v - p[0].v};
    };
    Vec2 a = direction(lineA);
    const Vec2 b = direction(lineB);
    if (flipped) {
        a = {-a.u, -a.v};
    }
    return std::abs(std::atan2(a.u * b.v - a.v * b.u, a.u * b.u + a.v * b.v)) * 180.0 / std::numbers::pi;
}

double MeasuredSize(const SketchData& sketch, const SketchConstraint& dimension) {
    const auto at = [&](std::size_t i) { return document::FindPoint(sketch, dimension.points[i])->at; };
    const auto shape = [&](std::size_t i) {
        return document::GeometryOf(sketch, *document::FindCurve(sketch, dimension.curves[i]));
    };
    switch (dimension.kind) {
    case SketchConstraintKind::Distance: return Distance(at(0), at(1));
    case SketchConstraintKind::HorizontalDistance: return std::abs(at(0).u - at(1).u);
    case SketchConstraintKind::VerticalDistance: return std::abs(at(0).v - at(1).v);
    case SketchConstraintKind::PointLineDistance:
    case SketchConstraintKind::LineDiameter: {
        const auto line = shape(0).points;
        const Vec2 along{line[1].u - line[0].u, line[1].v - line[0].v};
        const double across = along.u * (at(0).v - line[0].v) - along.v * (at(0).u - line[0].u);
        const double gap = std::abs(across) / std::max(Distance(line[0], line[1]), kMinSize);
        return dimension.kind == SketchConstraintKind::LineDiameter ? 2.0 * gap : gap;
    }
    case SketchConstraintKind::Angle:
        return MeasuredAngle(sketch, dimension.curves[0], dimension.curves[1], dimension.flipped);
    case SketchConstraintKind::Radius:
    case SketchConstraintKind::Diameter: {
        const auto round = shape(0);
        const double radius = round.kind == SketchCurveKind::Circle ? round.radius : Distance(round.points[0], round.points[1]);
        return dimension.kind == SketchConstraintKind::Radius ? radius : 2.0 * radius;
    }
    default: return dimension.value;
    }
}

} // namespace spark3d::sketch
