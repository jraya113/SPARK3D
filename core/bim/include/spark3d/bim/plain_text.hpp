#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace spark3d::bim {

// Numbers and file names as text, the same on every computer: with a point in numbers whatever its language is, and
// with every letter in file names.

/// Reads a number such as "-1.5E-3" at the start of a text. Gives back where it ends, or null when there is none.
/// std::from_chars cannot do this for the tablets, whose standard library lacks it for decimals.
[[nodiscard]] const char* ReadNumber(const char* from, const char* end, double& value);
/// The number that a text starts with, or `otherwise`.
[[nodiscard]] double NumberOr(std::string_view text, double otherwise);
[[nodiscard]] std::string NumberText(double value);

/// UTF-8. path::string() fails on Windows for letters that its code page lacks.
[[nodiscard]] std::string PathText(const std::filesystem::path& path);

} // namespace spark3d::bim
