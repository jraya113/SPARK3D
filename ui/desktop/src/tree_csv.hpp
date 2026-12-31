#pragma once

#include <QByteArray>
#include <QList>
#include <QStringList>

class QTreeWidget;

namespace spark3d::ui::desktop {

/// The rows as they are shown, without the levels, as the text of a CSV file.
[[nodiscard]] QByteArray AsCsv(const QTreeWidget& tree);
/// The same for rows of cells.
[[nodiscard]] QByteArray AsCsv(const QList<QStringList>& rows);

} // namespace spark3d::ui::desktop
