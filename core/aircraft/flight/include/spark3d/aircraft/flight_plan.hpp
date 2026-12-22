#pragma once

#include "spark3d/aircraft/ready_designs.hpp"

#include <string>
#include <vector>

namespace spark3d::aircraft {

enum class Maneuver {
    // Drones
    Hover,
    UpAndDown,
    Square,
    // Both
    Circle,
    // Airplanes
    Straight, // Nobody steers, which shows how stable the airplane is
    Climb,    // By `sizeM`
    Glide,    // With the motor off
};

[[nodiscard]] std::vector<Maneuver> ManeuversFor(const ReadyDesign& design);

struct FlightPlan {
    Maneuver maneuver = Maneuver::Hover;
    double heightM = 10.0; // Above the ground. An airplane starts there, a drone climbs there
    double sizeM = 20.0;   // Side of the square, diameter of the circle or height of the climb
    double speedMs = 5.0;  // Along the way. Through the air for an airplane
    double windMs = 0.0;
    double windFromDeg = 0.0; // Clockwise from north, which is ahead at the start
};

/// The smallest circle that the aircraft can fly at a speed without banking too far, in m across.
[[nodiscard]] double SmallestCircleM(double speedMs);

struct PlannedFlight {
    flight::FlightRecord record;
    std::vector<DriveSample> drive; // Of a drone, one for each sample but the last
    std::string problem;            // Why it ended early. Empty when it did not
};

/// Flies the plan. The airflow in `design.airplane` must have been analyzed for its center of gravity.
/// An airplane that reaches the ground ends its flight there.
[[nodiscard]] kernel::Result<PlannedFlight> FlyPlan(const ReadyDesign& design, const FlightPlan& plan);

} // namespace spark3d::aircraft
