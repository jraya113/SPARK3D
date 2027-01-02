#include "spark3d/ui/desktop/crash_reports.hpp"
#ifdef SPARK3D_HAS_UPDATES
#include "spark3d/ui/desktop/update_controller.hpp"
#endif
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "automatic_saving.hpp"
#include "command_catalog.hpp"
#include "command_search.hpp"
#include "drawing_canvas.hpp"
#include "file_contents.hpp"
#include "feature_form.hpp"
#include "file_dialogs.hpp"
#include "last_command.hpp"
#include "machining_controller.hpp"
#ifdef SPARK3D_HAS_MOTION
#include "free_mode_controller.hpp"
#include "motion_controller.hpp"
#endif
#include "model_files.hpp"
#include "own_files.hpp"
#include "parameter_dialog.hpp"
#include "picked_file.hpp"
#include "render_page.hpp"
#include "ribbon_builder.hpp"
#include "section_tool.hpp"
#include "title_label.hpp"
#include "undo_names.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/ui/help/about_window.hpp"
#include "spark3d/ui/help/help_popup.hpp"
#include "spark3d/ui/icons/icon_library.hpp"
#include "spark3d/ui/shell/command_registry.hpp"
#include "spark3d/ui/shell/program_setup.hpp"

#ifdef SPARK3D_HAS_PRESENTATION
#include "document_exports.hpp"
#include "spark3d/io/io_pipeline.hpp"
#endif
#ifdef SPARK3D_HAS_BUILDINGS
#include "building_controller.hpp"
#endif

#include <QAction>
#include <QAbstractItemView>
#include <QComboBox>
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
#ifdef SPARK3D_HAS_BUILDINGS
    const auto addBuilding = [this, add]() {
        add("newBuildingAction", tr("New Building"), "building", [this]() { BuildingController::Of(*this)->StartInNewDocument(); });
    };
#else
    const auto addBuilding = []() {};
#endif
    const bool buildingsFirst = shell::CurrentSetup().buildingsFirst;
    if (buildingsFirst) {
        addBuilding();
    }
    add("newPartAction", tr("New Part"), "new-part", [this]() { OnNewPart(); });
    add("newAssemblyAction", tr("New Assembly"), "new-assembly", [this]() { OnNewAssembly(); });
    if (!buildingsFirst) {
        addBuilding();
    }
    add("newDrawingAction", tr("New Drawing"), "new-drawing", [this]() { OnNewDrawing(); });
    add("newPresentationAction", tr("New Presentation"), "new-presentation", [this]() { OnNewPresentation(); });
    menu->addSeparator();
    add("openAction", tr("Open..."), "open", [this]() { OnOpen(); });
    add("fileContentsAction", tr("File Contents..."), "documents", [this]() { FileContents(*this).Show(); });
    add("openPartlyAction", tr("Open Partly..."), "load-parts", [this]() { OnOpenPartly(); });
    add("saveAction", tr("Save"), "save", [this]() { OnSave(); });
    add("saveAsAction", tr("Save As..."), "save-as", [this]() { RunRegistryCommand("file.save_as"); });
    add("saveDrawingAsFileAction", tr("Save Drawing as File..."), "new-drawing", [this]() { OnSaveDrawingAsFile(); });
    add("saveAsPresentationAction", tr("Save as Presentation..."), "new-presentation", [this]() { OnSaveAsPresentation(); });
    add("closeAction", tr("Close"), "close-document", [this]() { OnCloseDocument(); });
    add("automaticSavingAction", tr("Automatic Saving..."), "automatic-saving", [this]() { automaticSaving_->OnAutomaticSaving(); });
    add("crashReportsAction", tr("Crash Reports..."), "crash-reports", [this]() { ExecuteRegistryCommand(QStringLiteral("help.crash_reports")); });
#ifdef SPARK3D_HAS_UPDATES
    if (shell::CurrentSetup().offersUpdates) {
        add("updatesAction", tr("Check for Updates..."), "check-updates", [this]() { ExecuteRegistryCommand(QStringLiteral("help.updates")); });
    }
#endif
    menu->addSeparator();
    add("importAction", tr("Import..."), "import-model", [this]() { OnImport(); });
    add("importHereAction", tr("Import into This Document..."), "import-model",
        [this]() { ExecuteRegistryCommand(QStringLiteral("file.import_here")); });
    add("exportAction", tr("Export..."), "export", [this]() { OnExportModel(); });
    add("exportStlAction", tr("Export STL (3D Print)..."), "export-stl", [this]() { OnExportStl(); });
    add("exportStepAction", tr("Export STEP..."), "export-step", [this]() { OnExportStep(); });
    menu->addSeparator();
    add("unitsAction", tr("Document Units..."), "units", [this]() { OnDocumentUnits(); });
    add("propertiesAction", tr("Parameters..."), "parameters", [this]() { OnShowParameterTable(); });
    return menu;
}

void DesktopWorkspace::AddLookChoices(QToolBar* qat) {
    // Coupled, so that Appearance only offers finishes that the selected Material can have
    materialCombo_ = new QComboBox(qat);
    materialCombo_->setObjectName(QStringLiteral("materialChoice"));
    materialCombo_->setToolTip(tr("Material of the document. It sets the mass and the finishes to choose from."));
    materialCombo_->setMinimumWidth(90);
    materialCombo_->setMaximumWidth(130);
    materialCombo_->view()->setMinimumWidth(240); // Shows long names whole
    connect(materialCombo_, &QComboBox::currentIndexChanged, this, &DesktopWorkspace::OnMaterialChanged);
    qat->addWidget(materialCombo_);

    appearanceCombo_ = new QComboBox(qat);
    appearanceCombo_->setObjectName(QStringLiteral("appearanceChoice"));
    appearanceCombo_->setToolTip(tr("Appearance (filtered to finishes compatible with selected Material)"));
    appearanceCombo_->setMinimumWidth(90);
    appearanceCombo_->setMaximumWidth(150);
    connect(appearanceCombo_, &QComboBox::currentIndexChanged,
            this, &DesktopWorkspace::OnAppearanceChanged);
    qat->addWidget(appearanceCombo_);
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
        auto* button = addButton(name, icon, CommandLabel(id));
        button->setProperty("command", id); // ApplyCustomization adds the keys.
        connect(button, &QToolButton::clicked, this, [this, id]() { ExecuteRegistryCommand(id); });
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
#ifdef SPARK3D_HAS_BUILDINGS
    auto* building = new QAction(tr("New Building"), newMenu);
    building->setObjectName(QStringLiteral("menu.newBuilding"));
    connect(building, &QAction::triggered, this, [this]() {
        ParameterDialog::RunCommand(this, [this]() { BuildingController::Of(*this)->StartInNewDocument(); });
    });
    newMenu->insertAction(newMenu->actions().value(shell::CurrentSetup().buildingsFirst ? 0 : 2), building);
#endif
    newButton->setMenu(newMenu);
    addCommand("openButton", "open", "file.open");
    addCommand("saveButton", "save", "file.save");
    qat->addSeparator();
    addCommand("undoButton", "undo", "edit.undo");
    addCommand("redoButton", "redo", "edit.redo");
    addCommand("localUpdateButton", "local-update", "doc.local_update");
    qat->addSeparator();
    addCommand("homeViewButton", "home-view", "view.iso");

    // The lists, the title and the search get narrower, so that a small window still shows every button.
    auto* filter = MakeFilterChoice(qat);
    filter->setMinimumWidth(90);
    qat->addWidget(filter);
    auto* moreButton = addButton("selectMoreButton", "select-more", tr("Select more items that belong with the selected ones"));
    moreButton->setPopupMode(QToolButton::InstantPopup);
    auto* moreMenu = new QMenu(moreButton);
    connect(moreMenu, &QMenu::aboutToShow, this, [this, moreMenu]() { FillSelectMenu(*moreMenu); });
    moreButton->setMenu(moreMenu);
    qat->addSeparator();

    AddLookChoices(qat);

    RestoreMaterial({});

    titleLabel_ = new TitleLabel(qat);
    titleLabel_->setObjectName(QStringLiteral("documentTitle"));
    qat->addWidget(titleLabel_);

    auto* search = new QLineEdit(qat);
    search->setObjectName(QStringLiteral("commandSearch"));
    search->setPlaceholderText(tr("Search commands"));
    search->setClearButtonEnabled(true);
    search->setMinimumWidth(110);
    search->setMaximumWidth(190);
    qat->addWidget(search);
    addCommand("helpButton", "help", "help.manual");
    addCommand("aboutButton", "about", "help.about");
    addCommand("tabletModeButton", "desktop-tablet", "ui.toggle_mode");

    addToolBar(Qt::TopToolBarArea, qat);
    addToolBarBreak(Qt::TopToolBarArea);
}

QString DesktopWorkspace::CommandLabel(const QString& commandId) {
    const auto* command = shell::CommandRegistry::Instance().FindById(commandId.toStdString());
    return command ? QString::fromStdString(command->label) : commandId;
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
    if (id == "edit.find_command") {
        findChild<CommandSearch*>()->Begin(); // Leaves an open command panel alone.
        return;
    }
#ifdef SPARK3D_HAS_BUILDINGS
    if (id == "file.new_building") {
        BuildingController::Of(*this)->StartInNewDocument();
        return;
    }
#endif
    if (id == "help.about") {
        help::OpenAbout();
        return;
    }
#ifdef SPARK3D_HAS_UPDATES
    if (id == "help.updates") {
        if (auto* updates = UpdateController::Of(*this)) {
            updates->ShowWindow();
        }
        return;
    }
#endif
    if (id == "help.crash_reports") {
        ShowCrashReports(this);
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

void DesktopWorkspace::PrepareCommand(const std::string& id) {
    miniToolbar_->hide();
    // The Motion tab decides itself, as some of its commands are about what the player shows.
    if (!id.starts_with("tools.") && !id.starts_with("edit.") && !id.starts_with("file.save") && !id.starts_with("motion.")) {
        FinishTools();
    }
    if (id != "sketch.on_face" && !sectionTool_->IsRunning()) {
        ChoosePlane(false);
    }
    if (!inSketch_ || id == "sketch.cancel") {
        ForgetStart();
    }
}

const std::map<std::string, void (DesktopWorkspace::*)()>& DesktopWorkspace::CommandTable() {
    static const std::map<std::string, void (DesktopWorkspace::*)()> kCommands{
        {"file.new", &DesktopWorkspace::OnNewPart},
        {"file.new_assembly", &DesktopWorkspace::OnNewAssembly},
        {"file.open", &DesktopWorkspace::OnOpen},
        {"file.close", &DesktopWorkspace::OnCloseDocument},
        {"file.import", &DesktopWorkspace::OnImport},
        {"file.import_here", &DesktopWorkspace::OnImportHere},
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
        {"model.from_drawing", &DesktopWorkspace::OnPartFromDrawing},
        {"model.ply_patterns", &DesktopWorkspace::OnPlyPatterns},
        {"model.plastic_rule", &DesktopWorkspace::OnPlasticRule},
        {"asm.as_built_joint", &DesktopWorkspace::OnAsBuiltJoint},
        {"asm.rigid_group", &DesktopWorkspace::OnRigidGroup},
        {"asm.contact_set", &DesktopWorkspace::OnContactSet},
        {"asm.joint_origin", &DesktopWorkspace::OnJointOrigin},
        {"asm.copy_with_joints", &DesktopWorkspace::OnCopyWithJoints},
        {"asm.fastener_stack", &DesktopWorkspace::OnFastenerStacks},
        {"asm.suggest", &DesktopWorkspace::OnSuggestConstraints},
        {"design.fill_holes", &DesktopWorkspace::OnFillHoles},
        {"asm.create", &DesktopWorkspace::OnCreateComponent},
        {"asm.edit_in_place", &DesktopWorkspace::OnEditInPlace},
        {"asm.surroundings", &DesktopWorkspace::OnToggleSurroundings},
        {"asm.make_part", &DesktopWorkspace::OnMakePart},
        {"asm.imate", &DesktopWorkspace::OnIMate},
        {"asm.connect_imates", &DesktopWorkspace::OnConnectIMates},
        {"asm.adapt_size", &DesktopWorkspace::OnAdaptSize},
        {"model.make_components", &DesktopWorkspace::OnMakeComponents},
        {"model.save_feature", &DesktopWorkspace::OnSaveFeature},
        {"model.insert_feature", &DesktopWorkspace::OnInsertFeature},
        {"asm.assemble", &DesktopWorkspace::OnAssemble},
        {"asm.show_relationships", &DesktopWorkspace::OnShowRelations},
        {"asm.removal_path", &DesktopWorkspace::OnRemovalPath},
        {"asm.load_parts", &DesktopWorkspace::OnLoadParts},
        {"asm.simplify", &DesktopWorkspace::OnSimplify},
        {"asm.new_view", &DesktopWorkspace::OnNewDesignView},
        {"asm.new_position", &DesktopWorkspace::OnNewPosition},
        {"asm.show_sick", &DesktopWorkspace::OnShowBrokenRelations},
        {"asm.hide_relationships", &DesktopWorkspace::OnHideRelations},
        {"asm.free_move", &DesktopWorkspace::OnFreeMove},
        {"asm.free_rotate", &DesktopWorkspace::OnFreeRotate},
        {"asm.grid_snap", &DesktopWorkspace::OnGridSnap},
        {"asm.place", &DesktopWorkspace::OnPlaceComponent},
        {"asm.update", &DesktopWorkspace::OnUpdateComponents},
        {"asm.replace", &DesktopWorkspace::OnReplaceComponent},
        {"asm.open_part", &DesktopWorkspace::OnOpenPart},
        {"asm.explode", &DesktopWorkspace::OnExplodedView},
        {"asm.return", &DesktopWorkspace::OnReturnToAssembly},
        {"asm.joint", &DesktopWorkspace::OnJoint},
        {"asm.align", &DesktopWorkspace::OnConstrain},
        {"rocket.flight", &DesktopWorkspace::OnRocketFlight},
        {"doc.parameters", &DesktopWorkspace::OnShowParameterTable},
        {"tools.measure", &DesktopWorkspace::OnMeasure},
        {"select.bodies", &DesktopWorkspace::OnSelectBodies},
    };
    return kCommands;
}

bool DesktopWorkspace::RunProgramCommand(const std::string& id) {
    if (id == "ui.toggle_mode") {
        emit ModeSwitchRequested();
        return true;
    }
    if (id == "model.press_pull") {
        FeatureForm::RunPressPull(*this);
        return true;
    }
    if (id == "doc.local_update") {
        if (findChild<QToolButton*>(QStringLiteral("localUpdateButton"))->isEnabled()) {
            UpdateParts();
        } else {
            emit StatusMessage(tr("All parts are up to date."));
        }
        return true;
    }
    if (id == "edit.repeat") {
        if (const auto* last = catalog_->Find(lastCommand_)) {
            emit StatusMessage(tr("Repeat %1").arg(last->label)); // Until the command says what it needs
            RunCatalogCommand(last->id);
        }
        return true;
    }
    if (id == "file.save") {
        // They come first, because the shown document can use them.
        if (FileContents(*this).SaveOthers()) {
            TellChangedParts();
        }
        OnSave();
        return true;
    }
    if (id == "file.save_as") {
#ifdef SPARK3D_HAS_PDM
        if (OnFinishSketch() && !SaveNewIntoVault()) {
            OnSaveAs();
        }
#else
        OnSaveAs();
#endif
        return true;
    }
    return false;
}

bool DesktopWorkspace::RefuseCommand(const std::string& id) {
    const bool addsParts = id == "file.import_here" || (byTouch_ && id == "file.import");
    if (atHome_ && (id == "edit.undo" || id == "edit.redo" || id == "file.import_here")) {
        Refuse(tr("Open the tab of a document first. This would change one that is not on show."));
        return true;
    }
    if (presentation_ && id == "asm.update") {
        OnUpdatePresentation();
        return true;
    }
    static const std::set<std::string> kForPresentations{"asm.explode", "asm.open_part", "asm.return"};
    if (presentation_ && !kForPresentations.contains(id) &&
        (id.starts_with("model.") || id.starts_with("sketch.") || id.starts_with("asm.") || id.starts_with("rocket.") || id.starts_with("cam.") || id.starts_with("motion.") || id.starts_with("bim.") || addsParts)) {
        Refuse(tr("A presentation cannot change its model. Choose Open Model on the Presentation tab."));
        return true;
    }
    if (drawingFile_ && (id.starts_with("model.") || id.starts_with("sketch.") || id.starts_with("asm.") || id.starts_with("rocket.") || id.starts_with("cam.") || id.starts_with("motion.") || id.starts_with("bim.") || addsParts)) {
        Refuse(tr("A drawing cannot change its models. Right-click a model in the browser and choose Open."));
        return true;
    }
    return false;
}

bool DesktopWorkspace::RunWhileSketching(const std::string& id) {
    if (inSketch_) {
        if (id == "edit.undo" || id == "edit.redo") {
            SketchUndo(id == "edit.redo");
            return true;
        }
        if (id == "sketch.finish") {
            FinishAndResume();
            return true;
        }
        if (id == "sketch.cancel") {
            OnCancelSketch();
            return true;
        }
        lastCommand_ = QString::fromStdString(id);
        if (RunSketchCommand(id)) {
            return true;
        }
        if (!id.starts_with("file.")) {
            if (OnTablet() || id.starts_with("view.") || id.starts_with("select.") || id.starts_with("tools.")) {
                Refuse(tr("Finish the sketch first."));
                return true;
            }
            // As in Autodesk Inventor, a command of the model finishes the sketch and uses it.
            if (!OnFinishSketch()) {
                return true;
            }
        }
    }
    return false;
}

bool DesktopWorkspace::UndoElsewhere(const std::string& id) {
    if (renderShown_ && (id == "edit.undo" || id == "edit.redo")) {
        const bool redo = id == "edit.redo";
        if (!(redo ? renderPage_->Redo() : renderPage_->Undo())) {
            emit StatusMessage(redo ? tr("There is nothing to redo in the Render tab.") : tr("There is nothing to undo in the Render tab."));
        }
        return true;
    }
    if (drawingShown_ && (id == "edit.undo" || id == "edit.redo")) {
        const bool redo = id == "edit.redo";
        if (!(redo ? drawing_.Redo() : drawing_.Undo())) {
            emit StatusMessage(redo ? tr("There is nothing to redo in the drawing.") : tr("There is nothing to undo in the drawing."));
            return true;
        }
        // Whoever takes back a wrong dimension wants to add the right one.
        const bool goesOn = drawingCanvas_->CurrentTool() == DrawingCanvas::Tool::Dimension;
        drawingCanvas_->SetTool(goesOn ? DrawingCanvas::Tool::Dimension : DrawingCanvas::Tool::Select);
        drawingCanvas_->AfterEdit();
        if (drawingFile_) {
            RefreshDrawing(); // Another model can be back.
        }
        return true;
    }
    if ((id == "edit.undo" || id == "edit.redo") && UndoSimulation(id == "edit.redo")) {
        return true;
    }
    return false;
}

bool DesktopWorkspace::RunTabCommand(const std::string& id) {
    if (id.starts_with("cam.")) {
        MachiningController::Of(*this)->Run(id);
        return true;
    }
#ifdef SPARK3D_HAS_MOTION
    if (id.starts_with("motion.")) {
        MotionController::Of(*this)->Run(id);
        return true;
    }
    if (id == "asm.free_mode") {
        FreeModeController::Of(*this)->Start();
        return true;
    }
#endif
#ifdef SPARK3D_HAS_BUILDINGS
    if (id.starts_with("bim.")) {
        BuildingController::Of(*this)->Run(id);
        return true;
    }
#endif
    return false;
}

void DesktopWorkspace::RunRegistryCommand(const std::string& id) {
    PrepareCommand(id);
    static const std::map<std::string, viewport::SectionView::Kind> kSections{
        {"tools.section", viewport::SectionView::Kind::Half},
        {"tools.quarter_section", viewport::SectionView::Kind::Quarter},
        {"tools.three_quarter_section", viewport::SectionView::Kind::ThreeQuarter}};
    if (RunProgramCommand(id)) {
        return;
    }
    ClearError();
    if (RefuseCommand(id)) {
        return;
    }
    if (RunWhileSketching(id)) {
        return;
    }
    if (UndoElsewhere(id)) {
        return;
    }
    if (id.starts_with("model.") || id.starts_with("asm.") || id.starts_with("tools.") || id == "select.bodies" ||
        id == "sketch.on_face") {
        LeaveDrawing();
    }
    if (id.starts_with("model.") || id.starts_with("asm.") || id == "sketch.on_face") {
        ShowHome(false);
    }
    if (IsWorthRepeating(id)) {
        lastCommand_ = QString::fromStdString(id);
    }
    if (RunTabCommand(id)) {
        return;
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
    const auto command = CommandTable().find(id);
    if (command == CommandTable().end()) {
        Refuse(id.starts_with("sketch.") ? tr("Start a sketch first.") : tr("This command is not available yet."));
        return;
    }
    (this->*command->second)();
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

void DesktopWorkspace::OnNewSheetMetal() {
    if (AskForUnit(tr("New Sheet Metal Part")) && StartNewDocument(tr("Part%1"))) {
        SelectRibbonTabByName(tr("Sheet Metal"));
    }
}

void DesktopWorkspace::OnNewAssembly() {
    if (AskForUnit(tr("New Assembly")) && StartNewDocument(tr("Assembly%1"))) {
        isAssembly_ = true;
        RefreshFromDocument();
        GoToTab(FirstTab());
    }
}

void DesktopWorkspace::OpenDrawing() {
    if (!OnFinishSketch()) {
        return;
    }
    ShowHome(false);
    if (!drawingShown_) {
        GoToTab(drawingTabIndex_);
    }
    if (!drawingCanvas_->CurrentSheet().views.empty()) {
        return;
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
        const QString model = FileContents(*this).AskForModel(tr("Choose a Part or an Assembly"), QString());
        if (model.isEmpty() || !OpenInTab(model)) {
            return;
        }
    }
    OnSaveAsPresentation();
}

void DesktopWorkspace::OnUndo() {
    const auto before = session_.ListFeatures();
    const auto done = session_.Undo();
    const QString step = SketchStepText(before, session_.ListFeatures(), false);
    Report(done, step.isEmpty() ? tr("Undid last operation.") : step);
}

void DesktopWorkspace::OnRedo() {
    const auto before = session_.ListFeatures();
    const auto done = session_.Redo();
    const QString step = SketchStepText(before, session_.ListFeatures(), true);
    Report(done, step.isEmpty() ? tr("Redid operation.") : step);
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
