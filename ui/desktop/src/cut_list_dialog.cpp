#include "spark3d/document/cut_list.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSaveFile>
#include <QTableWidget>
#include <QVBoxLayout>

namespace spark3d::ui::desktop {

void DesktopWorkspace::OnShowCutList() {
    const auto rows = document::CutListOf(session_);
    if (rows.empty()) {
        Refuse(tr("The cut list is for frames. Make one with the Frame command first."));
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Cut List"));
    dialog.setObjectName(QStringLiteral("cutListDialog"));
    dialog.resize(680, 360);
    auto* layout = new QVBoxLayout(&dialog);
    auto* table = new QTableWidget(static_cast<int>(rows.size()), 7, &dialog);
    table->setObjectName(QStringLiteral("cutListTable"));
    table->setHorizontalHeaderLabels({tr("Item"), tr("Quantity"), tr("Part"), tr("Length (mm)"), tr("End 1"), tr("End 2"),
                                      tr("Mass (kg, %1)").arg(activeMaterialName_)});
    table->verticalHeader()->hide();
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    double mass = 0.0;
    double length = 0.0;
    int item = 0;
    for (const auto& row : rows) {
        const auto count = static_cast<double>(row.bodyIds.size());
        const double each = row.volume * 1.0e-9 * activeMaterialDensityKgM3_;
        mass += count * each;
        length += count * row.length;
        const bool cut = row.length > 0.0 && !row.bent;
        const QString name = QString::fromStdString(row.name);
        const QStringList cells{QString::number(item + 1),
                                QString::number(row.bodyIds.size()),
                                row.bent ? tr("%1, bent").arg(name) : name,
                                row.length > 0.0 ? QString::number(row.length, 'f', 1) : QString(),
                                cut ? tr("%1°").arg(row.startAngle, 0, 'f', 1) : QString(),
                                cut ? tr("%1°").arg(row.endAngle, 0, 'f', 1) : QString(),
                                QString::number(count * each, 'f', 3)};
        for (int column = 0; column < cells.size(); ++column) {
            auto* cell = new QTableWidgetItem(cells[column]);
            if (column != 2) {
                cell->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            }
            table->setItem(item, column, cell);
        }
        ++item;
    }
    table->resizeColumnsToContents();
    table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    layout->addWidget(table);
    auto* total = new QLabel(
        tr("Total: %1 m of sections, %2 kg. The angle says how far an end is off a square cut.")
            .arg(length / 1000.0, 0, 'f', 2)
            .arg(mass, 0, 'f', 2),
        &dialog);
    total->setObjectName(QStringLiteral("cutListTotal"));
    total->setWordWrap(true);
    layout->addWidget(total);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    auto* save = buttons->addButton(tr("Save as CSV..."), QDialogButtonBox::ActionRole);
    save->setObjectName(QStringLiteral("saveCutList"));
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(save, &QPushButton::clicked, &dialog, [&]() {
        QString path = QFileDialog::getSaveFileName(&dialog, tr("Save Cut List"), QStringLiteral("cut-list.csv"),
                                                    tr("Table (*.csv)"));
        if (path.isEmpty()) {
            return;
        }
        QSaveFile file(path);
        const auto text = QByteArray::fromStdString(document::CutListCsv(rows, activeMaterialDensityKgM3_));
        if (!file.open(QIODevice::WriteOnly) || file.write(text) != text.size() || !file.commit()) {
            QMessageBox::warning(&dialog, tr("Save Cut List"), tr("The file could not be written: %1").arg(file.errorString()));
            return;
        }
        emit StatusMessage(tr("Saved the cut list."));
    });
    layout->addWidget(buttons);
    dialog.exec();
}

} // namespace spark3d::ui::desktop
