#pragma once

#include "polygon.hpp"

#include <string>
#include <vector>

/// Sloped roofs over any outline: hips, valleys and ridges come out where the sides meet as they rise.
namespace spark3d::bim {

/// One sloped side of a roof
struct RoofPlane {
    std::size_t side = 0; // Of the outline, from this point to the next one
    double slope = 0.0;   // Meters up for each meter inward
    std::vector<Loop> loops; // Seen from above, counterclockwise
    std::vector<std::vector<double>> heights; // Of the points above the outline
};

struct RoofPlanes {
    std::vector<RoofPlane> planes;
    std::string problem; // Empty when it worked
};

/// `outline` is counterclockwise. `slopes` has the angle in degrees of each side. A side with 90 is a gable: its wall goes
/// up to the roof, and the roof has no plane there.
[[nodiscard]] RoofPlanes RoofPlanesOf(const Loop& outline, const std::vector<double>& slopes);

} // namespace spark3d::bim
