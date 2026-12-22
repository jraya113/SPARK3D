#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <vector>

namespace spark3d::kernel {

/// A connected region where only one of two bodies has material.
struct DifferentRegion {
    Shape shape;
    double volume = 0.0;
    BoundingBox bounds{};
};

/// How a rebuilt body differs from the original one. The regions come largest first.
struct ShapeDifference {
    double originalVolume = 0.0;
    double rebuiltVolume = 0.0;
    std::vector<DifferentRegion> missing; // Only in the original
    std::vector<DifferentRegion> extra;   // Only in the rebuilt body

    /// The part of the space filled by either body that both fill, from 0 to 1.
    [[nodiscard]] double Match() const noexcept;
};

/// Compares two solid bodies where they are. Regions smaller than `smallest`, in mm3, are left
/// out. They come from rounding where the two surfaces should coincide.
[[nodiscard]] Result<ShapeDifference> CompareShapes(const Shape& original, const Shape& rebuilt, double smallest = 1.0e-3);

/// The flat faces where a plane cuts through a solid body, which show its walls and hollows.
/// Fails when the plane misses the body.
[[nodiscard]] Result<Shape> CrossSection(const Shape& body, const Plane3& plane);

} // namespace spark3d::kernel
