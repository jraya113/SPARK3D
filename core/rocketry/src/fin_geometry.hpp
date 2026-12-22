#pragma once

#include "spark3d/rocketry/rocket_design.hpp"

#include <algorithm>
#include <vector>

namespace spark3d::rocketry {

/// A thin slice of a fin along the airflow.
struct FinStrip {
    double y = 0.0;     ///< Middle of the slice, from the body.
    double height = 0.0;
    double lead = 0.0;  ///< Front edge, from the front of the root chord.
    double chord = 0.0; ///< From the front edge to the back edge, over notches too.
    double solid = 0.0; ///< The part of the chord that the fin fills.
    double center = 0.0; ///< Middle of the solid part, from the front of the root chord.
    double spread = 0.0; ///< Mean square distance of the solid part from its center.
};

inline std::vector<FinStrip> FinStrips(const std::vector<FinPoint>& outline, int count) {
    double span = 0.0;
    for (const FinPoint& p : outline) {
        span = std::max(span, p.y);
    }
    std::vector<FinStrip> strips;
    strips.reserve(static_cast<std::size_t>(count));
    const double height = span / count;
    std::vector<double> edges;
    for (int i = 0; i < count; ++i) {
        const double y = (i + 0.5) * height;
        edges.clear();
        for (std::size_t k = 1; k < outline.size(); ++k) {
            const FinPoint& a = outline[k - 1];
            const FinPoint& b = outline[k];
            if ((a.y <= y) != (b.y <= y)) {
                edges.push_back(a.x + (y - a.y) / (b.y - a.y) * (b.x - a.x));
            }
        }
        if (edges.size() < 2) {
            continue;
        }
        std::ranges::sort(edges);
        FinStrip strip;
        strip.y = y;
        strip.height = height;
        strip.lead = edges.front();
        strip.chord = edges.back() - edges.front();
        double moment = 0.0;
        double square = 0.0;
        for (std::size_t k = 1; k < edges.size(); k += 2) { // From each edge into the fin to the edge out of it
            const double from = edges[k - 1] - strip.lead;
            const double to = edges[k] - strip.lead;
            strip.solid += to - from;
            moment += (to * to - from * from) / 2.0;
            square += (to * to * to - from * from * from) / 3.0;
        }
        if (strip.solid > 0.0) {
            const double center = moment / strip.solid;
            strip.center = strip.lead + center;
            strip.spread = std::max(0.0, square / strip.solid - center * center);
        } else {
            strip.center = strip.lead;
        }
        strips.push_back(strip);
    }
    return strips;
}

} // namespace spark3d::rocketry
