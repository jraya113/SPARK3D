#pragma once

#include "spark3d/scan/regions.hpp"

#include <array>
#include <vector>

namespace spark3d::scan {

/// A point of the scan with the direction out of the material.
struct Sample {
    Vec3 point{};
    Vec3 normal{};
};

/// Programs divide round faces into triangles that turn by less than this from one to the next, 31 degrees.
inline constexpr double kSharpCosine = 0.857;

/// The directions in which points spread the least and the most, each of length 1, with how much.
struct Spread {
    std::array<Vec3, 3> axes{};
    std::array<double, 3> amounts{}; // The smallest first
};
[[nodiscard]] Spread SpreadOf(const std::array<double, 6>& sums); // xx, xy, xz, yy, yz, zz

/// Moves a shape until the squares of the distances are as small as possible. `start` gives the kind.
/// Fails, with nullopt, when it runs away or becomes impossible.
/// It uses no more than `most` samples, because more make it slower, but hardly better.
[[nodiscard]] std::optional<FittedShape> Refine(const FittedShape& start, const std::vector<Sample>& samples, std::size_t most = 40000);

/// A first guess for a kind of shape from the points and normals alone.
[[nodiscard]] std::optional<FittedShape> Guess(RegionKind kind, const std::vector<Sample>& samples);

} // namespace spark3d::scan
