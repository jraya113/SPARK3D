#pragma once

#include "spark3d/flight/flight_engine.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <string>
#include <vector>

namespace spark3d::aircraft {

/// Something in an aircraft that weighs something, as a box of even density.
struct MassItem {
    std::string name;
    double massKg = 0.0;
    kernel::Vec3 at{};   // Its middle, in mm
    kernel::Vec3 size{}; // Along the axes, in mm. 0 makes it a point
};

struct MassSum {
    double massKg = 0.0;
    kernel::Vec3 centerOfGravity{}; // In mm
    flight::Inertia inertia{};      // Around the center of gravity
};

/// In the axes of the items. Fails when nothing weighs anything.
[[nodiscard]] kernel::Result<MassSum> AddMasses(const std::vector<MassItem>& items);

} // namespace spark3d::aircraft
