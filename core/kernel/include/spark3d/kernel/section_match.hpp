#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <vector>

namespace spark3d::kernel {

/// Places on the sections of a loft that belong together: one for each section, in their order. A place
/// counts the sides of the outline: 2.5 is the middle of the third side. Sections that are points take
/// any number.
using MatchedPlaces = std::vector<double>;

/// The same outlines, divided into the same number of sides, so that the loft joins the places of every
/// set. Sections are wires, faces with one loop, or points. All must be closed, or all open.
[[nodiscard]] Result<std::vector<Shape>> MatchSections(const std::vector<Shape>& sections, const std::vector<MatchedPlaces>& sets);

/// A point of an outline, to show it and to find what the user clicks. A section that is a point has one.
struct OutlinePoint {
    double place = 0.0;
    Vec3 at{};
    bool corner = false; // Where two sides meet, or the end of an open line
};
[[nodiscard]] Result<std::vector<OutlinePoint>> PointsOfOutline(const Shape& section);
[[nodiscard]] Result<Vec3> PointOnOutline(const Shape& section, double place);

} // namespace spark3d::kernel
