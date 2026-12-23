#pragma once

#include "spark3d/document/parameter_table.hpp"
#include "spark3d/document/sketch_data.hpp"

#include <vector>

namespace spark3d::document {

/// The name that stands for the running value in the formulas of a curve.
[[nodiscard]] const char* VariableOf(const CurveEquation& equation);

/// Places along the curve, as many as a spline through them needs to follow it closely.
[[nodiscard]] kernel::Result<std::vector<kernel::Vec2>> PlacesOf(const CurveEquation& equation, const ParameterTable& parameters);

} // namespace spark3d::document
