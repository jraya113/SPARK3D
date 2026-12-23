#pragma once

#include "spark3d/simulation/results.hpp"

#include <optional>
#include <string>
#include <vector>

namespace spark3d::simulation {

/// One number of several results.
struct ComparedValue {
    std::string title;
    std::string unit; // In UTF-8
    std::vector<std::optional<double>> values; // One for each result. Empty where the study does not have it
};

/// The masses, the highest stress and movement, the lowest safety factor and so on. A number that
/// none of the results has is left out.
[[nodiscard]] std::vector<ComparedValue> Compare(const std::vector<const StudyResult*>& results);
/// By how much the second value is larger than the first one, in percent. Empty when that says nothing.
[[nodiscard]] std::optional<double> ChangeInPercent(const ComparedValue& value);

} // namespace spark3d::simulation
