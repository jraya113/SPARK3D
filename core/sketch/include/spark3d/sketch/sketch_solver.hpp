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

struct SolveResult {
    SolveStatus status = SolveStatus::Inconsistent;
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

    // --- Coordinate systems / workplanes ---
    /// Adds a 2D workplane positioned at `origin` with orthonormal axes (uDir, vDir).
    EntityId AddWorkplane(
        const kernel::Vec3& origin,
        const kernel::Vec3& uDir,
        const kernel::Vec3& vDir);

    // --- Entities ---
    EntityId AddPoint2D(EntityId workplane, double u, double v);
    EntityId AddPoint3D(double x, double y, double z);
    EntityId AddLine2D(EntityId workplane, EntityId ptA, EntityId ptB);
    EntityId AddLine3D(EntityId ptA, EntityId ptB);
    EntityId AddCircle2D(EntityId workplane, EntityId centerPt, double radius);
    EntityId AddArc2D(EntityId workplane, EntityId centerPt, EntityId startPt, EntityId endPt);

    // --- Constraints ---
    ConstraintId AddCoincident(EntityId entityA, EntityId entityB, EntityId workplane = 0);
    ConstraintId AddPointOnLine(EntityId pt, EntityId line, EntityId workplane = 0);
    ConstraintId AddParallel(EntityId lineA, EntityId lineB, EntityId workplane = 0);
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
