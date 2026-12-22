#pragma once

#include "spark3d/render/vec.hpp"

#include <array>
#include <memory>
#include <vector>

namespace spark3d::render {

struct Ray;
struct Hit;

/// Finds triangles on a ray with Embree. Computers without Embree use the tree in Geometry.
class RayTree {
public:
    /// Empty when Embree is not in this build or cannot take the triangles.
    [[nodiscard]] static std::unique_ptr<RayTree> Make(const std::vector<std::array<Vec3f, 3>>& triangles);
    ~RayTree();

    RayTree(const RayTree&) = delete;
    RayTree& operator=(const RayTree&) = delete;

    [[nodiscard]] Hit FirstHit(const Ray& ray, float limit) const;
    [[nodiscard]] bool IsBlocked(const Ray& ray, float limit) const;

private:
    struct Impl;
    explicit RayTree(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

} // namespace spark3d::render
