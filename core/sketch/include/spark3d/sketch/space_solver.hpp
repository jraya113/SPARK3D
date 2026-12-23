#pragma once

#include "spark3d/document/space_sketch.hpp"

#include <string>
#include <vector>

namespace spark3d::sketch {

/// Moves the points of a 3D sketch to where its constraints want them. Points that are fixed or lie on
/// an edge stay, and `dragged` ones stay if they can. For DocumentSession::SetSketchSolver. Returns
/// the reason when it fails, and then leaves the sketch as it was.
[[nodiscard]] std::string SolveSpaceConstraints(document::SpaceSketch& sketch, const std::vector<int>& dragged);
[[nodiscard]] std::string SolveSpaceConstraints(document::SpaceSketch& sketch);

/// What a length or an angle measures now.
[[nodiscard]] double MeasuredSize(const document::SpaceSketch& sketch, const document::SpaceConstraint& size);

} // namespace spark3d::sketch
