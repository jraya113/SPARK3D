#pragma once

#include "spark3d/bim/building_issues.hpp"
#include "spark3d/bim/ifc_document.hpp"

#include <filesystem>
#include <vector>

/// Issues of a building as BCF files (.bcf or .bcfzip), which most programs for buildings read and write
namespace spark3d::bim_engines {

/// Writes version 2.1, which the most programs read. The parts get the IDs that they have in IFC files.
[[nodiscard]] bim::Result<bool> SaveIssues(const std::vector<bim::BuildingIssue>& issues, const std::filesystem::path& file);

/// Reads versions 2.0, 2.1 and 3.0. Of several views of an issue it takes the first one. Parts that the building does
/// not have keep their ID from the file.
[[nodiscard]] bim::Result<std::vector<bim::BuildingIssue>> OpenIssues(const std::filesystem::path& file, const bim::IfcDocument& building);

} // namespace spark3d::bim_engines
