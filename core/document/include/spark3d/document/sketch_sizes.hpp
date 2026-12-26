#pragma once

#include "spark3d/document/parameter_table.hpp"
#include "spark3d/document/sketch_data.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <string>
#include <string_view>

namespace spark3d::document {

/// The name that formulas in the same sketch use for a dimension, such as "d12". It never changes. A
/// parameter of the document with the same name comes first.
[[nodiscard]] std::string SizeName(const SketchConstraint& dimension);

/// Whether a formula of the sketch uses another dimension of it.
[[nodiscard]] bool HasLinkedSizes(const SketchData& sketch);

/// The value of a formula that may use the parameters and the dimensions of the sketch.
[[nodiscard]] kernel::Result<double> EvaluateInSketch(const SketchData& sketch, const ParameterTable& parameters, std::string_view formula);

/// Computes every dimension that has a formula, each one after those it uses. Returns what is wrong, or
/// nothing. The geometry stays where it is.
[[nodiscard]] std::string UpdateSizes(SketchData& sketch, const ParameterTable& parameters, bool& changed);

/// Formulas that use a dimension of `before` which is gone get its last size instead.
void ReplaceMissingSizes(SketchData& sketch, const SketchData& before);

} // namespace spark3d::document
