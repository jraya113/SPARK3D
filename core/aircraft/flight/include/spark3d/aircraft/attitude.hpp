#pragma once

#include "spark3d/flight/flight_record.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::aircraft {

/// How a vehicle lies in the air, in radians.
struct Attitude {
    double heading = 0.0; // Clockwise from north
    double pitch = 0.0;   // Nose up
    double bank = 0.0;    // Right side down
};

inline Attitude AttitudeOf(const flight::FlightSample& at) {
    const auto forward = flight::Rotate(at.attitude, {1.0, 0.0, 0.0});
    const auto left = flight::Rotate(at.attitude, {0.0, 1.0, 0.0});
    const auto up = flight::Rotate(at.attitude, {0.0, 0.0, 1.0});
    return {std::atan2(-forward.y, forward.x), std::asin(std::clamp(forward.z, -1.0, 1.0)), std::atan2(left.z, up.z)};
}

/// The same angle between half a turn to the left and half a turn to the right.
inline double Shortest(double angle) { return std::remainder(angle, 2.0 * std::numbers::pi); }

} // namespace spark3d::aircraft
