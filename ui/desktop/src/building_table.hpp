#pragma once

#include "parameter_dialog.hpp"

#include <QStringList>
#include <QTreeWidget>

namespace spark3d::ui::desktop {

/// A table that fills a panel
inline QTreeWidget* AddTable(ParameterDialog& panel, const char* name, const QStringList& columns) {
    auto* table = new QTreeWidget(&panel);
    table->setObjectName(QString::fromLatin1(name));
    table->setHeaderLabels(columns);
    table->setRootIsDecorated(false);
    table->setMinimumSize(columns.size() > 2 ? 560 : 420, 260);
    panel.AddWidget(table);
    panel.FitWidth();
    return table;
}

inline void FitColumns(QTreeWidget* table) {
    for (int i = 0; i + 1 < table->columnCount(); ++i) {
        table->resizeColumnToContents(i);
    }
}

} // namespace spark3d::ui::desktop
