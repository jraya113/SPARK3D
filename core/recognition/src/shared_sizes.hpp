#pragma once

#include "spark3d/document/document_session.hpp"
#include "spark3d/document/document_types.hpp"
#include "spark3d/document/parameter_table.hpp"

#include <string>
#include <vector>

namespace spark3d::recognition {

/// Sizes that say the same thing get one parameter: where round shapes lie on one axis, such as a post and the hole in it, and
/// how far a centered pattern reaches. Writes the formulas into `features` and returns the parameters that they use.
/// `session` holds the same features. The parameters get none of the names in `taken`.
[[nodiscard]] std::vector<document::ParameterInput> ShareSizes(std::vector<document::FeatureNode>& features,
                                                               const document::DocumentSession& session,
                                                               const std::vector<std::string>& taken);

} // namespace spark3d::recognition
