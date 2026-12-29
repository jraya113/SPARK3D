#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/kernel/plastic_features.hpp"

#include <vector>

// Joints between parts that come out of a 3D printer or a laser cutter.
namespace spark3d::kernel {

enum class JointShape {
    Tabs,
    Dovetail,
    Fingers,
};

/// Tabs, a dovetail or fingers along straight lines, and the room for them in another body.
struct EdgeJointSpec {
    struct Line {
        Vec3 start{};
        Vec3 end{};
    };
    std::vector<Line> lines; // Along the middle of the joint, in the plane where the bodies meet
    Vec3 out{0.0, 0.0, 1.0}; // From the body with the tabs into the other one
    JointShape shape = JointShape::Tabs;
    int count = 2;          // Tabs on each line, or its parts for tabs and gaps in turn
    double width = 8.0;     // Of a tab along the line, or of a dovetail across it at its foot
    double height = 3.0;
    double thickness = 3.0; // Of tabs and fingers, across the line
    double angleDegrees = 15.0; // Of the sides of a dovetail
    double clearance = 0.2; // On every side
};
[[nodiscard]] Result<Shape> MakeJointTabs(const EdgeJointSpec& spec);
[[nodiscard]] Result<Shape> MakeJointSlots(const EdgeJointSpec& spec);

/// A post with lugs that goes into a socket and holds after a turn.
struct TwistLockSpec {
    std::vector<Axis3> axes; // From the body with the post into the other one
    Vec3 side{1.0, 0.0, 0.0}; // Where the first lug is, across the axes
    double diameter = 20.0;  // Of the post
    int lugs = 3;
    double lugWidth = 4.0;
    double lugReach = 1.5; // Out of the post
    double lugHeight = 2.5;
    double lugStart = 4.0; // From the face to the lug
    double turnDegrees = 30.0; // Until it holds. Negative turns the other way
    double clearance = 0.25;
};
[[nodiscard]] Result<Shape> MakeTwistPosts(const TwistLockSpec& spec);
[[nodiscard]] Result<Shape> MakeTwistSockets(const TwistLockSpec& spec);

enum class BodyJointKind {
    Fingers,
    Tabs,
    Dovetails,
    TwistLock,
};

/// A joint where two bodies meet, without a sketch. They overlap, or one stands on a flat face of the other.
struct BodyJointSpec {
    BodyJointKind kind = BodyJointKind::Fingers;
    int count = 5;          // Fingers of both bodies together, or tabs, tails or lugs of the second body
    double width = 10.0;    // Of a tab, or of a tail at its foot
    double angleDegrees = 10.0; // Of the sides of a tail
    double depth = 0.0;     // How far the second body goes into the first. 0 goes through it
    double diameter = 0.0;  // Of the post of a twist lock. 0 takes one that fits
    double turnDegrees = 30.0;
    double clearance = 0.15;
};
struct JoinedBodies {
    BodyChange first;
    BodyChange second;
};
[[nodiscard]] Result<JoinedBodies> MakeBodyJoint(const Shape& first, const Shape& second, const BodyJointSpec& spec);

} // namespace spark3d::kernel
