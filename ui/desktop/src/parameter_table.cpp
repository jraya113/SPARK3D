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

/// The window with the parameters and sizes of a part
class ParameterTable {
public:
    explicit ParameterTable(DesktopWorkspace& workspace) : workspace_(workspace) {}

    void Run();

private:
    void BuildTables();
    /// The linked spreadsheet, and what is wrong
    void BuildSheetRow();
    void BuildButtons();
    void Sift();
    void Later(std::function<document::CommandResult()> run);
    void Fill();
    void FillParameters(const std::vector<document::GlobalParameter>& parameters, std::map<std::string, QString>& derived);
    void Changed(const document::CommandResult& result);
    void ConnectSheet();
    void ConnectEditing();
    void OnTableChanged(QTableWidgetItem* item);
    void OnModelChanged(QTableWidgetItem* item);
    void OnChoices();
    void OnAdd();

    DesktopWorkspace& workspace_;
    QDialog dialog_{&workspace_};
    QVBoxLayout* layout_ = nullptr;
    QLineEdit* search_ = nullptr;
    QComboBox* filter_ = nullptr;
    QTabWidget* pages_ = nullptr;
    QTableWidget* table_ = nullptr;
    QTableWidget* model_ = nullptr;
    QLabel* sheetName_ = nullptr;
    QPushButton* linkButton_ = nullptr;
    QPushButton* updateButton_ = nullptr;
    QPushButton* unlinkButton_ = nullptr;
    QPushButton* saveButton_ = nullptr;
    QLabel* problem_ = nullptr;
    QPushButton* addButton_ = nullptr;
    QPushButton* removeButton_ = nullptr;
    QPushButton* choices_ = nullptr;
    QPushButton* goals_ = nullptr;
    QPushButton* closeButton_ = nullptr;
    std::vector<document::ModelValue> values_;
    document::ParameterNotes notes_;
    std::optional<ParameterUnits> units_; // As the document is now
};

void ParameterTable::Run() {
    dialog_.setWindowTitle(DesktopWorkspace::tr("Parameters"));
    dialog_.setObjectName(QStringLiteral("parameterDialog"));
    dialog_.resize(720, 480);
    layout_ = new QVBoxLayout(&dialog_);
    auto* hint = new QLabel(DesktopWorkspace::tr("Type a name in any number field, on its own or in a formula such as width / 2 + 5."), &dialog_);
    hint->setWordWrap(true);
    layout_->addWidget(hint);

    BuildTables();

    BuildSheetRow();

    BuildButtons();

    // These say what they did, or what is wrong, in the status bar behind this window as well.
    ConnectSheet();

    workspace_.findChild<PartParameterController*>()->AddPage(*pages_, *search_, [this](const document::CommandResult& result) { Changed(result); });

    ConnectEditing();
    QObject::connect(closeButton_, &QPushButton::clicked, &dialog_, &QDialog::accept);
    Fill();
    dialog_.exec();
}

void ParameterTable::BuildTables() {
    auto* finding = new QHBoxLayout;
    search_ = new QLineEdit(&dialog_);
    search_->setObjectName(QStringLiteral("parameterSearch"));
    search_->setPlaceholderText(DesktopWorkspace::tr("Search"));
    search_->setClearButtonEnabled(true);
    finding->addWidget(search_, 1);
    filter_ = new QComboBox(&dialog_);
    filter_->setObjectName(QStringLiteral("parameterFilter"));
    filter_->addItems({DesktopWorkspace::tr("All"), DesktopWorkspace::tr("Key"), DesktopWorkspace::tr("Used in a formula"),
                       DesktopWorkspace::tr("Not used"), DesktopWorkspace::tr("Exported as property")});
    finding->addWidget(filter_);
    layout_->addLayout(finding);

    pages_ = new QTabWidget(&dialog_);
    pages_->setObjectName(QStringLiteral("parameterPages"));
    table_ = MakeTable(pages_, "parameterTable",
                       {DesktopWorkspace::tr("Name"), DesktopWorkspace::tr("Formula"), DesktopWorkspace::tr("Value"),
                        DesktopWorkspace::tr("Key"), DesktopWorkspace::tr("Export"), DesktopWorkspace::tr("Comment"),
                        DesktopWorkspace::tr("Unit")});
    for (const int column : {kValue, kKey, kExport, kUnit}) {
        table_->horizontalHeader()->setSectionResizeMode(column, QHeaderView::ResizeToContents);
    }
    table_->horizontalHeaderItem(kKey)->setToolTip(DesktopWorkspace::tr("Marks the ones that matter, for the filter"));
    table_->horizontalHeaderItem(kExport)->setToolTip(DesktopWorkspace::tr("Makes it a property too, for title blocks and lists"));
    table_->horizontalHeaderItem(kUnit)->setToolTip(
        DesktopWorkspace::tr("Tells whether the parameter is a length, an angle or a plain number. Its size stays the same"));
    table_->horizontalHeader()->moveSection(kUnit, kKey); // Beside the value
    pages_->addTab(table_, DesktopWorkspace::tr("User Parameters"));
    model_ = MakeTable(pages_, "modelTable",
                       {DesktopWorkspace::tr("Size"), DesktopWorkspace::tr("Name"), DesktopWorkspace::tr("Formula"),
                        DesktopWorkspace::tr("Value")});
    model_->horizontalHeader()->setSectionResizeMode(kModelValue, QHeaderView::ResizeToContents);
    model_->horizontalHeaderItem(kModelName)->setToolTip(DesktopWorkspace::tr("Type a name to use the size in other formulas"));
    pages_->addTab(model_, DesktopWorkspace::tr("Model Parameters"));
    layout_->addWidget(pages_);
}

void ParameterTable::BuildSheetRow() {
    auto* sheet = new QHBoxLayout;
    sheetName_ = new QLabel(&dialog_);
    sheetName_->setObjectName(QStringLiteral("sheetName"));
    sheet->addWidget(sheetName_, 1);
    const auto addSheetButton = [&](const char* name, const QString& text) {
        auto* button = new QPushButton(text, &dialog_);
        button->setObjectName(QString::fromLatin1(name));
        button->setAutoDefault(false);
        sheet->addWidget(button);
        return button;
    };
    linkButton_ = addSheetButton("linkSheet", DesktopWorkspace::tr("Link Spreadsheet..."));
    updateButton_ = addSheetButton("updateSheet", DesktopWorkspace::tr("Update"));
    unlinkButton_ = addSheetButton("unlinkSheet", DesktopWorkspace::tr("Unlink"));
    saveButton_ = addSheetButton("saveSheet", DesktopWorkspace::tr("Save as Spreadsheet..."));
    layout_->addLayout(sheet);

    problem_ = new QLabel(&dialog_);
    problem_->setObjectName(QStringLiteral("parameterProblem"));
    problem_->setProperty("missing", true);
    problem_->setWordWrap(true);
    layout_->addWidget(problem_);
}

void ParameterTable::BuildButtons() {
    auto* buttons = new QHBoxLayout;
    addButton_ = new QPushButton(DesktopWorkspace::tr("Add"), &dialog_);
    addButton_->setObjectName(QStringLiteral("addParameter"));
    removeButton_ = new QPushButton(DesktopWorkspace::tr("Delete"), &dialog_);
    removeButton_->setObjectName(QStringLiteral("deleteParameter"));
    choices_ = new QPushButton(DesktopWorkspace::tr("List of Values..."), &dialog_);
    choices_->setObjectName(QStringLiteral("parameterChoices"));
    choices_->setToolTip(DesktopWorkspace::tr("Lets the parameter have only the values of a list"));
    goals_ = new QPushButton(DesktopWorkspace::tr("Find Sizes..."), &dialog_);
    goals_->setObjectName(QStringLiteral("findSizesButton"));
    goals_->setToolTip(DesktopWorkspace::tr("Looks for the sizes that meet a goal, such as a weight"));
    closeButton_ = new QPushButton(DesktopWorkspace::tr("Close"), &dialog_);
    closeButton_->setObjectName(QStringLiteral("closeParameters"));
    for (auto* button : {addButton_, removeButton_, choices_, goals_, closeButton_}) {
        button->setAutoDefault(false); // Enter ends the typing in a cell, not the dialog.
    }
    buttons->addWidget(addButton_);
    buttons->addWidget(removeButton_);
    buttons->addWidget(choices_);
    buttons->addWidget(goals_);
    buttons->addStretch();
    buttons->addWidget(closeButton_);
    layout_->addLayout(buttons);
}

void ParameterTable::Sift() {
    const QString wanted = search_->text().trimmed();
    for (int row = 0; row < table_->rowCount(); ++row) {
        const QString name = table_->item(row, kName)->text();
        const auto note = notes_[name.toStdString()];
        const int chosen = filter_->currentIndex();
        const bool isUsed = (chosen == kUsed || chosen == kUnused) && !document::UsesOf(workspace_.session_, name.toStdString()).empty();
        const bool fits = chosen == kAll || (chosen == kOnlyKey && note.isKey) || (chosen == kUsed && isUsed) ||
                          (chosen == kUnused && !isUsed) || (chosen == kExported && note.isExported);
        table_->setRowHidden(row, !fits || !(name.contains(wanted, Qt::CaseInsensitive) ||
                                             table_->item(row, kComment)->text().contains(wanted, Qt::CaseInsensitive)));
    }
    for (int row = 0; row < model_->rowCount(); ++row) {
        const bool isLinked = !values_[static_cast<std::size_t>(row)].formula.empty();
        const bool fits = filter_->currentIndex() == kAll || (filter_->currentIndex() == kUsed && isLinked) ||
                          (filter_->currentIndex() == kUnused && !isLinked);
        model_->setRowHidden(row, !fits || !(model_->item(row, kSize)->text().contains(wanted, Qt::CaseInsensitive) ||
                                             model_->item(row, kModelFormula)->text().contains(wanted, Qt::CaseInsensitive)));
    }
}

void ParameterTable::Later(std::function<document::CommandResult()> run) {
    // The table must not be filled again while it still handles an item.
    QMetaObject::invokeMethod(&dialog_, [this, run = std::move(run)]() { Changed(run()); }, Qt::QueuedConnection);
}

void ParameterTable::Fill() {
    const QSignalBlocker quiet(table_);
    const QSignalBlocker quietToo(model_);
    notes_ = document::ReadParameterNotes(workspace_.session_);
    values_ = document::ModelValues(workspace_.session_);
    units_.emplace(workspace_.session_);
    const bool isLinked = !workspace_.sheetPath_.isEmpty();
    sheetName_->setText(isLinked ? DesktopWorkspace::tr("From %1").arg(QFileInfo(workspace_.sheetPath_).fileName())
                                 : DesktopWorkspace::tr("No spreadsheet is linked."));
    updateButton_->setVisible(isLinked);
    unlinkButton_->setVisible(isLinked);
    linkButton_->setVisible(!isLinked);
    const auto parameters = workspace_.session_.ListGlobalParameters();
    saveButton_->setEnabled(!parameters.empty());
    table_->setRowCount(static_cast<int>(parameters.size()));
    std::map<std::string, QString> derived; // Parameters from another document, and its file
    for (const auto& f : workspace_.session_.ListFeatures()) {
        for (const auto& [name, source] : f.derivedParameters) {
            derived[name] = QFileInfo(QString::fromStdString(f.componentFile)).fileName();
        }
    }
    FillParameters(parameters, derived);
    model_->setRowCount(static_cast<int>(values_.size()));
    for (int row = 0; row < model_->rowCount(); ++row) {
        const auto& value = values_[static_cast<std::size_t>(row)];
        const bool isName = std::any_of(parameters.begin(), parameters.end(), [&](const auto& p) { return p.name == value.formula; });
        model_->setItem(row, kSize,
                        Fixed(QStringLiteral("%1: %2").arg(QString::fromStdString(value.featureName),
                                                           DesktopWorkspace::tr(value.label.c_str()))));
        model_->setItem(row, kModelName, isName ? Fixed(QString::fromStdString(value.formula)) : new QTableWidgetItem);
        model_->setItem(row, kModelFormula,
                        new QTableWidgetItem(value.formula.empty() ? units_->Number(value.value, value.kind)
                                                                   : units_->Shown(value.formula, value.kind)));
        model_->setItem(row, kModelValue, Fixed(units_->ValueText(value.value, value.kind)));
    }
    Sift();
}

void ParameterTable::FillParameters(const std::vector<document::GlobalParameter>& parameters, std::map<std::string, QString>& derived) {
    for (int row = 0; row < table_->rowCount(); ++row) {
        const auto& p = parameters[static_cast<std::size_t>(row)];
        auto* name = new QTableWidgetItem(QString::fromStdString(p.name));
        name->setData(Qt::UserRole, name->text());
        const auto& note = notes_[p.name];
        QStringList uses;
        for (const auto& use : document::UsesOf(workspace_.session_, p.name)) {
            uses << QString::fromStdString(use);
        }
        name->setToolTip(uses.isEmpty() ? DesktopWorkspace::tr("Not used yet")
                                        : DesktopWorkspace::tr("Used by") + QLatin1Char('\n') + uses.join(QLatin1Char('\n')));
        const auto kind = units_->KindOf(p.name);
        auto* formula = new QTableWidgetItem(units_->Shown(p.expression, kind));
        if (workspace_.sheetNames_.contains(name->text().toLower().toStdString())) {
            for (auto* item : {name, formula}) {
                item->setFlags(item->flags() & ~Qt::ItemIsEditable);
                item->setToolTip(DesktopWorkspace::tr("Change it in the spreadsheet"));
            }
        }
        if (const auto source = derived.find(p.name); source != derived.end()) {
            for (auto* item : {name, formula}) {
                item->setFlags(item->flags() & ~Qt::ItemIsEditable);
                item->setToolTip(DesktopWorkspace::tr("Comes from %1. Change it there").arg(source->second));
            }
        }
        table_->setItem(row, kName, name);
        table_->setItem(row, kFormula, formula);
        table_->setItem(row, kValue, Fixed(units_->Number(p.value, kind)));
        table_->setItem(row, kKey, CheckItem(note.isKey));
        table_->setItem(row, kExport, CheckItem(note.isExported));
        table_->setItem(row, kComment, new QTableWidgetItem(QString::fromStdString(note.comment)));
        auto* unit = KindBox(table_, *units_, p.name);
        QObject::connect(unit, &QComboBox::activated, &dialog_, [&, unit, id = p.name](int) {
            Later([this, id, chosen = static_cast<ValueKind>(unit->currentData().toInt())]() {
                auto all = document::ReadParameterNotes(workspace_.session_);
                all[id].kind = chosen;
                return document::StoreParameterNotes(workspace_.session_, all);
            });
        });
        table_->setCellWidget(row, kUnit, unit);
        table_->removeCellWidget(row, kFormula);
        if (!note.choices.empty() && formula->flags().testFlag(Qt::ItemIsEditable)) {
            auto* list = new QComboBox(table_);
            list->setObjectName(QStringLiteral("choices.") + name->text());
            for (const auto& choice : note.choices) {
                list->addItem(units_->Shown(choice, kind), QString::fromStdString(choice));
            }
            list->setCurrentIndex(list->findData(QString::fromStdString(p.expression)));
            list->setPlaceholderText(formula->text());
            QObject::connect(list, &QComboBox::activated, &dialog_, [&, list, id = p.name](int) {
                Later([this, id, text = list->currentData().toString().toStdString()]() { return workspace_.session_.SetGlobalParameter(id, text); });
            });
            table_->setCellWidget(row, kFormula, list);
        }
    }
}

void ParameterTable::Changed(const document::CommandResult& result) {
    problem_->setText(result.ok ? QString() : QString::fromStdString(result.error));
    if (result.ok) {
        emit workspace_.DocumentMutated();
    }
    Fill(); // Also takes back what was refused
}

void ParameterTable::ConnectSheet() {
    const auto useSheet = [this](auto run) {
        problem_->clear();
        const auto shown = workspace_.connect(&workspace_, &DesktopWorkspace::StatusMessage, &dialog_,
                                              [&](const QString& text) { problem_->setText(text); });
        run();
        workspace_.disconnect(shown);
        Fill();
    };
    QObject::connect(linkButton_, &QPushButton::clicked, &dialog_, [this, useSheet]() { useSheet([this]() { workspace_.OnLinkSheet(); }); });
    QObject::connect(updateButton_, &QPushButton::clicked, &dialog_, [this, useSheet]() { useSheet([this]() { workspace_.UpdateFromSheet(); }); });
    QObject::connect(unlinkButton_, &QPushButton::clicked, &dialog_, [this, useSheet]() { useSheet([this]() { workspace_.OnUnlinkSheet(); }); });
    QObject::connect(saveButton_, &QPushButton::clicked, &dialog_, [this, useSheet]() { useSheet([this]() { workspace_.OnSaveSheet(); }); });
    QObject::connect(&workspace_, &DesktopWorkspace::DocumentMutated, &dialog_,
                     [this]() { Fill(); }); // The spreadsheet can change while this is open.
}

void ParameterTable::ConnectEditing() {
    QObject::connect(search_, &QLineEdit::textChanged, &dialog_, [this]() { Sift(); });
    QObject::connect(filter_, &QComboBox::currentIndexChanged, &dialog_, [this]() { Sift(); });
    QObject::connect(table_, &QTableWidget::itemChanged, &dialog_, [this](QTableWidgetItem* item) { OnTableChanged(item); });
    QObject::connect(model_, &QTableWidget::itemChanged, &dialog_, [this](QTableWidgetItem* item) { OnModelChanged(item); });
    QObject::connect(choices_, &QPushButton::clicked, &dialog_, [this] { OnChoices(); });
    QObject::connect(addButton_, &QPushButton::clicked, &dialog_, [this] { OnAdd(); });
    QObject::connect(removeButton_, &QPushButton::clicked, &dialog_, [&]() {
        if (const int row = table_->currentRow(); row >= 0) {
            Changed(workspace_.session_.RemoveGlobalParameter(table_->item(row, kName)->text().toStdString()));
        }
    });
    QObject::connect(goals_, &QPushButton::clicked, &dialog_, [&]() {
        workspace_.OnFindSizes();
        Fill();
    });
}

void ParameterTable::OnTableChanged(QTableWidgetItem* item) {
    const std::string name = table_->item(item->row(), kName)->data(Qt::UserRole).toString().toStdString();
    const std::string typed = item->text().trimmed().toStdString();
    Later([this, name, typed, column = item->column(), isOn = item->checkState() == Qt::Checked, kind = units_->KindOf(name),
           formula = units_->FormulaFor(item->text(), units_->KindOf(name))]() {
        if (column == kName) {
            return workspace_.session_.RenameGlobalParameter(name, typed);
        }
        if (column == kFormula) {
            return workspace_.session_.SetGlobalParameter(name, formula);
        }
        auto all = document::ReadParameterNotes(workspace_.session_);
        auto& note = all[name];
        switch (column) {
        case kKey: note.isKey = isOn; break;
        case kExport:
            note.isExported = isOn;
            note.kind = note.kind.value_or(kind); // A property has to know its unit.
            break;
        default: note.comment = typed; break;
        }
        return document::StoreParameterNotes(workspace_.session_, all);
    });
}

void ParameterTable::OnModelChanged(QTableWidgetItem* item) {
    const auto value = values_[static_cast<std::size_t>(item->row())];
    if (item->column() == kModelName) {
        Later([this, value, name = item->text().trimmed().toStdString()]() { return document::NameModelValue(workspace_.session_, value, name); });
    } else {
        Later([this, value, formula = units_->FormulaFor(item->text(), value.kind)]() {
            return workspace_.session_.ChangeParameters({{}, {}, {{value.featureId, value.parameter, formula}}});
        });
    }
}

void ParameterTable::OnChoices() {
    const int row = table_->currentRow();
    if (row < 0) {
        problem_->setText(DesktopWorkspace::tr("Select a parameter first."));
        return;
    }
    const std::string name = table_->item(row, kName)->text().toStdString();
    QStringList lines;
    const auto kind = units_->KindOf(name);
    for (const auto& choice : notes_[name].choices) {
        lines << units_->Shown(choice, kind);
    }
    bool isAccepted = false;
    const QString typed =
        QInputDialog::getMultiLineText(&dialog_, DesktopWorkspace::tr("List of Values"),
                                       DesktopWorkspace::tr("One value or formula on each line. An empty list allows any value."),
                                       lines.join(QLatin1Char('\n')), &isAccepted);
    if (!isAccepted) {
        return;
    }
    auto all = notes_;
    all[name].choices.clear();
    for (const auto& line : typed.split(QLatin1Char('\n'))) {
        if (const auto formula = units_->FormulaFor(line, kind, notes_[name].choices); !formula.empty()) {
            if (const auto value = workspace_.session_.EvaluateFormula(formula); !value) {
                problem_->setText(QString::fromStdString(value.error));
                return;
            }
            all[name].choices.push_back(formula);
        }
    }
    Changed(document::StoreParameterNotes(workspace_.session_, all));
}

void ParameterTable::OnAdd() {
    const auto parameters = workspace_.session_.ListGlobalParameters();
    std::string name;
    for (int number = 1; name.empty(); ++number) {
        const std::string candidate = "p" + std::to_string(number);
        if (std::none_of(parameters.begin(), parameters.end(), [&](const auto& p) { return p.name == candidate; })) {
            name = candidate;
        }
    }
    pages_->setCurrentWidget(table_);
    filter_->setCurrentIndex(kAll);
    search_->clear();
    Changed(workspace_.session_.SetGlobalParameter(name, units_->Unit() == document::LengthUnit::Inch ? "25.4" : "10"));
    for (int row = 0; row < table_->rowCount(); ++row) {
        if (table_->item(row, kName)->text().toStdString() == name) {
            table_->setCurrentCell(row, kName);
            table_->editItem(table_->item(row, kName));
        }
    }
}

// Every change goes to the document at once, as an undo step of its own.
void DesktopWorkspace::OnShowParameterTable() {
    ParameterTable(*this).Run();
}

} // namespace spark3d::ui::desktop
