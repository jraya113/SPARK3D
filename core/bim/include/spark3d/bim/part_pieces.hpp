#pragma once

#include "spark3d/bim/bim_types.hpp"

#include <optional>
#include <string>
#include <vector>

/// What the parts of a building look like up close: the layer on each side of a wall, and the frame and the glass of a window.
namespace spark3d::bim {

enum class PieceUse {
    Material, // Looks like its material
    Frame,    // Of a door, a window or a glass wall
    Glass,
    Leaf,     // Of a door
    Handle,
};

/// A piece of a part that looks the same everywhere. Points in meters
struct PartPiece {
    PieceUse use = PieceUse::Material;
    std::string material;
    std::optional<PartColor> color{}; // From another program
    ElementMesh mesh;
};

/// `type` may be null. `openings` are those in a wall that is a plain box, as for NodeOf in scene_model.hpp.
[[nodiscard]] std::vector<PartPiece> PiecesOf(const IfcElement& part, const IfcFamilyType* type, const std::vector<Aabb3>& openings);

} // namespace spark3d::bim
