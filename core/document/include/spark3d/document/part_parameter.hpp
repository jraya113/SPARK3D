#pragma once

#include "spark3d/document/length_unit.hpp"

#include <string>
#include <vector>

namespace spark3d::document {

class ICommandSession;

/// A parameter or a size of a part, as an assembly sees it.
struct PartParameter {
    std::string name; // In formulas, such as "width" or "Extrude1_Distance"
    std::string featureId{}; // Empty for a parameter of the user
    std::string parameter{}; // As in FormulaLink, or the name of the user's parameter
    std::string expression{}; // With the names of the part. Never empty
    double value = 0.0;
    ValueKind kind = ValueKind::Length;
    bool isTaken = false; // From another file, so it cannot be changed here
};

/// The parameters of the user first, then the sizes that do not just repeat one of them. Every name is there once.
[[nodiscard]] std::vector<PartParameter> ParametersOfPart(const ICommandSession& part);

/// Words that a formula can use as a name: "3 mm / a-b" becomes "mm_a_b" with letters, digits and "_" only.
[[nodiscard]] std::string NameForFormula(const std::string& text);

/// The names in a formula, without functions, in small letters.
[[nodiscard]] std::vector<std::string> NamesInFormula(std::string_view formula);

} // namespace spark3d::document
