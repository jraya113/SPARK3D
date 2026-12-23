#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <vector>

namespace spark3d::kernel {

/// For every shape, whether any of it can be seen from outside past the other ones. Looks from 26
/// sides. In doubt, a shape counts as visible.
[[nodiscard]] Result<std::vector<bool>> SeenFromOutside(const std::vector<Shape>& shapes);

struct FilledVoids {
    Shape shape;
    int voids = 0;
};

/// Fills the closed spaces inside of solids.
[[nodiscard]] Result<FilledVoids> FillVoids(const Shape& shape);

/// Joins shapes into as few solids as possible. Those that do not touch stay apart, in one shape.
/// Fails when any of them is made of triangles only.
[[nodiscard]] Result<Shape> JoinShapes(const std::vector<Shape>& shapes);

} // namespace spark3d::kernel
