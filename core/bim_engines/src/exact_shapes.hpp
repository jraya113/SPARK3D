#pragma once

#include "spark3d/bim/ifc_document.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <filesystem>
#include <vector>

namespace spark3d::bim_engines {

/// The exact solid of a part in millimeters, with the openings of these bounds when it is a plain wall.
[[nodiscard]] kernel::Result<kernel::Shape> ExactShape(const bim::IfcElement& part, const std::vector<bim::Aabb3>& openings);

/// Saves the building as an exact model, with one group for each level.
[[nodiscard]] bim::Result<bool> SaveStep(const bim::IfcDocument& building, const std::filesystem::path& file);

} // namespace spark3d::bim_engines
