#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <optional>

namespace spark3d::kernel {

/// A body, or one of its faces or edges.
struct MeasuredItem {
    enum class Kind { Body,
                      Face,
                      Edge };

    Shape body;
    Kind kind = Kind::Body;
    int index = -1; // Of the face or edge
};

/// The size of one item. Only what makes sense for the item has a value.
struct ItemSize {
    std::optional<double> volume;
    std::optional<double> area;       // The whole surface of a body
    std::optional<double> length;     // Of an edge
    std::optional<double> perimeter;  // Of a flat face, with the edges of its holes
    std::optional<double> radius;     // Of a round edge or face
    std::optional<double> arcDegrees; // Of a round edge that is no full circle
    std::optional<BoundingBox> box;   // Of a body
};

/// How two items lie to each other.
struct Separation {
    double distance = 0.0; // Between the points where they come closest
    Vec3 from{};
    Vec3 to{};
    /// Between 0 and 90 degrees. For flat faces, straight edges and the axes of round ones.
    std::optional<double> angleDegrees;
    /// Between the centers or axes of two round items.
    std::optional<double> centerDistance;
};

[[nodiscard]] Result<ItemSize> MeasureSize(const MeasuredItem& item);
[[nodiscard]] Result<Separation> MeasureSeparation(const MeasuredItem& a, const MeasuredItem& b);

} // namespace spark3d::kernel
