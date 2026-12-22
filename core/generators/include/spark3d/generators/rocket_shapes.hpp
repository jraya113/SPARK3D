#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/rocketry/rocket_design.hpp"

#include <vector>

namespace spark3d::generators {

// The solids of model rockets. The designs are in meters, as everywhere in `rocketry`, and the
// solids in millimeters. The rocket stands upright around the Z axis with its nose at the top, and
// each solid has its front end at Z = 0.

/// A thinner piece that slides into the next tube. No length means that there is none.
struct RocketShoulder {
    double length = 0.0;
    double outerRadius = 0.0;
};

/// A nose cone, a body tube or a transition with its shoulders. A front shoulder lies above Z = 0.
/// A wall as thick as the radius makes a solid piece.
[[nodiscard]] kernel::Result<kernel::Shape> MakeRocketSection(const rocketry::BodySection& section,
                                                              const RocketShoulder& front = {},
                                                              const RocketShoulder& rear = {});

/// A plain tube, or a disc when it has no inner radius.
[[nodiscard]] kernel::Result<kernel::Shape> MakeRocketTube(double length, double outerRadius, double innerRadius);

/// One flat fin on a body of this radius. It points to X, turned by `angleDegrees` around the axis.
[[nodiscard]] kernel::Result<kernel::Shape> MakeRocketFin(const rocketry::FinSet& fins, double bodyRadius,
                                                          double angleDegrees);

} // namespace spark3d::generators
