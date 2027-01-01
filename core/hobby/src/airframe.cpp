// Propellers, and carbon tubes for frames and spars.
#include "spark3d/hobby/hobby_parts.hpp"

#include <array>
#include <optional>
#include <span>

namespace spark3d::hobby {

namespace {

constexpr std::nullopt_t kNo = std::nullopt; // Not published

// clang-format off
// Diameter and pitch in inches, blades, shaft, height of the hub, and the widest place of a blade.
constexpr std::array kPropellers{
    Propeller{{"Gemfan", "Hurricane 51433", "", 3.8, "https://www.getfpv.com/gemfan-hurricane-durable-51433-3-blade-propeller-set-of-4.html"}, 5.09, 4.33, 3, 5, 7, 15.43},
    Propeller{{"Gemfan", "LR 7035", "", 4.2, "https://www.getfpv.com/propellers/mini-quad-propellers/gemfan-lr-7035-2-blade-propeller-set-of-4-5mm-black.html"}, 7.03, 3.5, 2, 5, 5.5, kNo},
    Propeller{{"APC", "10x4.7 Slow Flyer", "LPB10047SF", 11.9, "https://www.motionrc.com/products/apc-10x4-7-slow-flyer-electric-propeller-black-lpb10047sf"}, 10, 4.7, 2, 6.35, kNo, kNo},
    Propeller{{"APC", "12x4.7 Slow Flyer", "LP12047SF", 17.86, "https://motionrc.com/products/apc-12x4-7-slow-flyer-electric-propeller-lp12047sf"}, 12, 4.7, 2, 6.35, kNo, kNo},
};

// Outside and inside.
constexpr std::array kTubes{
    Tube{{"Easy Composites", "3 mm pultruded", "", 5.9, "https://www.easycomposites.co.uk/3mm-pultruded-carbon-fibre-tube"}, 3, 2},
    Tube{{"Easy Composites", "4 mm pultruded", "", 7.9, "https://www.easycomposites.co.uk/4mm-pultruded-carbon-fibre-tube"}, 4, 3},
    Tube{{"Easy Composites", "6 mm pultruded", "", 23.5, "https://easycomposites.co.uk/6mm-pultruded-carbon-fibre-tube"}, 6, 4},
};
// clang-format on

} // namespace

std::span<const Propeller> Propellers() {
    return kPropellers;
}

std::span<const Tube> Tubes() {
    return kTubes;
}

} // namespace spark3d::hobby
