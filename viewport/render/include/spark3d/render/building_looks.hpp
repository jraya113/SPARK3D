#pragma once

#include "spark3d/render/material.hpp"

#include <string_view>

namespace spark3d::render {

/// Which side of a building shows the material
enum class BuildingSide {
    Any,
    Roof,  // From above
    Floor, // From above
};

/// The look of a building material, by its name in a building of any program, such as "Brick, Fired Clay" or "Beton C30/37".
/// Null when the name says nothing.
[[nodiscard]] const Material* LookOfBuildingMaterial(std::string_view name, BuildingSide side = BuildingSide::Any);

} // namespace spark3d::render
