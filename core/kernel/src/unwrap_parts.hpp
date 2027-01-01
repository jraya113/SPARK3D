#pragma once

#include "spark3d/kernel/unwrap.hpp"

#include <TopoDS_Face.hxx>
#include <gp_XY.hxx>

#include <vector>

// Private to core/kernel: lays faces flat.
namespace spark3d::kernel::unwrapping {

using P2 = gp_XY;
using Line = std::vector<P2>;    // Points along one edge of a flat border
using Loop = std::vector<Line>;  // Closed: every line ends where the next one starts
using Piece = std::vector<Loop>; // The outline of one flat face, and its holes

P2 Turned(const P2& p, double angle);

/// The mesh of the faces laid out flat, as one piece. Empty when the faces go all the way around.
/// `middle` gets the center of the first face and `along` the direction of its U there.
Piece FlatMesh(const std::vector<TopoDS_Face>& faces, double size, Unwrapped& result, P2& middle, P2& along);

} // namespace spark3d::kernel::unwrapping
