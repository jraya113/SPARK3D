#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <string>
#include <vector>

namespace spark3d::generators {

/// The numbers are stored in saved documents, so append new series and never reorder them.
enum class BearingSeries {
    Ball60,   // Deep groove ball bearings, ISO 15
    Ball62,
    Ball63,
    Roller2,  // Cylindrical roller bearings with the outer sizes of the 62 series
    Roller3,  // The same for 63
    Thrust511, // Thrust ball bearings, ISO 104
};

struct BearingSize {
    double bore = 0.0;
    double outer = 0.0;
    double width = 0.0; // Or height
};
/// The standard sizes of a series, from the smallest bore up.
[[nodiscard]] const std::vector<BearingSize>& BearingSizes(BearingSeries series);

/// The usual name of a bearing, such as "6204". Empty for a bore outside the series.
[[nodiscard]] std::string BearingName(BearingSeries series, double bore);

/// Rings and rolling elements as separate solids in one shape, around the Z axis from Z = 0. The
/// outer sizes are exact and the inside is a likeness, because makers choose it themselves.
[[nodiscard]] kernel::Result<kernel::Shape> MakeBearing(BearingSeries series, double bore);

} // namespace spark3d::generators
