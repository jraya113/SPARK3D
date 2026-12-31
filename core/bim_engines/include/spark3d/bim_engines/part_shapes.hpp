#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <filesystem>

namespace spark3d::bim_engines {

/// All bodies of a SPARK3D part or of a STEP file as one shape in meters, for a part of a building
[[nodiscard]] bim::Result<bim::ElementMesh> PartShapeFrom(const std::filesystem::path& file);

} // namespace spark3d::bim_engines
