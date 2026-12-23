#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "drawing_canvas.hpp"
#include "parameter_dialog.hpp"
#include "picked_file.hpp"
#include "render_page.hpp"
#include "ribbon_builder.hpp"
#include "section_tool.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/ui/help/about_window.hpp"
#include "spark3d/ui/help/help_popup.hpp"
#include "spark3d/ui/icons/icon_library.hpp"
#include "spark3d/ui/shell/command_registry.hpp"

#ifdef SPARK3D_HAS_PRESENTATION
#include "document_exports.hpp"
#include "spark3d/io/io_pipeline.hpp"
#endif

#include <QAction>
#include <QAbstractItemView>
#include <QComboBox>
#include <QCompleter>
#include <QDialog>
#include <QFileDialog>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QTabWidget>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <map>
#include <set>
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
    add("saveAsPresentationAction", tr("Save as Presentation..."), "new-presentation", [this]() { OnSaveAsPresentation(); });
    add("closeAction", tr("Close"), "close-document", [this]() { OnCloseDocument(); });
    add("automaticSavingAction", tr("Automatic Saving..."), "automatic-saving", [this]() { OnAutomaticSaving(); });
    menu->addSeparator();
    add("importAction", tr("Import..."), "import-model", [this]() { OnImport(); });
    add("exportAction", tr("Export..."), "export", [this]() { OnExportModel(); });
    add("exportStlAction", tr("Export STL (3D Print)..."), "export-stl", [this]() { OnExportStl(); });
    add("exportStepAction", tr("Export STEP..."), "export-step", [this]() { OnExportStep(); });
    menu->addSeparator();
    add("unitsAction", tr("Document Units..."), "units", [this]() { OnDocumentUnits(); });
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

    auto* badge = new QLabel(qat);
    badge->setPixmap(icons::AppIcon().pixmap(QSize(24, 24), devicePixelRatioF()));
    badge->setObjectName(QStringLiteral("appBadge"));
    qat->addWidget(badge);
    auto* newButton = addButton("newButton", "new", tr("New document"));
    newButton->setPopupMode(QToolButton::InstantPopup);
    auto* newMenu = new QMenu(newButton);
    struct NewDocument {
        const char* name;
        QString text;
        void (DesktopWorkspace::*run)();
    };
    for (const auto& [name, text, run] : {NewDocument{"menu.newPart", tr("New Part"), &DesktopWorkspace::OnNewPart},
                                    NewDocument{"menu.newAssembly", tr("New Assembly"), &DesktopWorkspace::OnNewAssembly},
                                    NewDocument{"menu.newDrawing", tr("New Drawing"), &DesktopWorkspace::OnNewDrawing},
                                    NewDocument{"menu.newPresentation", tr("New Presentation"), &DesktopWorkspace::OnNewPresentation}}) {
        auto* action = newMenu->addAction(text, this, [this, member = run]() {
            ParameterDialog::RunCommand(this, [this, member]() { (this->*member)(); });
        });
        action->setObjectName(QString::fromLatin1(name));
    }
    newButton->setMenu(newMenu);
    addCommand("openButton", "open", "file.open");
    addCommand("saveButton", "save", "file.save");
    qat->addSeparator();
    addCommand("undoButton", "undo", "edit.undo");
    addCommand("redoButton", "redo", "edit.redo");
    qat->addSeparator();
    addCommand("homeViewButton", "home-view", "view.iso");

    qat->addWidget(MakeFilterChoice(qat));
    auto* moreButton = addButton("selectMoreButton", "select-more", tr("Select more items that belong with the selected ones"));
    moreButton->setPopupMode(QToolButton::InstantPopup);
    auto* moreMenu = new QMenu(moreButton);
    connect(moreMenu, &QMenu::aboutToShow, this, [this, moreMenu]() { FillSelectMenu(*moreMenu); });
    moreButton->setMenu(moreMenu);
    qat->addSeparator();

    // Coupled, so that Appearance only offers finishes that the selected Material can have
    materialCombo_ = new QComboBox(qat);
    materialCombo_->setObjectName(QStringLiteral("materialChoice"));
    materialCombo_->setToolTip(tr("Material of the document. It sets the mass and the finishes to choose from."));
    materialCombo_->setFixedWidth(130);
    materialCombo_->view()->setMinimumWidth(240); // Shows long names whole
    connect(materialCombo_, &QComboBox::currentIndexChanged, this, &DesktopWorkspace::OnMaterialChanged);
    qat->addWidget(materialCombo_);

    appearanceCombo_ = new QComboBox(qat);
    appearanceCombo_->setObjectName(QStringLiteral("appearanceChoice"));
    appearanceCombo_->setToolTip(tr("Appearance (filtered to finishes compatible with selected Material)"));
    appearanceCombo_->setFixedWidth(150);
    connect(appearanceCombo_, &QComboBox::currentIndexChanged,
            this, &DesktopWorkspace::OnAppearanceChanged);
    qat->addWidget(appearanceCombo_);

    RestoreMaterial({});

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
    addCommand("helpButton", "help", "help.manual");
    addCommand("aboutButton", "about", "help.about");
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
            // A drawing command needs the sheet, a render command the picture, and all others need the model.
            const bool forDrawing = ribbon_->widget(drawingTabIndex_)->isAncestorOf(match->second);
            if (forDrawing) {
                ribbon_->setCurrentIndex(drawingTabIndex_);
            } else if (ribbon_->widget(sheetAnnotateTabIndex_)->isAncestorOf(match->second)) {
                ribbon_->setCurrentIndex(drawingTabIndex_); // The other tab comes with the sheet.
                ribbon_->setCurrentIndex(sheetAnnotateTabIndex_);
            } else if (ribbon_->widget(renderTabIndex_)->isAncestorOf(match->second)) {
                ribbon_->setCurrentIndex(renderTabIndex_);
            } else if (pdmTabIndex_ >= 0 && ribbon_->widget(pdmTabIndex_)->isAncestorOf(match->second)) {
                ribbon_->setCurrentIndex(pdmTabIndex_);
            } else {
                LeaveDrawing();
            }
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
    if (RunPanelCommand(commandId)) {
        return;
    }
    const std::string id = commandId.toStdString();
    if (id == "help.manual") {
        help_->OpenManualHere(); // Leaves an open command panel alone.
        return;
    }
    if (id == "select.other" || id == "select.more") {
        RunSelectCommand(id); // Leaves an open command panel alone.
        return;
    }
    if (id == "help.about") {
        help::OpenAbout();
        return;
    }
    if (drawingShown_ && (id == "view.fit_all" || id == "view.iso")) {
        drawingCanvas_->FitAll();
        return;
    }
    if (pdmShown_ && id.starts_with("view.")) {
        return; // The model is not to be seen.
    }
    if (renderShown_ && id.starts_with("view.")) {
        if (id == "view.fit_all") {
            renderPage_->FitAll();
        } else if (id == "view.iso") {
            renderPage_->ShowCorner();
        } else {
            Refuse(tr("Leave the Render tab first."));
        }
        return;
    }
    if (id.starts_with("view.")) {
        RunViewCommand(id); // Works while a command panel is open.
        return;
    }
    ParameterDialog::RunCommand(this, [this, id]() { RunRegistryCommand(id); });
}

void DesktopWorkspace::RunRegistryCommand(const std::string& id) {
    miniToolbar_->hide();
    if (!id.starts_with("tools.") && !id.starts_with("edit.") && !id.starts_with("file.save")) {
        sectionTool_->Finish();
    }
    if (id != "sketch.on_face" && !sectionTool_->IsRunning()) {
        ChoosePlane(false);
    }
    if (!inSketch_ || id == "sketch.cancel") {
        ForgetStart();
    }
    static const std::map<std::string, void (DesktopWorkspace::*)()> kCommands{
        {"file.new", &DesktopWorkspace::OnNewPart},
        {"file.open", &DesktopWorkspace::OnOpen},
        {"file.close", &DesktopWorkspace::OnCloseDocument},
        {"file.import", &DesktopWorkspace::OnImport},
        {"file.export", &DesktopWorkspace::OnExportModel},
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
        {"model.delete_heal", &DesktopWorkspace::OnDeleteFaceHeal},
        {"model.find_features", &DesktopWorkspace::OnFindFeatures},
        {"model.edit_form", &DesktopWorkspace::OnEditForm},
        {"model.edit_feature", &DesktopWorkspace::OnEditFeature},
        {"model.derive", &DesktopWorkspace::OnDerive},
        {"asm.as_built_joint", &DesktopWorkspace::OnAsBuiltJoint},
        {"asm.rigid_group", &DesktopWorkspace::OnRigidGroup},
        {"asm.contact_set", &DesktopWorkspace::OnContactSet},
        {"asm.joint_origin", &DesktopWorkspace::OnJointOrigin},
        {"asm.copy_with_joints", &DesktopWorkspace::OnCopyWithJoints},
        {"asm.fastener_stack", &DesktopWorkspace::OnFastenerStacks},
        {"asm.create", &DesktopWorkspace::OnCreateComponent},
        {"asm.edit_in_place", &DesktopWorkspace::OnEditInPlace},
        {"asm.surroundings", &DesktopWorkspace::OnToggleSurroundings},
        {"asm.make_part", &DesktopWorkspace::OnMakePart},
        {"asm.place", &DesktopWorkspace::OnPlaceComponent},
        {"asm.update", &DesktopWorkspace::OnUpdateComponents},
        {"asm.replace", &DesktopWorkspace::OnReplaceComponent},
        {"asm.open_part", &DesktopWorkspace::OnOpenPart},
        {"asm.explode", &DesktopWorkspace::OnExplodedView},
        {"asm.return", &DesktopWorkspace::OnReturnToAssembly},
        {"asm.joint", &DesktopWorkspace::OnJoint},
        {"asm.align", &DesktopWorkspace::OnConstrain},
        {"rocket.flight", &DesktopWorkspace::OnRocketFlight},
        {"tools.measure", &DesktopWorkspace::OnMeasure},
        {"select.bodies", &DesktopWorkspace::OnSelectBodies},
    };
    static const std::map<std::string, viewport::SectionView::Kind> kSections{
        {"tools.section", viewport::SectionView::Kind::Half},
        {"tools.quarter_section", viewport::SectionView::Kind::Quarter},
        {"tools.three_quarter_section", viewport::SectionView::Kind::ThreeQuarter}};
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
    if (presentation_ && id == "asm.update") {
        OnUpdatePresentation();
        return;
    }
    static const std::set<std::string> kForPresentations{"asm.explode", "asm.open_part", "asm.return"};
    if (presentation_ && !kForPresentations.contains(id) &&
        (id.starts_with("model.") || id.starts_with("sketch.") || id.starts_with("asm.") || id.starts_with("rocket.") || id == "file.import")) {
        Refuse(tr("A presentation cannot change its model. Choose Open Model on the Presentation tab."));
        return;
    }
    if (inSketch_) {
        if (id == "edit.undo" || id == "edit.redo") { SketchUndo(id == "edit.redo"); return; }
        if (id == "sketch.finish") { FinishAndResume(); return; }
        if (id == "sketch.cancel") { OnCancelSketch(); return; }
        lastCommand_ = QString::fromStdString(id);
        if (RunSketchCommand(id)) { return; }
        if (!id.starts_with("file.")) {
            Refuse(tr("Finish the sketch first."));
            return;
        }
    }
    if (renderShown_ && (id == "edit.undo" || id == "edit.redo")) {
        const bool redo = id == "edit.redo";
        if (!(redo ? renderPage_->Redo() : renderPage_->Undo())) {
            emit StatusMessage(redo ? tr("There is nothing to redo in the Render tab.") : tr("There is nothing to undo in the Render tab."));
        }
        return;
    }
    if (drawingShown_ && (id == "edit.undo" || id == "edit.redo")) {
        const bool redo = id == "edit.redo";
        if (!(redo ? drawing_.Redo() : drawing_.Undo())) {
            emit StatusMessage(redo ? tr("There is nothing to redo in the drawing.") : tr("There is nothing to undo in the drawing."));
            return;
        }
        drawingCanvas_->SetTool(DrawingCanvas::Tool::Select);
        drawingCanvas_->AfterEdit();
        return;
    }
    if ((id == "edit.undo" || id == "edit.redo") && UndoSimulation(id == "edit.redo")) {
        return;
    }
    if (id.starts_with("model.") || id.starts_with("asm.") || id.starts_with("tools.") || id == "select.bodies" ||
        id == "sketch.on_face") {
        LeaveDrawing();
    }
    if (id.starts_with("model.") || id.starts_with("asm.") || id == "sketch.on_face") {
        ShowHome(false);
        lastCommand_ = QString::fromStdString(id);
    }
    if (RunFeatureCommand(id)) {
        return;
    }
    if (const auto section = kSections.find(id); section != kSections.end()) {
        StartSection(section->second);
        return;
    }
    if (id == "tools.end_section") {
        sectionTool_->EndSection();
        return;
    }
    const auto command = kCommands.find(id);
    if (command == kCommands.end()) {
        Refuse(id.starts_with("sketch.") ? tr("Start a sketch first.") : tr("This command is not available yet."));
        return;
    }
    (this->*command->second)();
}

void DesktopWorkspace::BuildShortcuts() {
    auto* escape = new QAction(tr("Stop the tool"), this);
    escape->setShortcut(Qt::Key_Escape);
    escape->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    escape->setEnabled(false);
    connect(escape, &QAction::triggered, this, &DesktopWorkspace::OnSketchEscape);
    addAction(escape);
    sketchShortcuts_.push_back(escape);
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
        if (command.id == "model.delete_heal") {
            connect(action, &QAction::triggered, this, [this, id]() {
                if (DeleteInSimulation()) {
                    return;
                }
                if (const int view = FocusedView(); view != 0) {
                    ParameterDialog::RunCommand(this, [this, view]() { DeleteView(view); });
                } else if (const QString feature = FocusedFeature(); !feature.isEmpty()) {
                    ParameterDialog::RunCommand(this, [this, feature]() { DeleteFeature(feature); });
                } else if (const int annotation = FocusedAnnotation(); annotation != 0) {
                    ParameterDialog::RunCommand(this, [this, annotation]() { DeleteAnnotation(annotation); });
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
    if (AskForUnit(tr("New Part"))) {
        StartPart();
    }
}

void DesktopWorkspace::StartPart() {
    if (StartNewDocument(tr("Part%1"))) {
        SelectRibbonTabByName(tr("3D Model"));
    }
}

void DesktopWorkspace::OnNewAssembly() {
    if (AskForUnit(tr("New Assembly")) && StartNewDocument(tr("Assembly%1"))) {
        SelectRibbonTabByName(tr("Assemble"));
    }
}

void DesktopWorkspace::OnNewDrawing() {
    if (!OnFinishSketch()) {
        return;
    }
    // A drawing that was started already is shown as it is.
    if (!drawing_.CanUndo() && drawing_.Get().sheets.size() == 1 && drawing_.Get().sheets.front().views.empty() && !StartDrawing()) {
        return;
    }
    OpenDrawing();
}

void DesktopWorkspace::OpenDrawing() {
    if (!OnFinishSketch()) {
        return;
    }
    ShowHome(false);
    if (!drawingShown_) {
        ribbon_->setCurrentIndex(drawingTabIndex_);
    }
    emit StatusMessage(Unit() == document::LengthUnit::Inch
                           ? tr("Use Base View to put the model on the sheet. Dimensions are in inches, like the model.")
                           : tr("Use Base View to put the model on the sheet. Dimensions are in millimeters, like the model."));
}

void DesktopWorkspace::OnNewPresentation() {
    if (!OnFinishSketch()) {
        return;
    }
    if (session_.ListBodies().empty() || !homePage_->isHidden()) {
        const QString model = QFileDialog::getOpenFileName(this, tr("Choose a Part or an Assembly"), QString(), tr("SPARK3D Documents (*.spark3d)"));
        if (model.isEmpty() || !OpenInTab(model)) {
            return;
        }
    }
    OnSaveAsPresentation();
}

void DesktopWorkspace::OnUndo() {
    Report(session_.Undo(), tr("Undid last operation."));
}

void DesktopWorkspace::OnRedo() {
    Report(session_.Redo(), tr("Redid operation."));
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

} // namespace spark3d::ui::desktop
