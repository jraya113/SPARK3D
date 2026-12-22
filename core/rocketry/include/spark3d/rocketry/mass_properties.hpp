#pragma once

#include "spark3d/rocketry/rocket_design.hpp"

namespace spark3d::rocketry {

struct MassProperties {
    double mass = 0.0;
    /// Center of gravity, from the nose tip.
    double centerOfGravity = 0.0;
    /// Moment of inertia about the long axis.
    double rollInertia = 0.0;
    /// Moment of inertia about a sideways axis through the center of gravity.
    double pitchInertia = 0.0;

    /// Puts another body on the same axis.
    void Add(const MassProperties& other);
};

/// A cylinder, solid or hollow, with its front end at `position`.
[[nodiscard]] MassProperties CylinderMass(double mass,
                                          double position,
                                          double length,
                                          double outerRadius,
                                          double innerRadius = 0.0);

/// The parts of one stage without its motors.
[[nodiscard]] MassProperties StageMass(const RocketDesign& design, int stage);

/// The rocket without a motor.
[[nodiscard]] MassProperties EmptyMass(const RocketDesign& design);

} // namespace spark3d::rocketry
