#pragma once

#include "part_shapes.hpp"
#include "spark3d/hobby/hobby_parts.hpp"

namespace spark3d::generators::parts {

// Likenesses of parts that people buy. The outside, the mounting holes and the shaft have the sizes that
// the maker publishes. What is not published has the usual form. Most of them stand on Z = 0.

/// Mounted at Z = 0, with the shaft up.
[[nodiscard]] Made HobbyMotor(const hobby::Motor& motor);
/// Lies along X, with the shaft towards +X. The axis of the shaft is the X axis.
[[nodiscard]] Made HobbyGearMotor(const hobby::GearMotor& motor);
/// Turns around the Z axis, with the hub on Z = 0. Counterclockwise, it blows down and pulls up.
[[nodiscard]] Made HobbyPropeller(const hobby::Propeller& propeller);
/// Along Z.
[[nodiscard]] Made HobbyTube(const hobby::Tube& tube, double length);
/// The axis of the shaft is the Z axis.
[[nodiscard]] Made HobbyServo(const hobby::Servo& servo);
[[nodiscard]] Made HobbySpeedController(const hobby::SpeedController& controller);
[[nodiscard]] Made HobbyBattery(const hobby::Battery& battery);
[[nodiscard]] Made HobbyPlug(const hobby::PowerPlug& plug);
[[nodiscard]] Made HobbyBoard(const hobby::Board& board);

/// The usual places of the holes in the ears of a servo, in mm.
struct EarPattern {
    double length = 0.0; // From one end of the ears to the other
    double apart = 0.0;  // The holes, along the servo
    double across = 0.0; // The same across it. 0 with one hole at each end
    double hole = 0.0;
};
[[nodiscard]] EarPattern EarsOf(hobby::ServoEars ears);

} // namespace spark3d::generators::parts
