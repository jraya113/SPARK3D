#pragma once

#include "spark3d/rocketry/rocket_design.hpp"

#include <algorithm>
#include <limits>
#include <vector>

namespace spark3d::rocketry {

/// A thin slice of a fin along the airflow.
struct FinStrip {
    double y = 0.0;     ///< Middle of the slice, from the body.
    double height = 0.0;
    double lead = 0.0;  ///< Front edge, from the front of the root chord.
    double chord = 0.0; ///< From the front edge to the back edge.
};

inline std::vector<FinStrip> FinStrips(const std::vector<FinPoint>& outline, int count) {
    double span = 0.0;
    for (const FinPoint& p : outline) {
        span = std::max(span, p.y);
    }
    std::vector<FinStrip> strips;
    strips.reserve(static_cast<std::size_t>(count));
    const double height = span / count;
    for (int i = 0; i < count; ++i) {
        const double y = (i + 0.5) * height;
        double lead = std::numeric_limits<double>::infinity();
        double trail = -lead;
        for (std::size_t k = 1; k < outline.size(); ++k) {
            const FinPoint& a = outline[k - 1];
            const FinPoint& b = outline[k];
            if ((a.y <= y) != (b.y <= y)) {
                const double x = a.x + (y - a.y) / (b.y - a.y) * (b.x - a.x);
                lead = std::min(lead, x);
                trail = std::max(trail, x);
            }
        }
        if (trail >= lead) {
            strips.push_back({y, height, lead, trail - lead});
        }
    }
    return strips;
}

} // namespace spark3d::rocketry
