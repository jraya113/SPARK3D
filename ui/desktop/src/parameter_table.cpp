#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <string>

namespace spark3d::ui::desktop {

namespace {

enum Column { kName, kFormula, kValue };

} // namespace

// Every change goes to the document at once, as an undo step of its own.
void DesktopWorkspace::OnShowParameterTable() {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Parameters"));
    dialog.setObjectName(QStringLiteral("parameterDialog"));
    dialog.resize(560, 380);
    auto* layout = new QVBoxLayout(&dialog);
    auto* hint = new QLabel(tr("Type a name in any number field, on its own or in a formula such as width / 2 + 5."), &dialog);
    hint->setWordWrap(true);
    layout->addWidget(hint);

    auto* table = new QTableWidget(0, 3, &dialog);
    table->setObjectName(QStringLiteral("parameterTable"));
    table->setHorizontalHeaderLabels({tr("Name"), tr("Formula"), tr("Value")});
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->verticalHeader()->hide();
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    layout->addWidget(table);

    auto* problem = new QLabel(&dialog);
    problem->setObjectName(QStringLiteral("parameterProblem"));
    problem->setProperty("missing", true);
    problem->setWordWrap(true);
    layout->addWidget(problem);

    auto* buttons = new QHBoxLayout;
    auto* add = new QPushButton(tr("Add"), &dialog);
    add->setObjectName(QStringLiteral("addParameter"));
    auto* remove = new QPushButton(tr("Delete"), &dialog);
    remove->setObjectName(QStringLiteral("deleteParameter"));
    auto* close = new QPushButton(tr("Close"), &dialog);
    close->setObjectName(QStringLiteral("closeParameters"));
    for (auto* button : {add, remove, close}) {
        button->setAutoDefault(false); // Enter ends the typing in a cell, not the dialog.
    }
    buttons->addWidget(add);
    buttons->addWidget(remove);
    buttons->addStretch();
    buttons->addWidget(close);
    layout->addLayout(buttons);

    const auto fill = [&]() {
        const QSignalBlocker quiet(table);
        const auto parameters = session_.ListGlobalParameters();
        table->setRowCount(static_cast<int>(parameters.size()));
        for (int row = 0; row < table->rowCount(); ++row) {
            const auto& p = parameters[static_cast<std::size_t>(row)];
            auto* name = new QTableWidgetItem(QString::fromStdString(p.name));
            name->setData(Qt::UserRole, name->text());
            auto* value = new QTableWidgetItem(QString::number(p.value, 'g', 8));
            value->setFlags(value->flags() & ~Qt::ItemIsEditable);
            table->setItem(row, kName, name);
            table->setItem(row, kFormula, new QTableWidgetItem(QString::fromStdString(p.expression)));
            table->setItem(row, kValue, value);
        }
    };
    const auto changed = [&](const document::CommandResult& result) {
        problem->setText(result.ok ? QString() : QString::fromStdString(result.error));
        if (result.ok) {
            emit DocumentMutated();
        }
        fill(); // Also takes back what was refused
    };

    connect(table, &QTableWidget::itemChanged, &dialog, [&](QTableWidgetItem* item) {
        const std::string name = table->item(item->row(), kName)->data(Qt::UserRole).toString().toStdString();
        const std::string typed = item->text().trimmed().toStdString();
        // The table must not be filled again while it still handles this item.
        QMetaObject::invokeMethod(&dialog, [&changed, this, name, typed, column = item->column()]() {
            changed(column == kName ? session_.RenameGlobalParameter(name, typed)
                                    : session_.SetGlobalParameter(name, typed));
        }, Qt::QueuedConnection);
    });
    connect(add, &QPushButton::clicked, &dialog, [&]() {
        const auto parameters = session_.ListGlobalParameters();
        std::string name;
        for (int number = 1; name.empty(); ++number) {
            const std::string candidate = "p" + std::to_string(number);
            if (std::none_of(parameters.begin(), parameters.end(), [&](const auto& p) { return p.name == candidate; })) {
                name = candidate;
            }
        }
        changed(session_.SetGlobalParameter(name, "10"));
        for (int row = 0; row < table->rowCount(); ++row) {
            if (table->item(row, kName)->text().toStdString() == name) {
                table->setCurrentCell(row, kName);
                table->editItem(table->item(row, kName));
            }
        }
    });
    connect(remove, &QPushButton::clicked, &dialog, [&]() {
        if (const int row = table->currentRow(); row >= 0) {
            changed(session_.RemoveGlobalParameter(table->item(row, kName)->text().toStdString()));
        }
    });
    connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
    fill();
    dialog.exec();
}

} // namespace spark3d::ui::desktop
