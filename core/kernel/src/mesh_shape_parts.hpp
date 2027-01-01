#pragma once

#include "mesh_round.hpp"
#include "spark3d/kernel/mesh_shape.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

// Private to core/kernel: what the files on bodies made of triangles share.
namespace spark3d::kernel::mesh_parts {

std::vector<std::array<Index, 3>> JoinTriangles(const Triangles& in, double tolerance, std::vector<gp_Pnt>& points);

/// Files sometimes list a triangle twice. Keeps one of them, and none when they face opposite ways,
/// because together they are a sheet without thickness.
void DropRepeatedTriangles(std::vector<std::array<Index, 3>>& corners);

struct SideCounts {
    std::size_t open = 0;    // Edges with a triangle on one side only
    std::size_t crowded = 0; // Edges where more than two triangles meet
};

/// Finds the neighbour across every side. Sides without exactly one neighbour get none.
SideCounts FindTwins(ClosedMesh& mesh);

/// The same for both directions of a side.
inline std::uint64_t SideKey(Index a, Index b) {
    return (std::uint64_t{std::min(a, b)} << 32U) | std::max(a, b);
}

/// The flat regions that no round one takes the place of, and the round ones. `origin` gets the number
/// in `flats` that each flat one had.
MixedRegions Mix(const std::vector<FlatRegion>& flats, const std::vector<Index>& flatOf, const std::vector<RoundRegion>& rounds,
                 std::vector<Index>& origin);

} // namespace spark3d::kernel::mesh_parts
