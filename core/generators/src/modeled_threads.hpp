#pragma once

#include "spark3d/generators/library.hpp"

namespace spark3d::generators {

/// Cuts the thread of a screw that points down, from its tip and through the chamfer there.
[[nodiscard]] kernel::Result<kernel::Shape> CutShankThread(const kernel::Shape& screw, const PartThread& thread,
                                                           kernel::TopologyHistory* history = nullptr);
/// Cuts the thread of a nut whose hole is as wide as CoreOfNut says.
[[nodiscard]] kernel::Result<kernel::Shape> CutNutThread(const kernel::Shape& nut, const PartThread& thread,
                                                         kernel::TopologyHistory* history = nullptr);

} // namespace spark3d::generators
