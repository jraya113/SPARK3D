#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/drawing/model_annotations.hpp"

#include <vector>

namespace spark3d::mbd {

/// The sizes of the sketches that show theirs on the model, see document::BrowserNotes. They are only
/// there to look at, so their IDs are negative.
[[nodiscard]] std::vector<drawing::ModelAnnotation> SketchSizes(const document::ICommandSession& session);

} // namespace spark3d::mbd
