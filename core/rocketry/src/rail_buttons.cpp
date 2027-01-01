#include "rail_buttons.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>

namespace spark3d::rocketry {

namespace {

struct CylinderDrag {
    double mach;
    double coefficient;
};

/// A cylinder across the flow. The values are those of OpenRocket 24.12 (GPL-3.0-or-later).
constexpr std::array kCylinder{CylinderDrag{0.0, 1.2}, CylinderDrag{0.2, 1.22}, CylinderDrag{0.3, 1.25},
                               CylinderDrag{0.4, 1.3}, CylinderDrag{0.5, 1.4}, CylinderDrag{0.6, 1.5},
                               CylinderDrag{0.7, 1.6}, CylinderDrag{1.0, 2.1}, CylinderDrag{1.6, 1.5},
                               CylinderDrag{2.0, 1.45}, CylinderDrag{2.8, 1.33}};

double CylinderCoefficient(double mach) {
    for (std::size_t i = 1; i < kCylinder.size(); ++i) {
        const auto& a = kCylinder[i - 1];
        const auto& b = kCylinder[i];
        if (mach < b.mach) {
            return a.coefficient + (b.coefficient - a.coefficient) * (mach - a.mach) / (b.mach - a.mach);
        }
    }
    return kCylinder.back().coefficient;
}

} // namespace

double RailButton::Volume() const {
    const double wide = baseThickness + rimThickness;
    return std::numbers::pi * (outerRadius * outerRadius * wide + innerRadius * innerRadius * (height - wide));
}

double RailButton::FrontArea() const {
    const double wide = baseThickness + rimThickness;
    return 2.0 * (outerRadius * wide + innerRadius * (height - wide));
}

double ButtonDragArea(const RailButton& button, double speed, const Air& air) {
    // The layer of slow air along the body, which is turbulent from the nose on. The speed rises
    // evenly through it, and the whole button counts with the mean.
    double share = 1.0;
    if (button.position > 0.0) {
        const double reynolds = speed * button.position / air.kinematicViscosity;
        const double layer = 0.37 * button.position / std::pow(reynolds, 0.2);
        share = button.height > layer ? 1.0 - 0.5 * layer / button.height : 0.5 * button.height / layer;
    }
    return CylinderCoefficient(share * speed / air.soundSpeed) * share * share * button.FrontArea();
}

} // namespace spark3d::rocketry
