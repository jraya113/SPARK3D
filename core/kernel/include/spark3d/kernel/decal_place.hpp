#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <array>
#include <optional>
#include <vector>

namespace spark3d::kernel {

/// Where a picture lies on a surface. It is wrapped around a round face, and laid straight onto any other.
struct DecalPlace {
    Vec3 middle{};                 // Of the picture. On the axis of a round face
    Vec3 normal{0.0, 0.0, 1.0};    // Out of the body, in the middle of the picture
    Vec3 right{1.0, 0.0, 0.0};     // Along the lower edge of the picture
    Vec3 up{0.0, 1.0, 0.0};
    Vec3 axis{};                   // Of a round face
    double radius = 0.0;           // Of a round face, or 0
    bool isHole = false;           // The picture is on the wall of a hole, which looks at the axis
    bool flipped = false;          // Mirrored, left and right
    double width = 1.0;
    double height = 1.0;

    friend bool operator==(const DecalPlace& a, const DecalPlace& b);
};

/// The point of the picture at a point of the surface: 0, 0 is its lower left corner and 1, 1 the upper
/// right one. `normal` points out of the body there. Nothing beside the picture and on the far side.
[[nodiscard]] std::optional<Vec2> OnPicture(const DecalPlace& place, const Vec3& point, const Vec3& normal);

/// A corner of a piece of a triangle.
struct DecalCorner {
    Vec2 onPicture{};
    std::array<double, 3> shares{}; // Of the three corners of the triangle. They add up to 1
};
/// The parts of a triangle that the picture covers, as outlines. It has to lie on the surface.
[[nodiscard]] std::vector<std::vector<DecalCorner>> CoveredParts(const DecalPlace& place, const std::array<Vec3, 3>& triangle);

} // namespace spark3d::kernel
