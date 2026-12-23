#pragma once

#include "spark3d/document/sketch_data.hpp"
#include "spark3d/sketch/sketch_solver.hpp"

#include <vector>

namespace spark3d::sketch {

/// Solves the constraints and moves the points and radii of `sketch` to the solution. Leaves the
/// sketch unchanged when there is none. The solver keeps `dragged` points in place if it can.
SolveResult SolveSketch(document::SketchData& sketch, const std::vector<int>& dragged = {});

/// The angle in degrees that an Angle constraint measures between two lines.
double MeasuredAngle(const document::SketchData& sketch, int lineA, int lineB, bool flipped);

/// The present size of what a dimension measures.
double MeasuredSize(const document::SketchData& sketch, const document::SketchConstraint& dimension);

} // namespace spark3d::sketch
