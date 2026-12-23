#include "spark3d/sketch/space_solver.hpp"

#include "spark3d/sketch/sketch_solver.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>

namespace spark3d::sketch {
namespace {

using document::SpaceConstraint;
using document::SpaceRule;
using document::SpaceSketch;
using kernel::Vec3;

constexpr double kShortest = 1.0e-4;

Vec3 Along(const SpaceSketch& sketch, int curve) {
    const auto& ends = document::FindCurve(sketch, curve)->points;
    const auto& a = document::FindPoint(sketch, ends.front())->at;
    const auto& b = document::FindPoint(sketch, ends.back())->at;
    return {b.x - a.x, b.y - a.y, b.z - a.z};
}
double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
double Size(const Vec3& v) {
    return std::sqrt(Dot(v, v));
}

double AngleBetween(const SpaceSketch& sketch, int a, int b) {
    // From the corner that the lines share, so that the angle is the one people see there.
    Vec3 first = Along(sketch, a);
    const Vec3 second = Along(sketch, b);
    const auto& one = document::FindCurve(sketch, a)->points;
    const auto& two = document::FindCurve(sketch, b)->points;
    if (one.back() == two.front() || one.front() == two.back()) {
        first = {-first.x, -first.y, -first.z};
    }
    const double sizes = Size(first) * Size(second);
    return sizes > 0.0 ? std::acos(std::clamp(Dot(first, second) / sizes, -1.0, 1.0)) * 180.0 / std::numbers::pi : 0.0;
}

} // namespace

double MeasuredSize(const SpaceSketch& sketch, const SpaceConstraint& size) {
    return size.rule == SpaceRule::Angle ? AngleBetween(sketch, size.a, size.b) : Size(Along(sketch, size.a));
}

std::string SolveSpaceConstraints(SpaceSketch& sketch, const std::vector<int>& dragged) {
    if (auto damage = document::CheckSpaceSketch(sketch); !damage.empty()) {
        return damage;
    }
    if (std::all_of(sketch.constraints.begin(), sketch.constraints.end(), [](const auto& c) { return c.rule == SpaceRule::Tangent; })) {
        return {}; // Tangent shapes the spline and moves no point.
    }
    SketchSolver solver;
    solver.AddFixedGeometry(true);
    const auto origin = solver.AddPoint3D(0.0, 0.0, 0.0);
    const EntityId axes[] = {solver.AddLine3D(origin, solver.AddPoint3D(1.0, 0.0, 0.0)),
                             solver.AddLine3D(origin, solver.AddPoint3D(0.0, 1.0, 0.0)),
                             solver.AddLine3D(origin, solver.AddPoint3D(0.0, 0.0, 1.0))};
    std::map<int, EntityId> points;
    std::map<int, EntityId> lines;
    std::vector<EntityId> kept;
    const auto isHeld = [](const auto& p) { return p.fixed || p.anchor; };
    for (const auto& p : sketch.points) {
        solver.AddFixedGeometry(isHeld(p));
        points[p.id] = solver.AddPoint3D(p.at.x, p.at.y, p.at.z);
        if (std::find(dragged.begin(), dragged.end(), p.id) != dragged.end()) {
            kept.push_back(points[p.id]);
        }
    }
    solver.AddFixedGeometry(false);
    for (const auto& c : sketch.curves) {
        if (c.kind == document::SpaceCurveKind::Line) {
            lines[c.id] = solver.AddLine3D(points[c.points[0]], points[c.points[1]]);
        }
    }
    const auto direction = [&](int curve) { return Along(sketch, curve); };
    for (const auto& c : sketch.constraints) {
        switch (c.rule) {
        case SpaceRule::AlongX:
        case SpaceRule::AlongY:
        case SpaceRule::AlongZ: solver.AddParallel(lines[c.a], axes[static_cast<int>(c.rule)]); break;
        case SpaceRule::Parallel: solver.AddParallel(lines[c.a], lines[c.b]); break;
        case SpaceRule::Perpendicular: solver.AddPerpendicular(lines[c.a], lines[c.b]); break;
        case SpaceRule::EqualLength: solver.AddEqualLength(lines[c.a], lines[c.b], 0); break;
        case SpaceRule::Length: {
            const auto& ends = document::FindCurve(sketch, c.a)->points;
            solver.AddDistance(points[ends[0]], points[ends[1]], c.value);
            break;
        }
        case SpaceRule::Angle: {
            // The solver measures between the directions in which the lines were drawn.
            const double sizes = Size(direction(c.a)) * Size(direction(c.b));
            const double drawn = sizes > 0.0 ? std::acos(std::clamp(Dot(direction(c.a), direction(c.b)) / sizes, -1.0, 1.0)) * 180.0 / std::numbers::pi : 0.0;
            const bool isOther = std::abs(drawn - AngleBetween(sketch, c.a, c.b)) > 1.0e-6;
            solver.AddAngle(lines[c.a], lines[c.b], isOther ? 180.0 - c.value : c.value);
            break;
        }
        case SpaceRule::Tangent: break;
        }
    }
    solver.SetDragged(kept);
    if (std::all_of(sketch.points.begin(), sketch.points.end(), isHeld)) {
        return "Every point is held in place, so nothing can move";
    }
    const auto result = solver.Solve();
    if (!result.Ok()) {
        return result.message.empty() ? "The constraints contradict each other" : result.message;
    }
    SpaceSketch solved = sketch;
    for (auto& p : solved.points) {
        if (!isHeld(p)) {
            p.at = solver.GetPoint3D(points[p.id]);
        }
    }
    for (const auto& c : solved.curves) {
        // A line without a length is parallel to everything, which is not what was meant.
        if (c.kind == document::SpaceCurveKind::Line && !(Size(Along(solved, c.id)) > kShortest)) {
            return "The constraints would shrink a line to nothing";
        }
    }
    sketch = std::move(solved);
    return {};
}

std::string SolveSpaceConstraints(SpaceSketch& sketch) {
    return SolveSpaceConstraints(sketch, {});
}

} // namespace spark3d::sketch
