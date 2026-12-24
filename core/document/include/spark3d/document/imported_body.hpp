#pragma once

#include "spark3d/document/document_state.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace spark3d::document {

/// The number in an ID such as "feat_12", or 0 for any other.
[[nodiscard]] int NumberOfFeature(std::string_view id);

/// A feature that holds a shape from a file of another program. `name` may be empty.
[[nodiscard]] kernel::Result<FeatureNode> MakeImportedBody(const std::string& name, const kernel::Shape& shape);

/// A new document that holds these features, each of which makes one body.
[[nodiscard]] DocumentState DocumentOf(std::vector<FeatureNode> features);

/// A new document that holds the steps of one or several bodies. The features keep their IDs.
[[nodiscard]] DocumentState DocumentWithSteps(std::vector<FeatureNode> features);

/// The bodies that these features make, in their order.
[[nodiscard]] std::vector<std::string> BodiesMadeBy(const std::vector<FeatureNode>& features);

} // namespace spark3d::document
