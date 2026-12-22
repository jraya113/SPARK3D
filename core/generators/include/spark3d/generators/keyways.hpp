#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <optional>

namespace spark3d::generators {

/// Parallel key and its grooves after DIN 6885 part 1 (ISO/R 773), in mm.
struct KeySize {
    double width = 0.0;
    double height = 0.0;
    double shaftDepth = 0.0;
    double hubDepth = 0.0;
};
/// Nothing for a diameter that the standard leaves out: up to 6 mm and above 130 mm.
[[nodiscard]] std::optional<KeySize> KeyForShaft(double diameter);

/// A key with round ends along X, from the bottom of the groove in the shaft up along Z.
[[nodiscard]] kernel::Result<kernel::Shape> MakeKey(const KeySize& size, double length);

/// Cuts the groove for a key through a hub whose bore lies on the Z axis.
[[nodiscard]] kernel::Result<kernel::Shape> CutHubKeyway(const kernel::Shape& hub, double bore,
                                                         double from, double to);

} // namespace spark3d::generators
