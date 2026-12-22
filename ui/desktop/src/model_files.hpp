#pragma once

#include "spark3d/document/document_state.hpp"

#include <QString>

#include <vector>

namespace spark3d::ui::desktop {

/// Filter of a file dialog for everything that can be opened. SPARK3D documents are optional.
[[nodiscard]] QString OpenFilter(bool withDocuments);

/// A new document that holds these features.
[[nodiscard]] document::DocumentState DocumentOf(std::vector<document::FeatureNode> features);

} // namespace spark3d::ui::desktop
