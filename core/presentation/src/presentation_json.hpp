#pragma once

#include "spark3d/presentation/presentation_engine.hpp"

#include <nlohmann/json.hpp>

namespace spark3d::presentation {

/// A work instruction as it is saved.
[[nodiscard]] nlohmann::json DocToJson(const PresentationDocument& doc);

} // namespace spark3d::presentation
