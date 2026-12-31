#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace spark3d::bim_engines {

/// A kind of file that a building can be saved as.
struct BuildingFormat {
    std::string extension; // With the point, in small letters
    std::string title;     // For the user
};
[[nodiscard]] const std::vector<BuildingFormat>& BuildingFormats();

/// Saves the building as the kind of file that the extension names. A PDF file gets every sheet, and a DXF
/// file the plan of the lowest level.
[[nodiscard]] bim::Result<bool> SaveBuilding(const bim::IfcDocument& building, const std::filesystem::path& file);

/// Opens an IFC file or the building in a file of SPARK3D, or makes a new building from the walls of a DXF or DWG plan.
/// `dwgConverter` is the program spark3d-dwg. Empty looks for it on PATH.
[[nodiscard]] bim::Result<bim::IfcDocument> OpenBuilding(const std::filesystem::path& file, const std::filesystem::path& dwgConverter = {});

} // namespace spark3d::bim_engines
