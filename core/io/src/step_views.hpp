#pragma once

#include "step_text.hpp"
#include "step_tolerance_details.hpp"

#include "spark3d/io/step_annotation.hpp"

#include <map>
#include <vector>

namespace spark3d::io {

/// Adds views to a file that has pictures of annotations. Without any, there is nothing that a view could belong to.
void AddViews(StepFileText& file, const std::vector<StepView>& views, const std::vector<WrittenAnnotation>& written);

/// The views of a file. Their annotations are the numbers of the pictures.
[[nodiscard]] std::vector<StepView> ReadViews(const StepFileText& file);

} // namespace spark3d::io
