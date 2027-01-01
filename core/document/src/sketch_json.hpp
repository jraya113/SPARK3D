#pragma once

#include "spark3d/document/sketch_data.hpp"
#include "spark3d/document/space_sketch.hpp"

#include <nlohmann/json.hpp>

namespace spark3d::document {

/// How a document keeps its sketches. The functions that read throw when something is damaged.
[[nodiscard]] nlohmann::json ToJson(const SketchData& sketch);
[[nodiscard]] SketchData SketchFrom(const nlohmann::json& j);
[[nodiscard]] nlohmann::json ToJson(const SpaceSketch& sketch);
[[nodiscard]] SpaceSketch SpaceSketchFrom(const nlohmann::json& j);

} // namespace spark3d::document
