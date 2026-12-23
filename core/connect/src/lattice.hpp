#pragma once

#include "arms.hpp"

#include <TopoDS_Shape.hxx>

namespace spark3d::connect {

/// A girder as if cut from plate: a tube with four sides through the outlines, `thick` its walls, with a
/// three-cornered window in each half of each side of each bay. What stays are four angles along it and
/// flat bars across and at an angle, each about twice `bar` wide. All faces are flat and none is made by
/// cutting, so it takes no time and cannot fail by nearly touching faces. Null when it cannot be made.
[[nodiscard]] TopoDS_Shape LatticeTube(const Stations& stations, double bar, double thick);

} // namespace spark3d::connect
