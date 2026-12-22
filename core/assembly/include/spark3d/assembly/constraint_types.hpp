#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <optional>

namespace spark3d::assembly {

/// How two parts are held together. Saved documents store these as numbers, so append new entries
/// and never reorder them.
enum class ConstraintKind {
    // Constraints
    Mate,    // Faces against each other, axes on one line, points on each other
    Flush,   // Faces level with each other
    Angle,   // A fixed angle between the directions
    Tangent, // A round face touches a flat or a round one
    Insert,  // On one axis with the faces against each other, like a bolt in a hole
    // Joints. The name says what stays free
    Rigid,
    Rotational,
    Slider,
    Cylindrical,
    Planar,
    Ball,
};

[[nodiscard]] constexpr bool IsJoint(ConstraintKind kind) { return kind >= ConstraintKind::Rigid; }

/// The motions that a joint leaves free and that have a value: a turn around its axis and a slide
/// along it.
[[nodiscard]] constexpr bool CanTurn(ConstraintKind kind) {
    return kind == ConstraintKind::Rotational || kind == ConstraintKind::Cylindrical;
}
[[nodiscard]] constexpr bool CanSlide(ConstraintKind kind) {
    return kind == ConstraintKind::Slider || kind == ConstraintKind::Cylindrical;
}

/// The part of a face or an edge that a constraint holds on to.
struct Datum {
    enum class Form {
        Plane,  // `direction` points out of the material
        Circle, // The rim of a flat face. `direction` points out of that face
        Axis,   // A line, a cylinder or a cone. `radius` is 0 unless it is a cylinder
        Point,  // The center of a sphere with this radius
    };
    Form form = Form::Plane;
    kernel::Vec3 point{};
    kernel::Vec3 direction{0.0, 0.0, 1.0};
    kernel::Vec3 xDir{1.0, 0.0, 0.0}; // Square to `direction`. A turn is measured from here
    double radius = 0.0;
};

struct Range {
    double min = 0.0;
    double max = 0.0;
};

/// Holds `second` on part `b` to `first` on part `a`. Both are in the coordinates of their part.
struct PartConstraint {
    ConstraintKind kind = ConstraintKind::Mate;
    int a = 0; // Index of the part
    int b = 0;
    Datum first;
    Datum second;
    double offset = 0.0;   // Distance along `first`, in mm
    double angleDeg = 0.0; // Of an Angle, and the turn of a joint around its axis
    bool flipped = false;  // The other way round, or the inside of a tangent face
    /// Holds a joint at `offset` and `angleDeg`, also where it could move.
    bool driven = false;
    std::optional<Range> slideLimits; // In mm, for joints that slide
    std::optional<Range> turnLimits;  // In degrees, for joints that turn
};

/// A part that is not bent by the constraints.
struct RigidPart {
    kernel::Plane3 place{}; // Where its origin, its Z and its X axis are
    bool fixed = false;
    kernel::BoundingBox bounds{}; // In its own coordinates
};

struct JointPosition {
    double slide = 0.0;   // In mm
    double turnDeg = 0.0; // From -180 to 180, or within the limits of the joint
};

} // namespace spark3d::assembly
