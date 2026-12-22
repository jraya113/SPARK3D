#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "material_catalog.hpp"
#include "parameter_dialog.hpp"
#include "picked_file.hpp"
#include "ribbon_builder.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/ui/shell/command_registry.hpp"

#ifdef SPARK3D_HAS_PRESENTATION
#include "document_exports.hpp"
#include "spark3d/io/io_pipeline.hpp"
#endif

#include <QAction>
#include <QComboBox>
#include <QCompleter>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QHeaderView>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <map>
#include <string>

namespace spark3d::ui::desktop {

QMenu* DesktopWorkspace::BuildFileMenu(QWidget* parent) {
    auto* menu = new QMenu(parent);
    const auto add = [this, menu](const char* name, const QString& text, const char* icon, auto run) {
        auto* action = menu->addAction(text, this, [this, run]() { ParameterDialog::RunCommand(this, run); });
        action->setObjectName(QString::fromLatin1(name));
        SetThemedIcon(action, QString::fromLatin1(icon));
    };
    add("newPartAction", tr("New Part"), "new-part", [this]() { OnNewPart(); });
    add("newAssemblyAction", tr("New Assembly"), "new-assembly", [this]() { OnNewAssembly(); });
    add("newDrawingAction", tr("New Drawing"), "new-drawing", [this]() { OnNewDrawing(); });
    add("newPresentationAction", tr("New Presentation"), "new-presentation", [this]() { OnNewPresentation(); });
    menu->addSeparator();
    add("openAction", tr("Open..."), "open", [this]() { OnOpen(); });
    add("saveAction", tr("Save"), "save", [this]() { OnSave(); });
    add("saveAsAction", tr("Save As..."), "save-as", [this]() { OnSaveAs(); });
    menu->addSeparator();
    add("exportStlAction", tr("Export STL (3D Print)..."), "export-stl", [this]() { OnExportStl(); });
    add("exportStepAction", tr("Export STEP..."), "export-step", [this]() { OnExportStep(); });
    menu->addSeparator();
    add("propertiesAction", tr("Parameters..."), "parameters", [this]() { OnShowParameterTable(); });
    return menu;
}

void DesktopWorkspace::BuildQuickAccessToolbar() {
    auto* qat = new QToolBar(tr("Quick Access Toolbar"), this);
    qat->setObjectName(QStringLiteral("InventorQAT"));
    qat->setMovable(false);
    qat->setFloatable(false);

    const auto addButton = [qat](const char* name, const char* icon, const QString& tip) {
        auto* button = new QToolButton(qat);
        button->setObjectName(QString::fromLatin1(name));
        button->setToolTip(tip);
        button->setFocusPolicy(Qt::NoFocus);
        SetThemedIcon(button, QString::fromLatin1(icon), 18);
        qat->addWidget(button);
        return button;
    };
    const auto addCommand = [this, addButton](const char* name, const char* icon, const char* command) {
        const QString id = QString::fromLatin1(command);
        connect(addButton(name, icon, CommandTip(id)), &QToolButton::clicked, this,
                [this, id]() { ExecuteRegistryCommand(id); });
    };

    auto* badge = new QLabel(QStringLiteral("S"), qat);
    badge->setObjectName(QStringLiteral("appBadge"));
    qat->addWidget(badge);
    auto* newButton = addButton("newButton", "new", tr("New document"));
    newButton->setPopupMode(QToolButton::InstantPopup);
    auto* newMenu = new QMenu(newButton);
    struct NewDocument {
        QString text;
        void (DesktopWorkspace::*run)();
    };
    for (const auto& [text, run] : {NewDocument{tr("New Part"), &DesktopWorkspace::OnNewPart},
                                    NewDocument{tr("New Assembly"), &DesktopWorkspace::OnNewAssembly},
                                    NewDocument{tr("New Drawing"), &DesktopWorkspace::OnNewDrawing},
                                    NewDocument{tr("New Presentation"), &DesktopWorkspace::OnNewPresentation}}) {
        newMenu->addAction(text, this, [this, member = run]() {
            ParameterDialog::RunCommand(this, [this, member]() { (this->*member)(); });
        });
    }
    newButton->setMenu(newMenu);
    addCommand("openButton", "open", "file.open");
    addCommand("saveButton", "save", "file.save");
    qat->addSeparator();
    addCommand("undoButton", "undo", "edit.undo");
    addCommand("redoButton", "redo", "edit.redo");
    qat->addSeparator();
    addCommand("homeViewButton", "home-view", "view.iso");

    filterChoice_ = new QComboBox(qat);
    filterChoice_->setObjectName(QStringLiteral("selectionFilter"));
    filterChoice_->addItems({tr("Faces and Edges"), tr("Faces"), tr("Edges"), tr("Bodies")});
    filterChoice_->setToolTip(tr("What a click in the 3D view selects"));
    connect(filterChoice_, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (viewport_) {
            viewport_->SetSelectionFilter(static_cast<viewport::SelectionFilter>(index));
        }
    });
    qat->addWidget(filterChoice_);
    qat->addSeparator();

    // Coupled, so that Appearance only offers finishes that the selected Material can have
    materialCombo_ = new QComboBox(qat);
    materialCombo_->setObjectName(QStringLiteral("materialChoice"));
    for (const auto& m : MaterialCatalog()) {
        materialCombo_->addItem(QString::fromLatin1(m.name));
    }
    materialCombo_->setToolTip(tr("Physical Material (updates density and compatible Appearances)"));
    materialCombo_->setFixedWidth(130);
    connect(materialCombo_, &QComboBox::currentIndexChanged,
            this, &DesktopWorkspace::OnMaterialChanged);
    qat->addWidget(materialCombo_);

    appearanceCombo_ = new QComboBox(qat);
    appearanceCombo_->setObjectName(QStringLiteral("appearanceChoice"));
    appearanceCombo_->setToolTip(tr("Appearance (filtered to finishes compatible with selected Material)"));
    appearanceCombo_->setFixedWidth(150);
    connect(appearanceCombo_, &QComboBox::currentIndexChanged,
            this, &DesktopWorkspace::OnAppearanceChanged);
    qat->addWidget(appearanceCombo_);

    // Populate initial compatible appearances for Generic material.
    OnMaterialChanged(0);

    titleLabel_ = new QLabel(qat);
    titleLabel_->setObjectName(QStringLiteral("documentTitle"));
    titleLabel_->setAlignment(Qt::AlignCenter);
    titleLabel_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    titleLabel_->setMinimumWidth(1); // Gives way to the buttons
    qat->addWidget(titleLabel_);

    auto* search = new QLineEdit(qat);
    search->setObjectName(QStringLiteral("commandSearch"));
    search->setPlaceholderText(tr("Search commands"));
    search->setClearButtonEnabled(true);
    search->setFixedWidth(190);
    qat->addWidget(search);
    addCommand("tabletModeButton", "desktop-tablet", "ui.toggle_mode");

    addToolBar(Qt::TopToolBarArea, qat);
    addToolBarBreak(Qt::TopToolBarArea);
}

void DesktopWorkspace::BuildCommandSearch(QLineEdit* search) {
    std::map<QString, QToolButton*> found;
    for (int i = 0; i < ribbon_->count(); ++i) {
        for (auto* button : ribbon_->widget(i)->findChildren<QToolButton*>()) {
            if (!button->objectName().isEmpty()) {
                QString text = button->text();
                text.replace(QLatin1Char('\n'), QLatin1Char(' '));
                found.emplace(tr("%1 (%2)").arg(text, ribbon_->tabText(i)), button);
            }
        }
    }
    QStringList names;
    for (const auto& [name, button] : found) {
        names << name;
    }
    auto* completer = new QCompleter(names, search);
    completer->setCaseSensitivity(Qt::CaseInsensitive);
    completer->setFilterMode(Qt::MatchContains);
    search->setCompleter(completer);
    const auto run = [this, search, found](const QString& name) {
        const auto match = found.find(name);
        if (match == found.end()) {
            return;
        }
        // The completer writes the name into the field after this.
        QTimer::singleShot(0, search, &QLineEdit::clear);
        viewportHost_->setFocus();
        if (match->second->isEnabled() && ribbon_->isEnabled()) {
            match->second->click();
        } else {
            Refuse(tr("%1 cannot be used right now.").arg(name));
        }
    };
    connect(completer, qOverload<const QString&>(&QCompleter::activated), this, run);
    connect(search, &QLineEdit::returnPressed, this, [completer, search, run]() {
        // Enter takes the first match, unless the list already ran one.
        completer->setCompletionPrefix(search->text());
        if (!search->text().isEmpty() && completer->completionCount() > 0) {
            run(completer->currentCompletion());
        }
    });
}

QString DesktopWorkspace::CommandLabel(const QString& commandId) {
    const auto* command = shell::CommandRegistry::Instance().FindById(commandId.toStdString());
    return command ? QString::fromStdString(command->label) : commandId;
}

QString DesktopWorkspace::CommandTip(const QString& commandId) {
    const auto* command = shell::CommandRegistry::Instance().FindById(commandId.toStdString());
    if (!command || command->shortcut.empty()) {
        return CommandLabel(commandId);
    }
    return tr("%1 (%2)").arg(CommandLabel(commandId), QString::fromStdString(command->shortcut));
}

void DesktopWorkspace::ExecuteRegistryCommand(const QString& commandId) {
    const std::string id = commandId.toStdString();
    if (id.starts_with("view.") && !inSketch_) {
        RunViewCommand(id); // Works while a command panel is open.
        return;
    }
    ParameterDialog::RunCommand(this, [this, id]() { RunRegistryCommand(id); });
}

void DesktopWorkspace::RunRegistryCommand(const std::string& id) {
    miniToolbar_->hide();
    static const std::map<std::string, void (DesktopWorkspace::*)()> kCommands{
        {"file.new", &DesktopWorkspace::OnNewPart},
        {"file.open", &DesktopWorkspace::OnOpen},
        {"file.export_step", &DesktopWorkspace::OnExportStep},
        {"file.export_stl", &DesktopWorkspace::OnExportStl},
        {"edit.undo", &DesktopWorkspace::OnUndo},
        {"edit.redo", &DesktopWorkspace::OnRedo},
        {"sketch.on_face", &DesktopWorkspace::OnStartFaceSketch},
        {"model.extrude", &DesktopWorkspace::OnExtrude},
        {"model.revolve", &DesktopWorkspace::OnRevolve},
        {"model.sweep", &DesktopWorkspace::OnSweep},
        {"model.loft", &DesktopWorkspace::OnLoft},
        {"model.rib", &DesktopWorkspace::OnRib},
        {"model.hole", &DesktopWorkspace::OnHoleWizard},
        {"model.fillet", &DesktopWorkspace::OnFilletSelected},
        {"model.chamfer", &DesktopWorkspace::OnChamferSelected},
        {"model.shell", &DesktopWorkspace::OnShellSelected},
        {"model.draft", &DesktopWorkspace::OnDraft},
        {"model.thread", &DesktopWorkspace::OnThread},
        {"model.offset_face", &DesktopWorkspace::OnPushPullSelected},
        {"model.delete_heal", &DesktopWorkspace::OnDeleteFaceHeal},
        {"model.work_plane", &DesktopWorkspace::OnWorkPlane},
        {"model.work_axis", &DesktopWorkspace::OnWorkAxis},
        {"model.work_point", &DesktopWorkspace::OnWorkPoint},
        {"model.pattern_rect", &DesktopWorkspace::OnRectangularPattern},
        {"model.pattern_circ", &DesktopWorkspace::OnCircularPattern},
        {"model.mirror", &DesktopWorkspace::OnMirror},
        {"model.edit_feature", &DesktopWorkspace::OnEditFeature},
        {"asm.place", &DesktopWorkspace::OnPlaceComponent},
        {"asm.joint", &DesktopWorkspace::OnJoint},
        {"asm.align", &DesktopWorkspace::OnConstrain},
        {"tools.measure", &DesktopWorkspace::OnMeasure},
    };
    if (id == "ui.toggle_mode") {
        emit ModeSwitchRequested();
        return;
    }
    if (id == "edit.repeat") {
        if (!lastCommand_.isEmpty()) {
            RunRegistryCommand(lastCommand_.toStdString());
        }
        return;
    }
    if (id == "file.save") {
        OnSave();
        return;
    }
    if (id == "file.save_as") {
        OnSaveAs();
        return;
    }
    ClearError();
    if (inSketch_) {
        if (id == "edit.undo" || id == "edit.redo") { SketchUndo(id == "edit.redo"); return; }
        if (id == "view.fit_all") { FitSketch(); return; }
        if (id == "sketch.finish") { OnFinishSketch(); return; }
        if (id == "sketch.cancel") { OnCancelSketch(); return; }
        lastCommand_ = QString::fromStdString(id);
        if (RunSketchCommand(id)) { return; }
        if (!id.starts_with("file.")) {
            Refuse(tr("Finish the sketch first."));
            return;
        }
    }
    const auto command = kCommands.find(id);
    if (command == kCommands.end()) {
        Refuse(id.starts_with("sketch.") ? tr("Start a sketch first.") : tr("This command is not available yet."));
        return;
    }
    if (id.starts_with("model.") || id.starts_with("asm.") || id == "sketch.on_face") {
        ShowHome(false);
        lastCommand_ = QString::fromStdString(id);
    }
    (this->*command->second)();
}

void DesktopWorkspace::BuildShortcuts() {
    for (const auto& command : shell::CommandRegistry::Instance().AllCommands()) {
        if (command.shortcut.empty() || command.id == "ui.toggle_mode") {
            continue; // The shell owns the mode switch, because it must work in tablet mode too.
        }
        const QString id = QString::fromStdString(command.id);
        auto* action = new QAction(QString::fromStdString(command.label), this);
        action->setObjectName(id);
        action->setShortcut(QKeySequence(QString::fromStdString(command.shortcut)));
        // The tablet workspace is in the same window, so stay silent while it is shown.
        action->setShortcutContext(Qt::WidgetWithChildrenShortcut);
        if (command.id == "sketch.finish") {
            connect(action, &QAction::triggered, this, &DesktopWorkspace::OnSketchEscape);
        } else if (command.id == "model.delete_heal") {
            connect(action, &QAction::triggered, this, [this, id]() {
                if (const QString feature = FocusedFeature(); !feature.isEmpty()) {
                    ParameterDialog::RunCommand(this, [this, feature]() { DeleteFeature(feature); });
                } else {
                    ExecuteRegistryCommand(id);
                }
            });
        } else {
            connect(action, &QAction::triggered, this, [this, id]() { ExecuteRegistryCommand(id); });
        }
        addAction(action);
        if (command.sketchOnly) {
            action->setEnabled(false);
            sketchShortcuts_.push_back(action);
        } else if (!command.id.starts_with("file.") && !command.id.starts_with("edit.") &&
                   command.id != "view.fit_all") {
            modelShortcuts_.push_back(action); // Delete, for one, belongs to the sketch while one is open.
        }
    }
}

void DesktopWorkspace::OnNewPart() {
    if (StartNewDocument(tr("Part%1"))) {
        SelectRibbonTabByName(tr("3D Model"));
    }
}

void DesktopWorkspace::OnNewAssembly() {
    if (StartNewDocument(tr("Assembly%1"))) {
        SelectRibbonTabByName(tr("Assemble"));
    }
}

void DesktopWorkspace::OnNewDrawing() {
    if (!OnFinishSketch()) {
        return;
    }
    ShowHome(false);
    SelectRibbonTabByName(tr("Drawing"));
    emit StatusMessage(tr("Drawings show the current model."));
}

void DesktopWorkspace::OnNewPresentation() {
    if (!OnFinishSketch()) {
        return;
    }
    ShowHome(false);
    SelectRibbonTabByName(tr("Presentation"));
    emit StatusMessage(tr("Presentations show the current model."));
}

void DesktopWorkspace::OnUndo() {
    Report(session_.Undo(), tr("Undid last operation."));
}

void DesktopWorkspace::OnRedo() {
    Report(session_.Redo(), tr("Redid operation."));
}

void DesktopWorkspace::OnShowParameterTable() {
    auto* docSession = dynamic_cast<document::DocumentSession*>(&session_);
    if (!docSession) {
        emit StatusMessage(tr("fx Parameter Table unavailable for this session type."));
        return;
    }
    QDialog dlg(this, Qt::Tool | Qt::WindowStaysOnTopHint);
    dlg.setWindowTitle(tr("Parameters (Always on Top)"));
    dlg.resize(520, 340);
    auto* layout = new QVBoxLayout(&dlg);
    auto* table = new QTableWidget(&dlg);
    table->setColumnCount(3);
    table->setHorizontalHeaderLabels({tr("Name"), tr("Expression"), tr("Value")});
    table->horizontalHeader()->setStretchLastSection(true);
    const auto params = docSession->ListGlobalParameters();
    table->setRowCount(static_cast<int>(params.size()) + 1);
    for (int i = 0; i < static_cast<int>(params.size()); ++i) {
        table->setItem(i, 0, new QTableWidgetItem(QString::fromStdString(params[i].name)));
        table->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(params[i].expression)));
        table->setItem(i, 2, new QTableWidgetItem(QString::number(params[i].value)));
    }
    layout->addWidget(table);
    auto* btns = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    connect(btns, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    layout->addWidget(btns);
    if (dlg.exec() == QDialog::Accepted) {
        bool mutated = false;
        QStringList errors;
        for (int r = 0; r < table->rowCount(); ++r) {
            const auto* nItem = table->item(r, 0);
            const auto* eItem = table->item(r, 1);
            if (nItem && eItem && !nItem->text().trimmed().isEmpty() && !eItem->text().trimmed().isEmpty()) {
                const auto res = docSession->SetGlobalParameter(
                    nItem->text().trimmed().toStdString(),
                    eItem->text().trimmed().toStdString());
                if (res.ok) {
                    mutated = true;
                } else {
                    errors << nItem->text().trimmed() + QStringLiteral(": ") + QString::fromStdString(res.error);
                }
            }
        }
        if (!errors.isEmpty()) {
            Refuse(tr("Some parameters were not changed. %1").arg(errors.join(QStringLiteral("; "))));
        } else if (mutated) {
            ClearError();
            emit StatusMessage(tr("fx Parameter Table evaluated and propagated."));
        }
        if (mutated) {
            emit DocumentMutated();
        }
    }
}

bool DesktopWorkspace::RequireBodies() {
    if (session_.ListBodies().empty()) {
        Refuse(tr("Add a body first."));
        return false;
    }
    return true;
}

void DesktopWorkspace::ReportFile(const kernel::Result<bool>& result, const QString& success) {
    if (!result.ok) {
        Refuse(QString::fromStdString(result.error));
        return;
    }
    ClearError();
    emit StatusMessage(success);
}

void DesktopWorkspace::OnExportStl() {
#ifdef SPARK3D_HAS_PRESENTATION
    if (!RequireBodies()) {
        return;
    }
    const QString file = QFileDialog::getSaveFileName(
        this, tr("Export STL"), QStringLiteral("part.stl"), tr("STL Files (*.stl)"));
    if (file.isEmpty()) {
        return;
    }
    const auto shape = AllBodies(session_);
    if (!shape) {
        Refuse(QString::fromStdString(shape.error));
        return;
    }
    ReportFile(WritePickedFile(file, [&](const std::filesystem::path& path) {
                   return io::IoPipeline::ExportStl(shape.value, path, true);
               }),
               tr("Exported %1 bodies to %2.").arg(session_.ListBodies().size()).arg(file));
#else
    Refuse(tr("This build cannot export files."));
#endif
}

void DesktopWorkspace::OnExportStep() {
#ifdef SPARK3D_HAS_PRESENTATION
    if (!RequireBodies()) {
        return;
    }
    const QString file = QFileDialog::getSaveFileName(
        this, tr("Export STEP"), QStringLiteral("part.step"), tr("STEP Files (*.step *.stp)"));
    if (file.isEmpty()) {
        return;
    }
    ReportFile(WritePickedFile(file, [&](const std::filesystem::path& path) {
                   return io::IoPipeline::ExportStep(AssemblyOf(session_, "SPARK3D_Part"), path);
               }),
               tr("Exported STEP: %1").arg(file));
#else
    Refuse(tr("This build cannot export files."));
#endif
}

} // namespace spark3d::ui::desktop
