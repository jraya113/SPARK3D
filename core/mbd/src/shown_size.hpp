#pragma once

#include "spark3d/mbd/annotations.hpp"

// Private to core/mbd: a size as it is drawn on the model.
namespace spark3d::mbd {

/// Without its tolerance and its value
[[nodiscard]] drawing::ModelAnnotation SizeToDraw(const Annotation& annotation, const Size& size, const PartFeatures& part);

} // namespace spark3d::mbd
