#pragma once

#include "spark3d/simulation/fatigue.hpp"
#include "spark3d/simulation/results.hpp"

#include <optional>
#include <string>
#include <string_view>

// What the user reads about the strength of welds.
namespace spark3d::simulation {

/// Names for the user.
[[nodiscard]] const char* TitleOf(WeldCode code);

/// Whether parts that are welded hold together only at their welds in this kind of study.
[[nodiscard]] bool PartsAtWelds(StudyKind kind);
/// Whether the strength of welds is found in it.
[[nodiscard]] bool ChecksWelds(StudyKind kind);

/// The tensile strength in MPa from a name of the American Welding Society, such as "E7018" or "ER70S-6". Nothing for others.
[[nodiscard]] std::optional<double> FillerStrength(std::string_view name);

/// "64 % of its strength", or "" when that is not known.
[[nodiscard]] std::string UseText(const WeldForce& weld);

/// "Beside the weld, on Plate", "In the weld, from its root", or "Not known".
[[nodiscard]] std::string CrackPlaceText(const StudyResult& result, const WeldLife& life);
/// The name of a body of the study, or its ID.
[[nodiscard]] std::string NameOfPart(const StudyResult& result, const std::string& bodyId);

/// The weld that uses most of its strength. Null when none is known.
[[nodiscard]] const WeldForce* MostUsedWeld(const StudyResult& result);

} // namespace spark3d::simulation
