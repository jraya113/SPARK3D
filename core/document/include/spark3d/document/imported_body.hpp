#pragma once

#include "spark3d/document/document_state.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <string>
#include <vector>

namespace spark3d::document {

/// A feature that holds a shape from a file of another program. `name` may be empty.
[[nodiscard]] kernel::Result<FeatureNode> MakeImportedBody(const std::string& name, const kernel::Shape& shape);

/// A new document that holds these features, each of which makes one body.
[[nodiscard]] DocumentState DocumentOf(std::vector<FeatureNode> features);

} // namespace spark3d::document
