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

/// What a fit has to leave as it is.
struct Held {
    bool tilt = false;   // The direction
    bool across = false; // The place across the direction
    bool along = false;  // The place along it, or the height of a plane
    bool radius = false;
    bool tubeRadius = false;
    bool angle = false;
};

/// Moves a shape until the squares of the distances are as small as possible. `start` gives the kind.
/// Fails, with nullopt, when it runs away or becomes impossible.
/// It uses no more than `most` samples, because more make it slower, but hardly better.
[[nodiscard]] std::optional<FittedShape> Refine(const FittedShape& start, const std::vector<Sample>& samples, std::size_t most = 40000,
                                               const Held& held = {});

/// How well the points say where a shape is. A small number in a direction means that they say little about it.
struct Certainty {
    std::array<double, 9> tilt{};   // By row: turns of the direction, in radians
    std::array<double, 9> across{}; // Moves across the direction, in mm, when that is known
};
/// `scatter` is how far a point is from the surface by chance.
[[nodiscard]] Certainty CertaintyOf(const FittedShape& shape, const std::vector<Sample>& samples, double scatter);

/// Solves A x = b, or returns false. `a` has `n` rows and is symmetric. `b` becomes x.
[[nodiscard]] bool Solve(std::vector<double> a, std::vector<double>& b, std::size_t n);

/// A first guess for a kind of shape from the points and normals alone.
[[nodiscard]] std::optional<FittedShape> Guess(RegionKind kind, const std::vector<Sample>& samples);

} // namespace spark3d::scan
