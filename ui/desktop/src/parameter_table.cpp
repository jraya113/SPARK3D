#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QDialog>
#include <QFileInfo>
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

    auto* sheet = new QHBoxLayout;
    auto* sheetName = new QLabel(&dialog);
    sheetName->setObjectName(QStringLiteral("sheetName"));
    sheet->addWidget(sheetName, 1);
    const auto addSheetButton = [&](const char* name, const QString& text) {
        auto* button = new QPushButton(text, &dialog);
        button->setObjectName(QString::fromLatin1(name));
        button->setAutoDefault(false);
        sheet->addWidget(button);
        return button;
    };
    auto* link = addSheetButton("linkSheet", tr("Link Spreadsheet..."));
    auto* update = addSheetButton("updateSheet", tr("Update"));
    auto* unlink = addSheetButton("unlinkSheet", tr("Unlink"));
    auto* save = addSheetButton("saveSheet", tr("Save as Spreadsheet..."));
    layout->addLayout(sheet);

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
        const bool isLinked = !sheetPath_.isEmpty();
        sheetName->setText(isLinked ? tr("From %1").arg(QFileInfo(sheetPath_).fileName()) : tr("No spreadsheet is linked."));
        update->setVisible(isLinked);
        unlink->setVisible(isLinked);
        link->setVisible(!isLinked);
        const auto parameters = session_.ListGlobalParameters();
        save->setEnabled(!parameters.empty());
        table->setRowCount(static_cast<int>(parameters.size()));
        std::map<std::string, QString> derived; // Parameters from another document, and its file
        for (const auto& f : session_.ListFeatures()) {
            for (const auto& [name, source] : f.derivedParameters) {
                derived[name] = QFileInfo(QString::fromStdString(f.componentFile)).fileName();
            }
        }
        for (int row = 0; row < table->rowCount(); ++row) {
            const auto& p = parameters[static_cast<std::size_t>(row)];
            auto* name = new QTableWidgetItem(QString::fromStdString(p.name));
            name->setData(Qt::UserRole, name->text());
            auto* value = new QTableWidgetItem(QString::number(p.value, 'g', 8));
            value->setFlags(value->flags() & ~Qt::ItemIsEditable);
            auto* formula = new QTableWidgetItem(QString::fromStdString(p.expression));
            if (sheetNames_.contains(name->text().toLower().toStdString())) {
                for (auto* item : {name, formula}) {
                    item->setFlags(item->flags() & ~Qt::ItemIsEditable);
                    item->setToolTip(tr("Change it in the spreadsheet"));
                }
            }
            if (const auto source = derived.find(p.name); source != derived.end()) {
                for (auto* item : {name, formula}) {
                    item->setFlags(item->flags() & ~Qt::ItemIsEditable);
                    item->setToolTip(tr("Comes from %1. Change it there").arg(source->second));
                }
            }
            table->setItem(row, kName, name);
            table->setItem(row, kFormula, formula);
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

    // These say what they did, or what is wrong, in the status bar behind this window as well.
    const auto useSheet = [&](auto run) {
        problem->clear();
        const auto shown = connect(this, &DesktopWorkspace::StatusMessage, &dialog, [&](const QString& text) { problem->setText(text); });
        run();
        disconnect(shown);
        fill();
    };
    connect(link, &QPushButton::clicked, &dialog, [&]() { useSheet([this]() { OnLinkSheet(); }); });
    connect(update, &QPushButton::clicked, &dialog, [&]() { useSheet([this]() { UpdateFromSheet(); }); });
    connect(unlink, &QPushButton::clicked, &dialog, [&]() { useSheet([this]() { OnUnlinkSheet(); }); });
    connect(save, &QPushButton::clicked, &dialog, [&]() { useSheet([this]() { OnSaveSheet(); }); });
    connect(this, &DesktopWorkspace::DocumentMutated, &dialog, fill); // The spreadsheet can change while this is open.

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
