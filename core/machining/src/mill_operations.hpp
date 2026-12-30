#pragma once

#include "path_maker.hpp"
#include "polyline.hpp"

#include <set>
#include <string>
#include <vector>

namespace spark3d::machining {

/// What the operations share while they are planned
struct Planning {
    const MillTask& task;
    PathMaker& maker;
    kernel::BoundingBox area; // Around the block and the part
    std::set<std::string> notes;
};

void PlanRoughing(const Operation& operation, const Tool& tool, Planning& plan);
void PlanWaterline(const Operation& operation, const Tool& tool, Planning& plan);
void PlanRaster(const Operation& operation, const Tool& tool, Planning& plan);

/// The heights to cut at, from the highest one. They end at `floor` and meet flat faces on the way, with `allowance`.
[[nodiscard]] std::vector<double> LevelsOf(const kernel::Triangles& part, double top, double floor, double stepdown,
                                           double allowance);

/// The area with room for the tool all around
[[nodiscard]] kernel::BoundingBox Grown(const kernel::BoundingBox& area, double by);

/// Fine enough for the tool, in mm
[[nodiscard]] double StepFor(const Tool& tool);

} // namespace spark3d::machining
