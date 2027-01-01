#include "spark3d/rocketry/atmosphere.hpp"

#include "spark3d/constants/physical_constants.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace spark3d::rocketry {

Air StandardAir(double height, double seaLevelTemperature, double seaLevelPressure) {
    constexpr double kGravity = constants::kStandardGravity;
    constexpr double kGasConstant = constants::kDryAirGasConstant;
    struct Layer {
        double base;
        double lapse; ///< Kelvin per meter.
    };
    constexpr std::array<Layer, 7> kLayers{{{0.0, -0.0065}, {11000.0, 0.0}, {20000.0, 0.001},
                                            {32000.0, 0.0028}, {47000.0, 0.0}, {51000.0, -0.0028},
                                            {71000.0, -0.002}}};
    const double h = std::clamp(height, -1000.0, 84852.0);
    double t = seaLevelTemperature;
    double p = seaLevelPressure;
    for (std::size_t i = 0; i < kLayers.size(); ++i) {
        const double top = i + 1 < kLayers.size() ? std::min(h, kLayers[i + 1].base) : h;
        const double dh = top - kLayers[i].base;
        if (i > 0 && dh <= 0.0) {
            break;
        }
        if (kLayers[i].lapse == 0.0) {
            p *= std::exp(-kGravity * dh / (kGasConstant * t));
        } else {
            const double next = t + kLayers[i].lapse * dh;
            p *= std::pow(next / t, -kGravity / (kGasConstant * kLayers[i].lapse));
            t = next;
        }
    }
    Air air;
    air.temperature = t;
    air.pressure = p;
    air.density = p / (kGasConstant * t);
    air.soundSpeed = std::sqrt(1.4 * kGasConstant * t);
    // Sutherland's law.
    air.kinematicViscosity = 1.458e-6 * std::pow(t, 1.5) / (t + 110.4) / air.density;
    return air;
}

} // namespace spark3d::rocketry
