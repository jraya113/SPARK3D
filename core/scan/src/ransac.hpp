#pragma once

#include "shapes.hpp"

#include <cstddef>
#include <vector>

namespace spark3d::scan {

struct FoundShape {
    FittedShape shape;
    std::vector<std::size_t> samples; // That lie on it
};
struct SearchOptions {
    double distance = 0.1;       // Of a sample from its shape
    double gap = 1.0;            // Samples farther apart than this belong to different shapes
    double leastCosine = 0.95;   // Between the normals of a sample and the shape
    std::size_t least = 100;     // Samples of a shape
    bool onlyRings = false;
};
/// Tries shapes through a few random samples and keeps those that most samples lie on. The same samples give
/// the same shapes. Empty when `progress` stops it.
[[nodiscard]] std::vector<FoundShape> SearchShapes(const std::vector<Sample>& samples, const SearchOptions& options,
                                                   const Progress& progress);

} // namespace spark3d::scan
