#pragma once

#include "air_solver.hpp"
#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/kernel/mesh_shape.hpp"

#include <array>
#include <vector>

namespace spark3d::simulation {

/// The parts of a cooling study in boxes. The solid of a box is the place of its part.
struct CoolingGrid {
    AirGrid grid;
    std::vector<kernel::Triangles> surfaces; // Of each part, in mm
    std::array<double, 3> low{};             // mm, of the box around all parts
    std::array<double, 3> high{};
    double slanted = 0.0;                    // The share of the surface that does not follow X, Y or Z
};

struct CoolingGridOptions {
    double size = 0.0;                              // mm, of the boxes beside the parts. 0 picks one
    std::array<std::array<double, 2>, 3> margin{};  // Of the air beside the parts, compared with their size
    std::array<std::vector<double>, 3> planes;      // mm, more places that need a plane, such as fans
    std::size_t most = 250000;                      // Boxes, when `size` is 0
};

[[nodiscard]] kernel::Result<CoolingGrid> DivideForCooling(const std::vector<kernel::Shape>& parts, const CoolingGridOptions& options);

} // namespace spark3d::simulation
