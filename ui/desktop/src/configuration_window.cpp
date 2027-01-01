#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "document_address.hpp"
#include "file_dialogs.hpp"
#include "own_files.hpp"
#include "parameter_units.hpp"
#include "picked_file.hpp"
#include "spark3d/document/configuration_table.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/project_properties.hpp"
#include "material_catalog.hpp"
#include "materials_window.hpp"
#include "theme.hpp"

#ifdef SPARK3D_HAS_PRESENTATION
#include "document_exports.hpp"
#include "spark3d/io/io_pipeline.hpp"
#endif

#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QProgressDialog>
#include <QPushButton>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace spark3d::ui::desktop {

namespace {

using document::ConfigurationTable;

QString NameOf(const document::FeatureNode& f) {
    return QString::fromStdString(f.name.empty() ? f.id : f.name);
}

template <typename T>
bool Contains(const std::vector<T>& list, const T& item) {
    return std::find(list.begin(), list.end(), item) != list.end();
}

/// Adds the item, or takes it out when it is there.
void Toggle(std::vector<std::string>& list, const std::string& item) {
    if (std::erase(list, item) == 0) {
        list.push_back(item);
    }
}

/// A name that no configuration has yet, such as "Size 3".
std::string FreeName(const ConfigurationTable& table) {
    for (std::size_t number = table.rows.size() + 1;; ++number) {
        const QString name = DesktopWorkspace::tr("Size %1").arg(number);
        if (std::none_of(table.rows.begin(), table.rows.end(), [&](const auto& row) {
                return QString::fromStdString(row.name).compare(name, Qt::CaseInsensitive) == 0;
            })) {
            return name.toStdString();
        }
    }
}

/// Volume and outer size of all bodies.
QString Summary(const document::ICommandSession& session) {
    double volume = 0.0;
    kernel::BoundingBox all;
    bool isFirst = true;
    for (const auto& body : session.ListBodies()) {
        volume += body.volume;
        const auto& b = body.bounds;
        if (isFirst) {
            all = b;
            isFirst = false;
        }
        all.min = {std::min(all.min.x, b.min.x), std::min(all.min.y, b.min.y), std::min(all.min.z, b.min.z)};
        all.max = {std::max(all.max.x, b.max.x), std::max(all.max.y, b.max.y), std::max(all.max.z, b.max.z)};
    }
    if (isFirst) {
        return DesktopWorkspace::tr("No bodies");
    }
    const auto number = [](double value) { return QString::number(value, 'g', 6); };
    if (document::UnitOf(session) == document::LengthUnit::Inch) {
        const double inch = document::MillimetersIn(document::LengthUnit::Inch);
        return DesktopWorkspace::tr("%1 × %2 × %3 in, %4 in³")
            .arg(number((all.max.x - all.min.x) / inch), number((all.max.y - all.min.y) / inch), number((all.max.z - all.min.z) / inch),
                 number(volume / (inch * inch * inch)));
    }
    return DesktopWorkspace::tr("%1 × %2 × %3 mm, %4 cm³")
        .arg(number(all.max.x - all.min.x), number(all.max.y - all.min.y), number(all.max.z - all.min.z),
             number(volume / 1000.0));
}

} // namespace

/// The window with the versions of a part
class ConfigurationWindow {
public:
    explicit ConfigurationWindow(DesktopWorkspace& workspace) : workspace_(workspace) {}

    void Run();

private:
    QPushButton* AddButton(QHBoxLayout* row, const char* name, const QString& text);
    void BuildControls();
    QComboBox* MaterialChoice(const std::string& row, const std::string& material);
    QComboBox* AppearanceChoice(const std::string& row, const std::string& material, const std::string& finish);
    QComboBox* VersionChoice(const std::string& row, const std::string& id, const std::string& version);
    void Fill();
    void Say(const QString& text);
    bool Changed(const document::CommandResult& result);
    void SetProperty(const std::string& row, const std::string& property, const std::string& value);
    void ChangeLater(const std::function<void(ConfigurationTable&)>& change);
    std::string RowName(int row);
    /// What differs between the versions, to choose from
    void FillColumnMenu();
    void AddLook(const QString& text, const std::string& property, const std::string& start, const document::ConfigurationTable& now);
    void OnCellChanged(QTableWidgetItem* item);
    void OnAdd();
    /// Builds every configuration in a copy of the document and hands it to `each`.
    int BuildAll(const QString& title, const std::function<QString(const document::ICommandSession&, const std::string&)>& each);
    void ExportTo(const QString& ending);
    void OnRead();
    void OnSave();

    DesktopWorkspace& workspace_;
    QDialog dialog_{&workspace_};
    QVBoxLayout* layout_ = nullptr;
    QMenu* columnMenu_ = nullptr;
    QPushButton* readButton_ = nullptr;
    QPushButton* saveButton_ = nullptr;
    QTableWidget* table_ = nullptr;
    QLabel* problem_ = nullptr;
    QPushButton* addButton_ = nullptr;
    QPushButton* removeButton_ = nullptr;
    QPushButton* useButton_ = nullptr;
    QPushButton* checkButton_ = nullptr;
    QPushButton* exportAll_ = nullptr;
    QMenu* exportMenu_ = nullptr;
    QPushButton* closeButton_ = nullptr;
    std::map<std::string, std::pair<bool, QString>> results_; // What Check All found, by configuration
    QString kinds_;
};

void ConfigurationWindow::Run() {
    dialog_.setWindowTitle(DesktopWorkspace::tr("Configurations"));
    dialog_.setObjectName(QStringLiteral("configurationDialog"));
    dialog_.resize(820, 440);
    layout_ = new QVBoxLayout(&dialog_);
    auto* hint = new QLabel(DesktopWorkspace::tr("Each row is one version of this part. The columns are what differs between them."), &dialog_);
    hint->setWordWrap(true);
    layout_->addWidget(hint);

    BuildControls();

    QObject::connect(columnMenu_, &QMenu::aboutToShow, &dialog_, [this] { FillColumnMenu(); });
    QObject::connect(table_, &QTableWidget::itemChanged, &dialog_, [this](QTableWidgetItem* item) { OnCellChanged(item); });
    QObject::connect(addButton_, &QPushButton::clicked, &dialog_, [this] { OnAdd(); });
    QObject::connect(removeButton_, &QPushButton::clicked, &dialog_, [&]() {
        if (const int row = table_->currentRow(); row >= 0) {
            auto next = workspace_.session_.Configurations();
            next.rows.erase(next.rows.begin() + row);
            Changed(workspace_.session_.SetConfigurations(next));
        }
    });
    QObject::connect(useButton_, &QPushButton::clicked, &dialog_, [&]() {
        if (const int row = table_->currentRow(); row >= 0) {
            Changed(workspace_.session_.ActivateConfiguration(RowName(row)));
        }
    });

    QObject::connect(checkButton_, &QPushButton::clicked, &dialog_, [&]() {
        BuildAll(DesktopWorkspace::tr("Building every configuration..."), [](const auto&, const auto&) { return QString(); });
    });
    for (const auto& [text, ending] :
         {std::pair{DesktopWorkspace::tr("STEP Files..."), "step"}, std::pair{DesktopWorkspace::tr("STL Files..."), "stl"},
          std::pair{DesktopWorkspace::tr("3MF Files..."), "3mf"},
          std::pair{DesktopWorkspace::tr("Spark Designer Documents..."), "spark3d"}}) {
        auto* action = exportMenu_->addAction(text, &dialog_, [&, kind = QString::fromLatin1(ending)]() { ExportTo(kind); });
        action->setObjectName(QStringLiteral("export_") + QString::fromLatin1(ending));
    }

    kinds_ = document::CanUseExcelFiles() ? DesktopWorkspace::tr("Spreadsheets (*.xlsx *.csv)") : DesktopWorkspace::tr("CSV Files (*.csv)");
    QObject::connect(readButton_, &QPushButton::clicked, &dialog_, [this] { OnRead(); });
    QObject::connect(saveButton_, &QPushButton::clicked, &dialog_, [this] { OnSave(); });
    QObject::connect(closeButton_, &QPushButton::clicked, &dialog_, &QDialog::accept);
    Fill();
    dialog_.exec();
}

QPushButton* ConfigurationWindow::AddButton(QHBoxLayout* row, const char* name, const QString& text) {
    auto* button = new QPushButton(text, &dialog_);
    button->setObjectName(QString::fromLatin1(name));
    button->setAutoDefault(false); // Enter ends the typing in a cell, not the dialog.
    row->addWidget(button);
    return button;
}

void ConfigurationWindow::BuildControls() {
    auto* top = new QHBoxLayout;
    auto* columns = AddButton(top, "configurationColumns", DesktopWorkspace::tr("Columns"));
    columnMenu_ = new QMenu(columns);
    columns->setMenu(columnMenu_);
    top->addStretch();
    readButton_ = AddButton(top, "readConfigurations", DesktopWorkspace::tr("Read Spreadsheet..."));
    saveButton_ = AddButton(top, "saveConfigurations", DesktopWorkspace::tr("Save as Spreadsheet..."));
    layout_->addLayout(top);

    table_ = new QTableWidget(&dialog_);
    table_->setObjectName(QStringLiteral("configurationTable"));
    table_->verticalHeader()->hide();
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    layout_->addWidget(table_);

    problem_ = new QLabel(&dialog_);
    problem_->setObjectName(QStringLiteral("configurationProblem"));
    problem_->setProperty("missing", true);
    problem_->setWordWrap(true);
    layout_->addWidget(problem_);

    auto* bottom = new QHBoxLayout;
    addButton_ = AddButton(bottom, "addConfiguration", DesktopWorkspace::tr("Add"));
    removeButton_ = AddButton(bottom, "deleteConfiguration", DesktopWorkspace::tr("Delete"));
    useButton_ = AddButton(bottom, "useConfiguration", DesktopWorkspace::tr("Show in the Model"));
    checkButton_ = AddButton(bottom, "checkConfigurations", DesktopWorkspace::tr("Check All"));
    exportAll_ = AddButton(bottom, "exportConfigurations", DesktopWorkspace::tr("Export All"));
    exportMenu_ = new QMenu(exportAll_);
    exportAll_->setMenu(exportMenu_);
    bottom->addStretch();
    closeButton_ = AddButton(bottom, "closeConfigurations", DesktopWorkspace::tr("Close"));
    layout_->addLayout(bottom);
}

QComboBox* ConfigurationWindow::MaterialChoice(const std::string& row, const std::string& material) {
    auto* choice = new QComboBox(table_);
    choice->setObjectName(QStringLiteral("versionMaterial"));
    choice->addItems(FavoriteMaterials());
    const QString shown = QString::fromStdString(material);
    if (choice->findText(shown) < 0) {
        choice->addItem(shown);
    }
    choice->setCurrentText(shown);
    choice->addItem(DesktopWorkspace::tr("All Materials..."), true);
    QObject::connect(choice, &QComboBox::activated, &dialog_, [&, row, shown, choice](int index) {
        if (!choice->itemData(index).toBool()) {
            SetProperty(row, document::kMaterialColumn, choice->itemText(index).toStdString());
            return;
        }
        choice->setCurrentText(shown);
        QMetaObject::invokeMethod(&dialog_, [&, row, shown]() {
            MaterialsWindow window(workspace_.MaterialNamed(shown.toStdString()), 0.0, &dialog_);
            window.OnAssign([&](const materials::Material& picked) { SetProperty(row, document::kMaterialColumn, picked.name); });
            window.exec(); }, Qt::QueuedConnection);
    });
    return choice;
}

QComboBox* ConfigurationWindow::AppearanceChoice(const std::string& row, const std::string& material, const std::string& finish) {
    auto* choice = new QComboBox(table_);
    choice->setObjectName(QStringLiteral("versionAppearance"));
    for (const auto& option : AppearancesFor(workspace_.MaterialNamed(material))) {
        choice->addItem(option.label, option.id);
    }
    choice->setCurrentIndex(std::max(0, choice->findData(QString::fromStdString(finish))));
    QObject::connect(choice, &QComboBox::activated, &dialog_, [&, row, choice](int index) {
        SetProperty(row, document::kAppearanceColumn, choice->itemData(index).toString().toStdString());
    });
    return choice;
}

QComboBox* ConfigurationWindow::VersionChoice(const std::string& row, const std::string& id, const std::string& version) {
    auto* choice = new QComboBox(table_);
    choice->setObjectName(QStringLiteral("versionOfPart"));
    const auto feature = workspace_.session_.GetFeature(id);
    choice->addItem(DesktopWorkspace::tr("As in its file"), QString());
    if (feature && feature->component) {
        for (const auto& name : feature->component->configurations) {
            choice->addItem(QString::fromStdString(name), QString::fromStdString(name));
        }
    }
    const QString shown = QString::fromStdString(version);
    if (choice->findData(shown) < 0) {
        choice->addItem(shown, shown);
    }
    choice->setCurrentIndex(choice->findData(shown));
    QObject::connect(choice, &QComboBox::activated, &dialog_, [&, row, id, choice](int index) {
        ChangeLater([row, id, picked = choice->itemData(index).toString().toStdString()](ConfigurationTable& next) {
            if (auto* found = next.Find(row)) {
                found->versions[id] = picked;
            }
        });
    });
    return choice;
}

void ConfigurationWindow::Fill() {
    const QSignalBlocker quiet(table_);
    const int current = table_->currentRow();
    const auto now = workspace_.session_.Configurations();
    const ParameterUnits units(workspace_.session_);
    QStringList headings{DesktopWorkspace::tr("Configuration")};
    for (const auto& name : now.parameters) {
        headings << QString::fromStdString(name);
    }
    for (const auto& id : now.features) {
        const auto feature = workspace_.session_.GetFeature(id);
        headings << (feature ? NameOf(*feature) : QString::fromStdString(id));
    }
    for (const auto& property : now.properties) {
        headings << (property == document::kMaterialColumn     ? DesktopWorkspace::tr("Material")
                     : property == document::kAppearanceColumn ? DesktopWorkspace::tr("Appearance")
                                                               : QString::fromStdString(property));
    }
    for (const auto& id : now.components) {
        const auto feature = workspace_.session_.GetFeature(id);
        headings << DesktopWorkspace::tr("Version of %1").arg(feature ? NameOf(*feature) : QString::fromStdString(id));
    }
    headings << DesktopWorkspace::tr("Result");
    table_->clear();
    table_->setColumnCount(static_cast<int>(headings.size()));
    table_->setHorizontalHeaderLabels(headings);
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setStretchLastSection(true);
    table_->setRowCount(static_cast<int>(now.rows.size()));
    for (int r = 0; r < table_->rowCount(); ++r) {
        const auto& row = now.rows[static_cast<std::size_t>(r)];
        int c = 0;
        auto* name = new QTableWidgetItem(QString::fromStdString(row.name));
        name->setData(Qt::UserRole, name->text());
        if (row.name == now.active) {
            QFont bold = table_->font();
            bold.setBold(true);
            name->setFont(bold);
            name->setToolTip(DesktopWorkspace::tr("The model shows this one"));
        }
        table_->setItem(r, c++, name);
        for (const auto& parameter : now.parameters) {
            table_->setItem(r, c++, new QTableWidgetItem(units.Shown(row.parameters.at(parameter), units.KindOf(parameter))));
        }
        for (const auto& id : now.features) {
            auto* cell = new QTableWidgetItem;
            cell->setFlags((cell->flags() | Qt::ItemIsUserCheckable) & ~Qt::ItemIsEditable);
            cell->setCheckState(row.suppressed.at(id) ? Qt::Unchecked : Qt::Checked);
            table_->setItem(r, c++, cell);
        }
        const auto materialCell = row.properties.find(document::kMaterialColumn);
        const std::string material = materialCell == row.properties.end() || materialCell->second.empty()
                                         ? workspace_.activeMaterial_.name
                                         : materialCell->second;
        for (const auto& property : now.properties) {
            if (!document::IsLookColumn(property)) {
                table_->setItem(r, c++, new QTableWidgetItem(QString::fromStdString(row.properties.at(property))));
                continue;
            }
            auto* choice = property == document::kMaterialColumn
                               ? MaterialChoice(row.name, material)
                               : AppearanceChoice(row.name, material, row.properties.at(property));
            table_->setItem(r, c, new QTableWidgetItem); // Gives the row its height
            table_->setCellWidget(r, c++, choice);
        }
        for (const auto& id : now.components) {
            table_->setItem(r, c, new QTableWidgetItem);
            table_->setCellWidget(r, c++, VersionChoice(row.name, id, row.versions.at(id)));
        }
        const auto found = results_.find(row.name);
        auto* result = new QTableWidgetItem(found == results_.end() ? QString() : found->second.second);
        result->setFlags(result->flags() & ~Qt::ItemIsEditable);
        result->setToolTip(result->text());
        if (found != results_.end() && !found->second.first) {
            result->setForeground(CurrentTheme().error);
        }
        table_->setItem(r, c, result);
    }
    if (table_->rowCount() > 0) {
        table_->setCurrentCell(std::clamp(current, 0, table_->rowCount() - 1), 0);
    }
    for (auto* button : {removeButton_, useButton_, checkButton_, exportAll_, saveButton_}) {
        button->setEnabled(table_->rowCount() > 0);
    }
}

void ConfigurationWindow::Say(const QString& text) {
    problem_->setText(text);
}

bool ConfigurationWindow::Changed(const document::CommandResult& result) {
    Say(result.ok ? QString() : QString::fromStdString(result.error));
    if (result.ok) {
        results_.clear();
        emit workspace_.DocumentMutated();
    }
    Fill(); // Also takes back what was refused
    return result.ok;
}

void ConfigurationWindow::SetProperty(const std::string& row, const std::string& property, const std::string& value) {
    // The table must not be filled again while a list in it still handles the click.
    QMetaObject::invokeMethod(&dialog_, [&, row, property, value]() {
        auto next = workspace_.session_.Configurations();
        auto* changedRow = next.Find(row);
        if (!changedRow) {
            return;
        }
        changedRow->properties[property] = value;
        if (property == document::kMaterialColumn && Contains(next.properties, std::string(document::kAppearanceColumn))) {
            // The usual finish of the new material
            changedRow->properties[document::kAppearanceColumn] = AppearancesFor(workspace_.MaterialNamed(value)).front().id.toStdString();
        }
        Changed(workspace_.session_.SetConfigurations(next)); }, Qt::QueuedConnection);
}

void ConfigurationWindow::ChangeLater(const std::function<void(ConfigurationTable&)>& change) {
    QMetaObject::invokeMethod(&dialog_, [&, change]() {
        auto next = workspace_.session_.Configurations();
        change(next);
        Changed(workspace_.session_.SetConfigurations(next)); }, Qt::QueuedConnection);
}

std::string ConfigurationWindow::RowName(int row) {
    return table_->item(row, 0)->data(Qt::UserRole).toString().toStdString();
}

void ConfigurationWindow::FillColumnMenu() {
    columnMenu_->clear();
    const auto now = workspace_.session_.Configurations();
    const auto addColumn = [&](const QString& text, bool on, std::vector<std::string> ConfigurationTable::*list,
                               const std::string& item) {
        auto* action = columnMenu_->addAction(text);
        action->setCheckable(true);
        action->setChecked(on);
        QObject::connect(action, &QAction::triggered, &dialog_, [&, list, item]() {
            auto next = workspace_.session_.Configurations();
            if (next.rows.empty()) {
                next.rows.push_back({FreeName(next), {}, {}});
            }
            Toggle(next.*list, item);
            Changed(workspace_.session_.SetConfigurations(next));
        });
    };
    columnMenu_->addSection(DesktopWorkspace::tr("Parameters"));
    for (const auto& p : workspace_.session_.ListGlobalParameters()) {
        addColumn(QString::fromStdString(p.name), Contains(now.parameters, p.name), &ConfigurationTable::parameters, p.name);
    }
    columnMenu_->addSection(DesktopWorkspace::tr("Look and Weight"));
    AddLook(DesktopWorkspace::tr("Material"), document::kMaterialColumn, workspace_.activeMaterial_.name, now);
    AddLook(DesktopWorkspace::tr("Appearance"), document::kAppearanceColumn, workspace_.activeAppearanceId_.toStdString(), now);
    const auto features = workspace_.session_.ListFeatures();
    auto* texts = columnMenu_->addMenu(DesktopWorkspace::tr("Properties"));
    const auto addText = [&](const std::string& name) {
        auto* action = texts->addAction(QString::fromStdString(name));
        action->setCheckable(true);
        action->setChecked(Contains(now.properties, name));
        QObject::connect(action, &QAction::triggered, &dialog_, [&, name]() {
            ChangeLater([name](ConfigurationTable& next) {
                if (next.rows.empty()) {
                    next.rows.push_back({FreeName(next), {}, {}});
                }
                Toggle(next.properties, name);
            });
        });
    };
    for (const auto& field : document::kPropertyFields) {
        addText(field.name);
    }
    for (const auto& own : document::ParseProjectProperties(workspace_.session_.Record(document::kProjectRecord)).own) {
        addText(own.name);
    }
    if (std::any_of(features.begin(), features.end(), [](const auto& f) { return f.component && !f.component->configurations.empty(); })) {
        columnMenu_->addSection(DesktopWorkspace::tr("Versions of Parts"));
        for (const auto& f : features) {
            if (f.component && !f.component->configurations.empty()) {
                addColumn(NameOf(f), Contains(now.components, f.id), &ConfigurationTable::components, f.id);
            }
        }
    }
    columnMenu_->addSection(DesktopWorkspace::tr("Features"));
    for (const auto& f : workspace_.session_.ListFeatures()) {
        addColumn(NameOf(f), Contains(now.features, f.id), &ConfigurationTable::features, f.id);
    }
}

void ConfigurationWindow::AddLook(const QString& text, const std::string& property, const std::string& start,
                                  const document::ConfigurationTable& now) {
    auto* action = columnMenu_->addAction(text);
    action->setCheckable(true);
    action->setChecked(Contains(now.properties, property));
    QObject::connect(action, &QAction::triggered, &dialog_, [&, name = property, start]() {
        auto next = workspace_.session_.Configurations();
        if (next.rows.empty()) {
            next.rows.push_back({FreeName(next), {}, {}});
        }
        Toggle(next.properties, name);
        for (auto& row : next.rows) {
            const auto material = row.properties.find(document::kMaterialColumn);
            const bool isOther = material != row.properties.end() && material->second != workspace_.activeMaterial_.name && !material->second.empty();
            row.properties[name] = name == document::kAppearanceColumn && isOther
                                       ? AppearancesFor(workspace_.MaterialNamed(material->second)).front().id.toStdString()
                                       : start;
        }
        Changed(workspace_.session_.SetConfigurations(next));
    });
}

void ConfigurationWindow::OnCellChanged(QTableWidgetItem* item) {
    // The table must not be filled again while it still handles this item.
    QMetaObject::invokeMethod(
        &dialog_,
        [&, name = RowName(item->row()), column = item->column(), text = item->text().trimmed().toStdString(),
         included = item->checkState() == Qt::Checked]() {
            auto next = workspace_.session_.Configurations();
            auto* row = next.Find(name);
            const auto index = static_cast<std::size_t>(column) - 1;
            if (!row) {
                return;
            }
            if (column == 0) {
                if (next.active == name) {
                    next.active = text;
                }
                row->name = text;
            } else if (index < next.parameters.size()) {
                const ParameterUnits units(workspace_.session_);
                auto& formula = row->parameters[next.parameters[index]];
                formula = units.FormulaFor(QString::fromStdString(text), units.KindOf(next.parameters[index]), {formula});
            } else if (index - next.parameters.size() < next.features.size()) {
                row->suppressed[next.features[index - next.parameters.size()]] = !included;
            } else if (const auto at = index - next.parameters.size() - next.features.size(); at < next.properties.size()) {
                row->properties[next.properties[at]] = text;
            }
            Changed(workspace_.session_.SetConfigurations(next));
        },
        Qt::QueuedConnection);
}

void ConfigurationWindow::OnAdd() {
    auto next = workspace_.session_.Configurations();
    if (next.rows.empty()) {
        for (const auto& p : workspace_.session_.ListGlobalParameters()) {
            next.parameters.push_back(p.name);
        }
    }
    document::Configuration row;
    if (const auto* like = next.Find(table_->currentRow() < 0 ? next.active : RowName(table_->currentRow()))) {
        row = *like;
    }
    row.name = FreeName(next);
    next.rows.push_back(row);
    if (Changed(workspace_.session_.SetConfigurations(next))) {
        table_->setCurrentCell(table_->rowCount() - 1, 0);
        table_->editItem(table_->item(table_->rowCount() - 1, 0));
    }
}

int ConfigurationWindow::BuildAll(const QString& title, const std::function<QString(const document::ICommandSession&, const std::string&)>& each) {
    const auto now = workspace_.session_.Configurations();
    const auto copy = workspace_.session_.Copy();
    QProgressDialog progress(title, DesktopWorkspace::tr("Cancel"), 0, static_cast<int>(now.rows.size()), &dialog_);
    progress.setObjectName(QStringLiteral("configurationProgress"));
    progress.setWindowModality(Qt::WindowModal);
    results_.clear();
    int good = 0;
    for (const auto& row : now.rows) {
        progress.setValue(static_cast<int>(results_.size()));
        if (progress.wasCanceled()) {
            break;
        }
        const auto made = copy->ActivateConfiguration(row.name);
        const QString error = made.ok ? each(*copy, row.name) : QString::fromStdString(made.error);
        good += error.isEmpty() ? 1 : 0;
        results_[row.name] = {error.isEmpty(), error.isEmpty() ? Summary(*copy) : error};
    }
    Fill();
    const auto bad = static_cast<int>(results_.size()) - good;
    Say(bad == 0 ? QString() : DesktopWorkspace::tr("%1 of %2 configurations do not work. See the last column.").arg(bad).arg(results_.size()));
    return good;
}

void ConfigurationWindow::ExportTo(const QString& ending) {
    const QString folder = files::ExistingDirectory(&dialog_, DesktopWorkspace::tr("Export All"), FolderWith(workspace_.documentPath_));
    if (folder.isEmpty()) {
        return;
    }
    std::set<QString> used;
    const int count = BuildAll(
        DesktopWorkspace::tr("Exporting every configuration..."),
        [&](const document::ICommandSession& part, const std::string& row) {
            QString base = workspace_.documentName_ + QStringLiteral(" - ") + QString::fromStdString(row);
            static const QRegularExpression kNotInFileNames(QStringLiteral("[<>:\"/\\\\|?*\\x00-\\x1f]"));
            base.replace(kNotInFileNames, QStringLiteral("_"));
            QString name = base;
            for (int number = 2; !used.insert(name.toLower()).second; ++number) {
                name = base + QStringLiteral(" (%1)").arg(number);
            }
            auto file = ToPath(QDir(folder).filePath(name + QLatin1Char('.') + ending));
            auto written = kernel::Result<bool>::Failure(DesktopWorkspace::tr("This build cannot export files.").toStdString());
            if (ending == QLatin1String("spark3d")) {
                auto state = part.ExportState();
                workspace_.StoreMaterial(state);
                if (const auto* shown = state.configurations.Find(state.configurations.active)) {
                    for (const auto& [property, value] : shown->properties) {
                        if (!value.empty() && document::IsLookColumn(property)) {
                            state.properties[property] = value;
                        }
                    }
                    const auto& kept = state.configurations.properties;
                    if (!std::all_of(kept.begin(), kept.end(), document::IsLookColumn)) {
                        auto& record = state.records[std::string(document::kProjectRecord)];
                        record = document::ProjectPropertiesText(
                            document::OfVersion(document::ParseProjectProperties(record), state.configurations));
                    }
                }
                state.configurations = {};
                file.replace_extension(package::kEnding);
                written = document::SaveDocument(state, file);
            }
#ifdef SPARK3D_HAS_PRESENTATION
            if (part.ListBodies().empty()) {
                return DesktopWorkspace::tr("It has no bodies.");
            }
            if (ending == QLatin1String("step")) {
                written = io::IoPipeline::ExportStep(AnnotatedAssemblyOf(part, name.toStdString()), file);
            } else if (ending == QLatin1String("3mf")) {
                written = io::IoPipeline::Export3mf(AssemblyOf(part, name.toStdString()), file);
            } else if (ending == QLatin1String("stl")) {
                const auto shape = AllBodies(part);
                written = shape ? io::IoPipeline::ExportStl(shape.value, file, true) : kernel::Result<bool>::Failure(shape.error);
            }
#endif
            return written ? QString() : QString::fromStdString(written.error);
        });
    emit workspace_.StatusMessage(DesktopWorkspace::tr("Exported %1 configurations to %2.").arg(count).arg(folder));
}

void ConfigurationWindow::OnRead() {
    const QString file = files::OpenFileName(&dialog_, DesktopWorkspace::tr("Read Spreadsheet"), FolderWith(workspace_.documentPath_), kinds_);
    if (file.isEmpty()) {
        return;
    }
    auto found = document::ReadConfigurationSheet(ToPath(PickedFile(file).ReadablePath()), workspace_.session_.ListFeatures());
    if (!found) {
        Say(DesktopWorkspace::tr("%1 was not used. %2").arg(NameWithEnding(file), QString::fromStdString(found.error)));
        return;
    }
    found.value.active = workspace_.session_.Configurations().active;
    Changed(workspace_.session_.SetConfigurations(found.value));
}

void ConfigurationWindow::OnSave() {
    files::Dialog files(&dialog_, DesktopWorkspace::tr("Save as Spreadsheet"), FolderWith(workspace_.documentPath_),
                        document::CanUseExcelFiles() ? DesktopWorkspace::tr("Excel Files (*.xlsx);;CSV Files (*.csv)")
                                                     : DesktopWorkspace::tr("CSV Files (*.csv)"));
    files.setAcceptMode(QFileDialog::AcceptSave);
    const QString usual = document::CanUseExcelFiles() ? QStringLiteral("xlsx") : QStringLiteral("csv");
    files.SetEnding(usual);
    QObject::connect(&files, &QFileDialog::filterSelected, &files, [&](const QString& chosen) {
        files.SetEnding(chosen.contains(QLatin1String("*.csv")) ? QStringLiteral("csv") : usual);
    });
    files.selectFile(workspace_.documentName_ + DesktopWorkspace::tr(" Configurations") + QLatin1Char('.') + usual);
    if (files.exec() != QDialog::Accepted || files.selectedFiles().isEmpty()) {
        return;
    }
    const auto written = WritePickedFile(files.selectedFiles().front(), [this](const std::filesystem::path& path) {
        return document::WriteConfigurationSheet(workspace_.session_.Configurations(), workspace_.session_.ListFeatures(), path);
    });
    Say(written ? QString() : QString::fromStdString(written.error));
}

// Every change goes to the document at once, as an undo step of its own.
void DesktopWorkspace::OnShowConfigurations() {
    ConfigurationWindow(*this).Run();
}

void DesktopWorkspace::ActivateConfiguration(const QString& name) {
    if (session_.Configurations().active == name.toStdString()) {
        return;
    }
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const auto result = session_.ActivateConfiguration(name.toStdString());
    QGuiApplication::restoreOverrideCursor();
    Report(result, tr("The model shows %1.").arg(name));
}

} // namespace spark3d::ui::desktop
