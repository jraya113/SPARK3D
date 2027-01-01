#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "parameter_units.hpp"
#include "part_parameter_controller.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/document/parameter_notes.hpp"

#include <QComboBox>
#include <QDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace spark3d::ui::desktop {

namespace {

using document::ValueKind;

enum Column { kName, kFormula, kValue, kKey, kExport, kComment, kUnit };
enum ModelColumn { kSize, kModelName, kModelFormula, kModelValue };
enum Filter { kAll, kOnlyKey, kUsed, kUnused, kExported };

QTableWidget* MakeTable(QWidget* parent, const char* name, const QStringList& headings) {
    auto* table = new QTableWidget(0, static_cast<int>(headings.size()), parent);
    table->setObjectName(QString::fromLatin1(name));
    table->setHorizontalHeaderLabels(headings);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->verticalHeader()->hide();
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    return table;
}

QTableWidgetItem* Fixed(const QString& text) {
    auto* item = new QTableWidgetItem(text);
    item->setFlags(item->flags() & ~Qt::ItemIsEditable);
    return item;
}

QTableWidgetItem* CheckItem(bool on) {
    auto* item = new QTableWidgetItem;
    item->setFlags((item->flags() | Qt::ItemIsUserCheckable) & ~Qt::ItemIsEditable);
    item->setCheckState(on ? Qt::Checked : Qt::Unchecked);
    return item;
}

/// Lets the user say what a parameter is. Nothing in the model changes with it, only how the parameter is shown.
QComboBox* KindBox(QWidget* parent, const ParameterUnits& units, const std::string& parameter) {
    auto* box = new QComboBox(parent);
    box->setObjectName(QStringLiteral("unit.") + QString::fromStdString(parameter));
    box->addItem(units.Symbol(ValueKind::Length), static_cast<int>(ValueKind::Length));
    box->addItem(DesktopWorkspace::tr("deg"), static_cast<int>(ValueKind::Angle));
    box->addItem(DesktopWorkspace::tr("None"), static_cast<int>(ValueKind::Number));
    box->setCurrentIndex(box->findData(static_cast<int>(units.KindOf(parameter))));
    return box;
}

} // namespace

// Every change goes to the document at once, as an undo step of its own.
void DesktopWorkspace::OnShowParameterTable() {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Parameters"));
    dialog.setObjectName(QStringLiteral("parameterDialog"));
    dialog.resize(720, 480);
    auto* layout = new QVBoxLayout(&dialog);
    auto* hint = new QLabel(tr("Type a name in any number field, on its own or in a formula such as width / 2 + 5."), &dialog);
    hint->setWordWrap(true);
    layout->addWidget(hint);

    auto* finding = new QHBoxLayout;
    auto* search = new QLineEdit(&dialog);
    search->setObjectName(QStringLiteral("parameterSearch"));
    search->setPlaceholderText(tr("Search"));
    search->setClearButtonEnabled(true);
    finding->addWidget(search, 1);
    auto* filter = new QComboBox(&dialog);
    filter->setObjectName(QStringLiteral("parameterFilter"));
    filter->addItems({tr("All"), tr("Key"), tr("Used in a formula"), tr("Not used"), tr("Exported as property")});
    finding->addWidget(filter);
    layout->addLayout(finding);

    auto* pages = new QTabWidget(&dialog);
    pages->setObjectName(QStringLiteral("parameterPages"));
    auto* table = MakeTable(pages, "parameterTable", {tr("Name"), tr("Formula"), tr("Value"), tr("Key"), tr("Export"), tr("Comment"), tr("Unit")});
    for (const int column : {kValue, kKey, kExport, kUnit}) {
        table->horizontalHeader()->setSectionResizeMode(column, QHeaderView::ResizeToContents);
    }
    table->horizontalHeaderItem(kKey)->setToolTip(tr("Marks the ones that matter, for the filter"));
    table->horizontalHeaderItem(kExport)->setToolTip(tr("Makes it a property too, for title blocks and lists"));
    table->horizontalHeaderItem(kUnit)->setToolTip(tr("Tells whether the parameter is a length, an angle or a plain number. Its size stays the same"));
    table->horizontalHeader()->moveSection(kUnit, kKey); // Beside the value
    pages->addTab(table, tr("User Parameters"));
    auto* model = MakeTable(pages, "modelTable", {tr("Size"), tr("Name"), tr("Formula"), tr("Value")});
    model->horizontalHeader()->setSectionResizeMode(kModelValue, QHeaderView::ResizeToContents);
    model->horizontalHeaderItem(kModelName)->setToolTip(tr("Type a name to use the size in other formulas"));
    pages->addTab(model, tr("Model Parameters"));
    layout->addWidget(pages);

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
    auto* choices = new QPushButton(tr("List of Values..."), &dialog);
    choices->setObjectName(QStringLiteral("parameterChoices"));
    choices->setToolTip(tr("Lets the parameter have only the values of a list"));
    auto* goals = new QPushButton(tr("Find Sizes..."), &dialog);
    goals->setObjectName(QStringLiteral("findSizesButton"));
    goals->setToolTip(tr("Looks for the sizes that meet a goal, such as a weight"));
    auto* close = new QPushButton(tr("Close"), &dialog);
    close->setObjectName(QStringLiteral("closeParameters"));
    for (auto* button : {add, remove, choices, goals, close}) {
        button->setAutoDefault(false); // Enter ends the typing in a cell, not the dialog.
    }
    buttons->addWidget(add);
    buttons->addWidget(remove);
    buttons->addWidget(choices);
    buttons->addWidget(goals);
    buttons->addStretch();
    buttons->addWidget(close);
    layout->addLayout(buttons);

    std::vector<document::ModelValue> values;
    document::ParameterNotes notes;
    std::optional<ParameterUnits> units; // As the document is now
    const auto sift = [&]() {
        const QString wanted = search->text().trimmed();
        for (int row = 0; row < table->rowCount(); ++row) {
            const QString name = table->item(row, kName)->text();
            const auto note = notes[name.toStdString()];
            const int chosen = filter->currentIndex();
            const bool isUsed = (chosen == kUsed || chosen == kUnused) && !document::UsesOf(session_, name.toStdString()).empty();
            const bool fits = chosen == kAll || (chosen == kOnlyKey && note.isKey) || (chosen == kUsed && isUsed) ||
                              (chosen == kUnused && !isUsed) || (chosen == kExported && note.isExported);
            table->setRowHidden(row, !fits || !(name.contains(wanted, Qt::CaseInsensitive) ||
                                                table->item(row, kComment)->text().contains(wanted, Qt::CaseInsensitive)));
        }
        for (int row = 0; row < model->rowCount(); ++row) {
            const bool isLinked = !values[static_cast<std::size_t>(row)].formula.empty();
            const bool fits = filter->currentIndex() == kAll || (filter->currentIndex() == kUsed && isLinked) ||
                              (filter->currentIndex() == kUnused && !isLinked);
            model->setRowHidden(row, !fits || !(model->item(row, kSize)->text().contains(wanted, Qt::CaseInsensitive) ||
                                                model->item(row, kModelFormula)->text().contains(wanted, Qt::CaseInsensitive)));
        }
    };
    std::function<void(const document::CommandResult&)> changed;
    const auto later = [&](std::function<document::CommandResult()> run) {
        // The table must not be filled again while it still handles an item.
        QMetaObject::invokeMethod(&dialog, [&changed, run = std::move(run)]() { changed(run()); }, Qt::QueuedConnection);
    };
    const auto fill = [&]() {
        const QSignalBlocker quiet(table);
        const QSignalBlocker quietToo(model);
        notes = document::ReadParameterNotes(session_);
        values = document::ModelValues(session_);
        units.emplace(session_);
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
            const auto& note = notes[p.name];
            QStringList uses;
            for (const auto& use : document::UsesOf(session_, p.name)) {
                uses << QString::fromStdString(use);
            }
            name->setToolTip(uses.isEmpty() ? tr("Not used yet") : tr("Used by") + QLatin1Char('\n') + uses.join(QLatin1Char('\n')));
            const auto kind = units->KindOf(p.name);
            auto* formula = new QTableWidgetItem(units->Shown(p.expression, kind));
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
            table->setItem(row, kValue, Fixed(units->Number(p.value, kind)));
            table->setItem(row, kKey, CheckItem(note.isKey));
            table->setItem(row, kExport, CheckItem(note.isExported));
            table->setItem(row, kComment, new QTableWidgetItem(QString::fromStdString(note.comment)));
            auto* unit = KindBox(table, *units, p.name);
            connect(unit, &QComboBox::activated, &dialog, [&, unit, id = p.name](int) {
                later([this, id, chosen = static_cast<ValueKind>(unit->currentData().toInt())]() {
                    auto all = document::ReadParameterNotes(session_);
                    all[id].kind = chosen;
                    return document::StoreParameterNotes(session_, all);
                });
            });
            table->setCellWidget(row, kUnit, unit);
            table->removeCellWidget(row, kFormula);
            if (!note.choices.empty() && formula->flags().testFlag(Qt::ItemIsEditable)) {
                auto* list = new QComboBox(table);
                list->setObjectName(QStringLiteral("choices.") + name->text());
                for (const auto& choice : note.choices) {
                    list->addItem(units->Shown(choice, kind), QString::fromStdString(choice));
                }
                list->setCurrentIndex(list->findData(QString::fromStdString(p.expression)));
                list->setPlaceholderText(formula->text());
                connect(list, &QComboBox::activated, &dialog, [&, list, id = p.name](int) {
                    later([this, id, text = list->currentData().toString().toStdString()]() { return session_.SetGlobalParameter(id, text); });
                });
                table->setCellWidget(row, kFormula, list);
            }
        }
        model->setRowCount(static_cast<int>(values.size()));
        for (int row = 0; row < model->rowCount(); ++row) {
            const auto& value = values[static_cast<std::size_t>(row)];
            const bool isName = std::any_of(parameters.begin(), parameters.end(), [&](const auto& p) { return p.name == value.formula; });
            model->setItem(row, kSize, Fixed(QStringLiteral("%1: %2").arg(QString::fromStdString(value.featureName), tr(value.label.c_str()))));
            model->setItem(row, kModelName, isName ? Fixed(QString::fromStdString(value.formula)) : new QTableWidgetItem);
            model->setItem(row, kModelFormula, new QTableWidgetItem(value.formula.empty() ? units->Number(value.value, value.kind) : units->Shown(value.formula, value.kind)));
            model->setItem(row, kModelValue, Fixed(units->ValueText(value.value, value.kind)));
        }
        sift();
    };
    changed = [&](const document::CommandResult& result) {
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

    findChild<PartParameterController*>()->AddPage(*pages, *search, changed);

    connect(search, &QLineEdit::textChanged, &dialog, sift);
    connect(filter, &QComboBox::currentIndexChanged, &dialog, sift);
    connect(table, &QTableWidget::itemChanged, &dialog, [&](QTableWidgetItem* item) {
        const std::string name = table->item(item->row(), kName)->data(Qt::UserRole).toString().toStdString();
        const std::string typed = item->text().trimmed().toStdString();
        later([this, name, typed, column = item->column(), isOn = item->checkState() == Qt::Checked, kind = units->KindOf(name),
               formula = units->FormulaFor(item->text(), units->KindOf(name))]() {
            if (column == kName) {
                return session_.RenameGlobalParameter(name, typed);
            }
            if (column == kFormula) {
                return session_.SetGlobalParameter(name, formula);
            }
            auto all = document::ReadParameterNotes(session_);
            auto& note = all[name];
            switch (column) {
            case kKey: note.isKey = isOn; break;
            case kExport:
                note.isExported = isOn;
                note.kind = note.kind.value_or(kind); // A property has to know its unit.
                break;
            default: note.comment = typed; break;
            }
            return document::StoreParameterNotes(session_, all);
        });
    });
    connect(model, &QTableWidget::itemChanged, &dialog, [&](QTableWidgetItem* item) {
        const auto value = values[static_cast<std::size_t>(item->row())];
        if (item->column() == kModelName) {
            later([this, value, name = item->text().trimmed().toStdString()]() { return document::NameModelValue(session_, value, name); });
        } else {
            later([this, value, formula = units->FormulaFor(item->text(), value.kind)]() {
                return session_.ChangeParameters({{}, {}, {{value.featureId, value.parameter, formula}}});
            });
        }
    });
    connect(choices, &QPushButton::clicked, &dialog, [&]() {
        const int row = table->currentRow();
        if (row < 0) {
            problem->setText(tr("Select a parameter first."));
            return;
        }
        const std::string name = table->item(row, kName)->text().toStdString();
        QStringList lines;
        const auto kind = units->KindOf(name);
        for (const auto& choice : notes[name].choices) {
            lines << units->Shown(choice, kind);
        }
        bool isAccepted = false;
        const QString typed = QInputDialog::getMultiLineText(&dialog, tr("List of Values"), tr("One value or formula on each line. An empty list allows any value."),
                                                             lines.join(QLatin1Char('\n')), &isAccepted);
        if (!isAccepted) {
            return;
        }
        auto all = notes;
        all[name].choices.clear();
        for (const auto& line : typed.split(QLatin1Char('\n'))) {
            if (const auto formula = units->FormulaFor(line, kind, notes[name].choices); !formula.empty()) {
                if (const auto value = session_.EvaluateFormula(formula); !value) {
                    problem->setText(QString::fromStdString(value.error));
                    return;
                }
                all[name].choices.push_back(formula);
            }
        }
        changed(document::StoreParameterNotes(session_, all));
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
        pages->setCurrentWidget(table);
        filter->setCurrentIndex(kAll);
        search->clear();
        changed(session_.SetGlobalParameter(name, units->Unit() == document::LengthUnit::Inch ? "25.4" : "10"));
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
    connect(goals, &QPushButton::clicked, &dialog, [&]() {
        OnFindSizes();
        fill();
    });
    connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
    fill();
    dialog.exec();
}

} // namespace spark3d::ui::desktop
