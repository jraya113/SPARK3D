#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace spark3d::document {

[[nodiscard]] std::string ToLower(std::string text);

/// The number in twelve digits, without the noise of a conversion such as 76.19999999999999.
[[nodiscard]] std::string NumberText(double value);

/// The number that the whole text is, always with a point. Nothing for a formula.
[[nodiscard]] std::optional<double> ParseNumber(std::string_view text);

} // namespace spark3d::document
