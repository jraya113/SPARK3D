#pragma once

#include "spark3d/aircraft/airplane_flight.hpp"
#include "spark3d/aircraft/multirotor_flight.hpp"

#include <vector>

namespace spark3d::aircraft {

/// Level flight of an airplane at one speed.
struct SpeedPoint {
    double speedMs = 0.0;
    Trim trim;
    double powerW = 0.0;  // From the battery
    double minutes = 0.0; // Until the usable part of the battery is empty
    double liftToDrag = 0.0;
};

struct AirplanePerformance {
    double staticMargin = 0.0; // See Balance
    double wingLoadKgM2 = 0.0;
    /// From the slowest to the fastest speed that the airplane can fly level. The slowest one leaves out
    /// speeds that need a larger angle of attack than was analyzed.
    std::vector<SpeedPoint> speeds;
};

/// Fails when it can't fly level at any speed. The airflow must have been analyzed.
[[nodiscard]] kernel::Result<AirplanePerformance> MeasurePerformance(const Airplane& airplane);

/// A drone that hovers with something heavy on board.
struct LoadPoint {
    double extraKg = 0.0;
    HoverEstimate hover;
};

/// From no extra weight up to where the motors would be overloaded or the thrust falls below 1.5 times
/// the weight. Empty when that is so without any.
[[nodiscard]] std::vector<LoadPoint> MeasureLoads(const Multirotor& drone);

} // namespace spark3d::aircraft
