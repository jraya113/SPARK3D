#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <vector>

namespace spark3d::generators {

/// One piece of a shaft, in mm. With two different diameters it is a cone.
struct ShaftSection {
    double diameter = 20.0;
    double endDiameter = 0.0; // 0 is the same as `diameter`
    double length = 30.0;
    double keyLength = 0.0;   // A keyway after DIN 6885 in the middle of the piece. 0 leaves it out
};

struct ShaftSpec {
    std::vector<ShaftSection> sections; // From Z = 0 upwards
    double endChamfer = 1.0;
    double shoulderFillet = 0.0; // Where a thinner piece meets a thicker one
    double bore = 0.0;           // Through the whole shaft
};

[[nodiscard]] kernel::Result<kernel::Shape> MakeShaft(const ShaftSpec& spec);

/// The keys that lie in the keyways, from the lowest one up.
[[nodiscard]] kernel::Result<std::vector<kernel::Shape>> MakeShaftKeys(const ShaftSpec& spec);

} // namespace spark3d::generators
