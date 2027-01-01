#pragma once

#include "spark3d/aircraft/wing.hpp"
#include "spark3d/constants/physical_constants.hpp"

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace spark3d::aircraft {

/// A part of a trailing edge that turns to steer, such as an elevator, an aileron or a rudder.
struct ControlSurface {
    enum class Sides {
        Together, // Both sides turn down, as an elevator does
        Opposite, // The right side turns down and the left side up, as ailerons do
    };

    std::string name;
    std::size_t wing = 0; // Counted from 0
    double fromMm = 0.0;  // Along the span, from the root
    double toMm = 0.0;
    double hinge = 0.75; // Part of the chord that lies ahead of the hinge
    Sides sides = Sides::Together;
};

struct AirplaneShape {
    std::vector<WingSpec> wings; // The main wing first. The coefficients refer to its size
    std::vector<ControlSurface> controls;
};

struct Airflow {
    double speedMs = 15.0;
    double density = constants::kSeaLevelAirDensity;               // kg / m^3
    double kinematicViscosity = 1.461e-5; // m^2 / s
    std::vector<double> anglesDeg{-2.0, 0.0, 2.0, 4.0, 6.0};
};

/// How strongly a control surface acts, for each radian it turns. An elevator that turns down makes
/// `pitch` negative. The trailing edge of a fin turns to the left, which makes `side` positive.
struct ControlEffect {
    std::string name;
    double lift = 0.0;
    double side = 0.0;
    double roll = 0.0;
    double pitch = 0.0;
    double yaw = 0.0;
};

/// Forces at one angle of attack, as coefficients. Moments are around the center of gravity. Roll is
/// positive to the right, pitch nose up, yaw nose to the right, and the side force to the right.
struct AeroPoint {
    double angleDeg = 0.0;
    double lift = 0.0;
    double drag = 0.0;        // All of it
    double inducedDrag = 0.0; // The part that comes from making lift
    double pitch = 0.0;

    /// Changes for each radian of angle of attack, and of sideslip with the air from the right.
    double liftByAngle = 0.0;
    double pitchByAngle = 0.0;
    double sideBySlip = 0.0;
    double rollBySlip = 0.0;
    double yawBySlip = 0.0;
    /// Changes by turning. Rates are made dimensionless with chord / (2 * speed) for the pitch rate
    /// and span / (2 * speed) for the others.
    double liftByPitchRate = 0.0;
    double pitchByPitchRate = 0.0;
    double sideByRollRate = 0.0;
    double rollByRollRate = 0.0;
    double yawByRollRate = 0.0;
    double sideByYawRate = 0.0;
    double rollByYawRate = 0.0;
    double yawByYawRate = 0.0;

    double neutralPointMm = 0.0; // The center of gravity must lie ahead of this X position
    std::vector<ControlEffect> controls;
};

struct Aerodynamics {
    double areaMm2 = 0.0; // The main wing's, which the coefficients refer to
    double spanMm = 0.0;
    double chordMm = 0.0;
    kernel::Vec3 centerOfGravity{};
    /// In order of the angle. Angles without a solution are missing, mostly because the wing stalls.
    std::vector<AeroPoint> points;
};

/// Calculates the flow around all wings together with flow5, which runs as a program of its own. It
/// leaves out the fuselage and the propeller.
[[nodiscard]] kernel::Result<Aerodynamics> AnalyzeAirplane(
    const std::filesystem::path& program, const AirplaneShape& airplane, const kernel::Vec3& centerOfGravity,
    const Airflow& airflow, std::chrono::milliseconds timeLimit = std::chrono::minutes(10));

} // namespace spark3d::aircraft
