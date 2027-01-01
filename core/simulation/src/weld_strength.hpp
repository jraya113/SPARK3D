#pragma once

#include "spark3d/simulation/run_study.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace spark3d::simulation {

/// What one part does to another one at a node of it that is glued to the other one.
struct GlueForce {
    std::size_t on = 0; // Places in the list of parts
    std::size_t from = 0;
    kernel::Vec3 at;
    kernel::Vec3 force; // N
};

/// Lets parts that are welded act on each other only through their welds, unless the study says something else about them.
void PartOnlyAtWelds(Study& study, const std::vector<WeldedJoint>& welds);

/// The largest elements that a weld may have, in mm. 0 for a body that is no weld.
[[nodiscard]] double WeldElementSize(const kernel::Shape& shape, const std::string& bodyId, const std::vector<WeldedJoint>& welds);

/// The force along each weld, as the parts pass it on, and how much of its strength that uses.
[[nodiscard]] std::vector<WeldForce> CheckWelds(const StudyResult& result, const std::vector<WeldedJoint>& welds, const std::vector<GlueForce>& glue);

} // namespace spark3d::simulation
