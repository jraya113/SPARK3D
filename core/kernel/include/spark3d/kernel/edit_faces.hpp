#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <span>
#include <utility>
#include <vector>

namespace spark3d::kernel {

// Changes to a finished body, whatever it was made with. Faces are given by their index, as in FaceInfo.

/// What happens to one face: it turns, then it shifts, then it grows or shrinks.
struct FaceMotion {
    int face = -1;
    Axis3 axis{};
    double angleDegrees = 0.0;
    Vec3 shift{};
    double offset = 0.0; // Towards the outside of the body. A round face changes its radius.
};

/// Moves faces, and lets the others grow or shrink to meet them. Fillets beside them keep their radius and
/// go along, and so does the chamfer of a hole that changes its size. Fails when a face would vanish.
[[nodiscard]] Result<Shape> MoveFaces(const Shape& body, std::span<const FaceMotion> motions, TopologyHistory* history = nullptr);

/// Takes faces that make a hole, a pocket or a boss, and puts copies of it at other places. `keep` leaves
/// the first one where it is.
[[nodiscard]] Result<Shape> CopyFaces(const Shape& body, const std::vector<int>& faces, std::span<const FaceMotion> places, bool keep,
                                      TopologyHistory* history = nullptr);

/// How faces can belong together. Values are added up.
enum FaceRelation : unsigned {
    kSamePlane = 1U,
    kSameAxis = 2U,
    kSameRadius = 4U, // Round faces that bend the same way
    kSmoothTo = 8U,   // Go on from the face without a corner
    kParallelTo = 16U,
};
/// The faces, and all others that have one of these relations to one of them. In rising order.
[[nodiscard]] std::vector<int> FacesRelatedTo(const Shape& body, std::span<const int> faces, unsigned relations);
/// Each of the faces with the one that is its mirror image. Those without one are left out, and those that
/// are their own.
[[nodiscard]] std::vector<std::pair<int, int>> MirroredFaces(const Shape& body, std::span<const int> faces, const Plane3& plane);

/// The radius of a cylinder or a ball, or the smaller one of a ring. Negative for other faces.
[[nodiscard]] double RadiusOfFace(const Shape& body, int face);
/// True for a round face whose axis or center lies outside of the body, such as the wall of a hole.
[[nodiscard]] bool IsHollowFace(const Shape& body, int face);

} // namespace spark3d::kernel
