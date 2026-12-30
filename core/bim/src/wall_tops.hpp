#pragma once

#include "polygon.hpp"
#include "spark3d/bim/bim_types.hpp"

#include <map>
#include <vector>

namespace spark3d::bim {

/// The property of a wall that names the roof it goes up to
inline constexpr const char* kTopRoof = "TopRoof";
/// The property of a railing that says on which side of its stair it is: Left or Right, as one goes up
inline constexpr const char* kStairSide = "StairSide";

/// The upper edges of the walls that go up to a sloped roof, by the number of the wall. See WallCuts::top.
[[nodiscard]] std::map<std::size_t, std::vector<Point2>> TopsUnderRoofs(const std::vector<IfcElement>& elements);

/// Gives the railings of stairs and ramps the line that goes with their stair
void FollowStairs(std::vector<IfcElement>& elements);

} // namespace spark3d::bim
