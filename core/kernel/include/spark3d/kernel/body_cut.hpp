#pragma once

#include "spark3d/kernel/kernel_adapter.hpp"

#include <vector>

// Cutting the room for bodies that pass through another one, such as a hole for a rod or a tube.
namespace spark3d::kernel {

/// A body after the cut. When `met` is false, no tool reaches into it, and the rest is empty.
struct PassageCut {
    Shape shape;
    TopologyHistory history; // Of the faces and edges of the body
    bool met = false;
};

/// Cuts solids out of a body, with `clearance` around them. A tube that passes through takes what is inside it along,
/// so that an open hole is left and no loose plug. The tools stay as they are.
[[nodiscard]] Result<PassageCut> CutPassages(const Shape& body, const std::vector<Shape>& tools, double clearance = 0.0);

} // namespace spark3d::kernel
