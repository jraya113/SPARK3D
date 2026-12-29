#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <array>
#include <optional>

namespace spark3d::kernel {

/// A body, or one of its faces, edges or corner points.
struct MeasuredItem {
    enum class Kind { Body,
                      Face,
                      Edge,
                      Vertex };

    Shape body;
    Kind kind = Kind::Body;
    int index = -1; // Of the face, edge or corner point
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
    std::optional<Vec3> position;     // Of a corner point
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

/// What a body weighs per density, in mm.
struct BodyMass {
    double volume = 0.0;
    double area = 0.0;
    Vec3 center{};
    std::array<std::array<double, 3>, 3> inertia{}; // Around the center, for a density of 1
};

/// Fails for a body that encloses nothing, such as an open surface.
[[nodiscard]] Result<BodyMass> MeasureMass(const Shape& body);
/// The same face, edge or corner point with geometry of its own, so that another thread can measure it while
/// the model changes.
[[nodiscard]] Result<MeasuredItem> CopyForMeasuring(const MeasuredItem& item);
[[nodiscard]] Result<ItemSize> MeasureSize(const MeasuredItem& item);
[[nodiscard]] Result<Separation> MeasureSeparation(const MeasuredItem& a, const MeasuredItem& b);

} // namespace spark3d::kernel
