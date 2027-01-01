#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <array>
#include <string>
#include <vector>

namespace spark3d::viewport {

/// A line of text as triangles, in the units that the font size is given in. The origin is at the left end of the base line.
struct TextShape {
    std::vector<kernel::Vec2> points;
    std::vector<std::array<int, 3>> triangles;
    double width = 0.0; // With the space that the font keeps beside the letters
};

/// Texts on the model are drawn as shapes, because Android does not show VTK's own ones, which are pictures.
[[nodiscard]] TextShape ShapeOfText(const std::string& text, int fontSize, bool isBold);

} // namespace spark3d::viewport
