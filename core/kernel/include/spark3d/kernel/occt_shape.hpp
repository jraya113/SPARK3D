#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <TopoDS_Shape.hxx>
#include <gp_Trsf.hxx>

namespace spark3d::kernel {

/// Gives modules that already link Open CASCADE direct access to the shape behind an opaque
/// kernel::Shape, so they do not have to write it to BREP text and read it back.
/// Returns a null TopoDS_Shape when `shape` is null. The result shares its topology with the
/// document: copy it before running anything that writes to it, such as meshing.
[[nodiscard]] const TopoDS_Shape& OcctShape(const Shape& shape) noexcept;

/// The other way round. The shape must not be changed afterwards.
[[nodiscard]] Shape FromOcctShape(const TopoDS_Shape& shape);

/// Where a shape comes from that PlaceCopy made.
struct CopyOrigin {
    Shape original; // Never a copy itself
    gp_Trsf place;
};

/// Null for a shape that is no such copy. Its faces and edges are in the same order as those of the original.
[[nodiscard]] const CopyOrigin* OriginOf(const Shape& shape) noexcept;

} // namespace spark3d::kernel
