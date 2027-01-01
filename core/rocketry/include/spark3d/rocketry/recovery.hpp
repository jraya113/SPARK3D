#pragma once

#include "spark3d/constants/physical_constants.hpp"

#include <string>

namespace spark3d::rocketry {

/// What makes a parachute open.
enum class ParachuteOpening {
    Charge, ///< The ejection delay of the launch, or the highest point when it has none
    Top,    ///< The highest point
    Height  ///< A height on the way down, as an altimeter does it
};

/// A parachute of the top stage. Once open, it stays open until the landing.
struct Parachute {
    std::string name;
    double dragArea = 0.0; ///< Drag coefficient times area, in square meters
    ParachuteOpening opening = ParachuteOpening::Charge;
    double height = 0.0; ///< Above the launch site, in meters. A rocket that stays below opens it at the top.
    double delay = 0.0;  ///< How many seconds later it opens
};

/// How fast a weight sinks under an open parachute, in meters per second near sea level.
/// `dragCoefficient` counts for the flat diameter of the canopy. Most round ones have 0.75 to 0.8.
[[nodiscard]] double DescentSpeed(double mass, double canopyDiameter, double dragCoefficient,
                                  double airDensity = constants::kSeaLevelAirDensity);

} // namespace spark3d::rocketry
