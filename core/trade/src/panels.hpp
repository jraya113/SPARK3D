#pragma once

#include "spark3d/trade/builders.hpp"

#include <string>

namespace spark3d::trade {

enum class Finish { Carcass, Front, Worktop, Steel, Handle, Glass };

/// A box with a corner in the origin. Its name has its sizes, so that equal panels are one part: "Shelf 564 x 534 x 18".
[[nodiscard]] Part Panel(const std::string& role, const kernel::Vec3& size, Finish finish);
/// Gives a part the material and the look.
void Finished(Part& part, Finish finish);

} // namespace spark3d::trade
