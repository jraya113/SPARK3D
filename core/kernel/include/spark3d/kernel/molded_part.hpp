#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <vector>

namespace spark3d::kernel {

/// What an element of a molded part is for. The numbers are stored in saved documents, so append new
/// entries and never reorder them.
enum class MoldedRole {
    Shape,   // Joins the outer shape, and gets hollowed with it
    Pocket,  // Goes away from the outer shape. A wall is left around it
    Rib,     // Fills the inside where it is, up to the walls
    KeepOut, // Room that ribs must leave free
    Cutout,  // Goes away from everything, walls and ribs
};

struct MoldedElement {
    MoldedRole role = MoldedRole::Shape;
    Shape solid;
};

/// A thin-walled part, described by what its pieces are for. The order of the elements has no effect.
struct MoldedPart {
    Shape shape;                  // The outside, before the elements
    std::vector<Plane3> openings; // The flat sides without a wall, with their normals out of the part
    double wall = 2.0;
    std::vector<MoldedElement> elements;
};

/// Fails with the reason when an element does nothing, or when loose pieces would be left.
[[nodiscard]] Result<Shape> MakeMoldedPart(const MoldedPart& part);

} // namespace spark3d::kernel
