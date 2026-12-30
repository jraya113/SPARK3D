// Steps of ChangeBuilding for sloped roofs, stairs with landings, ramps, railings, ceilings and glass walls
#pragma once

#include "request_values.hpp"

namespace spark3d::bim::requests {

/// Over an outline, from corner to corner, or else over the walls of the level
Made AddSlopedRoofStep(IfcDocument& building, const json& step);
/// A stair that begins at "start"
Made AddTurningStair(IfcDocument& building, const json& step);
Made AddRampStep(IfcDocument& building, const json& step);
Made AddRailingStep(IfcDocument& building, const json& step);
Made AddCeilingStep(IfcDocument& building, const json& step);
Made AddGlassWallStep(IfcDocument& building, const json& step);

/// Gives a sloped roof the "slope" and the "shape" of the step, and one slope for each side of its outline.
void SetSlopes(PartForm& roof, const json& step);

} // namespace spark3d::bim::requests
