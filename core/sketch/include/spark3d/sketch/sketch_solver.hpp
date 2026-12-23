#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace spark3d::sketch {

using EntityId = std::uint32_t;
using ConstraintId = std::uint32_t;
using ParamId = std::uint32_t;

enum class SolveStatus {
    Okay,
    RedundantOkay,
    Inconsistent,
    DidntConverge,
    TooManyUnknowns,
};

enum class DofStatus {
    UnderConstrained,
    FullyConstrained,
    OverConstrained,
};

[[nodiscard]] inline const char* DofStatusLabel(DofStatus s) noexcept {
    switch (s) {
    case DofStatus::UnderConstrained:
        return "Under-constrained";
    case DofStatus::FullyConstrained:
        return "Fully constrained";
    case DofStatus::OverConstrained:
        return "Over-constrained";
    }
    return "Unknown";
}

struct SolveResult {
    SolveStatus status = SolveStatus::Inconsistent;
    DofStatus dofStatus = DofStatus::UnderConstrained;
    int dof = -1;
    std::vector<ConstraintId> failedConstraints;
    std::string message;

    [[nodiscard]] bool Ok() const noexcept {
        return status == SolveStatus::Okay || status == SolveStatus::RedundantOkay;
    }
};

/// Stateless, thread-safe C++20 wrapper over SolveSpace's libslvs (Slvs_System API).
/// Supports 2D (workplane) and 3D geometric constraints with zero Qt dependencies.
class SketchSolver {
public:
    SketchSolver();
    ~SketchSolver();

    SketchSolver(const SketchSolver&) = delete;
    SketchSolver& operator=(const SketchSolver&) = delete;
    SketchSolver(SketchSolver&&) noexcept;
    SketchSolver& operator=(SketchSolver&&) noexcept;

    void Clear();

    /// Points and curves added while this is on keep their place. They add no degrees of freedom.
    void AddFixedGeometry(bool on);

    /// Points that should stay where they are if the constraints allow it.
    void SetDragged(const std::vector<EntityId>& points);

    // --- Coordinate systems / workplanes ---
    /// Adds a 2D workplane positioned at `origin` with orthonormal axes (uDir, vDir).
    EntityId AddWorkplane(
        const kernel::Vec3& origin,
        const kernel::Vec3& uDir,
        const kernel::Vec3& vDir);

    // --- Entities ---
    EntityId AddPoint2D(EntityId workplane, double u, double v);
    EntityId AddPoint3D(double x, double y, double z);
    EntityId AddLine2D(
        EntityId workplane,
        EntityId ptA,
        EntityId ptB,
        bool isConstruction = false);
    EntityId AddLine3D(EntityId ptA, EntityId ptB, bool isConstruction = false);
    EntityId AddCircle2D(
        EntityId workplane,
        EntityId centerPt,
        double radius,
        bool isConstruction = false);
    EntityId AddArc2D(
        EntityId workplane,
        EntityId centerPt,
        EntityId startPt,
        EntityId endPt,
        bool isConstruction = false);

    // --- Construction geometry flags ---
    void SetEntityConstruction(EntityId entity, bool isConstruction);
    [[nodiscard]] bool IsEntityConstruction(EntityId entity) const;

    // --- Parametric sketch patterns ---
    struct PatternResult2D {
        std::vector<EntityId> points;
        std::vector<EntityId> lines;
        std::vector<ConstraintId> constraints;
    };

    /// Creates a rectangular 2D pattern of copies of `seedLine` (cols x rows).
    PatternResult2D AddRectangularPattern2D(
        EntityId workplane,
        EntityId seedStartPt,
        EntityId seedEndPt,
        int cols,
        int rows,
        double spacingU,
        double spacingV,
        bool isConstruction = false);

    /// Creates a circular 2D pattern of `count` copies of a point/segment around `center`.
    PatternResult2D AddCircularPattern2D(
        EntityId workplane,
        const kernel::Vec2& center,
        const kernel::Vec2& seedStart,
        const kernel::Vec2& seedEnd,
        int count,
        double totalAngleDegrees = 360.0,
        bool isConstruction = false);

    // --- Constraints ---
    ConstraintId AddCoincident(EntityId entityA, EntityId entityB, EntityId workplane = 0);
    ConstraintId AddMidpoint(EntityId pt, EntityId line, EntityId workplane = 0);
    ConstraintId AddPointOnLine(EntityId pt, EntityId line, EntityId workplane = 0);
    ConstraintId AddParallel(EntityId lineA, EntityId lineB, EntityId workplane = 0);
    /// Keeps the distance between two points, measured along a line in space.
    ConstraintId AddProjectedDistance(EntityId ptA, EntityId ptB, EntityId line, double value);
    ConstraintId AddPerpendicular(EntityId lineA, EntityId lineB, EntityId workplane = 0);
    ConstraintId AddTangent(EntityId entityA, EntityId entityB, EntityId workplane = 0);
    ConstraintId AddDistance(
        EntityId entityA,
        EntityId entityB,
        double value,
        EntityId workplane = 0);
    ConstraintId AddPointLineDistance(
        EntityId pt,
        EntityId line,
        double value,
        EntityId workplane = 0);
    ConstraintId AddAngle(
        EntityId lineA,
        EntityId lineB,
        double angleDegrees,
        EntityId workplane = 0,
        bool supplementary = false);
    ConstraintId AddHorizontal(EntityId line, EntityId workplane);
    ConstraintId AddVertical(EntityId line, EntityId workplane);
    ConstraintId AddHorizontal(EntityId ptA, EntityId ptB, EntityId workplane);
    ConstraintId AddVertical(EntityId ptA, EntityId ptB, EntityId workplane);
    ConstraintId AddEqualLength(EntityId lineA, EntityId lineB, EntityId workplane);
    ConstraintId AddEqualRadius(EntityId circleA, EntityId circleB, EntityId workplane);
    ConstraintId AddSymmetric(EntityId ptA, EntityId ptB, EntityId line, EntityId workplane);
    ConstraintId AddFixedPoint(EntityId pt, EntityId workplane = 0);
    ConstraintId AddDiameter(EntityId circleOrArc, double diameter, EntityId workplane = 0);

    // --- Solve & query ---
    [[nodiscard]] SolveResult Solve(bool findFailedConstraints = true);

    [[nodiscard]] kernel::Vec2 GetPoint2D(EntityId pt) const;
    [[nodiscard]] kernel::Vec3 GetPoint3D(EntityId pt) const;
    [[nodiscard]] double GetCircleRadius(EntityId circle) const;

    void SetPoint2D(EntityId pt, double u, double v);
    void SetPoint3D(EntityId pt, double x, double y, double z);

private:
    struct Impl;
    Impl* impl_ = nullptr;
};

} // namespace spark3d::sketch
