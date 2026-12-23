#pragma once

#include "spark3d/document/sketch_data.hpp"

#include <vector>

namespace spark3d::sketch {

/// The relations that hold in the drawing without a constraint for them, around a point that is about to
/// move: ends that meet, level and upright lines, curves that touch, parallel and square lines, equal and
/// concentric circles. None follows from the others or from the constraints of the sketch.
[[nodiscard]] std::vector<document::SketchConstraint> FindRelations(const document::SketchData& sketch, int point);

} // namespace spark3d::sketch
