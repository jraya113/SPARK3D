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

// Every change goes to the document at once, as an undo step of its own.
void DesktopWorkspace::OnShowConfigurations() {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Configurations"));
    dialog.setObjectName(QStringLiteral("configurationDialog"));
    dialog.resize(820, 440);
    auto* layout = new QVBoxLayout(&dialog);
    auto* hint = new QLabel(tr("Each row is one version of this part. The columns are what differs between them."), &dialog);
    hint->setWordWrap(true);
    layout->addWidget(hint);

    const auto addButton = [&](QHBoxLayout* row, const char* name, const QString& text) {
        auto* button = new QPushButton(text, &dialog);
        button->setObjectName(QString::fromLatin1(name));
        button->setAutoDefault(false); // Enter ends the typing in a cell, not the dialog.
        row->addWidget(button);
        return button;
    };
    auto* top = new QHBoxLayout;
    auto* columns = addButton(top, "configurationColumns", tr("Columns"));
    auto* columnMenu = new QMenu(columns);
    columns->setMenu(columnMenu);
    top->addStretch();
    auto* read = addButton(top, "readConfigurations", tr("Read Spreadsheet..."));
    auto* save = addButton(top, "saveConfigurations", tr("Save as Spreadsheet..."));
    layout->addLayout(top);

    auto* table = new QTableWidget(&dialog);
    table->setObjectName(QStringLiteral("configurationTable"));
    table->verticalHeader()->hide();
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    layout->addWidget(table);

    auto* problem = new QLabel(&dialog);
    problem->setObjectName(QStringLiteral("configurationProblem"));
    problem->setProperty("missing", true);
    problem->setWordWrap(true);
    layout->addWidget(problem);

    auto* bottom = new QHBoxLayout;
    auto* add = addButton(bottom, "addConfiguration", tr("Add"));
    auto* remove = addButton(bottom, "deleteConfiguration", tr("Delete"));
    auto* use = addButton(bottom, "useConfiguration", tr("Show in the Model"));
    auto* check = addButton(bottom, "checkConfigurations", tr("Check All"));
    auto* exportAll = addButton(bottom, "exportConfigurations", tr("Export All"));
    auto* exportMenu = new QMenu(exportAll);
    exportAll->setMenu(exportMenu);
    bottom->addStretch();
    auto* close = addButton(bottom, "closeConfigurations", tr("Close"));
    layout->addLayout(bottom);

    std::map<std::string, std::pair<bool, QString>> results; // What Check All found, by configuration

    std::function<void(const std::string& row, const std::string& property, const std::string& value)> setProperty; // Set below
    const auto materialChoice = [&](const std::string& row, const std::string& material) {
        auto* choice = new QComboBox(table);
        choice->setObjectName(QStringLiteral("versionMaterial"));
        choice->addItems(FavoriteMaterials());
        const QString shown = QString::fromStdString(material);
        if (choice->findText(shown) < 0) {
            choice->addItem(shown);
        }
        choice->setCurrentText(shown);
        choice->addItem(tr("All Materials..."), true);
        connect(choice, &QComboBox::activated, &dialog, [&, row, shown, choice](int index) {
            if (!choice->itemData(index).toBool()) {
                setProperty(row, document::kMaterialColumn, choice->itemText(index).toStdString());
                return;
            }
            choice->setCurrentText(shown);
            QMetaObject::invokeMethod(&dialog, [&, row, shown]() {
                MaterialsWindow window(MaterialNamed(shown.toStdString()), 0.0, &dialog);
                window.OnAssign([&](const materials::Material& picked) { setProperty(row, document::kMaterialColumn, picked.name); });
                window.exec();
            }, Qt::QueuedConnection);
        });
        return choice;
    };
    const auto appearanceChoice = [&](const std::string& row, const std::string& material, const std::string& finish) {
        auto* choice = new QComboBox(table);
        choice->setObjectName(QStringLiteral("versionAppearance"));
        for (const auto& option : AppearancesFor(MaterialNamed(material))) {
            choice->addItem(option.label, option.id);
        }
        choice->setCurrentIndex(std::max(0, choice->findData(QString::fromStdString(finish))));
        connect(choice, &QComboBox::activated, &dialog, [&, row, choice](int index) {
            setProperty(row, document::kAppearanceColumn, choice->itemData(index).toString().toStdString());
        });
        return choice;
    };

    std::function<void(const std::function<void(ConfigurationTable&)>&)> changeLater; // Set below
    const auto versionChoice = [&](const std::string& row, const std::string& id, const std::string& version) {
        auto* choice = new QComboBox(table);
        choice->setObjectName(QStringLiteral("versionOfPart"));
        const auto feature = session_.GetFeature(id);
        choice->addItem(tr("As in its file"), QString());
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
        connect(choice, &QComboBox::activated, &dialog, [&, row, id, choice](int index) {
            changeLater([row, id, picked = choice->itemData(index).toString().toStdString()](ConfigurationTable& next) {
                if (auto* found = next.Find(row)) {
                    found->versions[id] = picked;
                }
            });
        });
        return choice;
    };

    const auto fill = [&]() {
        const QSignalBlocker quiet(table);
        const int current = table->currentRow();
        const auto now = session_.Configurations();
        const ParameterUnits units(session_);
        QStringList headings{tr("Configuration")};
        for (const auto& name : now.parameters) {
            headings << QString::fromStdString(name);
        }
        for (const auto& id : now.features) {
            const auto feature = session_.GetFeature(id);
            headings << (feature ? NameOf(*feature) : QString::fromStdString(id));
        }
        for (const auto& property : now.properties) {
            headings << (property == document::kMaterialColumn     ? tr("Material")
                         : property == document::kAppearanceColumn ? tr("Appearance")
                                                                   : QString::fromStdString(property));
        }
        for (const auto& id : now.components) {
            const auto feature = session_.GetFeature(id);
            headings << tr("Version of %1").arg(feature ? NameOf(*feature) : QString::fromStdString(id));
        }
        headings << tr("Result");
        table->clear();
        table->setColumnCount(static_cast<int>(headings.size()));
        table->setHorizontalHeaderLabels(headings);
        table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
        table->horizontalHeader()->setStretchLastSection(true);
        table->setRowCount(static_cast<int>(now.rows.size()));
        for (int r = 0; r < table->rowCount(); ++r) {
            const auto& row = now.rows[static_cast<std::size_t>(r)];
            int c = 0;
            auto* name = new QTableWidgetItem(QString::fromStdString(row.name));
            name->setData(Qt::UserRole, name->text());
            if (row.name == now.active) {
                QFont bold = table->font();
                bold.setBold(true);
                name->setFont(bold);
                name->setToolTip(tr("The model shows this one"));
            }
            table->setItem(r, c++, name);
            for (const auto& parameter : now.parameters) {
                table->setItem(r, c++, new QTableWidgetItem(units.Shown(row.parameters.at(parameter), units.KindOf(parameter))));
            }
            for (const auto& id : now.features) {
                auto* cell = new QTableWidgetItem;
                cell->setFlags((cell->flags() | Qt::ItemIsUserCheckable) & ~Qt::ItemIsEditable);
                cell->setCheckState(row.suppressed.at(id) ? Qt::Unchecked : Qt::Checked);
                table->setItem(r, c++, cell);
            }
            const auto materialCell = row.properties.find(document::kMaterialColumn);
            const std::string material = materialCell == row.properties.end() || materialCell->second.empty() ? activeMaterial_.name : materialCell->second;
            for (const auto& property : now.properties) {
                if (!document::IsLookColumn(property)) {
                    table->setItem(r, c++, new QTableWidgetItem(QString::fromStdString(row.properties.at(property))));
                    continue;
                }
                auto* choice = property == document::kMaterialColumn
                                   ? materialChoice(row.name, material)
                                   : appearanceChoice(row.name, material, row.properties.at(property));
                table->setItem(r, c, new QTableWidgetItem); // Gives the row its height
                table->setCellWidget(r, c++, choice);
            }
            for (const auto& id : now.components) {
                table->setItem(r, c, new QTableWidgetItem);
                table->setCellWidget(r, c++, versionChoice(row.name, id, row.versions.at(id)));
            }
            const auto found = results.find(row.name);
            auto* result = new QTableWidgetItem(found == results.end() ? QString() : found->second.second);
            result->setFlags(result->flags() & ~Qt::ItemIsEditable);
            result->setToolTip(result->text());
            if (found != results.end() && !found->second.first) {
                result->setForeground(CurrentTheme().error);
            }
            table->setItem(r, c, result);
        }
        if (table->rowCount() > 0) {
            table->setCurrentCell(std::clamp(current, 0, table->rowCount() - 1), 0);
        }
        for (auto* button : {remove, use, check, exportAll, save}) {
            button->setEnabled(table->rowCount() > 0);
        }
    };
    const auto say = [&](const QString& text) { problem->setText(text); };
    const auto changed = [&](const document::CommandResult& result) {
        say(result.ok ? QString() : QString::fromStdString(result.error));
        if (result.ok) {
            results.clear();
            emit DocumentMutated();
        }
        fill(); // Also takes back what was refused
        return result.ok;
    };
    setProperty = [&](const std::string& row, const std::string& property, const std::string& value) {
        // The table must not be filled again while a list in it still handles the click.
        QMetaObject::invokeMethod(&dialog, [&, row, property, value]() {
            auto next = session_.Configurations();
            auto* changedRow = next.Find(row);
            if (!changedRow) {
                return;
            }
            changedRow->properties[property] = value;
            if (property == document::kMaterialColumn && Contains(next.properties, std::string(document::kAppearanceColumn))) {
                // The usual finish of the new material
                changedRow->properties[document::kAppearanceColumn] = AppearancesFor(MaterialNamed(value)).front().id.toStdString();
            }
            changed(session_.SetConfigurations(next));
        }, Qt::QueuedConnection);
    };
    changeLater = [&](const std::function<void(ConfigurationTable&)>& change) {
        QMetaObject::invokeMethod(&dialog, [&, change]() {
            auto next = session_.Configurations();
            change(next);
            changed(session_.SetConfigurations(next));
        }, Qt::QueuedConnection);
    };
    const auto rowName = [&](int row) { return table->item(row, 0)->data(Qt::UserRole).toString().toStdString(); };

    connect(columnMenu, &QMenu::aboutToShow, &dialog, [&]() {
        columnMenu->clear();
        const auto now = session_.Configurations();
        const auto addColumn = [&](const QString& text, bool on, std::vector<std::string> ConfigurationTable::* list,
                                   const std::string& item) {
            auto* action = columnMenu->addAction(text);
            action->setCheckable(true);
            action->setChecked(on);
            connect(action, &QAction::triggered, &dialog, [&, list, item]() {
                auto next = session_.Configurations();
                if (next.rows.empty()) {
                    next.rows.push_back({FreeName(next), {}, {}});
                }
                Toggle(next.*list, item);
                changed(session_.SetConfigurations(next));
            });
        };
        columnMenu->addSection(tr("Parameters"));
        for (const auto& p : session_.ListGlobalParameters()) {
            addColumn(QString::fromStdString(p.name), Contains(now.parameters, p.name), &ConfigurationTable::parameters, p.name);
        }
        columnMenu->addSection(tr("Look and Weight"));
        const auto addLook = [&](const QString& text, const std::string& property, const std::string& start) {
            auto* action = columnMenu->addAction(text);
            action->setCheckable(true);
            action->setChecked(Contains(now.properties, property));
            connect(action, &QAction::triggered, &dialog, [&, name = property, start]() {
                auto next = session_.Configurations();
                if (next.rows.empty()) {
                    next.rows.push_back({FreeName(next), {}, {}});
                }
                Toggle(next.properties, name);
                for (auto& row : next.rows) {
                    const auto material = row.properties.find(document::kMaterialColumn);
                    const bool isOther = material != row.properties.end() && material->second != activeMaterial_.name && !material->second.empty();
                    row.properties[name] = name == document::kAppearanceColumn && isOther
                                               ? AppearancesFor(MaterialNamed(material->second)).front().id.toStdString()
                                               : start;
                }
                changed(session_.SetConfigurations(next));
            });
        };
        addLook(tr("Material"), document::kMaterialColumn, activeMaterial_.name);
        addLook(tr("Appearance"), document::kAppearanceColumn, activeAppearanceId_.toStdString());
        const auto features = session_.ListFeatures();
        auto* texts = columnMenu->addMenu(tr("Properties"));
        const auto addText = [&](const std::string& name) {
            auto* action = texts->addAction(QString::fromStdString(name));
            action->setCheckable(true);
            action->setChecked(Contains(now.properties, name));
            connect(action, &QAction::triggered, &dialog, [&, name]() {
                changeLater([name](ConfigurationTable& next) {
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
        for (const auto& own : document::ParseProjectProperties(session_.Record(document::kProjectRecord)).own) {
            addText(own.name);
        }
        if (std::any_of(features.begin(), features.end(), [](const auto& f) { return f.component && !f.component->configurations.empty(); })) {
            columnMenu->addSection(tr("Versions of Parts"));
            for (const auto& f : features) {
                if (f.component && !f.component->configurations.empty()) {
                    addColumn(NameOf(f), Contains(now.components, f.id), &ConfigurationTable::components, f.id);
                }
            }
        }
        columnMenu->addSection(tr("Features"));
        for (const auto& f : session_.ListFeatures()) {
            addColumn(NameOf(f), Contains(now.features, f.id), &ConfigurationTable::features, f.id);
        }
    });
    connect(table, &QTableWidget::itemChanged, &dialog, [&](QTableWidgetItem* item) {
        // The table must not be filled again while it still handles this item.
        QMetaObject::invokeMethod(&dialog, [&, name = rowName(item->row()), column = item->column(),
                                            text = item->text().trimmed().toStdString(),
                                            included = item->checkState() == Qt::Checked]() {
            auto next = session_.Configurations();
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
                const ParameterUnits units(session_);
                auto& formula = row->parameters[next.parameters[index]];
                formula = units.FormulaFor(QString::fromStdString(text), units.KindOf(next.parameters[index]), {formula});
            } else if (index - next.parameters.size() < next.features.size()) {
                row->suppressed[next.features[index - next.parameters.size()]] = !included;
            } else if (const auto at = index - next.parameters.size() - next.features.size(); at < next.properties.size()) {
                row->properties[next.properties[at]] = text;
            }
            changed(session_.SetConfigurations(next));
        }, Qt::QueuedConnection);
    });
    connect(add, &QPushButton::clicked, &dialog, [&]() {
        auto next = session_.Configurations();
        if (next.rows.empty()) {
            for (const auto& p : session_.ListGlobalParameters()) {
                next.parameters.push_back(p.name);
            }
        }
        document::Configuration row;
        if (const auto* like = next.Find(table->currentRow() < 0 ? next.active : rowName(table->currentRow()))) {
            row = *like;
        }
        row.name = FreeName(next);
        next.rows.push_back(row);
        if (changed(session_.SetConfigurations(next))) {
            table->setCurrentCell(table->rowCount() - 1, 0);
            table->editItem(table->item(table->rowCount() - 1, 0));
        }
    });
    connect(remove, &QPushButton::clicked, &dialog, [&]() {
        if (const int row = table->currentRow(); row >= 0) {
            auto next = session_.Configurations();
            next.rows.erase(next.rows.begin() + row);
            changed(session_.SetConfigurations(next));
        }
    });
    connect(use, &QPushButton::clicked, &dialog, [&]() {
        if (const int row = table->currentRow(); row >= 0) {
            changed(session_.ActivateConfiguration(rowName(row)));
        }
    });

    /// Builds every configuration in a copy of the document and hands it to `each`.
    const auto build = [&](const QString& title, const std::function<QString(const document::ICommandSession&, const std::string&)>& each) {
        const auto now = session_.Configurations();
        const auto copy = session_.Copy();
        QProgressDialog progress(title, tr("Cancel"), 0, static_cast<int>(now.rows.size()), &dialog);
        progress.setObjectName(QStringLiteral("configurationProgress"));
        progress.setWindowModality(Qt::WindowModal);
        results.clear();
        int good = 0;
        for (const auto& row : now.rows) {
            progress.setValue(static_cast<int>(results.size()));
            if (progress.wasCanceled()) {
                break;
            }
            const auto made = copy->ActivateConfiguration(row.name);
            const QString error = made.ok ? each(*copy, row.name) : QString::fromStdString(made.error);
            good += error.isEmpty() ? 1 : 0;
            results[row.name] = {error.isEmpty(), error.isEmpty() ? Summary(*copy) : error};
        }
        fill();
        const auto bad = static_cast<int>(results.size()) - good;
        say(bad == 0 ? QString() : tr("%1 of %2 configurations do not work. See the last column.").arg(bad).arg(results.size()));
        return good;
    };
    connect(check, &QPushButton::clicked, &dialog, [&]() {
        build(tr("Building every configuration..."), [](const auto&, const auto&) { return QString(); });
    });
    const auto exportTo = [&](const QString& ending) {
        const QString folder = files::ExistingDirectory(&dialog, tr("Export All"), FolderWith(documentPath_));
        if (folder.isEmpty()) {
            return;
        }
        std::set<QString> used;
        const int count = build(tr("Exporting every configuration..."), [&](const document::ICommandSession& part, const std::string& row) {
            QString base = documentName_ + QStringLiteral(" - ") + QString::fromStdString(row);
            static const QRegularExpression kNotInFileNames(QStringLiteral("[<>:\"/\\\\|?*\\x00-\\x1f]"));
            base.replace(kNotInFileNames, QStringLiteral("_"));
            QString name = base;
            for (int number = 2; !used.insert(name.toLower()).second; ++number) {
                name = base + QStringLiteral(" (%1)").arg(number);
            }
            auto file = ToPath(QDir(folder).filePath(name + QLatin1Char('.') + ending));
            auto written = kernel::Result<bool>::Failure(tr("This build cannot export files.").toStdString());
            if (ending == QLatin1String("spark3d")) {
                auto state = part.ExportState();
                StoreMaterial(state);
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
                return tr("It has no bodies.");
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
        emit StatusMessage(tr("Exported %1 configurations to %2.").arg(count).arg(folder));
    };
    for (const auto& [text, ending] : {std::pair{tr("STEP Files..."), "step"}, std::pair{tr("STL Files..."), "stl"},
                                       std::pair{tr("3MF Files..."), "3mf"}, std::pair{tr("Spark Designer Documents..."), "spark3d"}}) {
        auto* action = exportMenu->addAction(text, &dialog, [&, kind = QString::fromLatin1(ending)]() { exportTo(kind); });
        action->setObjectName(QStringLiteral("export_") + QString::fromLatin1(ending));
    }

    const QString kinds = document::CanUseExcelFiles() ? tr("Spreadsheets (*.xlsx *.csv)") : tr("CSV Files (*.csv)");
    connect(read, &QPushButton::clicked, &dialog, [&]() {
        const QString file = files::OpenFileName(&dialog, tr("Read Spreadsheet"), FolderWith(documentPath_), kinds);
        if (file.isEmpty()) {
            return;
        }
        auto found = document::ReadConfigurationSheet(ToPath(PickedFile(file).ReadablePath()), session_.ListFeatures());
        if (!found) {
            say(tr("%1 was not used. %2").arg(NameWithEnding(file), QString::fromStdString(found.error)));
            return;
        }
        found.value.active = session_.Configurations().active;
        changed(session_.SetConfigurations(found.value));
    });
    connect(save, &QPushButton::clicked, &dialog, [&]() {
        files::Dialog files(&dialog, tr("Save as Spreadsheet"), FolderWith(documentPath_),
                            document::CanUseExcelFiles() ? tr("Excel Files (*.xlsx);;CSV Files (*.csv)") : tr("CSV Files (*.csv)"));
        files.setAcceptMode(QFileDialog::AcceptSave);
        const QString usual = document::CanUseExcelFiles() ? QStringLiteral("xlsx") : QStringLiteral("csv");
        files.SetEnding(usual);
        connect(&files, &QFileDialog::filterSelected, &files, [&](const QString& chosen) {
            files.SetEnding(chosen.contains(QLatin1String("*.csv")) ? QStringLiteral("csv") : usual);
        });
        files.selectFile(documentName_ + tr(" Configurations") + QLatin1Char('.') + usual);
        if (files.exec() != QDialog::Accepted || files.selectedFiles().isEmpty()) {
            return;
        }
        const auto written = WritePickedFile(files.selectedFiles().front(), [this](const std::filesystem::path& path) {
            return document::WriteConfigurationSheet(session_.Configurations(), session_.ListFeatures(), path);
        });
        say(written ? QString() : QString::fromStdString(written.error));
    });
    connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
    fill();
    dialog.exec();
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
