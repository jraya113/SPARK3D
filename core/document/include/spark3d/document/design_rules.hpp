#pragma once

#include "spark3d/document/parameter_table.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <map>
#include <string>
#include <string_view>
#include <vector>

// Rules that the user writes, which keep the parameters and features of a part in line with each
// other. Zero Qt dependencies.
namespace spark3d::document {

struct FeatureNode;

/// A short program in the language of the formulas, with := to assign a parameter:
///
///     if (width > 100) { holes := 4; } else { holes := 2; }
///     include('Rib1', width > 100);
///     if (depth < 5) refuse('The depth must be at least 5 mm, not ', depth);
///     note('The part has ', holes, ' holes');
struct DesignRule {
    std::string name;
    std::string text;
    bool enabled = true;

    bool operator==(const DesignRule&) const = default;
};

/// What a rule wants.
struct RuleOutcome {
    std::vector<ParameterInput> parameters; // Only those that get another value
    std::map<std::string, bool> included;   // By feature ID
    std::vector<std::string> notes;
};

/// Runs a rule without changing anything. Fails, with the rule and the line, when the rule has a
/// mistake, runs too long or refuses the values.
[[nodiscard]] kernel::Result<RuleOutcome> RunRule(
    const DesignRule& rule, const ParameterTable& parameters, const std::vector<FeatureNode>& features);

/// The rule text with every 'from' in quotation marks replaced, for a feature that gets another name.
[[nodiscard]] std::string RenameInQuotes(std::string_view text, std::string_view from, std::string_view to);

} // namespace spark3d::document
