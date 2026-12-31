#pragma once

#include <QList>
#include <QString>
#include <QStringList>

#include <set>

class QTreeWidget;
class QWidget;

namespace spark3d::ui::desktop {

/// The headings and the lines of the first level, as they are shown.
[[nodiscard]] QList<QStringList> RowsOf(const QTreeWidget& tree);
/// Asks for a place and writes the rows as an Excel or CSV file. The first row has the headings, and the columns `numbers`
/// become numbers. Returns what to tell the user, or nothing when they changed their mind.
[[nodiscard]] QString SaveTable(QWidget& parent, const QString& name, const QList<QStringList>& rows, const std::set<int>& numbers);

} // namespace spark3d::ui::desktop
