#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <vector>

namespace spark3d::aircraft {

/// An oval cross section of a fuselage, in the axes of the wings: X backwards, Y to the right, Z up.
struct FuselageSection {
    double xMm = 0.0;
    double widthMm = 60.0;
    double heightMm = 60.0;
    double zMm = 0.0; // Of its middle
};

/// A solid that runs smoothly through the sections, from the nose to the tail.
[[nodiscard]] kernel::Result<kernel::Shape> MakeFuselage(const std::vector<FuselageSection>& sections);

} // namespace spark3d::aircraft
