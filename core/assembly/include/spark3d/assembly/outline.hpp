#pragma once

#include "spark3d/assembly/constraint_types.hpp"

#include <memory>

namespace spark3d::assembly {

using OutlineResult = kernel::Result<std::shared_ptr<const Outline>>;

/// The outline that a face or an edge belongs to, around the flat face beside it. With `edge`,
/// `index` counts the edges of the shape, else its faces.
[[nodiscard]] OutlineResult OutlineAt(const kernel::Shape& shape, bool edge, int index);

/// The middle line of a slot with round ends, from any of its walls or edges.
[[nodiscard]] OutlineResult SlotAt(const kernel::Shape& shape, bool edge, int index);

/// The nearest point of an outline, in its plane.
[[nodiscard]] kernel::Vec2 NearestOn(const Outline& outline, const kernel::Vec2& point);
/// The distance from the material, which is negative inside it.
[[nodiscard]] double DistanceFrom(const Outline& outline, const kernel::Vec2& point);

} // namespace spark3d::assembly
