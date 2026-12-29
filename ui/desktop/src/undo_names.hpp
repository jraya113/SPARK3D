#pragma once

#include "spark3d/document/document_types.hpp"

#include <QString>

#include <vector>

namespace spark3d::ui::desktop {

/// What Undo or Redo did when it was one edit of a sketch, such as "Undid: dimension added in Sketch1."
/// Empty for everything else.
[[nodiscard]] QString SketchStepText(const std::vector<document::FeatureNode>& before, const std::vector<document::FeatureNode>& after,
                                     bool redo);

} // namespace spark3d::ui::desktop
