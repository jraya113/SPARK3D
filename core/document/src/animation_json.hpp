#pragma once

#include "spark3d/document/animation.hpp"

#include <nlohmann/json.hpp>

namespace spark3d::document {

/// The way documents and presentations keep an animation: an array with one object for each action.
[[nodiscard]] nlohmann::json AnimationToJson(const Animation& animation);
/// Leaves out actions of a kind that this version does not know.
[[nodiscard]] Animation AnimationFromJson(const nlohmann::json& actions);

} // namespace spark3d::document
