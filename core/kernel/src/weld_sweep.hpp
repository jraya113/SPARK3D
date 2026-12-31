#pragma once

// Solids along the seams of welds. Private to core/kernel.

#include "weld_seam.hpp"

#include <TopoDS_Shape.hxx>

#include <functional>
#include <optional>
#include <vector>

namespace spark3d::kernel::weld {

/// A closed outline across a seam. It is straight from point to point, but an arc goes over a point in `arcs`.
struct Outline {
    std::vector<gp_Pnt> points;
    std::vector<std::size_t> arcs{}; // Never the first or the last point, or two in a row
    /// Where the outline leaves one of the faces of the parts, and the normal of that face. At a corner of the
    /// part, two outlines meet on its edge.
    struct Toe {
        gp_Pnt at;
        gp_Vec normal;
    };
    std::vector<Toe> toes{};
};

/// The outline of a weld at a place on a seam. Nothing when it cannot be there.
using OutlineAt = std::function<std::optional<Outline>(const Seam& seam, double parameter)>;

/// One solid along all seams of the chain. At sharp corners, the outlines go on until they meet, or turn around
/// the corner of the part. Throws Standard_Failure or gives a null shape when it cannot be made.
[[nodiscard]] TopoDS_Shape Sweep(const Chain& chain, const OutlineAt& outlineAt, WeldCorner corner);

} // namespace spark3d::kernel::weld
