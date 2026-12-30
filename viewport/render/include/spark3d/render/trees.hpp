#pragma once

#include "spark3d/render/scene.hpp"

#include <cstdint>
#include <vector>

namespace spark3d::render {

/// A leafy tree, in millimeters. The same `kind` always gives the same tree.
[[nodiscard]] std::vector<Object> MakeTree(const Vec3f& foot, float height, std::uint32_t kind);

inline constexpr int kMostTrees = 60;

/// Trees around a rectangle on the ground. The ways from the cameras to its middle stay free.
struct TreePlaces {
    Vec3f low;
    Vec3f high;
    std::vector<Vec3f> cameras;
    int count = 0;
};
[[nodiscard]] std::vector<Object> MakeTrees(const TreePlaces& places, float ground);

} // namespace spark3d::render
