#pragma once

#include "spark3d/document/sketch_data.hpp"

#include <set>

namespace spark3d::sketch {

/// What the constraints of a sketch still let move. Everything else has its place and size.
struct SketchFreedom {
    std::set<int> points;
    std::set<int> curves; // Also those with a free point
    int ways = 0;         // In how many ways it can move
    bool isKnown = true;  // False when the sketch is too large to work it out. Then all of it counts as free.

    [[nodiscard]] bool Empty() const { return points.empty() && curves.empty(); }
};

/// Works it out at the places where the geometry is, so the sketch must be solved.
[[nodiscard]] SketchFreedom FreedomOf(const document::SketchData& sketch);

} // namespace spark3d::sketch
