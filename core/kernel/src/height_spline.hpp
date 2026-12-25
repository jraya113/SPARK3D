#pragma once

#include "spark3d/kernel/free_surface.hpp"

#include <Geom_BSplineSurface.hxx>

namespace spark3d::kernel {

/// The height surface for the library. Its parameters are X and Y on the plane.
[[nodiscard]] Handle(Geom_BSplineSurface)
    SplineOf(const HeightSurface &surface);

} // namespace spark3d::kernel
