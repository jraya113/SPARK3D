#pragma once

#include "spark3d/mbd/annotation_rules.hpp"

#include <QString>

#include <vector>

// The rules of annotations that this computer remembers.
namespace spark3d::ui::desktop {

/// Those of the program first, then those of the company, then the user's own by name.
[[nodiscard]] std::vector<mbd::RuleSet> KnownRules();
[[nodiscard]] bool AreBuiltIn(const std::string& name);
/// Keeps the rules in place of those with the same name.
void RememberRules(const mbd::RuleSet& rules);
void ForgetRules(const std::string& name);

/// Those that the vault shares, as they were at the last connection, and its name
[[nodiscard]] std::vector<mbd::RuleSet> CompanyRules();
[[nodiscard]] QString CompanyVault();
/// Keeps the texts of the vault in place of those before. Own rules with the name of one of them get another name, and go
/// when they are the same.
void KeepCompanyRules(const QString& vault, const std::vector<std::string>& texts);

/// What to tell about the rules that have written the annotations: they are not here, or say something else now. Empty for none
[[nodiscard]] QString NewsOfRules(const mbd::AnnotationSet& set);

/// A name that is not among those, made from this one.
[[nodiscard]] std::string FreeName(const std::string& name, const std::vector<mbd::RuleSet>& taken);

/// The ones that were used last, for the next document
[[nodiscard]] QString LastRules();
void SetLastRules(const std::string& name);

} // namespace spark3d::ui::desktop
