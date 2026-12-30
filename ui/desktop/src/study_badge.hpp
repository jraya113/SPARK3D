#pragma once

#include "spark3d/simulation/readiness.hpp"

#include <QIcon>

class QTreeWidgetItem;

namespace spark3d::ui::desktop {

/// The small sign on the icon of a study, a support or a load. Each one has a shape of its own, so
/// that it can be told apart without its color.
enum class StudyBadge { None, Check, Question, Cross, BoltReady, BoltRunning, BoltFailed };

[[nodiscard]] StudyBadge BadgeOf(simulation::StudyStatus status);
[[nodiscard]] StudyBadge BadgeOf(simulation::ItemStatus status);
/// The icon with the sign in its lower right corner.
[[nodiscard]] QIcon WithBadge(const QIcon& icon, StudyBadge badge);
/// What the status means, for the user.
[[nodiscard]] QString TextOf(const simulation::Readiness& readiness);
/// Draws a row as one that the calculation leaves out.
void MarkSuppressed(QTreeWidgetItem& row);

} // namespace spark3d::ui::desktop
