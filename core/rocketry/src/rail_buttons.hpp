#pragma once

#include "spark3d/rocketry/aerodynamics.hpp"
#include "spark3d/rocketry/rocket_design.hpp"

namespace spark3d::rocketry {

/// The drag coefficient of one button times the area that it belongs to, in square meters, as a
/// share of the pressure that stops the air. Counts from the speed of the rocket, which is above 0.
[[nodiscard]] double ButtonDragArea(const RailButton& button, double speed, const Air& air);

} // namespace spark3d::rocketry
