#pragma once

#include "spark3d/document/sketch_data.hpp"

#include <optional>

namespace spark3d::sketch {

/// Makes a sketch as large as its first dimension says, so that it keeps its shape instead of
/// stretching one line. `sketch` holds the dimension with the size that the user typed. The geometry
/// grows or shrinks around the origin, or around the one place where it is held.
///
/// Nothing when that does not apply: there are other dimensions, the dimension is an angle or driven,
/// it is that large already, or the geometry is held in more than one place.
[[nodiscard]] std::optional<document::SketchData> ScaledToFirstSize(const document::SketchData& sketch, int dimension);

} // namespace spark3d::sketch
