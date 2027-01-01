#pragma once

#include "occt_helpers.hpp"
#include "time_limit.hpp"
#include "topology_tracker.hpp"

#include <TopoDS_Shape.hxx>

// Private to core/kernel: walls for bodies like gears, whose sides all run along one direction.
namespace spark3d::kernel::detail {

/// Walls inside `body` along the faces that are not in `open`. Works for bodies made of flat ends and of sides that are flat or
/// round and run straight along one direction. It works on the outlines instead of the faces, so narrow teeth simply stay full
/// and many faces take little time. Null for other bodies, without room inside, or when the time is over.
[[nodiscard]] TopoDS_Shape PrismWalls(
    const TopoDS_Shape& body, const ShapeMap& open, double thickness, TopologyTracker& tracker, TimeLimit& limit);

} // namespace spark3d::kernel::detail
