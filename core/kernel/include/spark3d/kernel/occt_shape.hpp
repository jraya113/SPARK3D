#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <TopoDS_Shape.hxx>

namespace spark3d::kernel {

/// Gives modules that already link Open CASCADE direct access to the shape behind an opaque
/// kernel::Shape, so they do not have to write it to BREP text and read it back.
/// Returns a null TopoDS_Shape when `shape` is null. The result shares its topology with the
/// document: copy it before running anything that writes to it, such as meshing.
[[nodiscard]] const TopoDS_Shape& OcctShape(const Shape& shape) noexcept;

/// The way back: a kernel::Shape that shares its topology with `shape`.
[[nodiscard]] Shape ShapeFromOcct(const TopoDS_Shape& shape);

} // namespace spark3d::kernel
