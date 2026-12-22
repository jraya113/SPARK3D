#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace spark3d::aircraft {

/// The cross section of a wing with a chord of 1. The points run from the trailing edge over the
/// top to the leading edge near (0, 0), and back along the bottom.
struct Airfoil {
    std::string name;
    std::vector<kernel::Vec2> points;
};

/// A NACA airfoil from its four digits, such as "2412". The trailing edge is sharp.
[[nodiscard]] kernel::Result<Airfoil> NacaAirfoil(std::string_view digits, int pointsPerSide = 40);

/// Reads the text of an airfoil file (.dat) in the Selig or the Lednicer layout.
[[nodiscard]] kernel::Result<Airfoil> ReadAirfoil(std::string_view text);

/// The largest thickness as a part of the chord.
[[nodiscard]] double MaxThickness(const Airfoil& airfoil);

} // namespace spark3d::aircraft
