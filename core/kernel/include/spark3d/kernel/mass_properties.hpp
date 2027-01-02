#pragma once

#include <GProp_GProps.hxx>
#include <TopoDS_Shape.hxx>

namespace spark3d::kernel {

/// Volume and center of mass within `relativeError`. Open CASCADE's own default can be 20 % off for
/// bodies with spline outlines, such as a loft between two airfoils.
[[nodiscard]] GProp_GProps VolumeProperties(const TopoDS_Shape& shape, double relativeError = 1.0e-6);

/// The same for the area of all faces.
[[nodiscard]] GProp_GProps SurfaceProperties(const TopoDS_Shape& shape);

/// The same without a second look at extruded and revolved splines, which is faster.
[[nodiscard]] GProp_GProps PlainSurfaceProperties(const TopoDS_Shape& shape, double relativeError);

} // namespace spark3d::kernel
