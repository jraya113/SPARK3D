#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <optional>
#include <span>
#include <vector>

namespace spark3d::kernel {

/// How far the surface of a face lies from each of these places, along the direction there. The borders of the
/// face do not count. Nothing for a place whose line does not meet the surface.
[[nodiscard]] std::vector<std::optional<double>> DistancesToSurface(const Shape& body, int face, std::span<const SurfacePlace> places);

/// What `after` has more than `before`, and what is gone. One of them is null when there is no such thing.
struct ShapeChange {
    Shape added;
    Shape removed;
};
[[nodiscard]] Result<ShapeChange> ChangeBetween(const Shape& before, const Shape& after);

} // namespace spark3d::kernel
