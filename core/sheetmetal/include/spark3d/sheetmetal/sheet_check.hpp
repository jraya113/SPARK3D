#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/sheetmetal/sheetmetal_types.hpp"

#include <vector>

namespace spark3d::sheetmetal {

/// Something in a flat sheet that is hard to make.
struct SheetConcern {
    enum class Kind {
        TightBend,    // The inner radius is smaller than the thickness, so the sheet can crack
        HoleNearBend, // The bend pulls the hole out of shape
    };
    Kind kind = Kind::TightBend;
    int bend = 0;          // The place in FlatPattern::bends
    double isMm = 0.0;     // The radius, or the distance from the hole to the middle of the bend
    double leastMm = 0.0;  // What it should be at least
    kernel::Vec2 at{};     // In the flat sheet
};

/// What the workshop could have trouble with, in the order of the bends. Lines for forming count as
/// bends too. Hems are tight on purpose, so their radius is left out.
[[nodiscard]] std::vector<SheetConcern> CheckFlatSheet(const FlatPattern& pattern);

} // namespace spark3d::sheetmetal
