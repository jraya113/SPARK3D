#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <vector>

namespace spark3d::flight {

/// A turn. As an attitude it takes the axes of the vehicle (X forward, Y left, Z up) to those of the
/// world (X north, Y west, Z up).
struct Quaternion {
    double w = 1.0;
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

[[nodiscard]] kernel::Vec3 Rotate(const Quaternion& turn, const kernel::Vec3& vector);

/// One moment of a flight, for playback and graphs of any vehicle. Units are meters, seconds and
/// radians. The origin of the world is the ground below the start.
struct FlightSample {
    double time = 0.0;
    kernel::Vec3 position{}; // Of the center of gravity
    Quaternion attitude{};
    kernel::Vec3 velocity{}; // Over the ground, in the axes of the world
    kernel::Vec3 turnRate{}; // In the axes of the vehicle
    double heightAboveGround = 0.0;
    double airspeed = 0.0;
    double angleOfAttack = 0.0; // Positive when the air comes from below
    double sideslip = 0.0;      // Positive when the air comes from the right
    double massKg = 0.0;
};

using FlightRecord = std::vector<FlightSample>;

/// The flight at any time, between two samples too. Before the first and after the last sample it
/// stands still. The record must not be empty.
[[nodiscard]] FlightSample SampleAt(const FlightRecord& record, double time);

} // namespace spark3d::flight
