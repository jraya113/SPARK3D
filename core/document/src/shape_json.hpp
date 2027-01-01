#pragma once

#include "spark3d/document/layup.hpp"
#include "spark3d/freeform/cage.hpp"
#include "spark3d/generators/harness_plan.hpp"

#include <nlohmann/json.hpp>

namespace spark3d::document {

/// How a document keeps forms, harnesses and layers of fibers. The functions that read throw when something is damaged.
[[nodiscard]] nlohmann::json ToJson(const freeform::Cage& cage);
[[nodiscard]] freeform::Cage CageFrom(const nlohmann::json& j);
[[nodiscard]] nlohmann::json ToJson(const generators::HarnessPlan& plan);
[[nodiscard]] generators::HarnessPlan HarnessFrom(const nlohmann::json& j);
[[nodiscard]] nlohmann::json ToJson(const Layup& layup);
[[nodiscard]] Layup LayupFrom(const nlohmann::json& j);

} // namespace spark3d::document
