#pragma once

#include <QByteArray>

class QTreeWidget;

namespace spark3d::ui::desktop {

/// The rows as they are shown, without the levels, as the text of a CSV file.
[[nodiscard]] QByteArray AsCsv(const QTreeWidget& tree);

} // namespace spark3d::ui::desktop
