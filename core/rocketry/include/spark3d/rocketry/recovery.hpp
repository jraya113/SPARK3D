#pragma once

namespace spark3d::rocketry {

/// How fast a weight sinks under an open parachute, in meters per second near sea level.
/// `dragCoefficient` counts for the flat diameter of the canopy. Most round ones have 0.75 to 0.8.
[[nodiscard]] double DescentSpeed(double mass, double canopyDiameter, double dragCoefficient,
                                  double airDensity = 1.225);

} // namespace spark3d::rocketry
