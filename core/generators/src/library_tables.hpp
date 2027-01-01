#pragma once

#include "spark3d/generators/library.hpp"

#include <vector>

namespace spark3d::generators::tables {

using Families = std::vector<LibraryFamily>;

[[nodiscard]] Families MetricFasteners();
[[nodiscard]] Families InchFasteners();

[[nodiscard]] Families RollingBearings();
[[nodiscard]] Families OtherBearings(); // Needle, mounted and plain ones
[[nodiscard]] Families LinearMotion();
[[nodiscard]] Families ExtrusionHardware();
[[nodiscard]] Families PinsAndRings(); // Those that are not among the fasteners
void AddRingSizes(Families& all); // To the metric retaining rings, which are among the fasteners
[[nodiscard]] Families KeysAndSeals();
[[nodiscard]] Families Lumber();
[[nodiscard]] Families HobbyParts(); // Motors, servos, batteries and electronics, one family for each maker

/// What a family is sold in, the usual material first.
[[nodiscard]] std::vector<std::string> MaterialsFor(const LibraryFamily& family);

/// The usual lengths from `least` to `most`: mm, or inches with `inch`.
[[nodiscard]] std::vector<double> UsualLengths(double least, double most, bool inch);

} // namespace spark3d::generators::tables
