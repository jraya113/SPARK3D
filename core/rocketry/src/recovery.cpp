#include "spark3d/rocketry/recovery.hpp"

#include "spark3d/constants/physical_constants.hpp"

#include <cmath>
#include <numbers>

namespace spark3d::rocketry {

double DescentSpeed(double mass, double canopyDiameter, double dragCoefficient, double airDensity) {
    constexpr double kGravity = constants::kStandardGravity;
    const double area = std::numbers::pi / 4.0 * canopyDiameter * canopyDiameter;
    const double resistance = 0.5 * airDensity * dragCoefficient * area;
    return mass > 0.0 && resistance > 0.0 ? std::sqrt(mass * kGravity / resistance) : 0.0;
}

} // namespace spark3d::rocketry
