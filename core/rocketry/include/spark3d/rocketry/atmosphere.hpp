#pragma once

#include "spark3d/constants/physical_constants.hpp"

namespace spark3d::rocketry {

/// The air at one height.
struct Air {
    double temperature = 0.0; ///< Kelvin.
    double pressure = 0.0;    ///< Pascal.
    double density = 0.0;
    double soundSpeed = 0.0;
    double kinematicViscosity = 0.0;
};

/// Standard atmosphere (ISA) at a height above sea level, up to 84 km. The temperature and
/// pressure at sea level can be set to those of the launch day.
[[nodiscard]] Air StandardAir(double height,
                              double seaLevelTemperature = constants::kSeaLevelTemperature,
                              double seaLevelPressure = constants::kSeaLevelPressure);

} // namespace spark3d::rocketry
