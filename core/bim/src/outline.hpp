#pragma once

#include "polygon.hpp"
#include "spark3d/bim/bim_types.hpp"

#include <vector>

/// Lines of a shape for plans, sections and elevations. Flat points hold the two other axes in their order:
/// x and y for axis 2, x and z for axis 1, y and z for axis 0.
namespace spark3d::bim {

/// Where the plane across the axis cuts the shape. Outer loops are counterclockwise, holes are clockwise.
[[nodiscard]] std::vector<Loop> SectionOf(const ElementMesh& mesh, int axis, double at);

/// The outline of the faces that can be seen from the far end of the axis (`fromAbove`) or from its near end.
/// Counterclockwise too.
[[nodiscard]] std::vector<Loop> SeenFrom(const ElementMesh& mesh, int axis, bool fromAbove);

/// The area inside the loops. Holes count as negative.
[[nodiscard]] double AreaOf(const std::vector<Loop>& loops);

} // namespace spark3d::bim
