#pragma once

#include "spark3d/mbd/annotation_rules.hpp"

#include <cstddef>
#include <string>
#include <vector>

// A set of rules as a table, to work on it in Excel.
namespace spark3d::mbd {

/// Such as "Holes for screws"
[[nodiscard]] std::string NameOf(RuleTarget target);
/// Such as "Flatness". What a rule writes can have another name for another target.
[[nodiscard]] std::string NameOf(RuleTarget target, RuleWrites writes);

/// The rows for document::WriteTable: what holds for all rules, and then one line for each rule.
[[nodiscard]] std::vector<std::vector<std::string>> RuleTable(const RuleSet& set);
/// The column of it that stays a text, because Excel would change its values.
inline constexpr std::size_t kRuleValueColumn = 4;
/// Reads such rows back, also after someone has changed them. Says in which row a mistake is.
[[nodiscard]] kernel::Result<RuleSet> RulesFromTable(const std::vector<std::vector<std::string>>& rows);

} // namespace spark3d::mbd
