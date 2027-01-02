#pragma once

#include "kernel_helpers.hpp"
#include "time_limit.hpp"
#include "topology_tracker.hpp"

#include <TopoDS_Shape.hxx>

#include <functional>

// Private to core/kernel: walls for hollow bodies around a modeled thread.
namespace spark3d::kernel::detail {

/// Makes the walls of a body without a thread. Null when it cannot.
using PlainWalls = std::function<TopoDS_Shape(const TopoDS_Shape& body, const ShapeMap& open)>;

/// Walls inside `body` along the faces that are not in `open`, where a thread or another groove with straight sides winds
/// around a round face. The library cannot move the sides of a thread. So this hollows the body without the groove, and
/// then keeps the material around a wider groove. Null when the body has no such groove, or when a step fails.
[[nodiscard]] TopoDS_Shape ThreadedWalls(
    const TopoDS_Shape& body, const ShapeMap& open, double thickness, const PlainWalls& hollow, TopologyTracker& tracker, TimeLimit& limit);

} // namespace spark3d::kernel::detail
