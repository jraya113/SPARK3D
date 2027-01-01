#pragma once

#include "spark3d/document/document_types.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace spark3d::services::automation {

/// What a kind of feature does
struct TypeText {
    document::FeatureType type;
    const char* text;
    const char* uses; // The fields beside its parameters, separated by spaces
};

using Names = std::vector<std::string>;

/// The names of the values that a parameter can have, or none when it is a number.
[[nodiscard]] Names ChoicesOf(document::FeatureType type, std::string_view parameter);
[[nodiscard]] bool IsSwitch(std::string_view parameter);
[[nodiscard]] const TypeText& TextOf(document::FeatureType type);
/// With commas between them
[[nodiscard]] std::string Joined(const Names& names);

} // namespace spark3d::services::automation
