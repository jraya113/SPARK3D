#pragma once

#include "kernel_helpers.hpp"
#include "topology_tracker.hpp"

#include <TopoDS_Shape.hxx>

// Private to core/kernel: walls of a body with a flat opening between round edges.
namespace spark3d::kernel::detail {

/// Walls inside `body` along the faces that are not in `open`. Where a flat open face runs smoothly into the faces around it,
/// such as the bottom of a tray with round edges, the library fails on most bodies. This puts a layer on each open face and
/// hollows the body without an opening, which the library can do. The layer does not change the room further inside,
/// because its sides are no nearer than the border of the face. Null for other open faces, or when a step fails.
[[nodiscard]] TopoDS_Shape ExtendedWalls(const TopoDS_Shape& body, const ShapeMap& open, double thickness, TopologyTracker& tracker);

} // namespace spark3d::kernel::detail
