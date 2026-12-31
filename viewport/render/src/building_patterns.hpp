#pragma once

#include "surface.hpp"

namespace spark3d::render {

/// Works a brick wall, a tiled roof, a wood floor or grass into the surface. `flat` is the normal of the triangle.
void ApplyBuildingPattern(const Material& material, const Vec3f& point, const Vec3f& flat, Surface& surface);

} // namespace spark3d::render
