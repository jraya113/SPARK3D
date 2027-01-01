#pragma once

#include "ransac.hpp"
#include "shapes.hpp"

#include <array>
#include <optional>
#include <vector>

// Private to core/scan: how well a surface fits the points of a region.
namespace spark3d::scan {

inline constexpr int kNone = -1;

/// The simplest kind first.
inline constexpr std::array kKinds{RegionKind::Plane, RegionKind::Ball, RegionKind::Cylinder, RegionKind::Cone, RegionKind::Ring};

/// A ring with a huge tube explains many a sculpted surface. A real one shows a good part of its tube.
bool IsRingEnough(const FittedShape& shape, const std::vector<Sample>& samples);

/// Whether a kind with more freedom is worth it. Any of them follows the errors of the scan a little better than
/// a simpler one, so that a flat face would become a huge cylinder.
bool IsBetter(const FittedShape& shape, const std::optional<FittedShape>& simpler, const std::vector<Sample>& samples, double error);

} // namespace spark3d::scan
