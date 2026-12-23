#pragma once

#include "spark3d/meshing/volume_mesh.hpp"
#include "spark3d/simulation/results.hpp"
#include "vec.hpp"

#include <array>
#include <cstddef>
#include <vector>

namespace spark3d::simulation {

/// A node of one part that lies on the surface of another one.
struct TouchingNode {
    int node = -1;
    const meshing::VolumeMesh::Triangle* on = nullptr;
    std::array<double, 6> shape{}; // How much each node of the triangle counts at the place that is touched
    Vec3 normal;                   // Of the surface that is touched, outward
};

/// Two parts that touch. The nodes of the finer one follow the surface of the coarser one.
struct TouchingParts {
    std::size_t follower = 0; // Places in the list of parts
    std::size_t leader = 0;
    std::vector<TouchingNode> nodes;
    std::vector<int> followerFaces;
    std::vector<int> leaderFaces;
    double edge = 1.0; // mm, the usual length of the edges of the leader's surface
};

/// Finds the pairs of parts that are not further apart than `gap`, or a small distance when it is 0.
/// The finest followers come first. No part follows one that follows it, not even through others.
[[nodiscard]] std::vector<TouchingParts> FindTouchingParts(
    const meshing::VolumeMesh& mesh, const std::vector<MeshPart>& parts, double gap);

} // namespace spark3d::simulation
