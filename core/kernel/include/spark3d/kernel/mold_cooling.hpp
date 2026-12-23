#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <utility>
#include <vector>

namespace spark3d::kernel {

/// Bores through one piece of a mold for the water that cools it.
struct CoolingSpec {
    Vec3 pull{0.0, 0.0, 1.0}; // The side of the piece that shapes the part looks this way, along an axis of the model
    double diameter = 8.0;
    double wall = 10.0; // Least steel between a bore and the part
    // Without lines, `count` bores run straight through the piece along `along`, behind the part
    Vec3 along{1.0, 0.0, 0.0};
    int count = 2;
    std::vector<std::pair<Vec3, Vec3>> lines;
    double fittingDiameter = 0.0; // Wider hole at each open end, for a fitting. 0 for none
    double fittingDepth = 0.0;
};

struct CoolingBore {
    Vec3 from{}; // On the outside of the piece
    Vec3 to{};
    bool through = false; // `to` is on the outside too
};

inline constexpr int kMostBores = 40;

/// Where the bores go. Bores that would meet a hole for the sprue or an ejector pin move aside.
[[nodiscard]] Result<std::vector<CoolingBore>> PlanCooling(const Shape& piece, const CoolingSpec& spec);
/// The holes that KernelAdapter::MakeHoles drills for them.
[[nodiscard]] std::vector<HoleSpec> CoolingHoles(const std::vector<CoolingBore>& bores, const CoolingSpec& spec);

} // namespace spark3d::kernel
