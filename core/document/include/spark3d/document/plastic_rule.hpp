#pragma once

#include "spark3d/document/parameter_table.hpp"

#include <optional>
#include <span>
#include <vector>

// The sizes that the features of a molded part share. They are ordinary parameters of the document, so
// that every feature that uses them follows a change.
namespace spark3d::document {

inline constexpr char kPlasticWall[] = "PlasticWall";
inline constexpr char kPlasticDraft[] = "PlasticDraft";   // In degrees
inline constexpr char kPlasticRadius[] = "PlasticRadius"; // Of inner corners
inline constexpr char kPlasticLeast[] = "PlasticWallLeast"; // The range that the plastic can be molded in
inline constexpr char kPlasticMost[] = "PlasticWallMost";
inline constexpr char kPlasticScrew[] = "PlasticScrewHole"; // As a part of the diameter of the screw

struct PlasticRule {
    double wall = 2.0;
    double draftDegrees = 1.0;
    double radius = 0.5;
    double leastWall = 1.143;
    double mostWall = 3.556;
    double screwHole = 0.8;
};

/// A common plastic, with walls that can be molded and the hole for a thread-forming screw.
struct Plastic {
    const char* name;
    double leastWall;
    double mostWall;
    double screwHole;
};
[[nodiscard]] std::span<const Plastic> Plastics();

/// The rule of a document, or nothing when it has none.
[[nodiscard]] std::optional<PlasticRule> FindPlasticRule(const std::vector<GlobalParameter>& parameters);
/// What to set for a rule. Only the values that differ from `now`, so that formulas behind the others stay.
[[nodiscard]] std::vector<ParameterInput> PlasticParameters(const PlasticRule& rule, const std::optional<PlasticRule>& now);

} // namespace spark3d::document
