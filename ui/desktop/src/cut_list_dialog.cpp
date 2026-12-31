#include "picked_file.hpp"
#include "file_dialogs.hpp"
#include "stock_bars_dialog.hpp"
#include "spark3d/document/cut_list.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace spark3d::ui::desktop {

void DesktopWorkspace::OnShowCutList() {
    auto rows = document::CutListOf(session_);
    for (auto& bar : document::OtherBars(session_)) {
        rows.push_back(std::move(bar)); // After the others, whose numbers are also those in the drawings
    }
    for (auto& row : rows) {
        row.density = row.material.empty() ? activeMaterialDensityKgM3_ : MaterialNamed(row.material).density;
    }
    if (rows.empty()) {
        Refuse(tr("There is nothing to cut here. The list has frames, pipes, cables, and straight bars and tubes that are at least three times as long as wide."));
        return;
    }
    const bool isInch = Unit() == document::LengthUnit::Inch;
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Cut List"));
    dialog.setObjectName(QStringLiteral("cutListDialog"));
    dialog.resize(680, 360);
    auto* layout = new QVBoxLayout(&dialog);
    auto* table = new QTableWidget(static_cast<int>(rows.size()), 8, &dialog);
    table->setObjectName(QStringLiteral("cutListTable"));
    table->setHorizontalHeaderLabels({tr("Item"), tr("Quantity"), tr("Part"), tr("Length (%1)").arg(QLatin1String(document::SymbolOf(Unit()))), tr("End 1"), tr("End 2"),
                                      tr("Mass (kg)"), tr("Bends")});
    table->horizontalHeaderItem(7)->setToolTip(tr("For each bend: the straight length before it, how far to turn the tube, and "
                                                  "the angle. The last number is the straight length that is left."));
    table->verticalHeader()->hide();
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    double mass = 0.0;
    double length = 0.0;
    int item = 0;
    for (const auto& row : rows) {
        const auto count = static_cast<double>(row.quantity);
        const double each = row.volume * 1.0e-9 * row.density;
        mass += count * each;
        length += count * row.length;
        const QString name = QString::fromStdString(row.name);
        const QStringList cells{QString::number(item + 1),
                                QString::number(row.quantity),
                                (row.bent ? tr("%1, bent").arg(name) : name) + (row.material.empty() ? QString() : QStringLiteral(", ") + QString::fromStdString(row.material)),
                                row.length > 0.0 ? QString::number(row.length / document::MillimetersIn(Unit()), 'f', isInch ? 3 : 1) : QString(),
                                row.angles ? tr("%1°").arg(row.startAngle, 0, 'f', 1) : QString(),
                                row.angles ? tr("%1°").arg(row.endAngle, 0, 'f', 1) : QString(),
                                row.volume > 0.0 ? QString::number(count * each, 'f', 3) : QString(),
                                QString::fromStdString(row.bends)};
        for (int column = 0; column < cells.size(); ++column) {
            auto* cell = new QTableWidgetItem(cells[column]);
            if (column != 2 && column != 7) {
                cell->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            }
            table->setItem(item, column, cell);
        }
        ++item;
    }
    table->resizeColumnsToContents();
    table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    table->setColumnHidden(7, std::all_of(rows.begin(), rows.end(), [](const auto& row) { return row.bends.empty(); }));
    layout->addWidget(table);
    auto* total = new QLabel(
        tr("Total: %1 %3 to cut, %2 kg. The angle says how far an end is off a square cut.")
            .arg(isInch ? length / 304.8 : length / 1000.0, 0, 'f', 2)
            .arg(mass, 0, 'f', 2)
            .arg(isInch ? tr("ft") : tr("m")),
        &dialog);
    total->setObjectName(QStringLiteral("cutListTotal"));
    total->setWordWrap(true);
    layout->addWidget(total);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    auto* save = buttons->addButton(tr("Save as CSV..."), QDialogButtonBox::ActionRole);
    save->setObjectName(QStringLiteral("saveCutList"));
    auto* bars = buttons->addButton(tr("Stock Bars..."), QDialogButtonBox::ActionRole);
    bars->setObjectName(QStringLiteral("stockBars"));
    bars->setToolTip(tr("Says how many bars to buy and which pieces to cut from each"));
    bars->setEnabled(std::any_of(rows.begin(), rows.end(), [](const auto& row) { return row.fromBar; }));
    connect(bars, &QPushButton::clicked, &dialog, [&]() {
        StockBarsDialog plan(rows, Unit(), &dialog);
        connect(&plan, &StockBarsDialog::Saved, this, [this]() { emit StatusMessage(tr("Saved the stock bars.")); });
        plan.exec();
    });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(save, &QPushButton::clicked, &dialog, [&]() {
        QString path = files::SaveFileName(&dialog, tr("Save Cut List"), QStringLiteral("cut-list.csv"),
                                           tr("Table (*.csv)"));
        if (path.isEmpty()) {
            return;
        }
        const auto text = QByteArray::fromStdString(document::CutListCsv(rows, activeMaterialDensityKgM3_));
        if (const auto written = WritePickedText(path, text); !written) {
            QMessageBox::warning(&dialog, tr("Save Cut List"), tr("The file could not be written: %1").arg(QString::fromStdString(written.error)));
            return;
        }
        emit StatusMessage(tr("Saved the cut list."));
    });
    layout->addWidget(buttons);
    dialog.exec();
}

} // namespace spark3d::ui::desktop
