#pragma once

#include "small_matrix.hpp"
#include "solver_math.hpp"

namespace spark3d::assembly::solving {

/// How a part can still move. `can` has the motions of the part as columns, square to each other.
[[nodiscard]] FreeMotions SplitMotions(const Matrix& can, const RigidPart& part, double size);

} // namespace spark3d::assembly::solving
