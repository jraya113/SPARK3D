#pragma once

#include "feature_operations.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <vector>

namespace spark3d::document {

/// Cuts threads into the walls of new holes and adds what they took away to `steps`. A `depth` of 0
/// threads all of each hole.
[[nodiscard]] kernel::Result<kernel::Shape> ThreadHoles(kernel::Shape body, const std::vector<kernel::HoleSpec>& holes, double pitch,
                                                        double depth, bool leftHanded, kernel::TopologyHistory& history,
                                                        std::vector<ToolStep>* steps = nullptr);

} // namespace spark3d::document
