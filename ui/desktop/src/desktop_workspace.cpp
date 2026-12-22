#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "spark3d/ui/desktop/cad_icons.hpp"
#include "spark3d/ui/desktop/marking_menu_widget.hpp"
#include "spark3d/ui/desktop/view_cube_widget.hpp"

#include <QComboBox>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPushButton>
#include <QResizeEvent>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace spark3d::ui::desktop {

namespace {

constexpr int kRoleKind = Qt::UserRole;
constexpr int kRoleBodyId = Qt::UserRole + 1;
constexpr int kRoleSubId = Qt::UserRole + 2;
constexpr int kRoleOcctIdx = Qt::UserRole + 3;
constexpr int kRoleSketchId = Qt::UserRole + 4;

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

    // Inventor 2021 right-edge vertical Navigation Bar directly underneath the ViewCube
    navBar_ = new QWidget(viewportHost_);
    navBar_->setFixedWidth(34);
    navBar_->setStyleSheet(QStringLiteral(
        "QWidget { background: rgba(241, 245, 249, 220); border: 1px solid #cbd5e1; border-radius: 5px; }"
        "QToolButton { border: none; padding: 4px; border-radius: 3px; background: transparent; }"
        "QToolButton:hover { background: #dbeafe; }"));
    auto* navLayout = new QVBoxLayout(navBar_);
    navLayout->setContentsMargins(2, 4, 2, 4);
    navLayout->setSpacing(3);
    auto addNavBtn = [&](const QString& tip, const QString& icon, auto slot) {
        auto* b = new QToolButton(navBar_);
        b->setToolTip(tip);
        b->setIcon(MakeCadIcon(icon, 18));
        b->setIconSize(QSize(18, 18));
        b->setFixedSize(28, 28);
        connect(b, &QToolButton::clicked, this, slot);
        navLayout->addWidget(b);
    };
    addNavBtn(tr("Zoom All (F6)"), QStringLiteral("fit"), [this]() {
        if (viewport_) viewport_->FitAll();
    });
    addNavBtn(tr("Free Orbit"), QStringLiteral("revolve"), [this]() {
        if (viewport_) viewport_->OrbitBy(25.0, 12.0);
    });
    addNavBtn(tr("Pan"), QStringLiteral("extrude"), [this]() {
        if (viewport_) viewport_->PanBy(15.0, 0.0);
    });
    addNavBtn(tr("Isometric Home"), QStringLiteral("box"), [this]() {
        if (viewport_) viewport_->SetStandardView(viewport::StandardView::Isometric);
    });
    navBar_->adjustSize();

    markingMenu_ = new MarkingMenuWidget(this);
    connect(markingMenu_, &MarkingMenuWidget::CommandTriggered,
            this, &DesktopWorkspace::ExecuteRegistryCommand);

    BuildQuickAccessToolbar();
    BuildRibbon();
    BuildStatusBarAndDocumentTabs();
    BuildModelBrowser();
    BuildPropertyPanel();
    BuildShortcuts();
    ApplyInventorStyle();
    MarkSaved();
}

void DesktopWorkspace::BuildRibbon() {
    ribbon_ = new QTabWidget(this);
    ribbon_->setObjectName(QStringLiteral("InventorRibbon"));
    ribbon_->setMaximumHeight(126);

    BuildPartTab();
    BuildSketchTab();
    BuildAssembleTab();
    BuildSheetMetalTab();
    BuildSurfacesTab();
    BuildDrawingTab();
    BuildVisualizeTab();
    BuildInspectTab();
    BuildSimulateTab();
    BuildPresentationTab();
    ribbon_->setCurrentIndex(0);

    auto* ribbonBar = new QToolBar(tr("Ribbon"), this);
    ribbonBar->setMovable(false);
    ribbonBar->setFloatable(false);
    ribbonBar->addWidget(ribbon_);
    addToolBar(Qt::TopToolBarArea, ribbonBar);
}

void DesktopWorkspace::BuildStatusBarAndDocumentTabs() {
    dofStatusLabel_ = new QLabel(tr("Sketch DOF: —"), this);
    dofStatusLabel_->setStyleSheet(QStringLiteral("padding: 0 8px; color: #334155; font-weight: 600;"));
    statusBar()->addPermanentWidget(dofStatusLabel_);
    auto* unitsLabel = new QLabel(tr("Units: mm  |  deg"), this);
    unitsLabel->setStyleSheet(QStringLiteral("padding: 0 8px; color: #475569; font-weight: 500;"));
    statusBar()->addPermanentWidget(unitsLabel);

    // Inventor 2021 bottom document tabs strip directly above status bar
    auto* docTabs = new QToolBar(tr("Document Tabs"), this);
    docTabs->setMovable(false);
    docTabs->setFloatable(false);
    docTabs->setStyleSheet(QStringLiteral(
        "QToolBar { background: #e5e9ef; border-top: 1px solid #cbd5e1; padding: 1px 6px; spacing: 2px; }"
        "QToolButton { padding: 3px 12px; border: 1px solid transparent; border-top: none; font-size: 11px; color: #334155; }"
        "QToolButton:checked { background: #ffffff; border: 1px solid #cbd5e1; border-bottom: 2px solid #2563eb; color: #0f172a; font-weight: 600; }"));
    auto* tabHome = new QToolButton(docTabs);
    tabHome->setText(tr("Home"));
    activeDocTab_ = new QToolButton(docTabs);
    activeDocTab_->setCheckable(true);
    activeDocTab_->setChecked(true);
    docTabs->addWidget(tabHome);
    docTabs->addWidget(activeDocTab_);
    addToolBar(Qt::BottomToolBarArea, docTabs);
}

void DesktopWorkspace::BuildModelBrowser() {
    auto* dock = new QDockWidget(tr("Model"), this);
    dock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);

    auto* browserTabs = new QTabWidget(dock);
    browserTabs->setMinimumWidth(230);

    modelBrowser_ = new QTreeWidget(browserTabs);
    modelBrowser_->setObjectName(QStringLiteral("modelBrowser"));
    modelBrowser_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(modelBrowser_, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        QMenu ctx(modelBrowser_);
        ctx.addAction(tr("Start 2D Sketch"), this, &DesktopWorkspace::OnStartFaceSketch);
        ctx.addAction(tr("Extrude / Offset Face"), this, &DesktopWorkspace::OnExtrude);
        ctx.addAction(tr("Shell..."), this, &DesktopWorkspace::OnShellSelected);
        ctx.addAction(tr("Fillet Edge"), this, &DesktopWorkspace::OnFilletSelected);
        ctx.addAction(tr("Chamfer Edge"), this, &DesktopWorkspace::OnChamferSelected);
        ctx.addAction(tr("Delete Face / Heal"), this, &DesktopWorkspace::OnDeleteFaceHeal);
        ctx.addSeparator();
        ctx.addAction(tr("Zoom All"), this, [this]() { if (viewport_) viewport_->FitAll(); });
        ctx.addAction(tr("Validate B-Rep"), this, [this]() {
            std::string err;
            emit StatusMessage(session_.ValidateAll(&err) ? tr("B-Rep check passed.") : QString::fromStdString(err));
        });
        ctx.exec(modelBrowser_->viewport()->mapToGlobal(pos));
    });
    connect(modelBrowser_, &QTreeWidget::itemClicked,
            this, &DesktopWorkspace::OnBrowserItemClicked);
    connect(modelBrowser_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) {
        if (const QString sketch = item->data(0, kRoleSketchId).toString(); !sketch.isEmpty()) {
            EditSketch(sketch.toStdString());
        }
    });
    modelControls_.push_back(browserTabs);
    browserTabs->addTab(modelBrowser_, tr("Model"));

    // iLogic browser tab matching Inventor 2020/2024 (Thalmet / Klietsch GmbH)
    auto* ilogicTab = new QWidget(browserTabs);
    auto* iv = new QVBoxLayout(ilogicTab);
    iv->setContentsMargins(8, 8, 8, 8);
    iv->setSpacing(6);
    auto* iInfo = new QLabel(tr("iLogic Rules & Parameters"), ilogicTab);
    iInfo->setStyleSheet(QStringLiteral("font-weight: 700; color: #0f172a;"));
    iv->addWidget(iInfo);
    auto* btnOpenFx = new QPushButton(tr("Open fx Parameters..."), ilogicTab);
    connect(btnOpenFx, &QPushButton::clicked, this, &DesktopWorkspace::OnShowParameterTable);
    iv->addWidget(btnOpenFx);
    auto* iNote = new QLabel(tr("ExprTk-driven parametric rules propagate automatically across features and trade studies."), ilogicTab);
    iNote->setWordWrap(true);
    iNote->setStyleSheet(QStringLiteral("color: #475569; font-size: 11px;"));
    iv->addWidget(iNote);
    iv->addStretch(1);
    browserTabs->addTab(ilogicTab, tr("iLogic"));

    dock->setWidget(browserTabs);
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
    errorLabel_->setObjectName(QStringLiteral("errorLabel"));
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
    modelControls_.insert(modelControls_.end(),
                          {offsetSpin_, applyPushPull, filletSpin_, applyFillet, chamferSpin_, applyChamfer});

    dock->setWidget(panel);
    addDockWidget(Qt::RightDockWidgetArea, dock);
}

void DesktopWorkspace::ApplyInventorStyle() {
    setStyleSheet(QStringLiteral(R"(
        QMainWindow { background: #e8ecf1; color: #0f172a; }
        QLabel { color: #0f172a; }
        QDoubleSpinBox { color: #0f172a; background: #ffffff; border: 1px solid #cbd5e1; border-radius: 3px; padding: 2px 4px; }
        QPushButton { color: #0f172a; background: #ffffff; border: 1px solid #cbd5e1; border-radius: 4px; padding: 4px 10px; }
        QPushButton:hover { background: #dbeafe; border-color: #2563eb; }
        QPushButton:disabled, QDoubleSpinBox:disabled { color: #94a3b8; background: #f1f5f9; }
        QToolBar#InventorQAT {
            background: #f3f4f6;
            border-bottom: 1px solid #d1d5db;
            padding: 2px 8px;
            spacing: 4px;
        }
        QToolBar#InventorQAT QToolButton {
            color: #1e293b;
            background: transparent;
            border-radius: 3px;
            padding: 3px 8px;
            font-weight: 600;
            font-size: 11px;
        }
        QToolBar#InventorQAT QToolButton:hover {
            background: #dbeafe;
        }
        QComboBox {
            background: #ffffff;
            color: #0f172a;
            border: 1px solid #cbd5e1;
            border-radius: 3px;
            padding: 2px 6px;
            font-size: 11px;
        }
        QTabWidget#InventorRibbon::pane {
            background: #f5f7fa;
            border-top: 1px solid #c5cdd8;
            border-bottom: 1px solid #c5cdd8;
        }
        QTabWidget#InventorRibbon QTabBar::tab {
            background: #e5e9ef;
            color: #334155;
            padding: 6px 14px;
            margin-right: 1px;
            border: 1px solid transparent;
            font-weight: 600;
            font-size: 12px;
        }
        QTabWidget#InventorRibbon QTabBar::tab:selected {
            background: #f5f7fa;
            color: #0f172a;
            border-top: 2px solid #2563eb;
            border-left: 1px solid #c5cdd8;
            border-right: 1px solid #c5cdd8;
        }
        QTabWidget#InventorRibbon QTabBar::tab:disabled { color: #94a3b8; }
        QTabWidget#InventorRibbon QToolButton:disabled { color: #94a3b8; }
        QTabWidget#InventorRibbon QToolButton:checked { background: #dbeafe; border-color: #2563eb; }
        QTabWidget#InventorRibbon QToolButton {
            background: transparent;
            border: 1px solid transparent;
            border-radius: 4px;
            padding: 3px 4px;
            color: #1e293b;
            font-size: 10px;
            font-weight: 500;
        }
        QTabWidget#InventorRibbon QToolButton:hover {
            background: #dbeafe;
            border-color: #93c5fd;
        }
        QTabWidget#InventorRibbon QPushButton {
            background: #ffffff;
            border: 1px solid #cbd5e1;
            border-radius: 4px;
            padding: 4px 10px;
            color: #1e293b;
            font-weight: 500;
        }
        QTabWidget#InventorRibbon QPushButton:hover {
            background: #dbeafe;
            border-color: #2563eb;
        }
        QDockWidget::title {
            background: #e2e8f0;
            color: #0f172a;
            padding: 6px 10px;
            font-weight: 700;
            font-size: 11px;
        }
        QTreeWidget {
            background: #f8fafc;
            color: #0f172a;
            border: none;
            font-size: 12px;
        }
        QTreeWidget::item { color: #0f172a; padding: 2px 0; }
        QTreeWidget::item:selected { background: #dbeafe; color: #0f172a; }
        QTreeWidget:disabled, QTreeWidget::item:disabled { color: #94a3b8; }
    )"));
}

bool DesktopWorkspace::eventFilter(QObject* watched, QEvent* event) {
    if (watched == viewport_ && event && event->type() == QEvent::MouseButtonPress) {
        const auto* me = static_cast<const QMouseEvent*>(event);
        if (me->button() == Qt::RightButton && markingMenu_) {
            const auto& sel = selection_;
            shell::SelectionContext ctx = shell::SelectionContext::None;
            if (sel.kind == viewport::SelectionKind::Face) ctx = shell::SelectionContext::PlanarFace;
            else if (sel.kind == viewport::SelectionKind::Edge) ctx = shell::SelectionContext::Edge;
            else if (sel.kind == viewport::SelectionKind::Body) ctx = shell::SelectionContext::SolidBody;
            const auto wb = inSketch_ ? shell::WorkbenchContext::ActiveSketch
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
    viewport_->setVisible(!inSketch_);
    viewCube_->raise();
    PositionViewCube();

    connect(viewport_, &viewport::ViewportWidget::SelectionChanged,
            this, &DesktopWorkspace::OnSelectionChanged, Qt::UniqueConnection);
    connect(viewport_, &viewport::ViewportWidget::CameraChanged,
            viewCube_, &ViewCubeWidget::SetCameraState, Qt::UniqueConnection);

    OnSelectionChanged(viewport_->CurrentSelection());
}

void DesktopWorkspace::RefreshFromDocument() {
    UpdateDocumentTitle();
    modelBrowser_->clear();
    if (selection_.kind != viewport::SelectionKind::None && !session_.GetBodyShape(selection_.bodyId)) {
        OnSelectionChanged({}); // The selected body is gone.
    }

    // Classic Inventor 2027 Representations & Origin folders above Solid Bodies
    auto* repsRoot = new QTreeWidgetItem(modelBrowser_, {tr("Representations")});
    repsRoot->setIcon(0, MakeCadIcon(QStringLiteral("folder"), 16));
    new QTreeWidgetItem(repsRoot, {tr("View: [Primary]")});
    new QTreeWidgetItem(repsRoot, {tr("Model State: [Primary]")});

    auto* originRoot = new QTreeWidgetItem(modelBrowser_, {tr("Origin")});
    originRoot->setIcon(0, MakeCadIcon(QStringLiteral("folder"), 16));
    for (const char* pl : {"YZ Plane", "XZ Plane", "XY Plane"}) {
        auto* pItem = new QTreeWidgetItem(originRoot, {tr(pl)});
        pItem->setIcon(0, MakeCadIcon(QStringLiteral("plane"), 16));
    }
    for (const char* ax : {"X Axis", "Y Axis", "Z Axis"}) {
        auto* aItem = new QTreeWidgetItem(originRoot, {tr(ax)});
        aItem->setIcon(0, MakeCadIcon(QStringLiteral("axis"), 16));
    }
    auto* cpItem = new QTreeWidgetItem(originRoot, {tr("Center Point")});
    cpItem->setIcon(0, MakeCadIcon(QStringLiteral("circle"), 16));

    auto* bodiesRoot = new QTreeWidgetItem(modelBrowser_, {tr("Solid Bodies")});
    bodiesRoot->setIcon(0, MakeCadIcon(QStringLiteral("folder"), 16));
    for (const auto& body : session_.ListBodies()) {
        auto* bItem = new QTreeWidgetItem(bodiesRoot, {QString::fromStdString(body.id)});
        bItem->setIcon(0, MakeCadIcon(QStringLiteral("box"), 16));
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
        auto* item = new QTreeWidgetItem(featRoot, {QString::fromStdString(f.id + " (" + f.name + ")")});
        if (f.type == document::FeatureType::Sketch) {
            item->setIcon(0, MakeCadIcon(QStringLiteral("sketch"), 16));
            item->setData(0, kRoleSketchId, QString::fromStdString(f.id));
            item->setToolTip(0, tr("Double-click to edit the sketch"));
        }
    }

    bodiesRoot->setExpanded(true);
    featRoot->setExpanded(true);
    auto* eop = new QTreeWidgetItem(modelBrowser_, {tr("——— End of Part ———")});
    eop->setForeground(0, QColor(QStringLiteral("#dc2626")));
}

void DesktopWorkspace::OnSelectionChanged(const viewport::SelectionInfo& sel) {
    selection_ = sel;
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

void DesktopWorkspace::OnBrowserItemClicked(QTreeWidgetItem* item, int) {
    if (!item) {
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
    if (viewport_) {
        viewport_->SetSelection(sel); // Reports back through SelectionChanged
    } else {
        OnSelectionChanged(sel);
    }
}

void DesktopWorkspace::PositionViewCube() {
    if (!viewCube_ || !viewportHost_) {
        return;
    }
    viewCube_->move(viewportHost_->width() - viewCube_->width() - 14, 14);
    viewCube_->raise();
    if (navBar_) {
        navBar_->move(viewportHost_->width() - viewCube_->width() / 2 - navBar_->width() / 2 - 14,
                      viewCube_->y() + viewCube_->height() + 10);
        navBar_->raise();
    }
}

void DesktopWorkspace::resizeEvent(QResizeEvent* event) {
    QMainWindow::resizeEvent(event);
    PositionViewCube();
}

void DesktopWorkspace::SelectRibbonTabByName(const QString& tabTitle) {
    if (!ribbon_) {
        return;
    }
    for (int i = 0; i < ribbon_->count(); ++i) {
        if (ribbon_->tabText(i).compare(tabTitle, Qt::CaseInsensitive) == 0) {
            ribbon_->setCurrentIndex(i);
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

void DesktopWorkspace::Refuse(const QString& reason) {
    errorLabel_->setText(reason);
    emit StatusMessage(reason);
}

bool DesktopWorkspace::Report(const document::CommandResult& result, const QString& success) {
    if (!result.ok) {
        Refuse(QString::fromStdString(result.error));
        return false;
    }
    errorLabel_->clear();
    emit DocumentMutated();
    if (!result.lostReferences.empty()) {
        QStringList lost;
        for (const auto& reference : result.lostReferences) {
            lost << QString::fromStdString(reference);
        }
        const QString warning =
            tr("These loads or supports lost their face: %1. Assign them again.").arg(lost.join(QStringLiteral(", ")));
        errorLabel_->setText(warning);
        emit StatusMessage(warning);
    } else if (!success.isEmpty()) {
        emit StatusMessage(success);
    }
    return true;
}

bool DesktopWorkspace::Commit(const document::FeatureNode& feature, const QString& success) {
    return Report(session_.AddFeature(feature), success);
}

bool DesktopWorkspace::RequireSelection(viewport::SelectionKind kind, const QString& request) {
    if (selection_.kind != kind) {
        Refuse(request);
        return false;
    }
    return true;
}

std::optional<std::string> DesktopWorkspace::TargetBody(const QString& request) {
    if (selection_.kind != viewport::SelectionKind::None) {
        return selection_.bodyId;
    }
    const auto bodies = session_.ListBodies();
    if (bodies.size() == 1) {
        return bodies.front().id;
    }
    Refuse(request);
    return std::nullopt;
}

} // namespace spark3d::ui::desktop
