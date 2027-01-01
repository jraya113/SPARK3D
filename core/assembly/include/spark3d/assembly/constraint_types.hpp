#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <vector>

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
    // Motions. The first three link joints that are there already
    Gear,  // Two turns: gears, or a belt when flipped
    Rack,  // The turn of one joint and the slide of another one
    Screw, // The turn and the slide of one joint
    Cam,   // A round or flat follower stays on the outline of a part
    Slot,  // A pin stays in a slot with round ends
    // Sets of parts
    RigidGroup, // They keep their places to each other
    ContactSet, // They stop when they touch. Does not hold anything
    // More constraints
    Symmetry, // One is the mirror image of the other in a third plane
};

[[nodiscard]] constexpr bool IsJoint(ConstraintKind kind) { 
    return kind >= ConstraintKind::Rigid && kind <= ConstraintKind::Ball;
}
/// Links joints and has no faces of its own.
[[nodiscard]] constexpr bool IsLink(ConstraintKind kind) {
    return kind >= ConstraintKind::Gear && kind <= ConstraintKind::Screw;
}
[[nodiscard]] constexpr bool IsMotion(ConstraintKind kind) {
    return kind >= ConstraintKind::Gear && kind <= ConstraintKind::Slot;
}
/// Has any number of parts, and no faces.
[[nodiscard]] constexpr bool IsSet(ConstraintKind kind) {
    return kind == ConstraintKind::RigidGroup || kind == ConstraintKind::ContactSet;
}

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

/// A curve in a plane that a cam follower or a pin keeps to, as short straight pieces.
struct Outline {
    Datum frame; // The curve lies square to `direction`, with `xDir` as its X axis and `point` as its origin
    std::vector<kernel::Vec2> points; // A closed one does not repeat the first point
    bool closed = true;
    bool materialInside = true; // For a closed one: a cam, or else a hole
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
    /// The plane of a Symmetry, on part `c`, which may also be one of the two.
    int c = -1;
    Datum third{};
    std::shared_ptr<const Outline> outline; // For a Cam or a Slot, on part `a` in place of `first`
    double offset = 0.0;   // Distance along `first`, in mm
    double angleDeg = 0.0; // Of an Angle, and the turn of a joint around its axis
    bool flipped = false;  // The other way round, or the inside of a tangent face
    /// Holds a joint at `offset` and `angleDeg`, also where it could move.
    bool driven = false;
    /// What a driven joint leaves free all the same.
    bool freeSlide = false;
    bool freeTurn = false;
    std::optional<Range> slideLimits; // In mm, for joints that slide
    std::optional<Range> turnLimits;  // In degrees, for joints that turn

    // For links. `a`, `b` and the datums stay empty then.
    int firstJoint = -1; // Index of the constraint. For a Screw, the only joint
    int secondJoint = -1;
    double firstCount = 1.0; // Teeth of the gears. Whole numbers
    double secondCount = 1.0;
    double pitch = 1.0; // In mm of slide for a full turn
    /// Where the joints stand to each other, in degrees. Without it, they stay as they are now.
    std::optional<double> phaseDeg;
};

/// How two joints move together: `firstFactor` * (first motion) + `secondFactor` * (second motion) stays the same.
/// Turns are in radians and slides in mm, of the second part of a joint against its first one.
struct Coupling {
    std::size_t firstJoint = 0; // Its turn
    std::size_t secondJoint = 0;
    bool secondSlides = false;
    double firstFactor = 1.0;
    double secondFactor = 1.0;
};

/// A part that is not bent by the constraints.
struct RigidPart {
    kernel::Plane3 place{}; // Where its origin, its Z and its X axis are
    bool fixed = false;
    kernel::BoundingBox bounds{}; // In its own coordinates
};

/// The value of a constraint or a joint that is moved from one end to the other.
enum class DrivenValue { Offset, Angle };

struct JointPosition {
    double slide = 0.0;   // In mm
    double turnDeg = 0.0; // From -180 to 180, or within the limits of the joint
};

/// The single motions that together make up everything a part can still do. As many as its degrees of freedom.
struct FreeMotions {
    std::vector<kernel::Vec3> slides; // Directions in the model, square to each other
    struct Turn {
        kernel::Vec3 axis;
        kernel::Vec3 point; // On the axis, as near to the middle of the part as it goes
    };
    std::vector<Turn> turns;

    [[nodiscard]] int Count() const { return static_cast<int>(slides.size() + turns.size()); }
};

} // namespace spark3d::assembly
