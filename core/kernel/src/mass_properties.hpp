#pragma once

#include <GProp_GProps.hxx>
#include <TopoDS_Shape.hxx>

namespace spark3d::kernel {

/// Private to core/kernel. Volume and center of mass within a millionth. Open CASCADE's own default
/// can be 20 % off for bodies with spline outlines, such as a loft between two airfoils.
[[nodiscard]] GProp_GProps VolumeProperties(const TopoDS_Shape& shape);

/// The same for the area of all faces.
[[nodiscard]] GProp_GProps SurfaceProperties(const TopoDS_Shape& shape);

} // namespace spark3d::kernel
