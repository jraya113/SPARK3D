#pragma once

#include "spark3d/bim/bim_types.hpp"

namespace spark3d::bim {

/// Takes the space inside `hole` away from the shape. Both have to be closed. Colors stay, and the new faces get the
/// color of the shape's first triangle. False when nothing was changed because one of them has too many triangles
/// or lies too far away.
bool CutHole(ElementMesh& mesh, const ElementMesh& hole);

} // namespace spark3d::bim
