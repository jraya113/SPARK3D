#pragma once

#include "spark3d/document/command_session.hpp"

namespace spark3d::document {

/// What a document would gain by taking over a changed copy of itself: the new, changed and removed bodies.
[[nodiscard]] FeaturePreview PreviewOfChanges(const ICommandSession& before, const ICommandSession& after);

} // namespace spark3d::document
