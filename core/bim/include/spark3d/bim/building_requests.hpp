#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <string>
#include <vector>

namespace spark3d::bim {

// What AI assistants and scripts ask of a building, as JSON. Lengths are millimeters, as everywhere in SPARK3D.

/// Carries out a list of steps such as {"do": "wall", "from": [0, 0], "to": [5000, 0]} and gives back a JSON list
/// with the ID of what each step made or changed. A later step can use the name that an earlier one gave.
/// When a step fails, the building stays as it was.
Result<std::string> ChangeBuilding(IfcDocument& building, const std::string& stepsJson);

/// The levels and the parts as JSON. `find` leaves only the parts whose ID, name, kind or material contains it.
[[nodiscard]] std::string DescribeBuilding(const IfcDocument& building, const std::string& find = {});

/// The names that CheckBuilding knows, such as "collisions" and "loads"
[[nodiscard]] const std::vector<std::string>& BuildingChecks();
Result<std::string> CheckBuilding(const IfcDocument& building, const std::string& check);

} // namespace spark3d::bim
