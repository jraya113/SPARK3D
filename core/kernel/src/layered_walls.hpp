#pragma once

#include "occt_helpers.hpp"
#include "time_limit.hpp"
#include "topology_tracker.hpp"

#include <TopoDS_Shape.hxx>

// Private to core/kernel: walls for hollow bodies that the library cannot make in one step.
namespace spark3d::kernel::detail {

/// How the layers are taken away from the body. The library loses parts of some bodies in one way and not in the other.
enum class CutOrder {
    AllAtOnce,
    OneByOne, // Slower
};

/// Walls inside `body` along the faces that are not in `open`, joined from one layer for each face. Slower than the
/// library's own way, but it also works where an open face has an inside corner or runs smoothly into the next one. Null
/// when a layer cannot be made or the time is over. More than one solid when the open faces cut the walls into
/// loose pieces.
[[nodiscard]] TopoDS_Shape LayeredWalls(
    const TopoDS_Shape& body, const ShapeMap& open, double thickness, CutOrder order, TopologyTracker& tracker, TimeLimit& limit);

} // namespace spark3d::kernel::detail
