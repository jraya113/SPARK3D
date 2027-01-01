#pragma once

#include "spark3d/document/document_types.hpp"

#include <nlohmann/json.hpp>

namespace spark3d::document {

/// How a document keeps one feature. Reading throws when something is damaged.
[[nodiscard]] nlohmann::json ToJson(const FeatureNode& f);
[[nodiscard]] FeatureNode FeatureFrom(const nlohmann::json& j);

} // namespace spark3d::document
