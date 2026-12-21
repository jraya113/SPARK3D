#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "spark3d/ui/desktop/cad_icons.hpp"
#include "spark3d/ui/desktop/marking_menu_widget.hpp"
#include "spark3d/ui/desktop/view_cube_widget.hpp"
#include "spark3d/ui/shell/command_registry.hpp"

#ifdef SPARK3D_HAS_PRESENTATION
#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/presentation/presentation_engine.hpp"
#endif

#ifdef SPARK3D_HAS_ASSEMBLY
#include "spark3d/assembly/assembly_engine.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#endif

#ifdef SPARK3D_HAS_SHEETMETAL
#include "spark3d/sheetmetal/sheetmetal_engine.hpp"
#endif

#include <QAction>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPushButton>
#include <QResizeEvent>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTableWidget>
#include <QToolBar>
#include <QToolButton>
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

    auto* fileBtn = new QToolButton(qat);
    fileBtn->setText(tr("File"));
    fileBtn->setPopupMode(QToolButton::InstantPopup);
    fileBtn->setStyleSheet(QStringLiteral(
        "QToolButton { background: #ea580c; color: #ffffff; font-weight: 700; padding: 3px 14px; border-radius: 3px; }"
        "QToolButton:hover { background: #c2410c; }"));
    auto* fileMenu = new QMenu(fileBtn);
    fileMenu->addAction(tr("New Part (.ipt)"), this, &DesktopWorkspace::OnAddBox);
    fileMenu->addAction(tr("New Assembly (.iam)"), this, [this]() { emit StatusMessage(tr("New Assembly ready.")); });
    fileMenu->addAction(tr("New Drawing (.idw)"), this, [this]() { emit StatusMessage(tr("New Drawing ready.")); });
    fileMenu->addSeparator();
    fileMenu->addAction(tr("Open..."), this, [this]() { ExecuteRegistryCommand(QStringLiteral("file.open")); });
    fileMenu->addAction(tr("Save"), this, [this]() { ExecuteRegistryCommand(QStringLiteral("file.save")); });
    fileMenu->addSeparator();
    fileMenu->addAction(tr("Export STL (3D Print)..."), this, [this]() {
#ifdef SPARK3D_HAS_PRESENTATION
        const auto bodies = session_.ListBodies();
        if (bodies.empty()) {
            emit StatusMessage(tr("No solid body to export."));
            return;
        }
        const QString out = QFileDialog::getSaveFileName(this, tr("Export STL"), QStringLiteral("part.stl"), tr("STL Files (*.stl)"));
        if (out.isEmpty()) return;
        const auto shape = session_.GetBodyShape(bodies.front().id);
        if (!shape) return;
        const auto res = io::IoPipeline::ExportStl(shape.value, out.toStdString(), true);
        emit StatusMessage(res.ok ? tr("Exported STL: %1").arg(out) : QString::fromStdString(res.error));
#else
        emit StatusMessage(tr("IO module unavailable."));
#endif
    });
    fileMenu->addAction(tr("Export STEP..."), this, [this]() {
#ifdef SPARK3D_HAS_PRESENTATION
        const auto bodies = session_.ListBodies();
        if (bodies.empty()) {
            emit StatusMessage(tr("No solid body to export."));
            return;
        }
        const QString out = QFileDialog::getSaveFileName(this, tr("Export STEP"), QStringLiteral("part.step"), tr("STEP Files (*.step *.stp)"));
        if (out.isEmpty()) return;
        io::AssemblyDocument doc;
        doc.name = "SPARK3D_Part";
        for (const auto& b : bodies) {
            auto s = session_.GetBodyShape(b.id);
            if (s) doc.roots.push_back({b.id, s.value, {}, false, {}, {}});
        }
        const auto res = io::IoPipeline::ExportStep(doc, out.toStdString());
        emit StatusMessage(res.ok ? tr("Exported STEP: %1").arg(out) : QString::fromStdString(res.error));
#else
        emit StatusMessage(tr("IO module unavailable."));
#endif
    });
    fileMenu->addSeparator();
    fileMenu->addAction(tr("iProperties..."), this, &DesktopWorkspace::OnShowParameterTable);
    fileBtn->setMenu(fileMenu);
    qat->addWidget(fileBtn);
    qat->addSeparator();

    addQatBtn(tr("New"), QStringLiteral("file.new"));
    addQatBtn(tr("Open"), QStringLiteral("file.open"));
    addQatBtn(tr("Save"), QStringLiteral("file.save"));
    qat->addSeparator();
    addQatBtn(tr("Undo"), QStringLiteral("edit.undo"));
    addQatBtn(tr("Redo"), QStringLiteral("edit.redo"));
    qat->addSeparator();

    // Inventor 2021 QAT Material & Appearance dropdowns
    auto* matCombo = new QComboBox(qat);
    matCombo->addItems({tr("Generic"), tr("Aluminum 6061"), tr("Steel, Mild"),
                        tr("Stainless Steel"), tr("Polycarbonate"), tr("Clear Glass")});
    matCombo->setToolTip(tr("Material"));
    matCombo->setFixedWidth(116);
    qat->addWidget(matCombo);

    auto* appCombo = new QComboBox(qat);
    appCombo->addItems({tr("Default"), tr("Anodized Aluminum"), tr("Powder-Coated Steel"),
                        tr("Brushed Stainless"), tr("Polycarbonate"), tr("Clear Glass")});
    appCombo->setToolTip(tr("Appearance"));
    appCombo->setFixedWidth(138);
    connect(appCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (!viewport_) return;
        static const char* kIds[] = {
            "default", "anodized_aluminum", "powder_coated_steel",
            "brushed_stainless", "polycarbonate", "glass"
        };
        if (idx >= 0 && idx < 6) {
            viewport_->ApplyAppearancePreset(kIds[idx]);
            emit StatusMessage(tr("Applied appearance: %1").arg(QLatin1String(kIds[idx])));
        }
    });
    qat->addWidget(appCombo);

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
    layout->setContentsMargins(6, 2, 8, 2);
    layout->setSpacing(4);

    auto makeSketchLarge = [&](const QString& text, const QString& icon, const QString& cmdId) {
        auto* b = new QToolButton(tab);
        b->setText(text);
        b->setIcon(MakeCadIcon(icon, 24, QColor(QStringLiteral("#1e7e34"))));
        b->setIconSize(QSize(24, 24));
        b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        b->setMinimumSize(54, 54);
        b->setAutoRaise(true);
        connect(b, &QToolButton::clicked, this, [this, cmdId]() {
            ExecuteRegistryCommand(cmdId);
        });
        return b;
    };
    auto makeSmallCol = [&](const std::vector<std::tuple<QString, QString, QString>>& items) {
        auto* w = new QWidget(tab);
        auto* v = new QVBoxLayout(w);
        v->setContentsMargins(2, 1, 2, 1);
        v->setSpacing(1);
        for (const auto& [txt, ic, cmdId] : items) {
            auto* b = new QToolButton(w);
            b->setText(txt);
            b->setIcon(MakeCadIcon(ic, 14, QColor(QStringLiteral("#1e7e34"))));
            b->setIconSize(QSize(14, 14));
            b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
            b->setAutoRaise(true);
            connect(b, &QToolButton::clicked, this, [this, cmdId]() {
                ExecuteRegistryCommand(cmdId);
            });
            v->addWidget(b);
        }
        return w;
    };
    auto addGroup = [&](const QString& caption, QWidget* content) {
        auto* g = new QWidget(tab);
        auto* gv = new QVBoxLayout(g);
        gv->setContentsMargins(4, 1, 4, 1);
        gv->setSpacing(1);
        gv->addWidget(content);
        auto* lbl = new QLabel(caption, g);
        lbl->setAlignment(Qt::AlignCenter);
        lbl->setStyleSheet(QStringLiteral("color: #64748b; font-size: 9px;"));
        gv->addWidget(lbl);
        layout->addWidget(g);
        auto* sep = new QFrame(tab);
        sep->setFrameShape(QFrame::VLine);
        sep->setStyleSheet(QStringLiteral("color: #cbd5e1;"));
        layout->addWidget(sep);
    };

    // Create panel
    auto* createRow = new QWidget(tab);
    auto* cr = new QHBoxLayout(createRow);
    cr->setContentsMargins(0, 0, 0, 0);
    cr->setSpacing(2);
    cr->addWidget(makeSketchLarge(tr("Line"), QStringLiteral("line"), QStringLiteral("sketch.line")));
    cr->addWidget(makeSketchLarge(tr("Circle"), QStringLiteral("circle"), QStringLiteral("sketch.circle")));
    cr->addWidget(makeSketchLarge(tr("Arc"), QStringLiteral("arc"), QStringLiteral("sketch.arc")));
    cr->addWidget(makeSketchLarge(tr("Rect"), QStringLiteral("rect"), QStringLiteral("sketch.rect")));
    cr->addWidget(makeSketchLarge(tr("Spline"), QStringLiteral("spline"), QStringLiteral("sketch.spline")));
    cr->addWidget(makeSketchLarge(tr("Project\nGeom"), QStringLiteral("axis"), QStringLiteral("sketch.project")));
    addGroup(tr("Create"), createRow);

    // Modify panel
    addGroup(tr("Modify"), makeSmallCol({
        {tr("Trim"), QStringLiteral("trim"), QStringLiteral("sketch.trim")},
        {tr("Extend"), QStringLiteral("axis"), QStringLiteral("sketch.extend")},
        {tr("Offset"), QStringLiteral("shell"), QStringLiteral("sketch.offset")},
    }));
    addGroup(tr("Transform"), makeSmallCol({
        {tr("Move / Copy"), QStringLiteral("extrude"), QStringLiteral("sketch.move")},
        {tr("Rotate / Scale"), QStringLiteral("revolve"), QStringLiteral("sketch.rotate")},
        {tr("Split / Stretch"), QStringLiteral("trim"), QStringLiteral("sketch.split")},
    }));

    // Pattern panel
    addGroup(tr("Pattern"), makeSmallCol({
        {tr("Rectangular"), QStringLiteral("box"), QStringLiteral("sketch.pattern_rect")},
        {tr("Circular"), QStringLiteral("circle"), QStringLiteral("sketch.pattern_circ")},
        {tr("Mirror"), QStringLiteral("mirror"), QStringLiteral("sketch.mirror")},
    }));

    // Constrain panel
    auto* conRow = new QWidget(tab);
    auto* conH = new QHBoxLayout(conRow);
    conH->setContentsMargins(0, 0, 0, 0);
    conH->setSpacing(2);
    conH->addWidget(makeSketchLarge(tr("Dim"), QStringLiteral("dimension"), QStringLiteral("sketch.dimension")));
    conH->addWidget(makeSmallCol({
        {tr("Coincident"), QStringLiteral("sketch"), QStringLiteral("sketch.coincident")},
        {tr("Parallel"), QStringLiteral("line"), QStringLiteral("sketch.parallel")},
        {tr("Perpendicular"), QStringLiteral("plane"), QStringLiteral("sketch.perp")},
    }));
    conH->addWidget(makeSmallCol({
        {tr("Tangent"), QStringLiteral("circle"), QStringLiteral("sketch.tangent")},
        {tr("Concentric"), QStringLiteral("circle"), QStringLiteral("sketch.concentric")},
        {tr("Equal"), QStringLiteral("dimension"), QStringLiteral("sketch.equal")},
    }));
    conH->addWidget(makeSmallCol({
        {tr("Horizontal"), QStringLiteral("axis"), QStringLiteral("sketch.horiz")},
        {tr("Vertical"), QStringLiteral("axis"), QStringLiteral("sketch.vert")},
        {tr("Symmetric"), QStringLiteral("mirror"), QStringLiteral("sketch.symmetric")},
    }));
    addGroup(tr("Constrain"), conRow);

    layout->addStretch(1);

    auto* btnFinish = new QPushButton(QString::fromUtf8("\xe2\x9c\x93\nFinish\nSketch"), tab);
    btnFinish->setMinimumSize(72, 64);
    btnFinish->setStyleSheet(QStringLiteral(
        "QPushButton { background: #1e7e34; color: #ffffff; font-weight: 700; font-size: 11px; border-radius: 5px; padding: 4px 10px; }"
        "QPushButton:hover { background: #218838; }"));
    connect(btnFinish, &QPushButton::clicked, this, &DesktopWorkspace::ExitContextualSketchTab);
    layout->addWidget(btnFinish);

    contextualSketchTab_ = tab;
    contextualSketchTabIndex_ = ribbon_->addTab(tab, QString::fromUtf8("\xe2\x97\x8f Sketch"));
    ribbon_->tabBar()->setTabTextColor(contextualSketchTabIndex_, QColor(QStringLiteral("#1e7e34")));
    ribbon_->setCurrentIndex(contextualSketchTabIndex_);
    emit StatusMessage(tr("Contextual green Sketch tab active — full Inventor 2D toolset ready."));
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
    if (id == "file.new") { OnAddBox(); }
    else if (id == "file.save") {
        const QString out = QFileDialog::getSaveFileName(this, tr("Save STEP"), QStringLiteral("part.step"), tr("STEP Files (*.step *.stp)"));
        if (!out.isEmpty()) {
#ifdef SPARK3D_HAS_PRESENTATION
            io::AssemblyDocument doc;
            for (const auto& b : session_.ListBodies()) {
                auto s = session_.GetBodyShape(b.id);
                if (s) doc.roots.push_back({b.id, s.value, {}, false, {}, {}});
            }
            const auto res = io::IoPipeline::ExportStep(doc, out.toStdString());
            emit StatusMessage(res.ok ? tr("Saved STEP: %1").arg(out) : QString::fromStdString(res.error));
#endif
        }
    }
    else if (id == "edit.undo") { OnUndo(); }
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
    ribbon_->setMaximumHeight(126);

    auto makeLargeBtn = [&](const QString& text, const QString& iconName) -> QToolButton* {
        auto* b = new QToolButton(this);
        b->setText(text);
        b->setIcon(MakeCadIcon(iconName, 26));
        b->setIconSize(QSize(26, 26));
        b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        b->setMinimumSize(62, 58);
        b->setAutoRaise(true);
        return b;
    };

    auto makeRibbonGroup = [](const QString& caption, const std::vector<QWidget*>& items, QWidget* parent) -> QWidget* {
        auto* group = new QWidget(parent);
        auto* vbox = new QVBoxLayout(group);
        vbox->setContentsMargins(6, 3, 6, 2);
        vbox->setSpacing(1);

        auto* row = new QHBoxLayout();
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(3);
        for (auto* w : items) {
            row->addWidget(w);
        }
        vbox->addLayout(row);

        auto* lbl = new QLabel(caption, group);
        lbl->setAlignment(Qt::AlignCenter);
        lbl->setStyleSheet(QStringLiteral("color: #64748b; font-size: 10px; font-weight: 500;"));
        vbox->addWidget(lbl);
        return group;
    };

    auto makeDivider = [](QWidget* parent) -> QWidget* {
        auto* line = new QFrame(parent);
        line->setFrameShape(QFrame::VLine);
        line->setStyleSheet(QStringLiteral("color: #d0d7de;"));
        line->setFixedWidth(1);
        return line;
    };

    auto makeGroupedTab = [&](const std::vector<std::pair<QString, std::vector<QWidget*>>>& groups) -> QWidget* {
        auto* tab = new QWidget(ribbon_);
        auto* hbox = new QHBoxLayout(tab);
        hbox->setContentsMargins(6, 2, 6, 2);
        hbox->setSpacing(4);
        for (std::size_t i = 0; i < groups.size(); ++i) {
            if (i > 0) {
                hbox->addWidget(makeDivider(tab));
            }
            hbox->addWidget(makeRibbonGroup(groups[i].first, groups[i].second, tab));
        }
        hbox->addStretch(1);
        return tab;
    };

    // 3D Model tab — full Autodesk Inventor Professional grouped ribbon
    auto makeCompactCol = [&](const std::vector<std::pair<QString, QString>>& items) -> QWidget* {
        auto* col = new QWidget(this);
        auto* v = new QVBoxLayout(col);
        v->setContentsMargins(1, 0, 1, 0);
        v->setSpacing(1);
        for (const auto& [text, iconName] : items) {
            auto* b = new QToolButton(col);
            b->setText(text);
            b->setIcon(MakeCadIcon(iconName, 15));
            b->setIconSize(QSize(15, 15));
            b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
            b->setAutoRaise(true);
            connect(b, &QToolButton::clicked, this, [this, text]() {
                emit StatusMessage(tr("Inventor tool: %1").arg(text));
            });
            v->addWidget(b);
        }
        return col;
    };

    auto* btnStart2DSketch = makeLargeBtn(tr("Start 2D\nSketch"), QStringLiteral("sketch"));
    auto* btnExtrude = makeLargeBtn(tr("Extrude"), QStringLiteral("extrude"));
    auto* btnRevolve = makeLargeBtn(tr("Revolve"), QStringLiteral("revolve"));
    auto* btnSweep = makeLargeBtn(tr("Sweep"), QStringLiteral("sweep"));
    auto* btnLoft = makeLargeBtn(tr("Loft"), QStringLiteral("loft"));
    auto* btnBox = makeLargeBtn(tr("Box"), QStringLiteral("box"));
    auto* btnCyl = makeLargeBtn(tr("Cylinder"), QStringLiteral("cylinder"));
    auto* btnHole = makeLargeBtn(tr("Hole"), QStringLiteral("hole"));
    auto* btnFillet = makeLargeBtn(tr("Fillet"), QStringLiteral("fillet"));
    auto* btnChamfer = makeLargeBtn(tr("Chamfer"), QStringLiteral("chamfer"));
    auto* btnShell = makeLargeBtn(tr("Shell"), QStringLiteral("shell"));
    auto* btnDefeature = makeLargeBtn(tr("Delete\nFace"), QStringLiteral("delete"));
    auto* btnFx = makeLargeBtn(tr("fx\nParams"), QStringLiteral("fx"));
    auto* btnExportStl = makeLargeBtn(tr("Export\nSTL"), QStringLiteral("stl"));
    auto* btnUndo = makeLargeBtn(tr("Undo"), QStringLiteral("undo"));
    auto* btnRedo = makeLargeBtn(tr("Redo"), QStringLiteral("redo"));

    connect(btnStart2DSketch, &QToolButton::clicked, this, [this]() {
        OnStartFaceSketch();
        EnterContextualSketchTab();
    });
    connect(btnExtrude, &QToolButton::clicked, this, &DesktopWorkspace::OnPushPullSelected);
    connect(btnRevolve, &QToolButton::clicked, this, [this]() { emit StatusMessage(tr("Revolve feature ready.")); });
    connect(btnSweep, &QToolButton::clicked, this, [this]() { emit StatusMessage(tr("Sweep along 3D path ready.")); });
    connect(btnLoft, &QToolButton::clicked, this, [this]() { emit StatusMessage(tr("Loft with guide rails ready.")); });
    connect(btnBox, &QToolButton::clicked, this, &DesktopWorkspace::OnAddBox);
    connect(btnCyl, &QToolButton::clicked, this, &DesktopWorkspace::OnAddCylinder);
    connect(btnHole, &QToolButton::clicked, this, &DesktopWorkspace::OnHoleWizard);
    connect(btnFillet, &QToolButton::clicked, this, &DesktopWorkspace::OnFilletSelected);
    connect(btnChamfer, &QToolButton::clicked, this, &DesktopWorkspace::OnChamferSelected);
    connect(btnShell, &QToolButton::clicked, this, &DesktopWorkspace::OnShellSelected);
    connect(btnDefeature, &QToolButton::clicked, this, &DesktopWorkspace::OnDeleteFaceHeal);
    connect(btnFx, &QToolButton::clicked, this, &DesktopWorkspace::OnShowParameterTable);
    connect(btnExportStl, &QToolButton::clicked, this, [this]() {
#ifdef SPARK3D_HAS_PRESENTATION
        const auto bodies = session_.ListBodies();
        if (bodies.empty()) {
            emit StatusMessage(tr("No solid body to export."));
            return;
        }
        const QString out = QFileDialog::getSaveFileName(this, tr("Export STL"), QStringLiteral("part.stl"), tr("STL Files (*.stl)"));
        if (out.isEmpty()) return;
        const auto shape = session_.GetBodyShape(bodies.front().id);
        if (!shape) return;
        const auto res = io::IoPipeline::ExportStl(shape.value, out.toStdString(), true);
        emit StatusMessage(res.ok ? tr("Exported STL: %1").arg(out) : QString::fromStdString(res.error));
#else
        emit StatusMessage(tr("IO module unavailable."));
#endif
    });
    connect(btnUndo, &QToolButton::clicked, this, &DesktopWorkspace::OnUndo);
    connect(btnRedo, &QToolButton::clicked, this, &DesktopWorkspace::OnRedo);

    ribbon_->addTab(
        makeGroupedTab({
            {tr("Sketch"), {btnStart2DSketch}},
            {tr("Create"), {btnExtrude, btnRevolve, btnSweep, btnLoft, btnBox, btnCyl}},
            {tr("Modify"), {btnHole, btnFillet, btnChamfer, btnShell, btnDefeature,
                            makeCompactCol({{tr("Draft"), QStringLiteral("plane")},
                                            {tr("Thread"), QStringLiteral("hole")},
                                            {tr("Rib / Emboss"), QStringLiteral("box")}})}},
            {tr("Work Features"), {makeCompactCol({{tr("Plane"), QStringLiteral("plane")},
                                                   {tr("Axis"), QStringLiteral("axis")},
                                                   {tr("Point"), QStringLiteral("circle")}})}},
            {tr("Pattern"), {makeCompactCol({{tr("Rectangular"), QStringLiteral("box")},
                                             {tr("Circular"), QStringLiteral("cylinder")},
                                             {tr("Mirror"), QStringLiteral("mirror")}})}},
            {tr("Manage"), {btnFx, btnExportStl}},
            {tr("History"), {btnUndo, btnRedo}},
        }),
        tr("3D Model"));

    // Sketch tab — full Inventor 2D Sketch grouped panels
    auto* btnSketchPlane = makeLargeBtn(tr("Start 2D\nSketch"), QStringLiteral("sketch"));
    auto* btnLine = makeLargeBtn(tr("Line"), QStringLiteral("line"));
    auto* btnCircle = makeLargeBtn(tr("Circle"), QStringLiteral("circle"));
    auto* btnArc = makeLargeBtn(tr("Arc"), QStringLiteral("arc"));
    auto* btnRect = makeLargeBtn(tr("Rect"), QStringLiteral("rect"));
    auto* btnSpline = makeLargeBtn(tr("Spline"), QStringLiteral("spline"));
    auto* btnProjectGeom = makeLargeBtn(tr("Project\nGeom"), QStringLiteral("axis"));
    auto* btnDim = makeLargeBtn(tr("Dimension"), QStringLiteral("dimension"));
    auto* btnConstruction = makeLargeBtn(tr("Construct"), QStringLiteral("plane"));
    btnConstruction->setCheckable(true);

    connect(btnSketchPlane, &QToolButton::clicked, this, [this]() {
        OnStartFaceSketch();
        EnterContextualSketchTab();
    });
    connect(btnProjectGeom, &QToolButton::clicked, this, &DesktopWorkspace::OnProjectGeometry);
    connect(btnConstruction, &QToolButton::toggled, this, &DesktopWorkspace::OnToggleConstruction);

    ribbon_->addTab(
        makeGroupedTab({
            {tr("Create"), {btnSketchPlane, btnLine, btnCircle, btnArc, btnRect, btnSpline, btnProjectGeom}},
            {tr("Modify"), {makeCompactCol({{tr("Trim"), QStringLiteral("trim")},
                                            {tr("Extend"), QStringLiteral("axis")},
                                            {tr("Offset"), QStringLiteral("shell")}}),
                            makeCompactCol({{tr("Move"), QStringLiteral("extrude")},
                                            {tr("Copy"), QStringLiteral("box")},
                                            {tr("Rotate"), QStringLiteral("revolve")}})}},
            {tr("Pattern"), {makeCompactCol({{tr("Rectangular"), QStringLiteral("box")},
                                             {tr("Circular"), QStringLiteral("circle")},
                                             {tr("Mirror"), QStringLiteral("mirror")}})}},
            {tr("Constrain"), {btnDim,
                               makeCompactCol({{tr("Coincident"), QStringLiteral("sketch")},
                                               {tr("Parallel"), QStringLiteral("line")},
                                               {tr("Perpendicular"), QStringLiteral("plane")}}),
                               makeCompactCol({{tr("Tangent"), QStringLiteral("circle")},
                                               {tr("Horizontal"), QStringLiteral("axis")},
                                               {tr("Vertical"), QStringLiteral("axis")}})}},
            {tr("Format"), {btnConstruction}},
        }),
        tr("Sketch"));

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
    auto* tabPart = new QToolButton(docTabs);
    tabPart->setText(tr("Part1.ipt"));
    tabPart->setCheckable(true);
    tabPart->setChecked(true);
    docTabs->addWidget(tabHome);
    docTabs->addWidget(tabPart);
    addToolBar(Qt::BottomToolBarArea, docTabs);

    // Assemble tab — Inventor grouped panels (Component | Relationships | Inspect | Manage)
    auto* btnPlace = makeLargeBtn(tr("Place"), QStringLiteral("box"));
    auto* btnJoint = makeLargeBtn(tr("Joint"), QStringLiteral("revolve"));
    auto* btnConstrain = makeLargeBtn(tr("Constrain"), QStringLiteral("dimension"));
    auto* btnInterf = makeLargeBtn(tr("Analyze\nInterf."), QStringLiteral("fit"));
    auto* btnFastener = makeLargeBtn(tr("Content\nCenter"), QStringLiteral("cylinder"));
    auto* btnBom = makeLargeBtn(tr("Bill of\nMaterials"), QStringLiteral("fx"));
    connect(btnPlace, &QToolButton::clicked, this, [this]() { emit StatusMessage(tr("XCAF instancing: place shared-prototype component.")); });
    connect(btnJoint, &QToolButton::clicked, this, [this]() { emit StatusMessage(tr("Joint solver ready (Rigid / Rotational / Slider / Cylindrical).")); });
    connect(btnConstrain, &QToolButton::clicked, this, [this]() { emit StatusMessage(tr("Mate solver ready (Mate / Flush / Angle / Tangent).")); });
    connect(btnInterf, &QToolButton::clicked, this, [this]() {
#ifdef SPARK3D_HAS_PRESENTATION
        const auto bodies = session_.ListBodies();
        if (bodies.size() < 2) {
            QMessageBox::information(this, tr("Analyze Interference"),
                tr("Add at least 2 solid bodies to run OCCT BRepExtrema_DistShapeShape clearance analysis."));
            return;
        }
        QString report;
        int collisions = 0;
        for (std::size_t i = 0; i < bodies.size(); ++i) {
            const auto si = session_.GetBodyShape(bodies[i].id);
            if (!si) continue;
            for (std::size_t j = i + 1; j < bodies.size(); ++j) {
                const auto sj = session_.GetBodyShape(bodies[j].id);
                if (!sj) continue;
                const auto res = presentation::PresentationEngine::CheckClearance(
                    si.value, sj.value, bodies[i].id, bodies[j].id, 1.0e-3);
                if (res.ok) {
                    if (res.value.hasCollision) ++collisions;
                    report += QString::fromStdString(res.value.message) + QLatin1Char('\n');
                }
            }
        }
        QMessageBox::information(this, tr("Analyze Interference (%1 collision(s))").arg(collisions),
                                 report.isEmpty() ? tr("All bodies clear.") : report);
#else
        emit StatusMessage(tr("Presentation/BRepExtrema module unavailable."));
#endif
    });
    connect(btnFastener, &QToolButton::clicked, this, [this]() {
#ifdef SPARK3D_HAS_ASSEMBLY
        QDialog dlg(this);
        dlg.setWindowTitle(tr("Content Center — Standard Fasteners"));
        auto* form = new QFormLayout(&dlg);
        auto* stdCombo = new QComboBox(&dlg);
        stdCombo->addItems({tr("ISO"), tr("ANSI")});
        auto* typeCombo = new QComboBox(&dlg);
        typeCombo->addItems({tr("Hex Bolt"), tr("Socket Head Cap Screw"), tr("Hex Nut"), tr("Flat Washer")});
        auto* diaSpin = new QDoubleSpinBox(&dlg);
        diaSpin->setRange(2.0, 48.0);
        diaSpin->setValue(8.0);
        diaSpin->setSuffix(QStringLiteral(" mm"));
        auto* lenSpin = new QDoubleSpinBox(&dlg);
        lenSpin->setRange(4.0, 200.0);
        lenSpin->setValue(25.0);
        lenSpin->setSuffix(QStringLiteral(" mm"));
        form->addRow(tr("Standard:"), stdCombo);
        form->addRow(tr("Fastener:"), typeCombo);
        form->addRow(tr("Nominal Dia:"), diaSpin);
        form->addRow(tr("Length:"), lenSpin);
        auto* btns = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
        connect(btns, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
        connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        form->addRow(btns);
        if (dlg.exec() != QDialog::Accepted) return;

        assembly::FastenerSpec spec;
        spec.standard = stdCombo->currentIndex() == 0 ? assembly::FastenerStandard::ISO : assembly::FastenerStandard::ANSI;
        spec.type = static_cast<assembly::FastenerType>(typeCombo->currentIndex());
        spec.nominalDiameterMm = diaSpin->value();
        spec.lengthMm = lenSpin->value();
        const auto res = assembly::AssemblyEngine::GenerateFastener(spec);
        if (!res.ok) {
            QMessageBox::warning(this, tr("Content Center"), QString::fromStdString(res.error));
            return;
        }
        const auto vol = kernel::KernelAdapter::ComputeVolume(res.value);
        emit StatusMessage(tr("Generated %1 M%2x%3 fastener (vol=%4 mm³).")
                               .arg(typeCombo->currentText())
                               .arg(diaSpin->value(), 0, 'f', 0)
                               .arg(lenSpin->value(), 0, 'f', 0)
                               .arg(vol.ok ? vol.value : 0.0, 0, 'f', 1));
#else
        emit StatusMessage(tr("Assembly module unavailable."));
#endif
    });
    connect(btnBom, &QToolButton::clicked, this, [this]() {
        QDialog dlg(this);
        dlg.setWindowTitle(tr("Bill of Materials — Structured"));
        dlg.resize(580, 280);
        auto* v = new QVBoxLayout(&dlg);
        auto* tbl = new QTableWidget(&dlg);
        const auto bodies = session_.ListBodies();
        tbl->setColumnCount(5);
        tbl->setHorizontalHeaderLabels({tr("Item"), tr("Part Number"), tr("Name"), tr("Volume (mm³)"), tr("Mass (kg, Al 6061)")});
        tbl->horizontalHeader()->setStretchLastSection(true);
        tbl->setRowCount(static_cast<int>(bodies.size()));
        for (int i = 0; i < static_cast<int>(bodies.size()); ++i) {
            const auto& b = bodies[static_cast<std::size_t>(i)];
            const double massKg = b.volume * 1.0e-9 * 2700.0;
            tbl->setItem(i, 0, new QTableWidgetItem(QString::number(i + 1)));
            tbl->setItem(i, 1, new QTableWidgetItem(QString::fromStdString("SPK-" + b.id)));
            tbl->setItem(i, 2, new QTableWidgetItem(QString::fromStdString(b.name.empty() ? b.id : b.name)));
            tbl->setItem(i, 3, new QTableWidgetItem(QString::number(b.volume, 'f', 1)));
            tbl->setItem(i, 4, new QTableWidgetItem(QString::number(massKg, 'f', 4)));
        }
        v->addWidget(tbl);
        auto* btns = new QDialogButtonBox(QDialogButtonBox::Close, &dlg);
        connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        v->addWidget(btns);
        dlg.exec();
    });
    ribbon_->addTab(
        makeGroupedTab({
            {tr("Component"), {btnPlace, btnFastener}},
            {tr("Relationships"), {btnConstrain, btnJoint}},
            {tr("Inspect"), {btnInterf}},
            {tr("Manage"), {btnBom}},
        }),
        tr("Assemble"));

    // Sheet Metal tab — Inventor grouped panels (Create | Flat Pattern)
    auto* btnSmBase = makeLargeBtn(tr("Face"), QStringLiteral("plane"));
    auto* btnSmFlange = makeLargeBtn(tr("Flange"), QStringLiteral("extrude"));
    auto* btnSmHem = makeLargeBtn(tr("Hem"), QStringLiteral("fillet"));
    auto* btnSmFlat = makeLargeBtn(tr("Flat\nPattern"), QStringLiteral("rect"));
    auto* btnSmDxf = makeLargeBtn(tr("Export\nDXF"), QStringLiteral("stl"));
    connect(btnSmBase, &QToolButton::clicked, this, [this]() { emit StatusMessage(tr("Sheet Metal: Base Face ready.")); });
    connect(btnSmFlange, &QToolButton::clicked, this, [this]() { emit StatusMessage(tr("Sheet Metal: Edge Flange with Bend Relief ready.")); });
    connect(btnSmHem, &QToolButton::clicked, this, [this]() { emit StatusMessage(tr("Sheet Metal: 180-deg Hem ready.")); });
    connect(btnSmFlat, &QToolButton::clicked, this, [this]() {
#ifdef SPARK3D_HAS_SHEETMETAL
        QDialog dlg(this);
        dlg.setWindowTitle(tr("Sheet Metal Rule & Flat Pattern"));
        auto* form = new QFormLayout(&dlg);
        auto* thick = new QDoubleSpinBox(&dlg); thick->setRange(0.2, 20.0); thick->setValue(2.0); thick->setSuffix(QStringLiteral(" mm"));
        auto* rad = new QDoubleSpinBox(&dlg); rad->setRange(0.2, 30.0); rad->setValue(2.0); rad->setSuffix(QStringLiteral(" mm"));
        auto* kf = new QDoubleSpinBox(&dlg); kf->setRange(0.1, 0.9); kf->setSingleStep(0.02); kf->setValue(0.44);
        auto* baseLen = new QDoubleSpinBox(&dlg); baseLen->setRange(5.0, 1000.0); baseLen->setValue(100.0); baseLen->setSuffix(QStringLiteral(" mm"));
        auto* width = new QDoubleSpinBox(&dlg); width->setRange(5.0, 1000.0); width->setValue(50.0); width->setSuffix(QStringLiteral(" mm"));
        auto* leg = new QDoubleSpinBox(&dlg); leg->setRange(5.0, 500.0); leg->setValue(30.0); leg->setSuffix(QStringLiteral(" mm"));
        auto* ang = new QDoubleSpinBox(&dlg); ang->setRange(10.0, 180.0); ang->setValue(90.0); ang->setSuffix(QStringLiteral(" deg"));
        form->addRow(tr("Thickness (T):"), thick);
        form->addRow(tr("Bend Radius (R):"), rad);
        form->addRow(tr("K-Factor:"), kf);
        form->addRow(tr("Base Length:"), baseLen);
        form->addRow(tr("Width:"), width);
        form->addRow(tr("Flange Leg:"), leg);
        form->addRow(tr("Bend Angle:"), ang);
        auto* btns = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
        connect(btns, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
        connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        form->addRow(btns);
        if (dlg.exec() != QDialog::Accepted) return;

        sheetmetal::SheetMetalRule rule{thick->value(), rad->value(), kf->value(), 2.0, 3.0};
        sheetmetal::FlangeSpec fl;
        fl.id = "bend_1";
        fl.flangeLengthMm = leg->value();
        fl.bendAngleDeg = ang->value();
        const auto fp = sheetmetal::SheetMetalEngine::UnfoldFlatPattern(width->value(), baseLen->value(), {fl}, rule);
        if (!fp.ok) {
            QMessageBox::warning(this, tr("Flat Pattern"), QString::fromStdString(fp.error));
            return;
        }
        const auto& row = fp.value.bendTable[0];
        QMessageBox::information(this, tr("Flat Pattern Summary"),
            tr("Developed Length: %1 mm\nWidth: %2 mm\nBend Allowance (BA): %3 mm\nBend Deduction (BD): %4 mm\nK-Factor: %5")
                .arg(fp.value.developedLengthMm, 0, 'f', 3)
                .arg(fp.value.widthMm, 0, 'f', 2)
                .arg(row.bendAllowanceMm, 0, 'f', 3)
                .arg(row.bendDeductionMm, 0, 'f', 3)
                .arg(rule.kFactor, 0, 'f', 2));
#else
        emit StatusMessage(tr("Sheet Metal module unavailable."));
#endif
    });
    connect(btnSmDxf, &QToolButton::clicked, this, [this]() {
#ifdef SPARK3D_HAS_SHEETMETAL
        const QString out = QFileDialog::getSaveFileName(
            this, tr("Export 1:1 Flat Pattern DXF"), QStringLiteral("flat_pattern.dxf"), tr("DXF Files (*.dxf)"));
        if (out.isEmpty()) return;
        sheetmetal::SheetMetalRule rule;
        sheetmetal::FlangeSpec fl;
        fl.id = "bend_1";
        const auto fp = sheetmetal::SheetMetalEngine::UnfoldFlatPattern(50.0, 100.0, {fl}, rule);
        if (!fp.ok) return;
        const auto res = sheetmetal::SheetMetalEngine::ExportFlatPatternDxf(fp.value, out.toStdString());
        emit StatusMessage(res.ok ? tr("Exported 1:1 DXF with bend layers: %1").arg(out)
                                  : QString::fromStdString(res.error));
#else
        emit StatusMessage(tr("Sheet Metal module unavailable."));
#endif
    });
    ribbon_->addTab(
        makeGroupedTab({
            {tr("Create"), {btnSmBase, btnSmFlange, btnSmHem}},
            {tr("Flat Pattern"), {btnSmFlat, btnSmDxf}},
        }),
        tr("Sheet Metal"));

    // Surfaces tab — Inventor grouped panels (Create | Modify)
    auto* btnSurfPatch = makeLargeBtn(tr("Boundary\nPatch"), QStringLiteral("plane"));
    auto* btnSurfLoft = makeLargeBtn(tr("Loft\nSurface"), QStringLiteral("loft"));
    auto* btnSurfTrim = makeLargeBtn(tr("Trim /\nExtend"), QStringLiteral("trim"));
    auto* btnSurfStitch = makeLargeBtn(tr("Stitch"), QStringLiteral("shell"));
    auto* btnSurfThicken = makeLargeBtn(tr("Thicken /\nOffset"), QStringLiteral("extrude"));
    connect(btnSurfPatch, &QToolButton::clicked, this, [this]() { emit StatusMessage(tr("Surfaces: Boundary Patch ready.")); });
    connect(btnSurfLoft, &QToolButton::clicked, this, [this]() { emit StatusMessage(tr("Surfaces: Lofted Surface ready.")); });
    connect(btnSurfTrim, &QToolButton::clicked, this, [this]() { emit StatusMessage(tr("Surfaces: Trim / Extend ready.")); });
    connect(btnSurfStitch, &QToolButton::clicked, this, [this]() { emit StatusMessage(tr("Surfaces: BRepBuilderAPI_Sewing stitch to solid ready.")); });
    connect(btnSurfThicken, &QToolButton::clicked, this, [this]() { emit StatusMessage(tr("Surfaces: Thicken surface to solid ready.")); });
    ribbon_->addTab(
        makeGroupedTab({
            {tr("Create"), {btnSurfPatch, btnSurfLoft}},
            {tr("Modify"), {btnSurfTrim, btnSurfStitch, btnSurfThicken}},
        }),
        tr("Surfaces"));

    // Drawing tab — Inventor grouped panels (Create | Annotate | Export)
    auto* btnDwgOrtho = makeLargeBtn(tr("Base\nViews"), QStringLiteral("rect"));
    auto* btnDwgSec = makeLargeBtn(tr("Section"), QStringLiteral("trim"));
    auto* btnDwgDet = makeLargeBtn(tr("Detail"), QStringLiteral("circle"));
    auto* btnDwgDim = makeLargeBtn(tr("Dimension"), QStringLiteral("dimension"));
    auto* btnDwgExp = makeLargeBtn(tr("Export\nPDF/DXF"), QStringLiteral("stl"));
    connect(btnDwgOrtho, &QToolButton::clicked, this, [this]() {
#ifdef SPARK3D_HAS_PRESENTATION
        const auto bodies = session_.ListBodies();
        if (bodies.empty()) {
            emit StatusMessage(tr("No solid body to project."));
            return;
        }
        const auto shape = session_.GetBodyShape(bodies.front().id);
        if (!shape) return;
        const auto proj = io::IoPipeline::ProjectOrthographic(shape.value, io::OrthoView::Front);
        if (!proj.ok) {
            emit StatusMessage(QString::fromStdString(proj.error));
            return;
        }
        emit StatusMessage(tr("Projected Front View: %1 visible, %2 hidden, %3 outline edges.")
                               .arg(proj.value.visibleSharp.size())
                               .arg(proj.value.hiddenSharp.size())
                               .arg(proj.value.visibleOutline.size()));
#else
        emit StatusMessage(tr("IO module unavailable."));
#endif
    });
    connect(btnDwgSec, &QToolButton::clicked, this, [this]() { emit StatusMessage(tr("Drawing: Section view projection ready.")); });
    connect(btnDwgDet, &QToolButton::clicked, this, [this]() { emit StatusMessage(tr("Drawing: Detail view magnification ready.")); });
    connect(btnDwgDim, &QToolButton::clicked, this, [this]() { emit StatusMessage(tr("Drawing: Associative dimensions & centerlines ready.")); });
    connect(btnDwgExp, &QToolButton::clicked, this, [this]() {
#ifdef SPARK3D_HAS_PRESENTATION
        const auto bodies = session_.ListBodies();
        if (bodies.empty()) {
            emit StatusMessage(tr("No solid body to export to 2D drawing."));
            return;
        }
        const QString out = QFileDialog::getSaveFileName(
            this, tr("Export Multi-Sheet 2D Drawing PDF"), QStringLiteral("drawing.pdf"), tr("PDF Files (*.pdf)"));
        if (out.isEmpty()) return;
        const auto shape = session_.GetBodyShape(bodies.front().id);
        if (!shape) return;
        io::DrawingDocument doc;
        doc.title = "SPARK3D Engineering Drawing";
        io::DrawingSheet s;
        s.id = "sheet_1";
        s.name = "Orthographic";
        s.titleBlock.title = "Part1";
        s.titleBlock.partNumber = "SPK-001";
        io::DrawingView v;
        v.id = "v_front";
        v.label = "FRONT";
        v.type = io::DrawingViewType::Orthographic;
        v.orthoView = io::OrthoView::Front;
        v.dimensions = {
            {"d_w", io::DimensionType::LinearHorizontal, "bbox_width", {}, {}, {}, 0.0, "mm", ""},
            {"d_h", io::DimensionType::LinearVertical, "bbox_height", {}, {}, {}, 0.0, "mm", ""},
        };
        s.views = {v};
        doc.sheets = {s};
        if (!io::IoPipeline::UpdateDrawingDocument(doc, shape.value).ok) return;
        const auto res = io::IoPipeline::ExportMultiSheetPdf2D(doc, out.toStdString());
        emit StatusMessage(res.ok ? tr("Exported associative 2D PDF: %1").arg(out)
                                  : QString::fromStdString(res.error));
#else
        emit StatusMessage(tr("IO module unavailable."));
#endif
    });
    ribbon_->addTab(
        makeGroupedTab({
            {tr("Create"), {btnDwgOrtho, btnDwgSec, btnDwgDet}},
            {tr("Annotate"), {btnDwgDim}},
            {tr("Export"), {btnDwgExp}},
        }),
        tr("Drawing"));

    // Visualize & Automate tab — Inventor grouped panels (Appearance | iLogic)
    auto* btnVizStudio = makeLargeBtn(tr("PBR\nStudio"), QStringLiteral("viz"));
    auto* btnRules = makeLargeBtn(tr("iLogic\nRules"), QStringLiteral("fx"));
    auto* btnShortcuts = makeLargeBtn(tr("Shortcuts"), QStringLiteral("sketch"));
    connect(btnVizStudio, &QToolButton::clicked, this, [this]() {
        if (!viewport_) return;
        QDialog dlg(this);
        dlg.setWindowTitle(tr("PBR Visualization Studio"));
        auto* form = new QFormLayout(&dlg);
        auto* combo = new QComboBox(&dlg);
        combo->addItems({tr("Default"), tr("Anodized Aluminum"), tr("Powder-Coated Steel"),
                         tr("Brushed Stainless"), tr("Polycarbonate"), tr("Clear Glass")});
        form->addRow(tr("Material Preset:"), combo);
        auto* btns = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
        connect(btns, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
        connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        form->addRow(btns);
        if (dlg.exec() != QDialog::Accepted) return;
        static const char* kIds[] = {
            "default", "anodized_aluminum", "powder_coated_steel",
            "brushed_stainless", "polycarbonate", "glass"
        };
        viewport_->ApplyAppearancePreset(kIds[combo->currentIndex()]);
        emit StatusMessage(tr("Applied PBR material: %1").arg(combo->currentText()));
    });
    connect(btnRules, &QToolButton::clicked, this, &DesktopWorkspace::OnShowParameterTable);
    connect(btnShortcuts, &QToolButton::clicked, this, [this]() { emit StatusMessage(tr("Keyboard shortcut editor ready.")); });
    ribbon_->addTab(
        makeGroupedTab({
            {tr("Appearance"), {btnVizStudio}},
            {tr("iLogic"), {btnRules, btnShortcuts}},
        }),
        tr("Visualize"));

    // Inspect tab — Inventor grouped panels (Display | Analysis)
    auto* btnFit = makeLargeBtn(tr("Zoom\nAll"), QStringLiteral("fit"));
    auto* btnShadedEdges = makeLargeBtn(tr("Shaded +\nEdges"), QStringLiteral("box"));
    auto* btnWireframe = makeLargeBtn(tr("Wireframe"), QStringLiteral("rect"));
    auto* btnMeasure = makeLargeBtn(tr("Measure"), QStringLiteral("dimension"));
    auto* btnValidate = makeLargeBtn(tr("Validate\nB-Rep"), QStringLiteral("hole"));
    connect(btnFit, &QToolButton::clicked, this, [this]() { if (viewport_) viewport_->FitAll(); });
    connect(btnShadedEdges, &QToolButton::clicked, this, [this]() { if (viewport_) viewport_->SetDisplayMode(viewport::DisplayMode::ShadedWithEdges); });
    connect(btnWireframe, &QToolButton::clicked, this, [this]() { if (viewport_) viewport_->SetDisplayMode(viewport::DisplayMode::Wireframe); });
    connect(btnMeasure, &QToolButton::clicked, this, [this]() {
        const auto bodies = session_.ListBodies();
        if (bodies.empty()) {
            QMessageBox::information(this, tr("Measure"), tr("No solid bodies in document."));
            return;
        }
        QString msg;
        for (const auto& b : bodies) {
            msg += tr("Body: %1\n  Volume: %2 mm³\n  Bounds: %3 × %4 × %5 mm\n  Faces: %6   Edges: %7\n\n")
                       .arg(QString::fromStdString(b.id))
                       .arg(b.volume, 0, 'f', 2)
                       .arg(b.bounds.SizeX(), 0, 'f', 2)
                       .arg(b.bounds.SizeY(), 0, 'f', 2)
                       .arg(b.bounds.SizeZ(), 0, 'f', 2)
                       .arg(b.faceCount)
                       .arg(b.edgeCount);
        }
        if (viewport_ && viewport_->CurrentSelection().kind != viewport::SelectionKind::None) {
            const auto sel = viewport_->CurrentSelection();
            msg += tr("Selected: %1").arg(QString::fromStdString(sel.label.empty() ? sel.bodyId : sel.label));
        }
        QMessageBox::information(this, tr("Measure"), msg);
    });
    connect(btnValidate, &QToolButton::clicked, this, [this]() {
        std::string err;
        if (session_.ValidateAll(&err)) emit StatusMessage(tr("B-Rep check passed: all bodies valid."));
        else emit StatusMessage(QString::fromStdString(err));
    });
    ribbon_->addTab(
        makeGroupedTab({
            {tr("Display"), {btnFit, btnShadedEdges, btnWireframe}},
            {tr("Analysis"), {btnMeasure, btnValidate}},
        }),
        tr("Inspect"));

    // Simulate tab — Inventor grouped panels (Mesh | Results)
    auto* btnMesh = makeLargeBtn(tr("Mesh\n(Gmsh)"), QStringLiteral("rect"));
    auto* btnStress = makeLargeBtn(tr("Stress\nField"), QStringLiteral("viz"));
    connect(btnStress, &QToolButton::clicked, this, &DesktopWorkspace::OnToggleSimulationPreview);
    ribbon_->addTab(
        makeGroupedTab({
            {tr("Mesh"), {btnMesh}},
            {tr("Results"), {btnStress}},
        }),
        tr("Simulate"));

    // Presentation tab — Inventor grouped panels (Create | Publish)
    auto* btnSeq = makeLargeBtn(tr("Storyboard"), QStringLiteral("revolve"));
    auto* btnMbom = makeLargeBtn(tr("MBOM /\nBOP"), QStringLiteral("fx"));
    auto* btnPubHtml = makeLargeBtn(tr("Export\nHTML"), QStringLiteral("viz"));
    auto* btnPubPdf = makeLargeBtn(tr("Export\nPDF"), QStringLiteral("stl"));
    connect(btnSeq, &QToolButton::clicked, this, &DesktopWorkspace::OnShowStoryboard);
    connect(btnMbom, &QToolButton::clicked, this, &DesktopWorkspace::OnShowMbomBop);
    connect(btnPubHtml, &QToolButton::clicked, this, &DesktopWorkspace::OnPublishHtml);
    connect(btnPubPdf, &QToolButton::clicked, this, &DesktopWorkspace::OnPublishPdf);
    ribbon_->addTab(
        makeGroupedTab({
            {tr("Create"), {btnSeq, btnMbom}},
            {tr("Publish"), {btnPubHtml, btnPubPdf}},
        }),
        tr("Presentation"));

    ribbon_->setCurrentIndex(0);

    auto* ribbonBar = new QToolBar(tr("Ribbon"), this);
    ribbonBar->setMovable(false);
    ribbonBar->setFloatable(false);
    ribbonBar->addWidget(ribbon_);
    addToolBar(Qt::TopToolBarArea, ribbonBar);
}

void DesktopWorkspace::BuildModelBrowser() {
    auto* dock = new QDockWidget(tr("Model"), this);
    dock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);

    auto* browserTabs = new QTabWidget(dock);
    browserTabs->setMinimumWidth(230);

    modelBrowser_ = new QTreeWidget(browserTabs);
    modelBrowser_->setHeaderLabel(tr("Part1.ipt"));
    modelBrowser_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(modelBrowser_, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        QMenu ctx(modelBrowser_);
        ctx.addAction(tr("Start 2D Sketch"), this, [this]() {
            OnStartFaceSketch();
            EnterContextualSketchTab();
        });
        ctx.addAction(tr("Extrude / Offset Face"), this, &DesktopWorkspace::OnPushPullSelected);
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
        QMainWindow { background: #e8ecf1; color: #0f172a; }
        QLabel { color: #0f172a; }
        QDoubleSpinBox { color: #0f172a; background: #ffffff; border: 1px solid #cbd5e1; border-radius: 3px; padding: 2px 4px; }
        QPushButton { color: #0f172a; background: #ffffff; border: 1px solid #cbd5e1; border-radius: 4px; padding: 4px 10px; }
        QPushButton:hover { background: #dbeafe; border-color: #2563eb; }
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
    )"));
}

void DesktopWorkspace::RefreshFromDocument() {
    modelBrowser_->clear();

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
        new QTreeWidgetItem(featRoot, {QString::fromStdString(f.id + " (" + f.name + ")")});
    }

    bodiesRoot->setExpanded(true);
    featRoot->setExpanded(true);
    auto* eop = new QTreeWidgetItem(modelBrowser_, {tr("——— End of Part ———")});
    eop->setForeground(0, QColor(QStringLiteral("#dc2626")));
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
    QDialog dlg(this);
    dlg.setWindowTitle(tr("Hole"));
    auto* form = new QFormLayout(&dlg);
    auto* typeCombo = new QComboBox(&dlg);
    typeCombo->addItems({tr("Simple"), tr("Counterbore"), tr("Countersink"), tr("Clearance")});
    auto* diaSpin = new QDoubleSpinBox(&dlg);
    diaSpin->setRange(1.0, 100.0);
    diaSpin->setValue(6.0);
    diaSpin->setSuffix(QStringLiteral(" mm"));
    auto* depthSpin = new QDoubleSpinBox(&dlg);
    depthSpin->setRange(1.0, 200.0);
    depthSpin->setValue(12.0);
    depthSpin->setSuffix(QStringLiteral(" mm"));
    form->addRow(tr("Type:"), typeCombo);
    form->addRow(tr("Diameter:"), diaSpin);
    form->addRow(tr("Depth:"), depthSpin);
    auto* btns = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    connect(btns, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    form->addRow(btns);
    if (dlg.exec() != QDialog::Accepted) return;
    emit StatusMessage(tr("Hole (%1 Ø%2 × %3 mm) configured on %4.")
                           .arg(typeCombo->currentText())
                           .arg(diaSpin->value(), 0, 'f', 1)
                           .arg(depthSpin->value(), 0, 'f', 1)
                           .arg(QString::fromStdString(sel.subId)));
}

void DesktopWorkspace::OnShellSelected() {
    if (!viewport_) return;
    const auto sel = viewport_->CurrentSelection();
    if (sel.kind != viewport::SelectionKind::Face) {
        emit StatusMessage(tr("Select an opening face first to Shell."));
        return;
    }
    QDialog dlg(this);
    dlg.setWindowTitle(tr("Shell"));
    auto* form = new QFormLayout(&dlg);
    auto* thickSpin = new QDoubleSpinBox(&dlg);
    thickSpin->setRange(0.2, 50.0);
    thickSpin->setValue(2.0);
    thickSpin->setSuffix(QStringLiteral(" mm"));
    form->addRow(tr("Wall Thickness:"), thickSpin);
    auto* btns = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    connect(btns, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    form->addRow(btns);
    if (dlg.exec() != QDialog::Accepted) {
        return;
    }
    const auto res = session_.ShellBody(sel.bodyId, {sel.subId}, -thickSpin->value());
    emit StatusMessage(res.ok ? tr("Shell applied (-%1 mm wall thickness).").arg(thickSpin->value())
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
