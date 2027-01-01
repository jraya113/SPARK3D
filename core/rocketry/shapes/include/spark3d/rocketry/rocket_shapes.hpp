#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/rocketry/rocket_design.hpp"

#include <vector>

namespace spark3d::rocketry {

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

/// A rail button on a body of this radius. It points to X, turned by `angleDegrees` around the axis, and its
/// middle is at Z = 0.
[[nodiscard]] kernel::Result<kernel::Shape> MakeRailButton(const rocketry::RailButton& button, double bodyRadius,
                                                           double angleDegrees);

/// Where the centers of up to seven equal tubes lie around the axis, side by side with a small gap.
/// The seventh tube is in the middle. In meters.
[[nodiscard]] std::vector<kernel::Vec2> TubePlaces(int count, double outerRadius);

/// A disc with a hole for each of the tubes.
[[nodiscard]] kernel::Result<kernel::Shape> MakeCenteringRing(double thickness, double outerRadius, double holeRadius,
                                                              const std::vector<kernel::Vec2>& holes);

/// One flat fin on a body of this radius. It points to X, turned by `angleDegrees` around the axis.
[[nodiscard]] kernel::Result<kernel::Shape> MakeRocketFin(const rocketry::FinSet& fins, double bodyRadius,
                                                          double angleDegrees);

} // namespace spark3d::rocketry
