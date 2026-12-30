#pragma once

#include "sampling.hpp"
#include "spark3d/render/material.hpp"

#include <array>

namespace spark3d::render {

/// A material at one point, with its pattern and pictures worked in.
struct Surface {
    Vec3f color;
    float metallic = 0.0F;
    float roughness = 0.5F;
    float ior = 1.5F;
    float transmission = 0.0F;
    float coat = 0.0F;
    float coatRoughness = 0.03F;
    Vec3f glow;
    Vec3f normal;     // Of what lies below the coat
    Vec3f coatNormal;
};

/// `normal` is the smooth normal on the side of the viewer, and `flat` that of the triangle. `u` chooses between the three
/// directions from which pictures are laid onto the part.
[[nodiscard]] Surface SurfaceAt(const Material& material, const Vec3f& point, const Vec3f& normal, const Vec3f& flat, float u);

/// Directions point away from the surface.
struct Bounce {
    Vec3f direction;
    Vec3f weight;          // What the light is multiplied by
    float density = 0.0F;  // Per solid angle. Zero for mirrors and glass, which have no other direction
    bool valid = false;
};

/// The share of light that goes from `in` to `out` on an opaque surface, times the cosine.
[[nodiscard]] Vec3f Reflect(const Surface& surface, const Vec3f& out, const Vec3f& in, float& density);
[[nodiscard]] Bounce SampleReflection(const Surface& surface, const Vec3f& out, float choice, const std::array<float, 2>& u);
/// Glass: reflects or lets through. `leaving` is set on the way out of the part.
[[nodiscard]] Bounce SampleGlass(const Surface& surface, const Vec3f& out, bool leaving, float choice, const std::array<float, 2>& u);

/// The reflected share of light that meets glass at this angle.
[[nodiscard]] float GlassReflection(float cosine, float ior);

} // namespace spark3d::render
