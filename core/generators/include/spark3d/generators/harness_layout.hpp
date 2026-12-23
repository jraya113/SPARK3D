#pragma once

#include "spark3d/generators/routes.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <vector>

namespace spark3d::generators {

/// A piece of the cable between two ends or branches, laid straight.
struct FlatRun {
    kernel::Vec2 from{};
    kernel::Vec2 to{};
    double length = 0.0;
    double diameter = 0.0;
    std::vector<int> wires; // Their places in HarnessSpec::wires
};

struct FlatEnd {
    int end = 0; // As in HarnessEnds
    kernel::Vec2 at{};
    kernel::Vec2 out{1.0, 0.0};
};

/// A cable laid flat on a board, in mm. All lengths are true, the angles of the branches are not.
struct FlatHarness {
    std::vector<FlatRun> runs;
    std::vector<FlatEnd> ends;
    kernel::Vec2 low{};
    kernel::Vec2 high{};
};

/// The longest way through the cable lies level, and branches leave it where there is room. Parts of a
/// cable that no wire connects lie below each other. A cable that forms a ring cannot be laid flat.
[[nodiscard]] kernel::Result<FlatHarness> LayFlat(const std::vector<HarnessRun>& runs);

} // namespace spark3d::generators
