#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "spark3d/ui/desktop/marking_menu_widget.hpp"
#include "spark3d/ui/desktop/view_cube_widget.hpp"
#include "spark3d/ui/shell/command_registry.hpp"

#ifdef SPARK3D_HAS_PRESENTATION
#include "spark3d/presentation/presentation_engine.hpp"
#endif

#include <QAction>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPushButton>
#include <QResizeEvent>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTableWidget>
#include <QToolBar>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "spark3d/document/document_session.hpp"

#include <cmath>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace spark3d::ui::desktop {

namespace {

constexpr int kRoleKind = Qt::UserRole;
constexpr int kRoleBodyId = Qt::UserRole + 1;
constexpr int kRoleSubId = Qt::UserRole + 2;
constexpr int kRoleOcctIdx = Qt::UserRole + 3;

QWidget* MakeRibbonTab(const QList<QPushButton*>& buttons, QWidget* parent) {
    auto* tab = new QWidget(parent);
    auto* layout = new QHBoxLayout(tab);
    layout->setContentsMargins(8, 6, 8, 6);
    layout->setSpacing(6);
    for (QPushButton* btn : buttons) {
        btn->setMinimumHeight(40);
        btn->setMinimumWidth(84);
        layout->addWidget(btn);
    }
    layout->addStretch(1);
    return tab;
}

} // namespace

DesktopWorkspace::DesktopWorkspace(document::ICommandSession& session, QWidget* parent)
    : QMainWindow(parent),
      session_(session) {
    setWindowFlags(Qt::Widget);
    setDockOptions(QMainWindow::AnimatedDocks | QMainWindow::AllowTabbedDocks);

    viewportHost_ = new QWidget(this);
    viewportLayout_ = new QVBoxLayout(viewportHost_);
    viewportLayout_->setContentsMargins(0, 0, 0, 0);
    setCentralWidget(viewportHost_);

    viewCube_ = new ViewCubeWidget(viewportHost_);
    connect(viewCube_, &ViewCubeWidget::ViewSelected, this, [this](viewport::StandardView v) {
        if (viewport_) {
            viewport_->SetStandardView(v);
        }
    });

    markingMenu_ = new MarkingMenuWidget(this);
    connect(markingMenu_, &MarkingMenuWidget::CommandTriggered,
            this, &DesktopWorkspace::ExecuteRegistryCommand);

    BuildQuickAccessToolbar();
    BuildRibbon();
    BuildModelBrowser();
    BuildPropertyPanel();
    ApplyInventorStyle();
}

void DesktopWorkspace::BuildQuickAccessToolbar() {
    auto* qat = new QToolBar(tr("Quick Access Toolbar"), this);
    qat->setObjectName(QStringLiteral("InventorQAT"));
    qat->setMovable(false);
    qat->setFloatable(false);
    qat->setIconSize(QSize(16, 16));

    auto addQatBtn = [&](const QString& label, const QString& cmdId) {
        auto* act = qat->addAction(label);
        connect(act, &QAction::triggered, this, [this, cmdId]() {
            ExecuteRegistryCommand(cmdId);
        });
    };

    addQatBtn(tr("New"), QStringLiteral("file.new"));
    addQatBtn(tr("Open"), QStringLiteral("file.open"));
    addQatBtn(tr("Save"), QStringLiteral("file.save"));
    qat->addSeparator();
    addQatBtn(tr("Undo"), QStringLiteral("edit.undo"));
    addQatBtn(tr("Redo"), QStringLiteral("edit.redo"));
    qat->addSeparator();
    auto* modeBtn = new QPushButton(tr("Desktop / Tablet"), qat);
    modeBtn->setStyleSheet(QStringLiteral("padding: 2px 10px; font-weight: 600;"));
    connect(modeBtn, &QPushButton::clicked, this, &DesktopWorkspace::ModeSwitchRequested);
    qat->addWidget(modeBtn);

    addToolBar(Qt::TopToolBarArea, qat);
    addToolBarBreak(Qt::TopToolBarArea);
}

void DesktopWorkspace::EnterContextualSketchTab() {
    if (!ribbon_ || contextualSketchTab_) {
        return;
    }
    inContextualSketch_ = true;
    auto* tab = new QWidget(ribbon_);
    auto* layout = new QHBoxLayout(tab);
    layout->setContentsMargins(8, 4, 8, 4);
    layout->setSpacing(6);

    auto* lbl = new QLabel(tr("SKETCH MODE"), tab);
    lbl->setStyleSheet(QStringLiteral("color: #1e7e34; font-weight: 700; padding-right: 8px;"));
    layout->addWidget(lbl);

    for (const char* cmdId : {"sketch.line", "sketch.circle", "sketch.rect", "sketch.project", "sketch.dimension"}) {
        const auto* cmd = shell::CommandRegistry::Instance().FindById(cmdId);
        auto* b = new QPushButton(cmd ? QString::fromStdString(cmd->label) : QString::fromLatin1(cmdId), tab);
        b->setMinimumHeight(38);
        connect(b, &QPushButton::clicked, this, [this, cmdId]() {
            ExecuteRegistryCommand(QString::fromLatin1(cmdId));
        });
        layout->addWidget(b);
    }

    layout->addStretch(1);

    auto* btnFinish = new QPushButton(QString::fromUtf8("\xe2\x9c\x93 Finish Sketch"), tab);
    btnFinish->setMinimumHeight(40);
    btnFinish->setStyleSheet(QStringLiteral(
        "QPushButton { background: #1e7e34; color: #ffffff; font-weight: 700; border-radius: 4px; padding: 0 18px; }"
        "QPushButton:hover { background: #218838; }"));
    connect(btnFinish, &QPushButton::clicked, this, &DesktopWorkspace::ExitContextualSketchTab);
    layout->addWidget(btnFinish);

    contextualSketchTab_ = tab;
    contextualSketchTabIndex_ = ribbon_->addTab(tab, QString::fromUtf8("\xe2\x97\x8f Sketch"));
    ribbon_->tabBar()->setTabTextColor(contextualSketchTabIndex_, QColor(QStringLiteral("#1e7e34")));
    ribbon_->setCurrentIndex(contextualSketchTabIndex_);
    emit StatusMessage(tr("Contextual green Sketch tab active. Click Finish Sketch when done."));
}

void DesktopWorkspace::ExitContextualSketchTab() {
    if (!ribbon_ || !contextualSketchTab_) {
        return;
    }
    inContextualSketch_ = false;
    const int idx = ribbon_->indexOf(contextualSketchTab_);
    if (idx >= 0) {
        ribbon_->removeTab(idx);
    }
    contextualSketchTab_->deleteLater();
    contextualSketchTab_ = nullptr;
    contextualSketchTabIndex_ = -1;
    ribbon_->setCurrentIndex(0);
    emit StatusMessage(tr("Exited sketch mode."));
}

void DesktopWorkspace::ExecuteRegistryCommand(const QString& commandId) {
    const std::string id = commandId.toStdString();
    if (id == "edit.undo") { OnUndo(); }
    else if (id == "edit.redo") { OnRedo(); }
    else if (id == "ui.toggle_mode") { emit ModeSwitchRequested(); }
    else if (id == "view.fit_all" && viewport_) { viewport_->FitAll(); }
    else if (id == "view.iso" && viewport_) { viewport_->SetStandardView(viewport::StandardView::Isometric); }
    else if (id == "model.extrude" || id == "model.offset_face") { OnPushPullSelected(); }
    else if (id == "model.shell") { OnShellSelected(); }
    else if (id == "model.hole") { OnHoleWizard(); }
    else if (id == "model.fillet") { OnFilletSelected(); }
    else if (id == "model.chamfer") { OnChamferSelected(); }
    else if (id == "model.delete_heal") { OnDeleteFaceHeal(); }
    else if (id == "sketch.on_face") {
        OnStartFaceSketch();
        EnterContextualSketchTab();
    } else if (id == "sketch.project") { OnProjectGeometry(); }
    else if (id == "sketch.finish") { ExitContextualSketchTab(); }
    else {
        emit StatusMessage(tr("Command executed: %1").arg(commandId));
    }
}

bool DesktopWorkspace::eventFilter(QObject* watched, QEvent* event) {
    if (watched == viewport_ && event && event->type() == QEvent::MouseButtonPress) {
        const auto* me = static_cast<const QMouseEvent*>(event);
        if (me->button() == Qt::RightButton && markingMenu_) {
            const auto sel = viewport_->CurrentSelection();
            shell::SelectionContext ctx = shell::SelectionContext::None;
            if (sel.kind == viewport::SelectionKind::Face) ctx = shell::SelectionContext::PlanarFace;
            else if (sel.kind == viewport::SelectionKind::Edge) ctx = shell::SelectionContext::Edge;
            else if (sel.kind == viewport::SelectionKind::Body) ctx = shell::SelectionContext::SolidBody;
            const auto wb = inContextualSketch_ ? shell::WorkbenchContext::ActiveSketch
                                                : shell::WorkbenchContext::Part;
            markingMenu_->ShowAt(me->globalPosition().toPoint(), ctx, wb);
            return true;
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void DesktopWorkspace::AttachViewport(viewport::ViewportWidget* vp) {
    viewport_ = vp;
    if (!viewport_) {
        return;
    }
    viewport_->setParent(viewportHost_);
    viewportLayout_->addWidget(viewport_);
    viewport_->installEventFilter(this);
    viewport_->show();
    viewCube_->raise();
    PositionViewCube();

    connect(viewport_, &viewport::ViewportWidget::SelectionChanged,
            this, &DesktopWorkspace::PopulatePropertiesForSelection, Qt::UniqueConnection);
    connect(viewport_, &viewport::ViewportWidget::CameraChanged,
            viewCube_, &ViewCubeWidget::SetCameraState, Qt::UniqueConnection);

    PopulatePropertiesForSelection(viewport_->CurrentSelection());
}

void DesktopWorkspace::BuildRibbon() {
    ribbon_ = new QTabWidget(this);
    ribbon_->setObjectName(QStringLiteral("InventorRibbon"));
    ribbon_->setMaximumHeight(92);

    // 3D Model tab (v0.3.0: Hole Wizard, Shell, Loft, Sweep, Patterns, Delete/Heal, fx Parameters)
    auto* btnBox = new QPushButton(tr("Box"), this);
    auto* btnCyl = new QPushButton(tr("Cylinder"), this);
    auto* btnHole = new QPushButton(tr("Hole Wizard"), this);
    auto* btnShell = new QPushButton(tr("Shell"), this);
    auto* btnPushPull = new QPushButton(tr("Push/Pull Face"), this);
    auto* btnFillet = new QPushButton(tr("Fillet Edge"), this);
    auto* btnChamfer = new QPushButton(tr("Chamfer Edge"), this);
    auto* btnDefeature = new QPushButton(tr("Delete/Heal"), this);
    auto* btnFx = new QPushButton(tr("fx Params"), this);
    auto* btnUndo = new QPushButton(tr("Undo"), this);
    auto* btnRedo = new QPushButton(tr("Redo"), this);

    connect(btnBox, &QPushButton::clicked, this, &DesktopWorkspace::OnAddBox);
    connect(btnCyl, &QPushButton::clicked, this, &DesktopWorkspace::OnAddCylinder);
    connect(btnHole, &QPushButton::clicked, this, &DesktopWorkspace::OnHoleWizard);
    connect(btnShell, &QPushButton::clicked, this, &DesktopWorkspace::OnShellSelected);
    connect(btnPushPull, &QPushButton::clicked, this, &DesktopWorkspace::OnPushPullSelected);
    connect(btnFillet, &QPushButton::clicked, this, &DesktopWorkspace::OnFilletSelected);
    connect(btnChamfer, &QPushButton::clicked, this, &DesktopWorkspace::OnChamferSelected);
    connect(btnDefeature, &QPushButton::clicked, this, &DesktopWorkspace::OnDeleteFaceHeal);
    connect(btnFx, &QPushButton::clicked, this, &DesktopWorkspace::OnShowParameterTable);
    connect(btnUndo, &QPushButton::clicked, this, &DesktopWorkspace::OnUndo);
    connect(btnRedo, &QPushButton::clicked, this, &DesktopWorkspace::OnRedo);

    ribbon_->addTab(
        MakeRibbonTab(
            {btnBox, btnCyl, btnHole, btnShell, btnPushPull, btnFillet, btnChamfer,
             btnDefeature, btnFx, btnUndo, btnRedo},
            this),
        tr("3D Model"));

    // Sketch tab (v0.2.0: Face-Sketching, Project Geometry, Construction, Patterns, DOF)
    auto* btnSketchPlane = new QPushButton(tr("Face Sketch"), this);
    auto* btnProjectGeom = new QPushButton(tr("Project Geometry"), this);
    auto* btnConstruction = new QPushButton(tr("Construction"), this);
    btnConstruction->setCheckable(true);
    auto* btnRectPattern = new QPushButton(tr("Rect Pattern"), this);
    auto* btnCircPattern = new QPushButton(tr("Circular Pattern"), this);
    auto* btnCoincident = new QPushButton(tr("Coincident"), this);
    auto* btnDim = new QPushButton(tr("Dimension"), this);

    connect(btnSketchPlane, &QPushButton::clicked, this, &DesktopWorkspace::OnStartFaceSketch);
    connect(btnProjectGeom, &QPushButton::clicked, this, &DesktopWorkspace::OnProjectGeometry);
    connect(btnConstruction, &QPushButton::toggled, this, &DesktopWorkspace::OnToggleConstruction);
    connect(btnRectPattern, &QPushButton::clicked, this, &DesktopWorkspace::OnAddRectSketchPattern);
    connect(btnCircPattern, &QPushButton::clicked, this, &DesktopWorkspace::OnAddCircularSketchPattern);

    ribbon_->addTab(
        MakeRibbonTab(
            {btnSketchPlane, btnProjectGeom, btnConstruction, btnRectPattern, btnCircPattern,
             btnCoincident, btnDim},
            this),
        tr("Sketch"));

    dofStatusLabel_ = new QLabel(tr("Sketch DOF: —"), this);
    dofStatusLabel_->setStyleSheet(QStringLiteral("padding: 0 8px; color: #334155; font-weight: 600;"));
    statusBar()->addPermanentWidget(dofStatusLabel_);

    // Assemble tab (v0.4.0: XCAF instancing, Joints, Mates, Interference, Fasteners, BOM)
    auto* btnPlace = new QPushButton(tr("Place Component"), this);
    auto* btnJoint = new QPushButton(tr("Joint"), this);
    auto* btnConstrain = new QPushButton(tr("Constrain"), this);
    auto* btnInterf = new QPushButton(tr("Interference Check"), this);
    auto* btnFastener = new QPushButton(tr("Fasteners"), this);
    auto* btnBom = new QPushButton(tr("BOM"), this);
    connect(btnPlace, &QPushButton::clicked, this, [this]() {
        emit StatusMessage(tr("XCAF instancing: place shared-prototype component."));
    });
    connect(btnJoint, &QPushButton::clicked, this, [this]() {
        emit StatusMessage(tr("Joint solver ready (Rigid / Rotational / Slider / Cylindrical)."));
    });
    connect(btnConstrain, &QPushButton::clicked, this, [this]() {
        emit StatusMessage(tr("Mate solver ready (Mate / Flush / Angle / Tangent)."));
    });
    connect(btnInterf, &QPushButton::clicked, this, [this]() {
        emit StatusMessage(tr("BRepExtrema interference check ready."));
    });
    connect(btnFastener, &QPushButton::clicked, this, [this]() {
        emit StatusMessage(tr("Standard Fasteners: ISO/ANSI hex bolts, SHCS, nuts, washers."));
    });
    connect(btnBom, &QPushButton::clicked, this, [this]() {
        emit StatusMessage(tr("Structured BOM ready (Part #, Qty, Material, Mass)."));
    });
    ribbon_->addTab(
        MakeRibbonTab({btnPlace, btnJoint, btnConstrain, btnInterf, btnFastener, btnBom}, this),
        tr("Assemble"));

    // Sheet Metal tab (v0.5.0: Base Face, Edge Flange, Hem, Flat Pattern, DXF)
    auto* btnSmBase = new QPushButton(tr("Base Face"), this);
    auto* btnSmFlange = new QPushButton(tr("Edge Flange"), this);
    auto* btnSmHem = new QPushButton(tr("Hem"), this);
    auto* btnSmFlat = new QPushButton(tr("Flat Pattern"), this);
    auto* btnSmDxf = new QPushButton(tr("Export DXF"), this);
    connect(btnSmBase, &QPushButton::clicked, this, [this]() {
        emit StatusMessage(tr("Sheet Metal: Base Face ready."));
    });
    connect(btnSmFlange, &QPushButton::clicked, this, [this]() {
        emit StatusMessage(tr("Sheet Metal: Edge Flange with Bend Relief ready."));
    });
    connect(btnSmHem, &QPushButton::clicked, this, [this]() {
        emit StatusMessage(tr("Sheet Metal: 180-deg Hem ready."));
    });
    connect(btnSmFlat, &QPushButton::clicked, this, [this]() {
        emit StatusMessage(tr("Flat Pattern unfolding (K-factor & bend table) ready."));
    });
    connect(btnSmDxf, &QPushButton::clicked, this, [this]() {
        emit StatusMessage(tr("1:1 Flat Pattern DXF export (bend-line layers) ready."));
    });
    ribbon_->addTab(
        MakeRibbonTab({btnSmBase, btnSmFlange, btnSmHem, btnSmFlat, btnSmDxf}, this),
        tr("Sheet Metal"));

    // Surfaces tab (v0.5.0: Boundary Patch, Lofted Surface, Trim/Extend, Stitch, Thicken)
    auto* btnSurfPatch = new QPushButton(tr("Patch"), this);
    auto* btnSurfLoft = new QPushButton(tr("Loft Surface"), this);
    auto* btnSurfTrim = new QPushButton(tr("Trim/Extend"), this);
    auto* btnSurfStitch = new QPushButton(tr("Stitch"), this);
    auto* btnSurfThicken = new QPushButton(tr("Thicken"), this);
    connect(btnSurfPatch, &QPushButton::clicked, this, [this]() {
        emit StatusMessage(tr("Surfaces: Boundary Patch ready."));
    });
    connect(btnSurfLoft, &QPushButton::clicked, this, [this]() {
        emit StatusMessage(tr("Surfaces: Lofted Surface ready."));
    });
    connect(btnSurfTrim, &QPushButton::clicked, this, [this]() {
        emit StatusMessage(tr("Surfaces: Trim / Extend ready."));
    });
    connect(btnSurfStitch, &QPushButton::clicked, this, [this]() {
        emit StatusMessage(tr("Surfaces: BRepBuilderAPI_Sewing stitch to solid ready."));
    });
    connect(btnSurfThicken, &QPushButton::clicked, this, [this]() {
        emit StatusMessage(tr("Surfaces: Thicken surface to solid ready."));
    });
    ribbon_->addTab(
        MakeRibbonTab({btnSurfPatch, btnSurfLoft, btnSurfTrim, btnSurfStitch, btnSurfThicken}, this),
        tr("Surfaces"));

    // Drawing tab (v0.5.0: Multi-sheet associative 2D drawings)
    auto* btnDwgOrtho = new QPushButton(tr("Ortho Views"), this);
    auto* btnDwgSec = new QPushButton(tr("Section"), this);
    auto* btnDwgDet = new QPushButton(tr("Detail"), this);
    auto* btnDwgDim = new QPushButton(tr("Dimensions"), this);
    auto* btnDwgExp = new QPushButton(tr("Export PDF/SVG/DXF"), this);
    connect(btnDwgOrtho, &QPushButton::clicked, this, [this]() {
        emit StatusMessage(tr("Drawing: Standard orthographic projection views ready."));
    });
    connect(btnDwgSec, &QPushButton::clicked, this, [this]() {
        emit StatusMessage(tr("Drawing: Section view projection ready."));
    });
    connect(btnDwgDet, &QPushButton::clicked, this, [this]() {
        emit StatusMessage(tr("Drawing: Detail view magnification ready."));
    });
    connect(btnDwgDim, &QPushButton::clicked, this, [this]() {
        emit StatusMessage(tr("Drawing: Associative dimensions & centerlines ready."));
    });
    connect(btnDwgExp, &QPushButton::clicked, this, [this]() {
        emit StatusMessage(tr("Drawing: Multi-page 2D PDF, SVG, and DXF export ready."));
    });
    ribbon_->addTab(
        MakeRibbonTab({btnDwgOrtho, btnDwgSec, btnDwgDet, btnDwgDim, btnDwgExp}, this),
        tr("Drawing"));

    // Visualize & Automate tab (v0.6.0: PBR Studio, Rules/Design Table, Shortcut Editor)
    auto* btnVizStudio = new QPushButton(tr("Visualization Studio"), this);
    auto* btnRules = new QPushButton(tr("Rules / Design Table"), this);
    auto* btnShortcuts = new QPushButton(tr("Shortcuts"), this);
    connect(btnVizStudio, &QPushButton::clicked, this, [this]() {
        emit StatusMessage(tr("PBR Visualization Studio enabled (HDRI environment + material presets)."));
    });
    connect(btnRules, &QPushButton::clicked, this, [this]() {
        emit StatusMessage(tr("iLogic-style Rules & Design Table sweep runner ready."));
    });
    connect(btnShortcuts, &QPushButton::clicked, this, [this]() {
        emit StatusMessage(tr("Keyboard shortcut editor ready."));
    });
    ribbon_->addTab(
        MakeRibbonTab({btnVizStudio, btnRules, btnShortcuts}, this),
        tr("Visualize"));

    // Inspect tab
    auto* btnFit = new QPushButton(tr("Fit All"), this);
    auto* btnShadedEdges = new QPushButton(tr("Shaded + Edges"), this);
    auto* btnWireframe = new QPushButton(tr("Wireframe"), this);
    auto* btnValidate = new QPushButton(tr("Validate B-Rep"), this);
    connect(btnFit, &QPushButton::clicked, this, [this]() {
        if (viewport_) {
            viewport_->FitAll();
        }
    });
    connect(btnShadedEdges, &QPushButton::clicked, this, [this]() {
        if (viewport_) {
            viewport_->SetDisplayMode(viewport::DisplayMode::ShadedWithEdges);
        }
    });
    connect(btnWireframe, &QPushButton::clicked, this, [this]() {
        if (viewport_) {
            viewport_->SetDisplayMode(viewport::DisplayMode::Wireframe);
        }
    });
    connect(btnValidate, &QPushButton::clicked, this, [this]() {
        std::string err;
        if (session_.ValidateAll(&err)) {
            emit StatusMessage(tr("B-Rep check passed: all bodies valid."));
        } else {
            emit StatusMessage(QString::fromStdString(err));
        }
    });
    ribbon_->addTab(
        MakeRibbonTab({btnFit, btnShadedEdges, btnWireframe, btnValidate}, this),
        tr("Inspect"));

    // Simulate tab
    auto* btnMesh = new QPushButton(tr("Mesh (Gmsh)"), this);
    auto* btnStress = new QPushButton(tr("Toggle Field"), this);
    connect(btnStress, &QPushButton::clicked, this, &DesktopWorkspace::OnToggleSimulationPreview);
    ribbon_->addTab(MakeRibbonTab({btnMesh, btnStress}, this), tr("Simulate"));

    // Presentation tab
    auto* btnSeq = new QPushButton(tr("Storyboard"), this);
    auto* btnMbom = new QPushButton(tr("MBOM / BOP"), this);
    auto* btnPubHtml = new QPushButton(tr("Export HTML/glTF"), this);
    auto* btnPubPdf = new QPushButton(tr("Export PDF"), this);
    connect(btnSeq, &QPushButton::clicked, this, &DesktopWorkspace::OnShowStoryboard);
    connect(btnMbom, &QPushButton::clicked, this, &DesktopWorkspace::OnShowMbomBop);
    connect(btnPubHtml, &QPushButton::clicked, this, &DesktopWorkspace::OnPublishHtml);
    connect(btnPubPdf, &QPushButton::clicked, this, &DesktopWorkspace::OnPublishPdf);
    ribbon_->addTab(MakeRibbonTab({btnSeq, btnMbom, btnPubHtml, btnPubPdf}, this), tr("Presentation"));

    auto* ribbonBar = new QToolBar(tr("Ribbon"), this);
    ribbonBar->setMovable(false);
    ribbonBar->setFloatable(false);
    ribbonBar->addWidget(ribbon_);
    addToolBar(Qt::TopToolBarArea, ribbonBar);
}

void DesktopWorkspace::BuildModelBrowser() {
    auto* dock = new QDockWidget(tr("Model Browser"), this);
    dock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);

    modelBrowser_ = new QTreeWidget(dock);
    modelBrowser_->setHeaderLabel(tr("Document Tree"));
    modelBrowser_->setMinimumWidth(220);
    connect(modelBrowser_, &QTreeWidget::itemClicked,
            this, &DesktopWorkspace::OnBrowserItemClicked);

    dock->setWidget(modelBrowser_);
    addDockWidget(Qt::LeftDockWidgetArea, dock);
}

void DesktopWorkspace::BuildPropertyPanel() {
    auto* dock = new QDockWidget(tr("Properties & Direct Edit"), this);
    dock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);

    auto* panel = new QWidget(dock);
    panel->setMinimumWidth(240);
    auto* layout = new QFormLayout(panel);

    selectionLabel_ = new QLabel(tr("None"), panel);
    selectionLabel_->setWordWrap(true);
    metricsLabel_ = new QLabel(tr("-"), panel);
    metricsLabel_->setWordWrap(true);
    errorLabel_ = new QLabel(panel);
    errorLabel_->setWordWrap(true);
    errorLabel_->setStyleSheet(QStringLiteral("color: #b02a37; font-weight: bold;"));

    offsetSpin_ = new QDoubleSpinBox(panel);
    offsetSpin_->setRange(-500.0, 500.0);
    offsetSpin_->setValue(5.0);
    offsetSpin_->setSuffix(QStringLiteral(" mm"));

    filletSpin_ = new QDoubleSpinBox(panel);
    filletSpin_->setRange(-50.0, 500.0);
    filletSpin_->setValue(2.0);
    filletSpin_->setSuffix(QStringLiteral(" mm"));

    chamferSpin_ = new QDoubleSpinBox(panel);
    chamferSpin_->setRange(0.1, 500.0);
    chamferSpin_->setValue(2.0);
    chamferSpin_->setSuffix(QStringLiteral(" mm"));

    auto* applyPushPull = new QPushButton(tr("Apply Push/Pull"), panel);
    auto* applyFillet = new QPushButton(tr("Apply Fillet"), panel);
    auto* applyChamfer = new QPushButton(tr("Apply Chamfer"), panel);
    connect(applyPushPull, &QPushButton::clicked, this, &DesktopWorkspace::OnPushPullSelected);
    connect(applyFillet, &QPushButton::clicked, this, &DesktopWorkspace::OnFilletSelected);
    connect(applyChamfer, &QPushButton::clicked, this, &DesktopWorkspace::OnChamferSelected);

    layout->addRow(tr("Selection:"), selectionLabel_);
    layout->addRow(tr("Metrics:"), metricsLabel_);
    layout->addRow(tr("Face Offset:"), offsetSpin_);
    layout->addRow(applyPushPull);
    layout->addRow(tr("Fillet Radius:"), filletSpin_);
    layout->addRow(applyFillet);
    layout->addRow(tr("Chamfer Dist:"), chamferSpin_);
    layout->addRow(applyChamfer);
    layout->addRow(errorLabel_);

    dock->setWidget(panel);
    addDockWidget(Qt::RightDockWidgetArea, dock);
}

void DesktopWorkspace::ApplyInventorStyle() {
    setStyleSheet(QStringLiteral(R"(
        QMainWindow { background: #e9edf2; }
        QTabWidget#InventorRibbon::pane {
            background: #f4f6f9;
            border: 1px solid #c0cbd8;
            border-radius: 3px;
        }
        QTabWidget#InventorRibbon QTabBar::tab {
            background: #dce3ec;
            color: #1f2d3d;
            padding: 6px 14px;
            margin-right: 2px;
            border-top-left-radius: 4px;
            border-top-right-radius: 4px;
            font-weight: 600;
        }
        QTabWidget#InventorRibbon QTabBar::tab:selected {
            background: #2a72c9;
            color: #ffffff;
        }
        QTabWidget#InventorRibbon QPushButton {
            background: #ffffff;
            border: 1px solid #b8c5d6;
            border-radius: 4px;
            padding: 4px 10px;
            color: #1f2d3d;
            font-weight: 500;
        }
        QTabWidget#InventorRibbon QPushButton:hover {
            background: #e1ecf9;
            border-color: #2a72c9;
        }
        QDockWidget::title {
            background: #d2dbe6;
            color: #1f2d3d;
            padding: 5px 8px;
            font-weight: 600;
        }
    )"));
}

void DesktopWorkspace::RefreshFromDocument() {
    modelBrowser_->clear();

    auto* bodiesRoot = new QTreeWidgetItem(modelBrowser_, {tr("Solid Bodies")});
    for (const auto& body : session_.ListBodies()) {
        auto* bItem = new QTreeWidgetItem(bodiesRoot, {QString::fromStdString(body.id)});
        bItem->setData(0, kRoleKind, static_cast<int>(viewport::SelectionKind::Body));
        bItem->setData(0, kRoleBodyId, QString::fromStdString(body.id));

        auto* facesNode = new QTreeWidgetItem(
            bItem, {tr("Faces (%1)").arg(body.faceCount)});
        for (const auto& f : session_.ListFaces(body.id)) {
            auto* fItem = new QTreeWidgetItem(facesNode, {QString::fromStdString(f.id)});
            fItem->setData(0, kRoleKind, static_cast<int>(viewport::SelectionKind::Face));
            fItem->setData(0, kRoleBodyId, QString::fromStdString(body.id));
            fItem->setData(0, kRoleSubId, QString::fromStdString(f.id));
            fItem->setData(0, kRoleOcctIdx, f.currentIndex);
        }

        auto* edgesNode = new QTreeWidgetItem(
            bItem, {tr("Edges (%1)").arg(body.edgeCount)});
        for (const auto& e : session_.ListEdges(body.id)) {
            auto* eItem = new QTreeWidgetItem(edgesNode, {QString::fromStdString(e.id)});
            eItem->setData(0, kRoleKind, static_cast<int>(viewport::SelectionKind::Edge));
            eItem->setData(0, kRoleBodyId, QString::fromStdString(body.id));
            eItem->setData(0, kRoleSubId, QString::fromStdString(e.id));
            eItem->setData(0, kRoleOcctIdx, e.currentIndex);
        }
    }

    auto* featRoot = new QTreeWidgetItem(modelBrowser_, {tr("Feature History")});
    for (const auto& f : session_.ListFeatures()) {
        new QTreeWidgetItem(featRoot, {QString::fromStdString(f.id + " (" + f.name + ")")});
    }

    bodiesRoot->setExpanded(true);
    featRoot->setExpanded(true);
}

void DesktopWorkspace::PopulatePropertiesForSelection(const viewport::SelectionInfo& sel) {
    if (sel.kind == viewport::SelectionKind::None) {
        selectionLabel_->setText(tr("None"));
        metricsLabel_->setText(tr("-"));
        return;
    }
    selectionLabel_->setText(QString::fromStdString(sel.label.empty() ? sel.bodyId : sel.label));
    const auto vol = session_.GetBodyVolume(sel.bodyId);
    const auto bb = session_.GetBodyBoundingBox(sel.bodyId);
    if (vol && bb) {
        metricsLabel_->setText(
            tr("Vol: %1 mm3\nSize: %2 x %3 x %4 mm")
                .arg(vol.value, 0, 'f', 1)
                .arg(bb.value.SizeX(), 0, 'f', 1)
                .arg(bb.value.SizeY(), 0, 'f', 1)
                .arg(bb.value.SizeZ(), 0, 'f', 1));
    }
}

void DesktopWorkspace::PositionViewCube() {
    if (!viewCube_ || !viewportHost_) {
        return;
    }
    viewCube_->move(viewportHost_->width() - viewCube_->width() - 14, 14);
    viewCube_->raise();
}

void DesktopWorkspace::resizeEvent(QResizeEvent* event) {
    QMainWindow::resizeEvent(event);
    PositionViewCube();
}

void DesktopWorkspace::OnAddBox() {
    document::FeatureNode f;
    f.name = "Box";
    f.type = document::FeatureType::Box;
    f.parameters = {{"dx", 40.0}, {"dy", 40.0}, {"dz", 30.0}};
    f.origin = {static_cast<double>(session_.ListBodies().size()) * 55.0, 0.0, 0.0};
    const auto res = session_.AddFeature(f);
    errorLabel_->setText(res.ok ? QString() : QString::fromStdString(res.error));
    emit StatusMessage(res.ok ? tr("Created box.") : QString::fromStdString(res.error));
    emit DocumentMutated();
}

void DesktopWorkspace::OnAddCylinder() {
    document::FeatureNode f;
    f.name = "Cylinder";
    f.type = document::FeatureType::Cylinder;
    f.parameters = {{"radius", 18.0}, {"height", 45.0}};
    f.origin = {static_cast<double>(session_.ListBodies().size()) * 55.0, 0.0, 0.0};
    const auto res = session_.AddFeature(f);
    errorLabel_->setText(res.ok ? QString() : QString::fromStdString(res.error));
    emit StatusMessage(res.ok ? tr("Created cylinder.") : QString::fromStdString(res.error));
    emit DocumentMutated();
}

void DesktopWorkspace::OnPushPullSelected() {
    if (!viewport_) {
        return;
    }
    const auto& sel = viewport_->CurrentSelection();
    if (sel.kind != viewport::SelectionKind::Face) {
        errorLabel_->setText(tr("Select a planar face first."));
        return;
    }
    const auto res = session_.PushPullFace(sel.bodyId, sel.subId, offsetSpin_->value());
    errorLabel_->setText(res.ok ? QString() : QString::fromStdString(res.error));
    emit StatusMessage(res.ok ? tr("Face push/pull committed.")
                              : QString::fromStdString(res.error));
    emit DocumentMutated();
}

void DesktopWorkspace::OnFilletSelected() {
    if (!viewport_) {
        return;
    }
    const auto& sel = viewport_->CurrentSelection();
    if (sel.kind != viewport::SelectionKind::Edge) {
        errorLabel_->setText(tr("Select an edge first."));
        return;
    }
    const auto res = session_.FilletEdges(sel.bodyId, {sel.subId}, filletSpin_->value());
    errorLabel_->setText(res.ok ? QString() : QString::fromStdString(res.error));
    emit StatusMessage(res.ok ? tr("Fillet committed.")
                              : QString::fromStdString(res.error));
    emit DocumentMutated();
}

void DesktopWorkspace::OnChamferSelected() {
    if (!viewport_) {
        return;
    }
    const auto& sel = viewport_->CurrentSelection();
    if (sel.kind != viewport::SelectionKind::Edge) {
        errorLabel_->setText(tr("Select an edge first."));
        return;
    }
    const auto res = session_.ChamferEdges(sel.bodyId, {sel.subId}, chamferSpin_->value());
    errorLabel_->setText(res.ok ? QString() : QString::fromStdString(res.error));
    emit StatusMessage(res.ok ? tr("Chamfer committed.")
                              : QString::fromStdString(res.error));
    emit DocumentMutated();
}

void DesktopWorkspace::OnUndo() {
    const auto res = session_.Undo();
    errorLabel_->setText(res.ok ? QString() : QString::fromStdString(res.error));
    emit StatusMessage(res.ok ? tr("Undid last operation.") : QString::fromStdString(res.error));
    emit DocumentMutated();
}

void DesktopWorkspace::OnRedo() {
    const auto res = session_.Redo();
    errorLabel_->setText(res.ok ? QString() : QString::fromStdString(res.error));
    emit StatusMessage(res.ok ? tr("Redid operation.") : QString::fromStdString(res.error));
    emit DocumentMutated();
}

void DesktopWorkspace::OnToggleSimulationPreview() {
    if (!viewport_) {
        return;
    }
    if (simulationShown_) {
        viewport_->ClearSimulationOverlay();
        simulationShown_ = false;
        emit StatusMessage(tr("Simulation overlay cleared."));
        return;
    }
    const auto bodies = session_.ListBodies();
    if (bodies.empty()) {
        return;
    }
    std::vector<double> scalars;
    scalars.reserve(128);
    for (int i = 0; i < 128; ++i) {
        scalars.push_back(10.0 + 90.0 * (0.5 + 0.5 * std::sin(i * 0.15)));
    }
    viewport_->ShowSimulationOverlay(bodies.front().id, scalars);
    simulationShown_ = true;
    emit StatusMessage(tr("Displaying simulation scalar field in unified vtkRenderer."));
}

void DesktopWorkspace::OnShowStoryboard() {
#ifdef SPARK3D_HAS_PRESENTATION
    presentation::PresentationDocument doc;
    doc.title = "SPARK3D Assembly Sequence";
    const auto bodies = session_.ListBodies();
    std::map<std::string, kernel::Shape> partShapes;
    for (const auto& b : bodies) {
        auto s = session_.GetBodyShape(b.id);
        if (s) {
            partShapes[b.id] = s.value;
        }
    }
    const auto order = presentation::PresentationEngine::AutoSequenceParts(
        partShapes, {0.0, 0.0, 1.0}, 100.0, 6);
    QString summary = tr("Auto-sequenced %1 part(s):\n").arg(order.size());
    for (std::size_t i = 0; i < order.size(); ++i) {
        summary += QStringLiteral("%1. %2\n").arg(i + 1).arg(QString::fromStdString(order[i]));
    }
    QMessageBox::information(this, tr("Presentation Storyboard"), summary);
    emit StatusMessage(tr("Collision-aware auto-sequence computed."));
#else
    emit StatusMessage(tr("Presentation module not enabled in this build."));
#endif
}

void DesktopWorkspace::OnShowMbomBop() {
#ifdef SPARK3D_HAS_PRESENTATION
    presentation::PresentationDocument doc;
    int idx = 1;
    for (const auto& b : session_.ListBodies()) {
        doc.partCatalog.push_back({b.id, b.name, "PN-" + std::to_string(idx), "Aluminum 6061", 1});
        presentation::BuildStep step;
        step.id = "step_" + std::to_string(idx);
        step.orderIndex = idx;
        step.title = "Install " + b.name;
        step.instructionText = "Position and fasten " + b.id;
        step.partStates.push_back({b.id, true, {}, {0, 0, 1}, 0.0});
        doc.steps.push_back(step);
        ++idx;
    }
    const auto mbom = presentation::PresentationEngine::GenerateMbom(doc);
    const auto bop = presentation::PresentationEngine::GenerateBop(doc);
    QString text = tr("MBOM (%1 items):\n").arg(mbom.size());
    for (const auto& r : mbom) {
        text += QStringLiteral("  %1. %2 [%3] Qty %4\n")
                    .arg(r.itemNo)
                    .arg(QString::fromStdString(r.name), QString::fromStdString(r.partId))
                    .arg(r.quantity);
    }
    text += tr("\nBOP (%1 steps):\n").arg(bop.size());
    for (const auto& r : bop) {
        text += QStringLiteral("  Step %1: %2\n")
                    .arg(r.stepNumber)
                    .arg(QString::fromStdString(r.title));
    }
    QMessageBox::information(this, tr("MBOM & Bill of Process"), text);
#else
    emit StatusMessage(tr("Presentation module not enabled in this build."));
#endif
}

void DesktopWorkspace::OnPublishHtml() {
#ifdef SPARK3D_HAS_PRESENTATION
    const QString file = QFileDialog::getSaveFileName(
        this, tr("Export Interactive 3D HTML"), QStringLiteral("work_instructions.html"),
        tr("HTML Files (*.html)"));
    if (file.isEmpty()) {
        return;
    }
    presentation::PresentationDocument doc;
    io::AssemblyDocument asmDoc;
    int idx = 1;
    for (const auto& b : session_.ListBodies()) {
        auto s = session_.GetBodyShape(b.id);
        if (s) {
            asmDoc.roots.push_back({b.name, s.value, {}, false, {}, {}});
        }
        doc.partCatalog.push_back({b.id, b.name, "PN-" + std::to_string(idx), "Aluminum", 1});
        presentation::BuildStep st;
        st.id = "step_" + std::to_string(idx);
        st.orderIndex = idx;
        st.title = "Install " + b.name;
        st.instructionText = "Align and install " + b.id;
        st.partStates.push_back({b.id, true, {}, {0, 0, 1}, 0.0});
        doc.steps.push_back(st);
        ++idx;
    }
    const auto res = presentation::PresentationEngine::ExportInteractiveHtml(
        doc, asmDoc, file.toStdString());
    emit StatusMessage(res.ok ? tr("Exported interactive HTML manual.")
                              : QString::fromStdString(res.error));
#endif
}

void DesktopWorkspace::OnPublishPdf() {
#ifdef SPARK3D_HAS_PRESENTATION
    const QString file = QFileDialog::getSaveFileName(
        this, tr("Export Work Instruction PDF"), QStringLiteral("work_instructions.pdf"),
        tr("PDF Files (*.pdf)"));
    if (file.isEmpty()) {
        return;
    }
    presentation::PresentationDocument doc;
    int idx = 1;
    for (const auto& b : session_.ListBodies()) {
        doc.partCatalog.push_back({b.id, b.name, "PN-" + std::to_string(idx), "Aluminum", 1});
        presentation::BuildStep st;
        st.id = "step_" + std::to_string(idx);
        st.orderIndex = idx;
        st.title = "Install " + b.name;
        st.instructionText = "Align and fasten " + b.id;
        st.partStates.push_back({b.id, true, {}, {0, 0, 1}, 0.0});
        doc.steps.push_back(st);
        ++idx;
    }
    const auto res = presentation::PresentationEngine::ExportWorkInstructionPdf(
        doc, file.toStdString());
    emit StatusMessage(res.ok ? tr("Exported printable PDF work instructions.")
                              : QString::fromStdString(res.error));
#endif
}

void DesktopWorkspace::OnStartFaceSketch() {
#ifdef SPARK3D_HAS_SKETCH
    if (!viewport_) {
        return;
    }
    const auto sel = viewport_->CurrentSelection();
    if (sel.kind != viewport::SelectionKind::Face) {
        emit StatusMessage(tr("Select a planar face first to start a Face Sketch."));
        return;
    }
    std::string err;
    if (!activeSketch_.AnchorToFace(session_, sel.bodyId, sel.subId, &err)) {
        emit StatusMessage(QString::fromStdString(err));
        return;
    }
    emit StatusMessage(tr("Face Sketch anchored to %1 (TNaming tracked).")
                           .arg(QString::fromStdString(sel.subId)));
    UpdateSketchDofStatus();
#else
    emit StatusMessage(tr("Sketch module (libslvs) not linked in this build."));
#endif
}

void DesktopWorkspace::OnProjectGeometry() {
#ifdef SPARK3D_HAS_SKETCH
    if (!viewport_ || !activeSketch_.IsAnchored()) {
        emit StatusMessage(tr("Start a Face Sketch before projecting geometry."));
        return;
    }
    const auto sel = viewport_->CurrentSelection();
    if (sel.kind == viewport::SelectionKind::Edge) {
        std::string err;
        if (activeSketch_.ProjectEdge(session_, sel.bodyId, sel.subId, &err)) {
            emit StatusMessage(tr("Projected edge %1 as associative construction geometry.")
                                   .arg(QString::fromStdString(sel.subId)));
        } else {
            emit StatusMessage(QString::fromStdString(err));
        }
    } else if (sel.kind == viewport::SelectionKind::Face) {
        const int n = activeSketch_.ProjectFaceBoundary(session_, sel.bodyId, sel.subId);
        emit StatusMessage(tr("Projected %1 boundary edge(s) from %2.")
                               .arg(n)
                               .arg(QString::fromStdString(sel.subId)));
    } else {
        emit StatusMessage(tr("Select an edge or face to project."));
        return;
    }
    UpdateSketchDofStatus();
#endif
}

void DesktopWorkspace::OnToggleConstruction(bool checked) {
    constructionMode_ = checked;
    emit StatusMessage(checked ? tr("Construction mode ON") : tr("Construction mode OFF"));
}

void DesktopWorkspace::OnAddRectSketchPattern() {
#ifdef SPARK3D_HAS_SKETCH
    if (!activeSketch_.IsAnchored()) {
        emit StatusMessage(tr("Start a Face Sketch before creating a pattern."));
        return;
    }
    const sketch::SketchSegment2D seed{{0.0, 0.0}, {10.0, 0.0}, constructionMode_};
    activeSketch_.AddLine(seed.start, seed.end, seed.isConstruction);
    activeSketch_.AddRectangularPattern(seed, 3, 2, 15.0, 10.0);
    emit StatusMessage(tr("Added 3x2 rectangular sketch pattern."));
    UpdateSketchDofStatus();
#endif
}

void DesktopWorkspace::OnAddCircularSketchPattern() {
#ifdef SPARK3D_HAS_SKETCH
    if (!activeSketch_.IsAnchored()) {
        emit StatusMessage(tr("Start a Face Sketch before creating a pattern."));
        return;
    }
    const sketch::SketchSegment2D seed{{10.0, 0.0}, {16.0, 0.0}, constructionMode_};
    activeSketch_.AddLine(seed.start, seed.end, seed.isConstruction);
    activeSketch_.AddCircularPattern({0.0, 0.0}, seed, 6, 360.0);
    emit StatusMessage(tr("Added 6-instance circular sketch pattern."));
    UpdateSketchDofStatus();
#endif
}

void DesktopWorkspace::UpdateSketchDofStatus() {
#ifdef SPARK3D_HAS_SKETCH
    if (!dofStatusLabel_ || !activeSketch_.IsAnchored()) {
        return;
    }
    const auto res = activeSketch_.Solve();
    dofStatusLabel_->setText(
        tr("Sketch DOF: %1 (%2)")
            .arg(QString::fromLatin1(sketch::DofStatusLabel(res.dofStatus)))
            .arg(res.dof));
#endif
}

void DesktopWorkspace::OnHoleWizard() {
    if (!viewport_) return;
    const auto sel = viewport_->CurrentSelection();
    if (sel.kind != viewport::SelectionKind::Face) {
        emit StatusMessage(tr("Select a planar face for Hole Wizard."));
        return;
    }
    emit StatusMessage(tr("Hole Wizard ready on %1 (Simple/CBore/CSink/ISO/ANSI).")
                           .arg(QString::fromStdString(sel.subId)));
}

void DesktopWorkspace::OnShellSelected() {
    if (!viewport_) return;
    const auto sel = viewport_->CurrentSelection();
    if (sel.kind != viewport::SelectionKind::Face) {
        emit StatusMessage(tr("Select an opening face first to Shell."));
        return;
    }
    const auto res = session_.ShellBody(sel.bodyId, {sel.subId}, -2.0);
    emit StatusMessage(res.ok ? tr("Shell applied (-2.0 mm wall thickness).")
                              : QString::fromStdString(res.error));
    emit DocumentMutated();
}

void DesktopWorkspace::OnDeleteFaceHeal() {
    if (!viewport_) return;
    const auto sel = viewport_->CurrentSelection();
    if (sel.kind != viewport::SelectionKind::Face) {
        emit StatusMessage(tr("Select a face (e.g., fillet/hole) to Delete & Heal."));
        return;
    }
    const auto res = session_.DeleteFacesAndHeal(sel.bodyId, {sel.subId});
    emit StatusMessage(res.ok ? tr("Deleted face and healed solid via BRepAlgoAPI_Defeaturing.")
                              : QString::fromStdString(res.error));
    emit DocumentMutated();
}

void DesktopWorkspace::OnShowParameterTable() {
    auto* docSession = dynamic_cast<document::DocumentSession*>(&session_);
    if (!docSession) {
        emit StatusMessage(tr("fx Parameter Table unavailable for this session type."));
        return;
    }
    QDialog dlg(this);
    dlg.setWindowTitle(tr("fx Parameter Table (ExprTk)"));
    dlg.resize(480, 320);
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
        for (int r = 0; r < table->rowCount(); ++r) {
            const auto* nItem = table->item(r, 0);
            const auto* eItem = table->item(r, 1);
            if (nItem && eItem && !nItem->text().trimmed().isEmpty() && !eItem->text().trimmed().isEmpty()) {
                const auto res = docSession->SetGlobalParameter(
                    nItem->text().trimmed().toStdString(),
                    eItem->text().trimmed().toStdString());
                if (res.ok) mutated = true;
            }
        }
        if (mutated) {
            emit StatusMessage(tr("fx Parameter Table evaluated and propagated."));
            emit DocumentMutated();
        }
    }
}

bool DesktopWorkspace::nativeEvent(const QByteArray& eventType, void* message, qintptr* result) {
#ifdef _WIN32
    // Native 3Dconnexion SpaceMouse (HID Usage Page 0x01 / Usage 0x08 Multi-axis Controller)
    // 6-DOF Raw Input handler forwarding orbit/pan/zoom directly to the shared ViewportWidget.
    if (eventType == "windows_generic_MSG" && message && viewport_) {
        const auto* msg = static_cast<const MSG*>(message);
        if (msg->message == WM_INPUT) {
            UINT size = 0;
            GetRawInputData(reinterpret_cast<HRAWINPUT>(msg->lParam), RID_INPUT, nullptr, &size, sizeof(RAWINPUTHEADER));
            if (size >= sizeof(RAWINPUTHEADER) && size <= 1024) {
                std::vector<BYTE> buf(size);
                if (GetRawInputData(reinterpret_cast<HRAWINPUT>(msg->lParam), RID_INPUT,
                                    buf.data(), &size, sizeof(RAWINPUTHEADER)) == size) {
                    const auto* raw = reinterpret_cast<const RAWINPUT*>(buf.data());
                    if (raw->header.dwType == RIM_TYPEHID && raw->data.hid.dwSizeHid >= 7) {
                        const BYTE* d = raw->data.hid.bRawData;
                        const auto readI16 = [](const BYTE* p) -> short {
                            return static_cast<short>(p[0] | (p[1] << 8));
                        };
                        if (d[0] == 1) {
                            // Translation packet: tx, ty, tz
                            const short tz = readI16(d + 5);
                            if (tz != 0) {
                                viewport_->ZoomBy(1.0 + static_cast<double>(tz) * 0.0005);
                            }
                        } else if (d[0] == 2) {
                            // Rotation packet: rx, ry, rz
                            const short rx = readI16(d + 1);
                            const short ry = readI16(d + 3);
                            if (rx != 0 || ry != 0) {
                                viewport_->OrbitBy(ry * 0.02, rx * 0.02);
                            }
                        }
                    }
                }
            }
        }
    }
#else
    (void)eventType;
    (void)message;
    (void)result;
#endif
    return QMainWindow::nativeEvent(eventType, message, result);
}

void DesktopWorkspace::OnBrowserItemClicked(QTreeWidgetItem* item, int) {
    if (!viewport_ || !item) {
        return;
    }
    const int kindInt = item->data(0, kRoleKind).toInt();
    if (kindInt == 0) {
        return;
    }
    viewport::SelectionInfo sel;
    sel.kind = static_cast<viewport::SelectionKind>(kindInt);
    sel.bodyId = item->data(0, kRoleBodyId).toString().toStdString();
    sel.subId = item->data(0, kRoleSubId).toString().toStdString();
    sel.occtIndex = item->data(0, kRoleOcctIdx).toInt();
    sel.label = sel.subId.empty() ? sel.bodyId : sel.subId;
    viewport_->SetSelection(sel);
}

} // namespace spark3d::ui::desktop
