#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "assemble_tool.hpp"
#include "automatic_saving.hpp"
#include "command_runner.hpp"
#include "document_tiles.hpp"
#include "workspace_commands.hpp"
#ifdef SPARK3D_HAS_CHAT
#include "chat_controller.hpp"
#endif
#include "live_readout.hpp"
#include "machining_controller.hpp"
#ifdef SPARK3D_HAS_MOTION
#include "free_mode_controller.hpp"
#include "motion_controller.hpp"
#endif
#include "move_tool.hpp"
#include "numbered_name.hpp"
#include "parameter_dialog.hpp"
#include "place_tool.hpp"
#include "point_snap.hpp"
#include "relation_marks.hpp"
#include "render_settings.hpp"
#include "ribbon_builder.hpp"
#include "rocket_tab.hpp"
#include "section_tool.hpp"
#include "server_question.hpp"
#include "settings.hpp"
#include "spark3d/ui/shell/program_setup.hpp"
#include "spacemouse_input.hpp"
#include "spark3d/ui/desktop/marking_menu_widget.hpp"
#ifdef SPARK3D_HAS_UPDATES
#include "spark3d/ui/desktop/update_controller.hpp"
#endif
#include "spark3d/ui/desktop/view_cube_widget.hpp"
#include "spark3d/ui/help/help_popup.hpp"
#include "spark3d/ui/icons/icon_library.hpp"
#include "theme.hpp"
#include "view_cube_controller.hpp"
#include "whole_value_clicks.hpp"
#ifdef SPARK3D_HAS_PDM
#include "pdm_page.hpp"
#endif
#ifdef SPARK3D_HAS_PLUGINS
#include "plugin_controller.hpp"
#endif
#ifdef SPARK3D_HAS_BUILDINGS
#include "building_controller.hpp"
#endif

#include <QApplication>
#include <QComboBox>
#include <QFrame>
#include <QLabel>
#include <QLineEdit>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace spark3d::ui::desktop {

namespace {

constexpr int kErrorSeconds = 8;

} // namespace

DesktopWorkspace::DesktopWorkspace(document::ICommandSession& session, QWidget* parent)
    : QMainWindow(parent),
      session_(session) {
    setWindowFlags(Qt::Widget);
    setDockOptions(QMainWindow::AnimatedDocks | QMainWindow::AllowTabbedDocks);
    setContextMenuPolicy(Qt::NoContextMenu); // Otherwise a right-click offers to hide the ribbon.

    commands_ = new WorkspaceCommands(*this);
    SetCommandRunner(&ParameterDialog::RunCommand);
    WholeValueClicks::Install();
    AskAboutServers();
    tiles_ = new DocumentTiles(*this);
    viewportHost_->installEventFilter(this);
    viewportLayout_ = new QVBoxLayout(viewportHost_);
    viewportLayout_->setContentsMargins(0, 0, 0, 0);

    viewCube_ = new ViewCubeController(*this);
    spaceMouse_ = new SpaceMouseInput(*this);
    snap_ = new PointSnap(*this);
    errorLabel_ = new QLabel(viewportHost_);
    errorLabel_->setObjectName(QStringLiteral("errorLabel"));
    errorLabel_->setWordWrap(true);
    errorLabel_->hide();
    errorTimer_ = new QTimer(this);
    errorTimer_->setSingleShot(true);
    connect(errorTimer_, &QTimer::timeout, errorLabel_, &QWidget::hide);

    markingMenu_ = new MarkingMenuWidget(this);
    connect(markingMenu_, &MarkingMenuWidget::CommandTriggered,
            this, &DesktopWorkspace::RunCatalogCommand);
    connect(this, &DesktopWorkspace::StatusMessage, this, [this](const QString& message) {
        statusBar()->showMessage(message);
    });

    drawing_.Reset(commands_->sheets.FreshDrawing());
    render_ = savedRender_ = std::make_shared<const RenderSettings>();

    help_ = help::HelpPopup::Install(this);
#ifdef SPARK3D_HAS_VOICE
    BuildSpokenQuestions();
#endif
    BuildNavigationBar();
    BuildMiniToolbar();
    BuildSectionTool();
    BuildQuickAccessToolbar();
    BuildRibbon();
    BuildStatusBarAndDocumentTabs();
    BuildModelBrowser();
    rocket_->BuildRocketPanel();
    BuildHomePage();
    BuildShortcuts();
#ifdef SPARK3D_HAS_PLUGINS
    findChild<PluginController*>(QStringLiteral("pluginController"))->Refresh(); // Its commands join the catalog.
#endif
    UseOptions();
    ApplyTheme(Settings().value(QStringLiteral("darkTheme"), false).toBool());
    automaticSaving_ = new AutomaticSaving(*this);
    UseUnitOfNewDocuments();
    drawing_.Reset(commands_->sheets.FreshDrawing()); // The sheet goes with the unit.
    MarkSaved();
    statusBar()->showMessage(tr("Ready"));
}

void DesktopWorkspace::BuildRibbon() {
    ribbon_ = new QTabWidget(this);
    ribbon_->setObjectName(QStringLiteral("InventorRibbon"));
    ribbon_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    auto* file = new QToolButton(ribbon_);
    file->setObjectName(QStringLiteral("fileButton"));
    file->setText(tr("File"));
    file->setPopupMode(QToolButton::InstantPopup);
    file->setFocusPolicy(Qt::NoFocus);
    file->setMenu(BuildFileMenu(file));
    ribbon_->setCornerWidget(file, Qt::TopLeftCorner);

#ifdef SPARK3D_HAS_BUILDINGS
    const bool buildingsFirst = shell::CurrentSetup().buildingsFirst;
    if (buildingsFirst) {
        new BuildingController(*this);
    }
#endif
    BuildPartTab();
    BuildSketchTab();
    BuildSheetMetalTab();
    BuildAssembleTab();
    BuildDesignTab();
    rocket_ = new RocketTab(*this);
    BuildInspectTab();
    commands_->annotations.BuildAnnotateTab();
    BuildToolsTab();
    BuildManageTab();
    BuildViewTab();
    BuildSimulateTab();
    BuildElectronicsTab();
    BuildAircraftTab();
    BuildDrawingTab();
    BuildRenderTab();
    BuildPresentationTab();
    BuildEnvironmentsTab();
    new MachiningController(*this);
#ifdef SPARK3D_HAS_MOTION
    new MotionController(*this);
    new FreeModeController(*this);
#endif
#ifdef SPARK3D_HAS_CHAT
    new ChatController(*this);
#endif
#ifdef SPARK3D_HAS_BUILDINGS
    if (!buildingsFirst) {
        new BuildingController(*this);
    }
#endif
#ifdef SPARK3D_HAS_PLUGINS
    new PluginController(*this);
#endif
#ifdef SPARK3D_HAS_UPDATES
    if (shell::CurrentSetup().offersUpdates) {
        new UpdateController(*this);
    }
#endif
#ifdef SPARK3D_HAS_PDM
    BuildPdmTab();
#endif
    SortTabs();
    ribbon_->setCurrentIndex(0);
    // Opening the Drawing tab for the first time starts a drawing. This comes before the tab changes.
    connect(ribbon_, &QTabWidget::tabBarClicked, this, [this](int index) {
        if (index != drawingTabIndex_ || drawingShown_ || !commands_->sheets.IsDrawingUntouched()) {
            return;
        }
        QTimer::singleShot(0, this, [this, before = ribbon_->currentIndex()]() {
            if (drawingShown_ && !commands_->sheets.StartDrawing()) {
                ribbon_->setCurrentIndex(before);
            }
        });
    });
    connect(ribbon_, &QTabWidget::currentChanged, this, [this](int index) {
        ChoosePlane(false);
        OpenEnvironment(index);
        // The page that was open goes first, so that two of them never fight over the 3D view.
        const bool isSheet = IsSheetTab(index);
        if (!isSheet) {
            ShowDrawing(false);
        }
        if (index != simulateTabIndex_) {
            ShowSimulation(false);
        }
        if (index != aircraftTabIndex_) {
            ShowAircraft(false);
        }
        if (index != rocket_->Index()) {
            rocket_->StopRocketFlight();
        }
#ifdef SPARK3D_HAS_PDM
        ShowPdm(index == pdmTabIndex_);
#endif
        ShowRender(index == renderTabIndex_);
        ShowDrawing(isSheet);
        ShowSimulation(index == simulateTabIndex_);
        ShowAircraft(index == aircraftTabIndex_);
    });

    auto* ribbonBar = new QToolBar(tr("Ribbon"), this);
    ribbonBar->setObjectName(QStringLiteral("ribbonBar"));
    ribbonBar->setMovable(false);
    ribbonBar->setFloatable(false);
    ribbonBar->addWidget(ribbon_);
    addToolBar(Qt::TopToolBarArea, ribbonBar);
    BuildCommandSearch(findChild<QLineEdit*>(QStringLiteral("commandSearch")));
}

void DesktopWorkspace::BuildStatusBarAndDocumentTabs() {
    statusBar()->setSizeGripEnabled(false);
    dofStatusLabel_ = new QLabel(this);
    dofStatusLabel_->setObjectName(QStringLiteral("dofStatus"));
    bodyCountLabel_ = new QLabel(this);
    bodyCountLabel_->setObjectName(QStringLiteral("bodyCount"));
    auto* readout = new LiveReadout(
        session_,
        [this]() {
            const bool isFree = !ParameterDialog::Current() && !inSketch_ && !atHome_ && !drawingShown_ && !renderShown_ && !pdmShown_ && !IsToolRunning();
            return isFree ? selectedItems_ : std::vector<viewport::SelectionInfo>{};
        },
        statusBar());
    for (const auto change : {&DesktopWorkspace::SelectionShown, &DesktopWorkspace::PanelStateChanged, &DesktopWorkspace::SketchStateChanged,
                              &DesktopWorkspace::SheetStateChanged, &DesktopWorkspace::DocumentMutated}) {
        connect(this, change, readout, &LiveReadout::Update);
    }
    connect(readout, &LiveReadout::Copied, this, &DesktopWorkspace::StatusMessage);
    statusBar()->addPermanentWidget(readout);
    statusBar()->addPermanentWidget(dofStatusLabel_);
    unitButton_ = new QToolButton(this);
    unitButton_->setObjectName(QStringLiteral("unitStatus"));
    unitButton_->setAutoRaise(true);
    unitButton_->setFocusPolicy(Qt::NoFocus);
    connect(unitButton_, &QToolButton::clicked, this, [this]() { ParameterDialog::RunCommand(this, [this]() { OnDocumentUnits(); }); });
    connect(this, &DesktopWorkspace::DocumentMutated, this, &DesktopWorkspace::FollowBoard);
    connect(this, &DesktopWorkspace::DocumentMutated, this, &DesktopWorkspace::ShowUnit);
    connect(this, &DesktopWorkspace::DocumentMutated, this, [this]() { commands_->clouds.ShowPointClouds(); });
    statusBar()->addPermanentWidget(unitButton_);
    ShowUnit();
    statusBar()->addPermanentWidget(bodyCountLabel_);

    BuildDocumentTabs();
    ShowPanelColumn();
}

void DesktopWorkspace::UpdateBodyCount(int count) {
    bodyCountLabel_->setText(tr("Bodies: %1").arg(count));
}

void DesktopWorkspace::ApplyTheme(bool dark) {
    if (auto* panel = ParameterDialog::Current()) {
        panel->reject(); // It keeps the colors that it was opened with.
    }
    SetCurrentTheme(dark);
    icons::SetDesktopIconTheme(dark ? icons::IconTheme::DesktopDark : icons::IconTheme::DesktopLight);
    const Theme& theme = CurrentTheme();
    QApplication::setPalette(PaletteOf(theme));
    setStyleSheet(WorkspaceStyle(theme));
    RefreshThemedIcons(this);
    if (viewport_ && viewport_->parentWidget() == viewportHost_) {
        viewport_->SetBackground(theme.canvasTop, theme.canvasBottom);
    }
    if (inSketch_) {
        ribbon_->tabBar()->setTabTextColor(sketchTabIndex_, theme.sketchTab);
    }
    RefreshFromDocument();
    PositionOverlays();
}

void DesktopWorkspace::AttachViewport(viewport::ViewportWidget* vp) {
    viewport_ = vp;
    shownSurroundings_.reset();
    if (!viewport_) {
        return;
    }
    viewport_->setParent(viewportHost_);
    viewportLayout_->addWidget(viewport_);
    viewport_->installEventFilter(this);
    viewport_->setVisible(!drawingShown_ && !renderShown_);
    viewport_->setFocusPolicy(Qt::StrongFocus);
    if (!drawingShown_ && !renderShown_) {
        viewportHost_->setFocusProxy(viewport_);
    }
    viewport_->SetMouseStyle(viewport::MouseStyle::Cad);
    options_.reset(); // The View tab changes some of them too.
    UseOptions();
    viewport_->SetBackground(CurrentTheme().canvasTop, CurrentTheme().canvasBottom);
    if (inSketch_) {
        ShowSketchCanvas(true);
    }
    PositionOverlays();
    sectionTool_->SetViewport(viewport_);
    placeTool_->SetViewport(viewport_);
    moveTool_->SetViewport(viewport_);
    ShowViewLook();
    if (!ParameterDialog::Current() && !choosingPlane_) {
        ResetPicking();
    }

    connect(viewport_, &viewport::ViewportWidget::SelectionChanged,
            this, &DesktopWorkspace::OnSelectionChanged, Qt::UniqueConnection);
    disconnect(viewport_, &viewport::ViewportWidget::DatumPicked, this, nullptr);
    connect(viewport_, &viewport::ViewportWidget::DatumPicked, this, [this](const std::string& id) { OnDatumPicked(id, true); });
    connect(viewport_, &viewport::ViewportWidget::ItemActivated,
            this, &DesktopWorkspace::OnItemActivated, Qt::UniqueConnection);
    connect(viewport_, &viewport::ViewportWidget::CameraChanged,
            viewCube_, &ViewCubeController::OnCameraChanged, Qt::UniqueConnection);
    connect(viewport_, &viewport::ViewportWidget::NavigationToolChanged,
            this, &DesktopWorkspace::UpdateNavigationButtons, Qt::UniqueConnection);
    connect(viewport_, &viewport::ViewportWidget::AnnotationClicked,
            &commands_->annotations, &AnnotationCommands::SelectAnnotation, Qt::UniqueConnection);
    connect(viewport_, &viewport::ViewportWidget::AnnotationActivated,
            &commands_->annotations, &AnnotationCommands::OnAnnotationActivated, Qt::UniqueConnection);
    connect(viewport_, &viewport::ViewportWidget::AnnotationDragged,
            &commands_->annotations, &AnnotationCommands::DragAnnotation, Qt::UniqueConnection);
    connect(viewport_, &viewport::ViewportWidget::BodyDragStarted,
            this, &DesktopWorkspace::StartBodyDrag, Qt::UniqueConnection);
    connect(viewport_, &viewport::ViewportWidget::BodyDragged,
            this, &DesktopWorkspace::DragBodyTo, Qt::UniqueConnection);
    connect(viewport_, &viewport::ViewportWidget::BodyDragFinished,
            this, &DesktopWorkspace::FinishBodyDrag, Qt::UniqueConnection);

    OnSelectionChanged(viewport_->CurrentSelection());
    ShowSimulation(ribbon_->currentIndex() == simulateTabIndex_);
    ShowAircraft(ribbon_->currentIndex() == aircraftTabIndex_);
    viewCube_->OnCameraChanged(viewport_->CaptureCameraState());
}

void DesktopWorkspace::ReleaseViewport() {
    if (!viewport_) {
        return;
    }
    if (auto* panel = ParameterDialog::Current()) {
        panel->reject();
    }
    sectionTool_->SetViewport(nullptr);
    placeTool_->SetViewport(nullptr);
    moveTool_->SetViewport(nullptr);
    ChoosePlane(false);
    ShowSimulation(false);
    ShowAircraft(false);
    viewportHost_->setFocusProxy(nullptr);
    viewport_->SetMouseStyle(viewport::MouseStyle::Orbit);
    viewport_->SetReverseZoom(false);
    viewport_->SetSelectionFilter(viewport::SelectionFilter::FacesAndEdges);
    viewport_->SetBackground(QColor(0xad, 0xc2, 0xdb), QColor(0xed, 0xf2, 0xfa));
    filterChoice_->setCurrentIndex(0);
}

void DesktopWorkspace::showEvent(QShowEvent* event) {
    QMainWindow::showEvent(event);
    spaceMouse_->RegisterSpaceMouseRawInput();
#ifdef SPARK3D_HAS_ASSISTANT
    if (!assistant_) {
        StartAssistantWithProgram();
    }
#endif
}

bool DesktopWorkspace::nativeEvent(const QByteArray& eventType, void* message, qintptr* result) {
    if (spaceMouse_) { // Messages can come while the window is being built.
        spaceMouse_->ReadNativeEvent(eventType, message);
    }
    return QMainWindow::nativeEvent(eventType, message, result);
}

void DesktopWorkspace::OnSpaceMouseReport(const SpaceMousePacket& packet) {
    spaceMouse_->OnSpaceMouseReport(packet);
}

void DesktopWorkspace::SaveForRecovery() {
    automaticSaving_->SaveForRecovery();
}

void DesktopWorkspace::OfferRecovery() {
    automaticSaving_->OfferRecovery();
}

void DesktopWorkspace::SetRecoveryFolder(const QString& folder) {
    automaticSaving_->SetRecoveryFolder(folder);
}

void DesktopWorkspace::OnRocketFlight() {
    rocket_->OnRocketFlight();
}

void DesktopWorkspace::GoHome(bool animate) {
    viewCube_->GoHome(animate);
}

void DesktopWorkspace::PositionOverlays() {
    constexpr int kMargin = 14;
    const int width = viewportHost_->width();
    PlaceSketchCanvas();
    auto& cube = viewCube_->Cube();
    const auto& options = viewCube_->Options();
    const bool cubeAtLeft = options.corner == CubeCorner::TopLeft || options.corner == CubeCorner::BottomLeft;
    const bool cubeAtTop = options.corner == CubeCorner::TopRight || options.corner == CubeCorner::TopLeft;
    cube.move(cubeAtLeft ? kMargin : width - cube.width() - kMargin,
              cubeAtTop ? kMargin : viewportHost_->height() - cube.height() - kMargin);
    navBar_->adjustSize();
    const bool cubeAboveBar = options.showCube && options.corner == CubeCorner::TopRight;
    navBar_->move(width - navBar_->width() - kMargin, cubeAboveBar ? cube.geometry().bottom() + 10 : kMargin);
    errorLabel_->setFixedWidth(std::clamp(width - 2 * kMargin, 100, 560));
    errorLabel_->adjustSize();
    errorLabel_->move((width - errorLabel_->width()) / 2, viewportHost_->height() - errorLabel_->height() - kMargin);
    if (planeHint_) {
        planeHint_->adjustSize();
        planeHint_->move((width - planeHint_->width()) / 2, kMargin);
        planeHint_->raise();
    }
    sectionTool_->PlaceToolbar();
    cube.raise();
    navBar_->raise();
    errorLabel_->raise();
    if (homePage_ && !homePage_->isHidden()) {
        homePage_->setGeometry(viewportHost_->rect());
        homePage_->raise();
    }
#ifdef SPARK3D_HAS_PDM
    if (pdmShown_) {
        pdmPage_->setGeometry(viewportHost_->rect());
        pdmPage_->raise();
        errorLabel_->raise();
    }
#endif
    if (relationMarks_) {
        relationMarks_->Place();
    }
}

void DesktopWorkspace::SelectRibbonTabByName(const QString& tabTitle) {
    if (!ribbon_) {
        return;
    }
    for (int i = 0; i < ribbon_->count(); ++i) {
        if (ribbon_->tabText(i).compare(tabTitle, Qt::CaseInsensitive) == 0) {
            GoToTab(i);
            return;
        }
    }
}

document::FeatureNode DesktopWorkspace::NewFeature(document::FeatureType type, const char* name) const {
    document::FeatureNode f;
    f.type = type;
    f.name = name;
    return f;
}

document::FeatureNode DesktopWorkspace::OnSelectedFace(document::FeatureType type, const char* name) const {
    auto f = NewFeature(type, name);
    f.targetBodyId = selection_.bodyId;
    f.targetFaceId = selection_.subId;
    return f;
}

kernel::Vec3 DesktopWorkspace::FreeSpot(double reach) const {
    constexpr double kGap = 15.0;
    const auto bodies = session_.ListBodies();
    if (bodies.empty()) {
        return {};
    }
    double end = bodies.front().bounds.max.x;
    for (const auto& body : bodies) {
        end = std::max(end, body.bounds.max.x);
    }
    return {end + kGap + reach, 0.0, 0.0};
}

void DesktopWorkspace::ShowError(const QString& message) {
    errorLabel_->setText(message);
    PositionOverlays();
    errorLabel_->show();
    errorTimer_->start(1000 * kErrorSeconds);
}

void DesktopWorkspace::ClearError() {
    errorLabel_->clear();
    errorLabel_->hide();
}

void DesktopWorkspace::Refuse(const QString& reason) {
    ShowError(reason);
    emit StatusMessage(reason);
}

bool DesktopWorkspace::Report(const document::CommandResult& result, const QString& success) {
    if (!result.ok) {
        Refuse(QString::fromStdString(result.error));
        return false;
    }
    ClearError();
    loose_.clear(); // The relationships have put every part in its place again.
    emit DocumentMutated();
    if (!result.lostReferences.empty()) {
        QStringList lost;
        for (const auto& reference : result.lostReferences) {
            lost << QString::fromStdString(reference);
        }
        const QString warning =
            tr("These loads or supports lost their face: %1. Assign them again.").arg(lost.join(QStringLiteral(", ")));
        ShowError(warning);
        emit StatusMessage(warning);
    } else if (!result.notes.empty()) {
        QStringList notes;
        for (const auto& note : result.notes) {
            notes << QString::fromStdString(note);
        }
        emit StatusMessage(notes.join(QStringLiteral("  ·  ")));
    } else if (!success.isEmpty()) {
        emit StatusMessage(success);
    }
    return true;
}

bool DesktopWorkspace::Commit(const document::FeatureNode& feature, const QString& success) {
    auto named = feature;
    // The names that Autodesk Inventor gives to what these two commands make
    const std::string& made = feature.name;
    named.name = NumberedName(made == "Extrude" ? "Extrusion" : made == "Revolve" ? "Revolution" : made, session_.ListFeatures());
    return Report(session_.AddFeature(named), success);
}

} // namespace spark3d::ui::desktop
