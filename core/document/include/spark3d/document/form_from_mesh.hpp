#pragma once

#include "spark3d/freeform/cage.hpp"
#include "spark3d/kernel/kernel_types.hpp"

namespace spark3d::document {

struct FormOfMesh {
    freeform::Cage cage;
    double farthest = 0.0; // The largest distance of the form from the mesh, at some points per face
};
/// A freeform body with about `faces` faces that follows a mesh. A solid is turned into a mesh first.
[[nodiscard]] kernel::Result<FormOfMesh> FormFromMesh(const kernel::Shape& mesh, int faces, bool keepEdges);

} // namespace spark3d::document
