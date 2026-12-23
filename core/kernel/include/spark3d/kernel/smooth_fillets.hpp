#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <vector>

namespace spark3d::kernel {

// Fillets that OCCT does not have.

/// Rounds edges like KernelAdapter::FilletEdges with one radius, but with a rounding whose curvature
/// goes on evenly from the faces beside it, so that reflections run over it without a step. It meets
/// those faces along the same lines as a round fillet with this radius.
[[nodiscard]] Result<Shape> SmoothFilletEdges(
    const Shape& solid, const std::vector<int>& edgeIndices, double radius, TopologyHistory* history = nullptr);

struct FullRoundSpec {
    std::vector<int> firstSide; // Face indices. Faces of one side go on smoothly from each other
    std::vector<int> middle;    // These go away
    std::vector<int> secondSide;
};
/// Replaces the middle faces by a rounding that touches both sides and the middle faces.
[[nodiscard]] Result<Shape> FullRoundFillet(
    const Shape& solid, const FullRoundSpec& spec, TopologyHistory* history = nullptr);

} // namespace spark3d::kernel
