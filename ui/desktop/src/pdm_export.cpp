// Lists of the vault as files for a spreadsheet.
#include "pdm_export.hpp"

#include "file_dialogs.hpp"
#include "picked_file.hpp"
#include "spark3d/document/table_file.hpp"
#include "tree_csv.hpp"

#include <QObject>
#include <QTreeWidget>
#include <QWidget>

#include <string>
#include <vector>

namespace spark3d::ui::desktop {

QList<QStringList> RowsOf(const QTreeWidget& tree) {
    const auto row = [&tree](const QTreeWidgetItem& line) {
        QStringList cells;
        for (int column = 0; column < tree.columnCount(); ++column) {
            cells << line.text(column);
        }
        return cells;
    };
    QList<QStringList> rows{row(*tree.headerItem())};
    for (int i = 0; i < tree.topLevelItemCount(); ++i) {
        rows << row(*tree.topLevelItem(i));
    }
    return rows;
}

QString SaveTable(QWidget& parent, const QString& name, const QList<QStringList>& rows, const std::set<int>& numbers) {
    const QString csv = QObject::tr("CSV Files (*.csv)");
    const bool canExcel = document::CanWriteExcel();
    const QString file = files::SaveFileName(&parent, name, name + (canExcel ? QStringLiteral(".xlsx") : QStringLiteral(".csv")),
                                             canExcel ? QObject::tr("Excel Files (*.xlsx)") + QStringLiteral(";;") + csv : csv);
    if (file.isEmpty()) {
        return {};
    }
    kernel::Result<bool> written = kernel::Result<bool>::Success(true);
    if (ShownFile(file).endsWith(QLatin1String(".xlsx"), Qt::CaseInsensitive)) {
        std::vector<std::vector<std::string>> cells;
        for (const auto& row : rows) {
            auto& to = cells.emplace_back();
            for (const auto& text : row) {
                to.push_back(text.toStdString());
            }
        }
        std::set<std::size_t> texts;
        for (int column = 0; column < rows.front().size(); ++column) {
            if (!numbers.contains(column)) {
                texts.insert(static_cast<std::size_t>(column));
            }
        }
        written = WritePickedFile(file, [&](const std::filesystem::path& path) { return document::WriteTable(cells, path, "Spark Vault", texts); });
    } else {
        written = WritePickedText(file, AsCsv(rows));
    }
    return written ? QObject::tr("Exported %1").arg(ShownFile(file)) : QObject::tr("%1 was not written. %2").arg(ShownFile(file), QString::fromStdString(written.error));
}

} // namespace spark3d::ui::desktop
