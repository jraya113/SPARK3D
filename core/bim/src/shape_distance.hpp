#pragma once

#include "spark3d/bim/bim_types.hpp"

#include <optional>

namespace spark3d::bim {

struct Gap {
    double distance = 0.0;
    Vec3 at{}; // In the middle of it
};

/// The least distance between the surfaces of two parts that do not overlap, or nothing when it is `limit` or more
[[nodiscard]] std::optional<Gap> GapBetween(const IfcElement& a, const IfcElement& b, double limit);

} // namespace spark3d::bim
