#pragma once

#include "spark3d/mbd/annotation_rules.hpp"

#include <QString>

#include <vector>

// The rules of annotations that this computer remembers.
namespace spark3d::ui::desktop {

/// Those of the program first, then the user's own by name.
[[nodiscard]] std::vector<mbd::RuleSet> KnownRules();
[[nodiscard]] bool AreBuiltIn(const std::string& name);
/// Keeps the rules in place of those with the same name.
void RememberRules(const mbd::RuleSet& rules);
void ForgetRules(const std::string& name);

/// The ones that were used last, for the next document
[[nodiscard]] QString LastRules();
void SetLastRules(const std::string& name);

} // namespace spark3d::ui::desktop
