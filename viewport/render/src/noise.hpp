#pragma once

#include "sampling.hpp"
#include "spark3d/render/vec.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

/// Random values that are the same at the same place, for patterns that are made by formula
namespace spark3d::render {

inline float SmoothStep(float from, float to, float x) {
    const float t = std::clamp((x - from) / (to - from), 0.0F, 1.0F);
    return t * t * (3.0F - 2.0F * t);
}

inline std::uint32_t CellHash(int x, int y, int z) {
    return HashOf(HashOf(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y)), static_cast<std::uint32_t>(z));
}
/// From 0 to 1
inline float Unit(std::uint32_t hash) { return static_cast<float>(hash >> 8U) * 0x1p-24F; }

/// Smooth random values from 0 to 1, about one hill per unit of length.
[[nodiscard]] float Noise(const Vec3f& p);
/// Noise with ever finer detail.
[[nodiscard]] float Rough(Vec3f p, int layers);

/// Tilts the normal as if the surface had these heights. `height` takes a point, and `step` is
/// the size of its finest detail.
template <typename Height>
Vec3f Bumped(const Vec3f& normal, const Vec3f& p, float step, float strength, const Height& height) {
    const float here = height(p);
    const Vec3f slope{height(p + Vec3f{step, 0.0F, 0.0F}) - here, height(p + Vec3f{0.0F, step, 0.0F}) - here,
                      height(p + Vec3f{0.0F, 0.0F, step}) - here};
    const Vec3f along = slope - normal * Dot(slope, normal);
    return Normalized(normal - along * (strength / step));
}

} // namespace spark3d::render
