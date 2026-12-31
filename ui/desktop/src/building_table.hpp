#pragma once

#include "parameter_dialog.hpp"

#include <QHeaderView>
#include <QScrollBar>
#include <QStringList>
#include <QTreeWidget>

#include <algorithm>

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

/// Makes each column as wide as its texts, and the table as wide as its columns, so that no number is cut in the middle.
/// A long text in the last column stays cut at the edge.
inline void FitColumns(QTreeWidget* table) {
    constexpr int kMostText = 200;
    constexpr int kMostName = 260;
    constexpr int kWidest = 820;
    int all = 2 * table->frameWidth() + table->verticalScrollBar()->sizeHint().width();
    for (int i = 0; i < table->columnCount(); ++i) {
        const QAbstractItemView& view = *table;
        const int wanted = std::clamp(view.sizeHintForColumn(i), table->header()->sectionSizeHint(i), std::max(kMostName, table->header()->sectionSizeHint(i)));
        const bool isLast = i + 1 == table->columnCount();
        if (!isLast) {
            table->setColumnWidth(i, wanted);
        }
        all += isLast ? std::min(wanted, kMostText) : wanted;
    }
    if (const int width = std::min(all, kWidest); width > table->minimumWidth()) {
        table->setMinimumWidth(width);
        for (auto* above = table->parentWidget(); above; above = above->parentWidget()) {
            if (auto* panel = qobject_cast<ParameterDialog*>(above)) {
                panel->FitSoon();
                break;
            }
        }
    }
}

} // namespace spark3d::ui::desktop
