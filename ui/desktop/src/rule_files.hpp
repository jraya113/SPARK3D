#pragma once

#include "spark3d/mbd/annotation_rules.hpp"

#include <QString>

#include <optional>

class QWidget;

// Rules of annotations in files, to hand them on or to work on them in Excel.
namespace spark3d::ui::desktop {

/// Asks for a file and reads the rules in it. Nothing when the user cancels, or with a `problem`.
[[nodiscard]] std::optional<mbd::RuleSet> OpenRuleFile(QWidget* parent, QString& problem);
/// Asks where to save the rules. Returns whether it was done. Otherwise the user has cancelled, or there is a `problem`.
bool SaveRuleFile(QWidget* parent, const mbd::RuleSet& rules, QString& problem);

} // namespace spark3d::ui::desktop
