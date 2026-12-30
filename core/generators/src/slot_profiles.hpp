#pragma once

#include "spark3d/generators/profiles.hpp"
#include "spark3d/kernel/sketch_profile.hpp"

#include <vector>

namespace spark3d::generators::slots {

/// The corner of an outline with its own radius.
struct Corner {
    kernel::Vec2 at{};
    double radius = 0.0;
};

/// A section of T-slot or V-slot aluminum. It is made of equal square cells, each with a bore in its
/// middle and a slot in each side that lies outside.
struct Section {
    std::vector<Corner> outer; // Counter-clockwise
    std::vector<std::vector<Corner>> hollows; // Between the cells, in the corners and behind closed slots
    std::vector<kernel::Vec2> bores;
    double boreRadius = 0.0;
};
[[nodiscard]] Section SectionOf(const ProfileSize& size);

// Saved documents hold the place of a size in these lists, so append and never reorder.
[[nodiscard]] const std::vector<ProfileSize>& TSlotSizes();
[[nodiscard]] const std::vector<ProfileSize>& VSlotSizes();
[[nodiscard]] const std::vector<ProfileSize>& TSlotUsSizes();

} // namespace spark3d::generators::slots
