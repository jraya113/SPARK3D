#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <array>
#include <cstddef>
#include <vector>

namespace spark3d::meshing {

/// Tetrahedra with a node in the middle of every edge, plus the triangles on every face of the
/// solid that they fill. All node numbers are indices into `nodes`.
struct VolumeMesh {
    /// Corners 0 to 3, then the middles of the edges 0-1, 1-2, 2-0, 0-3, 1-3 and 2-3.
    using Tetrahedron = std::array<int, 10>;
    /// Corners 0 to 2, then the middles of the edges 0-1, 1-2 and 2-0. Counter-clockwise when seen
    /// from outside the solid.
    using Triangle = std::array<int, 6>;

    struct Face {
        std::vector<Triangle> triangles;
        std::vector<int> nodes;             // Every node on the face, once
        std::vector<kernel::Vec3> normals;  // Of the exact surface at each node, pointing outward
    };

    std::vector<kernel::Vec3> nodes;
    std::vector<Tetrahedron> elements;
    std::vector<Face> faces; // By the index of the face in the solid, as in FaceInfo::index
    /// Elements with curved edges that had to be made straight, because they folded over.
    std::size_t straightened = 0;
};

} // namespace spark3d::meshing
