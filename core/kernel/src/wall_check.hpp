#pragma once

#include "occt_helpers.hpp"

#include <TopoDS_Shape.hxx>

// Private to core/kernel: finds hollow bodies that look valid to the library but have the wrong walls.
namespace spark3d::kernel::detail {

/// On how much of the surface outside `open` a wall this thick has nothing in its way, from 0 to 1.
[[nodiscard]] double ShareWithRoom(const TopoDS_Shape& body, const ShapeMap& open, double thickness);

/// Whether `walls`, made from `body`, are as thick as `thickness` along all faces that are not in `open`, and whether the
/// faces in `open` are really open. A negative thickness means walls inside the body. Works on triangles, so it only finds
/// faults of more than about a tenth of the thickness. The rim where a wall ends at an open face counts as right. On
/// `shareThicker` of the surface, from 0 to 1, the wall may be thicker, but it is never thinner anywhere.
[[nodiscard]] bool WallsAreRight(
    const TopoDS_Shape& body, const ShapeMap& open, const TopoDS_Shape& walls, double thickness, double shareThicker = 0.0);

/// The same for walls of two thicknesses: those along the faces in `others` are `otherThickness` thick.
[[nodiscard]] bool WallsAreRight(const TopoDS_Shape& body, const ShapeMap& open, const ShapeMap& others, const TopoDS_Shape& walls,
                                 double thickness, double otherThickness, double shareThicker = 0.0);

} // namespace spark3d::kernel::detail
