#pragma once

#include <string>
#include <vector>

/// Pieces of the text of an IFC file
namespace spark3d::bim {

/// A number with a point, as STEP wants it
[[nodiscard]] std::string StepReal(double value);
[[nodiscard]] std::string Ref(int id);
[[nodiscard]] std::string Refs(const std::vector<int>& ids);
[[nodiscard]] std::string OptionalText(const std::string& text);
/// Today's date and time in UTC, as in 2026-01-31T12:00:00
[[nodiscard]] std::string Now();

} // namespace spark3d::bim
