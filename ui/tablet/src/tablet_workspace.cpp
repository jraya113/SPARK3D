#include "spark3d/ui/tablet/tablet_workspace.hpp"
#include "spark3d/ui/shell/command_registry.hpp"
#include "spark3d/ui/tablet/icon_provider.hpp"

#if defined(SPARK3D_HAS_QUICK_VTK)
#include "spark3d/ui/tablet/quick_vtk_viewport.hpp"
#endif

#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWidget>
#include <QResizeEvent>
#include <QUrl>

#include <algorithm>
#include <cmath>

// Q_INIT_RESOURCE declares a global symbol, so it must be expanded outside every namespace.
static void InitTabletResources() {
    Q_INIT_RESOURCE(tablet_resources);
}

namespace spark3d::ui::tablet {

namespace {

/// The registry commands that work in tablet mode, and what a tap on each one does.
struct TabletAction {
    const char* commandId;
    void (*run)(TabletBridge&);
};

constexpr TabletAction kActions[] = {
    {"model.extrude", [](TabletBridge& b) { b.pushPullSelected(5.0); }},
    {"model.offset_face", [](TabletBridge& b) { b.pushPullSelected(5.0); }},
    {"model.shell", [](TabletBridge& b) { b.shellSelectedFace(2.0); }},
    {"sketch.on_face", [](TabletBridge& b) { b.sketchOnFace(); }},
    {"model.fillet", [](TabletBridge& b) { b.filletSelected(2.0); }},
    {"model.chamfer", [](TabletBridge& b) { b.chamferSelected(2.0); }},
    {"model.delete_heal", [](TabletBridge& b) { b.deleteHealSelectedFace(); }},
};

} // namespace

TabletBridge::TabletBridge(document::ICommandSession& session, QObject* parent)
    : QObject(parent),
      session_(session) {}

void TabletBridge::SetViewport(viewport::ViewportWidget* viewport) {
    viewport_ = viewport;
    if (viewport_) {
        UpdateSelection(viewport_->CurrentSelection());
    }
}

void TabletBridge::UpdateSelection(const viewport::SelectionInfo& sel) {
    selection_ = sel;
    emit SelectionUpdated();
}

QString TabletBridge::SelectionKindString() const {
    switch (selection_.kind) {
    case viewport::SelectionKind::Face:
        return QStringLiteral("face");
    case viewport::SelectionKind::Edge:
        return QStringLiteral("edge");
    case viewport::SelectionKind::Body:
        return QStringLiteral("body");
    case viewport::SelectionKind::None:
        return QStringLiteral("none");
    }
    return QStringLiteral("none");
}

QString TabletBridge::SelectionLabel() const {
    return QString::fromStdString(selection_.label.empty() ? selection_.bodyId : selection_.label);
}

QStringList TabletBridge::ValidCommandLabels() const {
    shell::SelectionContext ctx = shell::SelectionContext::None;
    if (selection_.kind == viewport::SelectionKind::Face) ctx = shell::SelectionContext::PlanarFace;
    else if (selection_.kind == viewport::SelectionKind::Edge) ctx = shell::SelectionContext::Edge;
    else if (selection_.kind == viewport::SelectionKind::Body) ctx = shell::SelectionContext::SolidBody;
    QStringList out;
    if (ctx == shell::SelectionContext::None) {
        return out;
    }
    const auto cmds = shell::CommandRegistry::Instance().GetCommandsForSelection(
        ctx, shell::WorkbenchContext::Part);
    for (const auto* c : cmds) {
        // Offer only commands that do something in tablet mode
        if (std::any_of(std::begin(kActions), std::end(kActions),
                        [c](const TabletAction& action) { return c->id == action.commandId; })) {
            out.push_back(QString::fromStdString(c->label));
        }
    }
    return out;
}

void TabletBridge::updateGizmoPreview(double deltaMm) {
    gizmoPreviewMm_ = deltaMm;
    emit GizmoUpdated();
}

void TabletBridge::commitGizmoDrag(double deltaMm) {
    gizmoPreviewMm_ = 0.0;
    emit GizmoUpdated();
    if (std::abs(deltaMm) < 0.05) {
        return;
    }
    applyQuickDimension(deltaMm);
}

void TabletBridge::executeCommand(const QString& label) {
    for (const auto& action : kActions) {
        const auto* command = shell::CommandRegistry::Instance().FindById(action.commandId);
        if (command && QString::fromStdString(command->label) == label) {
            action.run(*this);
            return;
        }
    }
    ShowToast(tr("%1 is not available in tablet mode.").arg(label));
}

void TabletBridge::applyAppearance(const QString& presetId) {
    if (!viewport_) {
        return;
    }
    viewport_->ApplyAppearancePreset(presetId.toStdString());
    ShowToast(tr("Material: %1").arg(presetId));
}

void TabletBridge::applyLighting(const QString& presetId) {
    if (!viewport_) {
        return;
    }
    if (presetId == QLatin1String("studio")) {
        viewport_->SetLighting(viewport::LightingPreset::StudioNeutral);
    } else if (presetId == QLatin1String("warm")) {
        viewport_->SetLighting(viewport::LightingPreset::WarmShowroom);
    } else if (presetId == QLatin1String("lab")) {
        viewport_->SetLighting(viewport::LightingPreset::HighContrastLab);
    } else {
        ShowToast(tr("Unknown lighting: %1").arg(presetId));
        return;
    }
    ShowToast(tr("Lighting: %1").arg(presetId));
}

QString TabletBridge::ToastMessage() const {
    return toast_;
}

void TabletBridge::ShowToast(const QString& msg) {
    toast_ = msg;
    emit ToastUpdated();
    emit StatusMessage(msg);
}

void TabletBridge::handleTap(int x, int y) {
    if (!viewport_) {
        return;
    }
    const auto sel = viewport_->PickAtPixel(x, y);
    UpdateSelection(sel);
}

void TabletBridge::handleOrbitDrag(double dx, double dy) {
    if (!viewport_) {
        return;
    }
    viewport_->OrbitBy(-dx * 0.35, dy * 0.35);
}

void TabletBridge::handlePinchZoom(double scaleFactor) {
    if (!viewport_) {
        return;
    }
    viewport_->ZoomBy(scaleFactor);
}

void TabletBridge::pushPullSelected(double offsetMm) {
    if (selection_.kind != viewport::SelectionKind::Face) {
        ShowToast(tr("Tap a face first."));
        return;
    }
    const auto res = session_.PushPullFace(selection_.bodyId, selection_.subId, offsetMm);
    ShowToast(res.ok ? tr("Face updated (%1 mm)").arg(offsetMm)
                     : QString::fromStdString(res.error));
    emit DocumentMutated();
}

void TabletBridge::offsetSelectedFace(double offsetMm) {
    if (selection_.kind != viewport::SelectionKind::Face) {
        ShowToast(tr("Tap a planar or cylindrical face first."));
        return;
    }
    const auto res = session_.OffsetFace(selection_.bodyId, selection_.subId, offsetMm);
    ShowToast(res.ok ? tr("Offset face (%1 mm)").arg(offsetMm)
                     : QString::fromStdString(res.error));
    emit DocumentMutated();
}

void TabletBridge::deleteHealSelectedFace() {
    if (selection_.kind != viewport::SelectionKind::Face) {
        ShowToast(tr("Tap a face (fillet/hole) to delete & heal."));
        return;
    }
    const auto res = session_.DeleteFacesAndHeal(selection_.bodyId, {selection_.subId});
    ShowToast(res.ok ? tr("Face deleted & healed")
                     : QString::fromStdString(res.error));
    emit DocumentMutated();
}

void TabletBridge::shellSelectedFace(double thicknessMm) {
    if (selection_.kind != viewport::SelectionKind::Face) {
        ShowToast(tr("Tap the face to open first."));
        return;
    }
    // Negative: the walls grow inward, so the outer size stays the same.
    const auto res = session_.ShellBody(selection_.bodyId, {selection_.subId}, -thicknessMm);
    ShowToast(res.ok ? tr("Shell applied (%1 mm walls)").arg(thicknessMm)
                     : QString::fromStdString(res.error));
    emit DocumentMutated();
}

void TabletBridge::addPrimitive(const QString& kind) {
    constexpr double kSizeMm = 40.0;
    constexpr double kGapMm = 20.0;

    // Start right of everything that exists, so the new body does not overlap another one.
    double left = 0.0;
    const auto bodies = session_.ListBodies();
    for (std::size_t i = 0; i < bodies.size(); ++i) {
        const double right = bodies[i].bounds.max.x + kGapMm;
        left = i == 0 ? right : std::max(left, right);
    }

    document::FeatureNode feature;
    if (kind == QLatin1String("box")) {
        feature.type = document::FeatureType::Box;
        feature.name = "Box";
        feature.origin = {left, 0.0, 0.0};
        feature.parameters = {{"dx", kSizeMm}, {"dy", kSizeMm}, {"dz", kSizeMm}};
    } else if (kind == QLatin1String("cylinder")) {
        feature.type = document::FeatureType::Cylinder;
        feature.name = "Cylinder";
        feature.origin = {left + kSizeMm / 2.0, kSizeMm / 2.0, 0.0};
        feature.parameters = {{"radius", kSizeMm / 2.0}, {"height", kSizeMm}};
    } else if (kind == QLatin1String("sphere")) {
        feature.type = document::FeatureType::Sphere;
        feature.name = "Sphere";
        feature.origin = {left + kSizeMm / 2.0, kSizeMm / 2.0, kSizeMm / 2.0};
        feature.parameters = {{"radius", kSizeMm / 2.0}};
    } else {
        ShowToast(tr("Unknown shape: %1").arg(kind));
        return;
    }
    const auto res = session_.AddFeature(feature);
    ShowToast(res.ok ? tr("%1 added").arg(QString::fromStdString(feature.name))
                     : QString::fromStdString(res.error));
    emit DocumentMutated();
    if (res.ok) {
        fitAll();
    }
}

void TabletBridge::filletSelected(double radiusMm) {
    if (selection_.kind != viewport::SelectionKind::Edge) {
        ShowToast(tr("Tap an edge first."));
        return;
    }
    const auto res = session_.FilletEdges(selection_.bodyId, {selection_.subId}, radiusMm);
    ShowToast(res.ok ? tr("Fillet applied (%1 mm)").arg(radiusMm)
                     : QString::fromStdString(res.error));
    emit DocumentMutated();
}

void TabletBridge::chamferSelected(double distanceMm) {
    if (selection_.kind != viewport::SelectionKind::Edge) {
        ShowToast(tr("Tap an edge first."));
        return;
    }
    const auto res = session_.ChamferEdges(selection_.bodyId, {selection_.subId}, distanceMm);
    ShowToast(res.ok ? tr("Chamfer applied (%1 mm)").arg(distanceMm)
                     : QString::fromStdString(res.error));
    emit DocumentMutated();
}

void TabletBridge::clearSelection() {
    if (viewport_) {
        viewport_->ClearSelection();
    }
    UpdateSelection(viewport::SelectionInfo{});
}

void TabletBridge::undo() {
    const auto res = session_.Undo();
    ShowToast(res.ok ? tr("Undo") : QString::fromStdString(res.error));
    emit DocumentMutated();
}

void TabletBridge::redo() {
    const auto res = session_.Redo();
    ShowToast(res.ok ? tr("Redo") : QString::fromStdString(res.error));
    emit DocumentMutated();
}

void TabletBridge::fitAll() {
    if (viewport_) {
        viewport_->FitAll();
    }
}

void TabletBridge::viewIsometric() {
    if (viewport_) {
        viewport_->SetStandardView(viewport::StandardView::Isometric);
    }
}

void TabletBridge::requestRemoteCaeInfo() {
    ShowToast(tr("Running a CAE analysis from the tablet is not available yet."));
}

void TabletBridge::SetConstructionMode(bool enabled) {
    if (constructionMode_ != enabled) {
        constructionMode_ = enabled;
        emit SketchStateUpdated();
    }
}

void TabletBridge::sketchOnFace() {
#ifdef SPARK3D_HAS_SKETCH
    if (selection_.kind != viewport::SelectionKind::Face) {
        ShowToast(tr("Tap a planar face to start a sketch."));
        return;
    }
    std::string err;
    if (!activeSketch_.AnchorToFace(session_, selection_.bodyId, selection_.subId, &err)) {
        ShowToast(QString::fromStdString(err));
        return;
    }
    const auto res = activeSketch_.Solve();
    dofStatus_ = tr("%1 (%2)")
                     .arg(QString::fromLatin1(sketch::DofStatusLabel(res.dofStatus)))
                     .arg(res.dof);
    emit SketchStateUpdated();
    ShowToast(tr("Sketch anchored to %1").arg(QString::fromStdString(selection_.subId)));
#else
    ShowToast(tr("Sketch solver not linked."));
#endif
}

void TabletBridge::projectSelected() {
#ifdef SPARK3D_HAS_SKETCH
    if (!activeSketch_.IsAnchored()) {
        ShowToast(tr("Tap a face and start a sketch first."));
        return;
    }
    if (selection_.kind == viewport::SelectionKind::Edge) {
        std::string err;
        if (activeSketch_.ProjectEdge(session_, selection_.bodyId, selection_.subId, &err)) {
            const auto res = activeSketch_.Solve();
            dofStatus_ = tr("%1 (%2)")
                             .arg(QString::fromLatin1(sketch::DofStatusLabel(res.dofStatus)))
                             .arg(res.dof);
            emit SketchStateUpdated();
            ShowToast(tr("Projected %1").arg(QString::fromStdString(selection_.subId)));
        } else {
            ShowToast(QString::fromStdString(err));
        }
    } else if (selection_.kind == viewport::SelectionKind::Face) {
        const int n = activeSketch_.ProjectFaceBoundary(session_, selection_.bodyId, selection_.subId);
        ShowToast(tr("Projected %1 edge(s)").arg(n));
    }
#endif
}

void TabletBridge::inferSketchSnap(double x1, double y1, double x2, double y2) {
#ifdef SPARK3D_HAS_SKETCH
    const auto inf = activeSketch_.InferAutoConstraints({x1, y1}, {x2, y2});
    activeInference_ = QString::fromStdString(inf.label);
    emit SketchStateUpdated();
#else
    (void)x1; (void)y1; (void)x2; (void)y2;
#endif
}

void TabletBridge::applyQuickDimension(double valueMm) {
    if (selection_.kind == viewport::SelectionKind::Face) {
        pushPullSelected(valueMm);
    } else if (selection_.kind == viewport::SelectionKind::Edge) {
        filletSelected(std::abs(valueMm));
    } else {
        ShowToast(tr("Tap a face or edge first."));
    }
}

TabletWorkspace::TabletWorkspace(document::ICommandSession& session, QWidget* parent, TabletView view)
    : QWidget(parent),
      session_(session) {
    InitTabletResources();
#if defined(SPARK3D_HAS_QUICK_VTK)
    qmlRegisterType<QuickVtkViewport>("Spark3D.Viewport", 1, 0, "SparkQuickVtkViewport");
#else
    view = TabletView::SharedWidget;
#endif
    // The bridge belongs to the QML widget, which deletes its bindings before its children. As a
    // sibling it could go first, and every binding would then report an error on exit.
    qmlOverlay_ = new QQuickWidget(this);
    AddIconProvider(*qmlOverlay_->engine());
    bridge_ = new TabletBridge(session, qmlOverlay_);
    qmlOverlay_->setResizeMode(QQuickWidget::SizeRootObjectToView);
    qmlOverlay_->rootContext()->setContextProperty(QStringLiteral("tabletBridge"), bridge_);
    if (view == TabletView::QuickItem) {
        qmlOverlay_->setClearColor(Qt::black);
        qmlOverlay_->setSource(QUrl(QStringLiteral("qrc:/spark3d/ui/tablet/qml/TabletAndroidView.qml")));
        ConnectQuickViewport();
    } else {
        qmlOverlay_->setAttribute(Qt::WA_AlwaysStackOnTop);
        qmlOverlay_->setClearColor(Qt::transparent);
        qmlOverlay_->setSource(QUrl(QStringLiteral("qrc:/spark3d/ui/tablet/qml/TabletOverlay.qml")));
    }

    connect(bridge_, &TabletBridge::DocumentMutated, this, &TabletWorkspace::DocumentMutated);
    connect(bridge_, &TabletBridge::StatusMessage, this, &TabletWorkspace::StatusMessage);
}

void TabletWorkspace::ConnectQuickViewport() {
#if defined(SPARK3D_HAS_QUICK_VTK)
    if (const QQuickItem* root = qmlOverlay_->rootObject()) {
        quickViewport_ = root->findChild<QuickVtkViewport*>();
    }
    if (!quickViewport_) {
        return;
    }
    connect(quickViewport_, &QuickVtkViewport::Picked, this, [this](const viewport::SelectionInfo& sel) {
        if (viewport_) {
            viewport_->SetSelection(sel); // Reaches the bridge through SelectionChanged
        } else {
            bridge_->UpdateSelection(sel);
        }
    });
    connect(quickViewport_, &QuickVtkViewport::CameraMoved, this, [this](const viewport::CameraState& camera) {
        if (viewport_) {
            viewport_->RestoreCameraState(camera);
        }
    });
    connect(bridge_, &TabletBridge::SelectionUpdated, quickViewport_, [this]() {
        quickViewport_->SetSelection(bridge_->Selection());
    });
#endif
}

void TabletWorkspace::SyncDocument() {
#if defined(SPARK3D_HAS_QUICK_VTK)
    if (quickViewport_) {
        quickViewport_->SyncDocument(session_);
    }
#endif
}

void TabletWorkspace::AttachViewport(viewport::ViewportWidget* vp) {
    viewport_ = vp;
    bridge_->SetViewport(viewport_);
    if (!viewport_) {
        return;
    }
    viewport_->setParent(this);
    viewport_->setGeometry(rect());
    viewport_->setVisible(quickViewport_ == nullptr);
#if defined(SPARK3D_HAS_QUICK_VTK)
    if (quickViewport_ && viewport_->HasFramedCamera()) {
        quickViewport_->SetCamera(viewport_->CaptureCameraState());
    }
#endif
    qmlOverlay_->setGeometry(rect());
    qmlOverlay_->raise();

    connect(viewport_, &viewport::ViewportWidget::SelectionChanged,
            bridge_, &TabletBridge::UpdateSelection, Qt::UniqueConnection);
}

void TabletWorkspace::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    if (viewport_) {
        viewport_->setGeometry(rect());
    }
    if (qmlOverlay_) {
        qmlOverlay_->setGeometry(rect());
        qmlOverlay_->raise();
    }
}

} // namespace spark3d::ui::tablet
