#pragma once

#include "spark3d/document/presentation_step.hpp"

#include <nlohmann/json.hpp>

#include <initializer_list>
#include <string_view>

namespace spark3d::document {

/// The values of an object that are not among the known ones
[[nodiscard]] OtherValues OthersIn(const nlohmann::json& object, std::initializer_list<std::string_view> known);
/// An object with these values, to put the known ones into
[[nodiscard]] nlohmann::json FromOthers(const OtherValues& others);

[[nodiscard]] nlohmann::json StepToJson(const PresentationStep& step);
/// Throws when a value is missing that must be there, or is of another type.
[[nodiscard]] PresentationStep StepFromJson(const nlohmann::json& step);

} // namespace spark3d::document
