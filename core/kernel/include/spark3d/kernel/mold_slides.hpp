#pragma once

#include "spark3d/kernel/mold_split.hpp"

#include <utility>
#include <vector>

namespace spark3d::kernel {

/// A piece of a mold that leaves sideways before the halves open. It forms the openings in the side
/// of a part, which the halves alone could not let go.
struct MoldSlide {
    Shape shape; // One solid, in the position where the mold is closed
    Vec3 out{};  // The way it is pulled out
};

struct SlideSpec {
    std::vector<int> faces; // Flat faces on the side of the part, each with one opening or more. One slide for each
    double margin = 5.0;    // From the openings to the edge of the slide, in mm
};

struct SlideMold {
    MoldHalves halves;
    std::vector<MoldSlide> slides; // In the order of the faces
};

/// SplitMold for a part with openings in its sides.
[[nodiscard]] Result<SlideMold> SplitMoldWithSlides(const Shape& part, const MoldSpec& spec, const SlideSpec& slides);

/// The channels through which the plastic flows into a mold.
struct RunnerSpec {
    std::vector<std::pair<Vec3, Vec3>> lines; // The middle of the channels, in the parting surface
    double diameter = 6.0;                    // They are round, half in each half of the mold
    double gateDiameter = 1.5;                // Where a channel meets the part
    double gateLength = 2.0;
    double nozzle = 4.0; // Diameter of the sprue at the outside. It widens by 1.5 degrees on each side
};

/// Cuts the runner out of both halves. A channel that ends on the part gets a gate there. One end has to
/// be away from the part: there the sprue goes out through the cavity half, along `pull`.
[[nodiscard]] Result<SlideMold> CutRunner(const SlideMold& mold, const Shape& part, const Vec3& pull,
                                          const RunnerSpec& spec);

} // namespace spark3d::kernel
