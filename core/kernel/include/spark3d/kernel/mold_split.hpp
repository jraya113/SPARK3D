#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <vector>

namespace spark3d::kernel {

/// How a block around a part is cut into the two halves of a mold.
struct MoldSpec {
    Vec3 pull{0.0, 0.0, 1.0};   // The cavity half opens this way, the core half the other way
    double sideMargin = 30.0;   // From the part to the sides of the block, in mm
    double cavityMargin = 30.0; // From the part to the end of the block on the cavity side
    double coreMargin = 30.0;
    double shrinkage = 0.0;   // The mold is made larger by this many percent, around the world origin
    bool wallsToCore = false; // Which half forms walls that run exactly along `pull`
};

struct MoldHalves {
    Shape cavity; // One solid each, in the position where the mold is closed
    Shape core;
    std::vector<std::vector<Vec3>> partingLines; // The outer one first, then one for every hole that is shut off
    bool flat = false;                           // The outer parting line lies in one plane across `pull`
};

/// Makes the two halves of a mold for a solid. The parting line follows the outline of the part as
/// seen along `pull`: the edges between faces that look up and faces that look down, and the
/// silhouette of round faces that do both. Through holes are shut off. Fails with a reason that a
/// user can act on, such as an undercut, instead of making halves that don't open.
[[nodiscard]] Result<MoldHalves> SplitMold(const Shape& part, const MoldSpec& spec);

} // namespace spark3d::kernel
