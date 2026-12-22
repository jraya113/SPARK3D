#pragma once

#include <span>
#include <string_view>

namespace spark3d::materials::data {

/// The lines of data/materials.csv, with the names of the columns first.
[[nodiscard]] std::span<const std::string_view> MaterialLines();
/// The lines of data/sources.csv, with the names of the columns first.
[[nodiscard]] std::span<const std::string_view> SourceLines();

} // namespace spark3d::materials::data
