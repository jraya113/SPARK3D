#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <utility>

// Private to core/mbd: which screw goes through a hole.
namespace spark3d::mbd {

/// The usual clearance hole for each metric screw, and the screw.
inline constexpr std::array<std::pair<double, double>, 13> kClearance{{{2.4, 2.0}, {2.9, 2.5}, {3.4, 3.0}, {4.5, 4.0}, {5.5, 5.0}, {6.6, 6.0}, {9.0, 8.0}, {11.0, 10.0}, {13.5, 12.0}, {17.5, 16.0}, {22.0, 20.0}, {26.0, 24.0}, {33.0, 30.0}}};

/// The diameter of the screw. Nothing when the hole is not one of the usual ones
inline std::optional<double> ScrewFor(double hole) {
    const auto screw = std::find_if(kClearance.begin(), kClearance.end(), [hole](const auto& each) { return std::abs(each.first - hole) < 0.11; });
    return screw == kClearance.end() ? std::nullopt : std::optional(screw->second);
}

} // namespace spark3d::mbd
