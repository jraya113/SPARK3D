#pragma once

#include "spark3d/kernel/free_surface.hpp"
#include "spark3d/scan/regions.hpp"

#include <functional>
#include <optional>
#include <vector>

namespace spark3d::scan {

/// How a freeform surface meets the surfaces around it, where the scan has no edge between them.
enum class Meeting {
    Apart,     // It takes no notice of them
    Tangent,   // Without a bend
    Curvature, // Also with the same curvature, so that reflections run on evenly
};

/// Another surface beside the region.
struct Neighbor {
    struct Foot {
        Vec3 point{}, normal{};
    };
    /// The nearest place on it, continued beyond its borders
    std::function<std::optional<Foot>(const Vec3&)> nearest;
    /// The box around it, when it is known. Far from it, the surface does not run into this neighbor.
    kernel::Vec3 low{-1.0e300, -1.0e300, -1.0e300}, high{1.0e300, 1.0e300, 1.0e300};
};

struct FreeformOptions {
    double within = 0.0; // How far the scan may be from the surface, in mm. 0 takes it from the scan
    Meeting meeting = Meeting::Tangent;
    double extend = -1.0; // How far it goes on past sharp edges and openings, in mm. Below 0, it suits the size
};

struct Freeform {
    kernel::FreeSurface surface;
    double within = 0.0; // The limit that was used
    double usual = 0.0;  // How far the scan is from the surface, without its scatter: the root of the mean square,
    double most = 0.0;   // and what 98 % of the points keep
    bool keepsLimit = false;
    double extend = 0.0; // As it was used
    std::vector<int> neighbors{}; // Those that are beside the region without an edge between them
    double joined = 0.0; // The share of the outer border that runs smoothly into a neighbor, from 0 to 1
};

} // namespace spark3d::scan
