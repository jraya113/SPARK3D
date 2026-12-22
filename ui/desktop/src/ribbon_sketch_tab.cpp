#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "ribbon_builder.hpp"
#include "spark3d/ui/desktop/cad_icons.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QTabBar>
#include <QTabWidget>
#include <QToolButton>
#include <QVBoxLayout>

namespace spark3d::ui::desktop {

void DesktopWorkspace::BuildSketchTab() {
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

    // Sketch tab — full Inventor 2D Sketch grouped panels
    auto* btnSketchPlane = MakeLargeButton(this, tr("Start 2D\nSketch"), QStringLiteral("sketch"));
    auto* btnLine = MakeLargeButton(this, tr("Line"), QStringLiteral("line"));
    auto* btnCircle = MakeLargeButton(this, tr("Circle"), QStringLiteral("circle"));
    auto* btnArc = MakeLargeButton(this, tr("Arc"), QStringLiteral("arc"));
    auto* btnRect = MakeLargeButton(this, tr("Rect"), QStringLiteral("rect"));
    auto* btnSpline = MakeLargeButton(this, tr("Spline"), QStringLiteral("spline"));
    auto* btnProjectGeom = MakeLargeButton(this, tr("Project\nGeom"), QStringLiteral("axis"));
    auto* btnDim = MakeLargeButton(this, tr("Dimension"), QStringLiteral("dimension"));
    auto* btnConstruction = MakeLargeButton(this, tr("Construct"), QStringLiteral("plane"));
    btnConstruction->setCheckable(true);

    connect(btnSketchPlane, &QToolButton::clicked, this, [this]() {
        OnStartFaceSketch();
        EnterContextualSketchTab();
    });
    connect(btnProjectGeom, &QToolButton::clicked, this, &DesktopWorkspace::OnProjectGeometry);
    connect(btnConstruction, &QToolButton::toggled, this, &DesktopWorkspace::OnToggleConstruction);

    ribbon_->addTab(
        MakeRibbonTab(ribbon_, {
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

void DesktopWorkspace::OnStartFaceSketch() {
#ifdef SPARK3D_HAS_SKETCH
    const auto sel = selection_;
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
    if (!activeSketch_.IsAnchored()) {
        emit StatusMessage(tr("Start a Face Sketch before projecting geometry."));
        return;
    }
    const auto sel = selection_;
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

} // namespace spark3d::ui::desktop
