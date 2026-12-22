#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/sketch/sketch_editor.hpp"

#include <string>

namespace spark3d::services::automation {

/// Draws a shape, given as JSON like the shapes of ModelApi, into a sketch that is being edited.
/// It is one undo step, and lines join the ends that are already there. Returns what is wrong, or
/// an empty text.
[[nodiscard]] std::string DrawInSketch(sketch::SketchEditor& editor, const kernel::Plane3& plane, const document::ICommandSession& session, const std::string& shape);

/// The outermost flat face of a body on one side: top, bottom, front, back, left or right.
[[nodiscard]] kernel::Result<std::string> FaceOnSide(const document::ICommandSession& session, const std::string& body, const std::string& side);

} // namespace spark3d::services::automation
