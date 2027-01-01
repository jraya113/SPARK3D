#pragma once

#include <TopoDS_Shape.hxx>

// Private to core/kernel: the narrow faces that a boolean leaves between two surfaces that nearly touch.
namespace spark3d::kernel::detail {

/// Closer than this, two surfaces that should be one leave slivers between them, and wider than any tolerance in a good body.
inline constexpr double kNearly = 1.0e-4;

/// True when a face is so narrow that it only fills the gap between two surfaces that nearly touch, as the end of a smooth
/// loft and the circle that it starts from.
[[nodiscard]] bool HasSlivers(const TopoDS_Shape& shape);

/// Whether the second run of a boolean, with `kNearly`, is the same body as the first without its slivers
[[nodiscard]] bool IsCleaner(const TopoDS_Shape& second, const TopoDS_Shape& first);

} // namespace spark3d::kernel::detail
