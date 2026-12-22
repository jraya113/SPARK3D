#pragma once

#include "spark3d/assembly/constraint_types.hpp"

namespace spark3d::assembly {

/// What a constraint can hold on to in a face: its plane, its axis or its center.
[[nodiscard]] kernel::Result<Datum> DatumOfFace(const kernel::Shape& shape, int faceIndex);
/// The same for an edge: its line, or the rim that it makes around a flat face.
[[nodiscard]] kernel::Result<Datum> DatumOfEdge(const kernel::Shape& shape, int edgeIndex);

} // namespace spark3d::assembly
