#pragma once

#include "math.hpp"
#include "spark3d/mbd/part_features.hpp"

#include <algorithm>

// Private to core/mbd: how large a face is.
namespace spark3d::mbd {

/// The longest distance between two points of the outline
inline double LongestSide(const Feature& f) {
    double most = 0.0;
    for (const auto& a : f.outline) {
        for (const auto& b : f.outline) {
            most = std::max(most, math::Length(math::Sub(a, b)));
        }
    }
    return most;
}

} // namespace spark3d::mbd
