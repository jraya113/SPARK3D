#pragma once

#include "spark3d/simulation/deck.hpp"
#include "vec.hpp"

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

namespace spark3d::simulation {

/// A bolt that is divided across its shank, between two layers of elements.
struct BoltCut {
    std::vector<int> nodes;          // Between the two sides
    std::vector<std::size_t> upper;  // The elements on the side to which the axis points, with one of these nodes
};

/// Finds a place along the round `faces` of the shank where no node is `taken` by a support or another part.
/// Returns why there is none, or nothing.
[[nodiscard]] std::string CutBolt(const meshing::VolumeMesh& mesh, const std::vector<MeshPart>& parts, const std::vector<int>& faces, const FaceFrame& frame,
                                  const std::function<bool(int node)>& taken, BoltCut& cut);

} // namespace spark3d::simulation
