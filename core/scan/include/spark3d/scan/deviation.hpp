#pragma once

#include "spark3d/kernel/mesh_shape.hpp"

#include <cstddef>
#include <vector>

namespace spark3d::scan {

/// How far a scan is from a model.
struct Deviation {
    std::size_t compared = 0; // How many points count
    double mean = 0.0;
    double usual = 0.0;  // The root of the mean square
    double lowest = 0.0; // The deepest inside of the model, below zero
    double highest = 0.0;
    double within = 0.0; // The part of the points, from 0 to 1, that keep the tolerance
};

/// The distance of every point: above zero outside of the model, below zero inside. Not a number for a point
/// that is farther away than `limit`. `model` is the surface of the body as fine triangles that look outwards.
[[nodiscard]] kernel::Result<std::vector<double>> DistancesTo(const std::vector<kernel::Vec3>& points,
                                                              const kernel::Triangles& model, double limit);

/// Leaves out the points farther away than `farthest`. They show something else, such as a table that was
/// scanned too.
[[nodiscard]] Deviation Summarize(const std::vector<double>& distances, double tolerance, double farthest);

} // namespace spark3d::scan
