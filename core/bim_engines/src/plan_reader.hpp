#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace spark3d::bim_engines {

/// A line of a plan, in meters.
struct PlanLine {
    bim::Vec3 start;
    bim::Vec3 end;
    std::string layer;
};

struct PlanWall {
    bim::Vec3 start; // In the middle of the wall
    bim::Vec3 end;
    double thickness = 0.0;
};

/// Two lines side by side, 5 cm to 60 cm apart, are the two sides of a wall.
[[nodiscard]] std::vector<PlanWall> FindWalls(const std::vector<PlanLine>& lines);

/// Adds the walls and the axes of a plan to the lowest level, which is made if there is none. A layer with "GRID"
/// or "AXIS" in its name has the axes. If layers have "WALL" in their name, only those have walls.
/// Returns how many walls and axes were added.
std::size_t AddPlan(bim::IfcDocument& document, const std::vector<PlanLine>& lines);

} // namespace spark3d::bim_engines
