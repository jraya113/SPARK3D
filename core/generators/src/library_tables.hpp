#pragma once

#include "spark3d/generators/library.hpp"

#include <vector>

namespace spark3d::generators::tables {

using Families = std::vector<LibraryFamily>;

[[nodiscard]] Families MetricFasteners();
[[nodiscard]] Families InchFasteners();

/// The usual lengths from `least` to `most`: mm, or inches with `inch`.
[[nodiscard]] std::vector<double> UsualLengths(double least, double most, bool inch);

} // namespace spark3d::generators::tables
