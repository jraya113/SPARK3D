#pragma once

#include "spark3d/bim/schedules.hpp"

#include <string>
#include <vector>

/// How the beams, columns and bars of a building are sawn from the lengths that one can buy
namespace spark3d::bim_engines {

struct CuttingPlan {
    bim::Schedule bars;                    // One line for bars that are cut in the same way
    std::vector<std::string> tooLong; // Such as "IPE 200, 14.5 m"
};
/// `bladeMm`: how much each cut takes away
[[nodiscard]] CuttingPlan CuttingPlanOf(const bim::IfcDocument& building, double stockLengthM, double bladeMm);

} // namespace spark3d::bim_engines
