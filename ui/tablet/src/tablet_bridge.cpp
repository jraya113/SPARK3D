#include "spark3d/ui/tablet/tablet_bridge.hpp"

#include "command_menu.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/ui/help/about_window.hpp"
#include "spark3d/ui/help/manual.hpp"
#include "spark3d/ui/help/manual_window.hpp"
#include "spark3d/viewport/pbr_materials.hpp"

#if defined(SPARK3D_HAS_QUICK_VTK)
#include "spark3d/ui/tablet/quick_vtk_viewport.hpp"
#endif

#include <QColor>
#include <QLocale>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::ui::tablet {

namespace {

using document::FeatureType;
using viewport::SelectionKind;

struct EditAction {
    const char* id;
    const char* label;
    const char* icon;
    EditKind kind;
};

constexpr EditAction kEditActions[] = {
    {"edit.offset", QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Offset Face"), "offset-face", EditKind::OffsetFace},
    {"edit.extrude", QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Extrude"), "extrude", EditKind::Extrude},
    {"edit.shell", QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Shell"), "shell", EditKind::Shell},
    {"edit.fillet", QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Fillet"), "fillet", EditKind::Fillet},
    {"edit.chamfer", QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Chamfer"), "chamfer", EditKind::Chamfer},
    {"edit.extrude_sketch", QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Extrude"), "extrude", EditKind::ExtrudeSketch},
};

struct ViewName {
    const char* name;
    viewport::StandardView view;
};

constexpr ViewName kViews[] = {
    {"front", viewport::StandardView::Front},   {"back", viewport::StandardView::Back},
    {"left", viewport::StandardView::Left},     {"right", viewport::StandardView::Right},
    {"top", viewport::StandardView::Top},       {"bottom", viewport::StandardView::Bottom},
    {"home", viewport::StandardView::Isometric},
};

struct DisplayName {
    const char* name;
    viewport::DisplayMode mode;
};

constexpr DisplayName kDisplayModes[] = {
    {"edges", viewport::DisplayMode::ShadedWithEdges},
    {"shaded", viewport::DisplayMode::Shaded},
    {"wireframe", viewport::DisplayMode::Wireframe},
};

/// Parameters that pick one of several variants, so a bare number means nothing to the person.
bool IsChoice(const std::string& parameter) {
    namespace param = document::param;
    for (const char* name : {param::kKind, param::kStandard, param::kPlane, param::kAxis, param::kSide,
                             param::kAxisLine, param::kThroughAll}) {
        if (parameter == name) {
            return true;
        }
    }
    return false;
}

/// "headDiameter" becomes "Head diameter".
QString ReadableName(const std::string& parameter) {
    QString out;
    for (const char c : parameter) {
        if (c >= 'A' && c <= 'Z') {
            out += QLatin1Char(' ');
        }
        out += out.isEmpty() ? QChar(QLatin1Char(c)).toUpper() : QChar(QLatin1Char(c)).toLower();
    }
    out.remove(QStringLiteral(" deg")).remove(QStringLiteral(" radians"));
    return out;
}

const char* IconOf(const document::FeatureNode& feature) {
    switch (feature.type) {
    case FeatureType::Box: return "box";
    case FeatureType::Cylinder: return "cylinder";
    case FeatureType::Sphere: return "sphere";
    case FeatureType::Cone: return "cone";
    case FeatureType::Torus: return "torus";
    case FeatureType::ExtrudeRect:
    case FeatureType::ExtrudeCircle:
    case FeatureType::ExtrudePolygon:
    case FeatureType::ExtrudeSketch: return "extrude";
    case FeatureType::PushPullFace: return "push-pull";
    case FeatureType::RevolveRect:
    case FeatureType::RevolveSketch: return "revolve";
    case FeatureType::LoftCircles: return "loft";
    case FeatureType::Boolean:
        switch (feature.booleanOp) {
        case kernel::BooleanOp::Fuse: return "union";
        case kernel::BooleanOp::Cut: return "subtract";
        case kernel::BooleanOp::Common: return "intersect";
        }
        return "union";
    case FeatureType::Fillet: return "fillet";
    case FeatureType::Chamfer: return "chamfer";
    case FeatureType::Shell: return "shell";
    case FeatureType::DeleteFaces: return "delete-face";
    case FeatureType::OffsetFace: return "offset-face";
    case FeatureType::Hole: return "hole";
    case FeatureType::Thread: return "thread";
    case FeatureType::Rib: return "rib";
    case FeatureType::Draft: return "draft";
    case FeatureType::Sweep: return "sweep";
    case FeatureType::PatternRectangular: return "pattern-rect";
    case FeatureType::PatternCircular: return "pattern-circ";
    case FeatureType::Mirror: return "mirror";
    case FeatureType::WorkPlane: return "work-plane";
    case FeatureType::WorkAxis: return "work-axis";
    case FeatureType::WorkPoint: return "work-point";
    case FeatureType::Sketch: return "sketch";
    case FeatureType::ImportedBody: return "import";
    case FeatureType::Fastener: return "fastener";
    case FeatureType::Mate: return "constrain";
    case FeatureType::Joint: return "joint";
    case FeatureType::SheetMetalFace: return "sheet-face";
    case FeatureType::SheetMetalFlange: return "sheet-flange";
    case FeatureType::SheetMetalHem: return "sheet-hem";
    case FeatureType::BoundaryPatch: return "boundary-patch";
    case FeatureType::LoftSurface: return "loft-surface";
    case FeatureType::ExtendSurface: return "extend-surface";
    case FeatureType::TrimSurface: return "trim-surface";
    case FeatureType::StitchSurfaces: return "stitch";
    case FeatureType::ThickenFace: return "thicken";
    case FeatureType::MoveFace: return "move-body";
    case FeatureType::RotateFace: return "rotate";
    default: return "feature";
    }
}

QString NameOf(FeatureType type) {
    switch (type) {
    case FeatureType::PushPullFace: return TabletBridge::tr("Extrude");
    case FeatureType::OffsetFace: return TabletBridge::tr("Offset Face");
    case FeatureType::MoveFace: return TabletBridge::tr("Move Face");
    case FeatureType::RotateFace: return TabletBridge::tr("Rotate Face");
    case FeatureType::DeleteFaces: return TabletBridge::tr("Delete Face");
    case FeatureType::Shell: return TabletBridge::tr("Shell");
    case FeatureType::Fillet: return TabletBridge::tr("Fillet");
    case FeatureType::Chamfer: return TabletBridge::tr("Chamfer");
    default: return TabletBridge::tr("Step");
    }
}

/// The nearest round step that a finger can still hit at this zoom.
double RoundToStep(double value, double mmPerPixel) {
    constexpr double kPixelsPerStep = 1.5;
    double step = 0.01;
    for (const double wider : {0.05, 0.1, 0.5, 1.0, 5.0, 10.0, 50.0, 100.0}) {
        if (step >= mmPerPixel * kPixelsPerStep) {
            break;
        }
        step = wider;
    }
    return std::round(value / step) * step;
}

} // namespace

TabletBridge::TabletBridge(document::ICommandSession& session, QObject* parent)
    : QObject(parent),
      session_(session),
      edit_(session),
      previewTimer_(new QTimer(this)),
      helpTimer_(new QTimer(this)) {
    // A drag asks for more values than the model can be rebuilt for, so only the last one counts.
    previewTimer_->setSingleShot(true);
    connect(previewTimer_, &QTimer::timeout, this, &TabletBridge::ShowPendingValue);
    constexpr int kHelpGraceMs = 450;
    helpTimer_->setSingleShot(true);
    helpTimer_->setInterval(kHelpGraceMs);
    connect(helpTimer_, &QTimer::timeout, this, &TabletBridge::hideHelp);
}

void TabletBridge::SetHost(shell::WorkspaceHost* host) {
    host_ = host;
    emit HostUpdated();
    UpdateSketch();
}

void TabletBridge::SetViewport(viewport::ViewportWidget* viewport) {
    viewport_ = viewport;
    if (viewport_) {
        if (viewport_->HasFramedCamera()) {
            UpdateCamera(viewport_->CaptureCameraState());
        }
        Select(viewport_->CurrentSelection());
    }
}

void TabletBridge::SetQuickViewport(QuickVtkViewport* viewport) {
    quick_ = viewport;
}

void TabletBridge::SetShown(bool shown) {
    if (!shown) {
        CommitEdit();
    }
    shown_ = shown;
    if (host_) {
        host_->UseSketchByTouch(shown);
    }
    if (viewport_) {
        viewport_->SetStyle(shown ? viewport::SceneStyle::Paper : viewport::SceneStyle::Backdrop);
    }
    ApplyHidden();
    if (shown && viewport_) {
        Select(viewport_->CurrentSelection());
    }
}

template <typename Change>
void TabletBridge::OnView(Change change) {
#if defined(SPARK3D_HAS_QUICK_VTK)
    if (quick_) {
        change(*quick_);
        return;
    }
#endif
    if (viewport_) {
        change(*viewport_);
    }
}

template <typename Change>
void TabletBridge::OnEveryView(Change change) {
    OnView(change);
    if (quick_ && viewport_) {
        change(*viewport_);
    }
}

// --- State ---

void TabletBridge::UpdateTitle(const QString& title) {
    title_ = title;
    emit TitleUpdated();
}

void TabletBridge::ShowToast(const QString& message) {
    if (message.isEmpty()) {
        return;
    }
    toast_ = message;
    emit ToastUpdated();
    emit toastShown();
    emit StatusMessage(message);
}

void TabletBridge::UpdateDocument() {
    for (auto it = hidden_.begin(); it != hidden_.end();) {
        it = session_.GetBodyShape(*it) ? std::next(it) : hidden_.erase(it);
    }
    if (!sketchId_.empty() && !session_.GetFeature(sketchId_)) {
        ClearSelection();
    }
    if (edit_.Active() && edit_.Value() == 0.0 && !pendingValue_) {
        StartEdit(edit_.Kind()); // The arrow's place may have moved.
    }
#if defined(SPARK3D_HAS_QUICK_VTK)
    if (quick_ && host_ && quickAppearance_ != host_->Appearance()) {
        quickAppearance_ = host_->Appearance();
        quick_->ApplyAppearancePreset(quickAppearance_);
    }
#endif
    emit DocumentUpdated();
}

void TabletBridge::UpdateCamera(const viewport::CameraState& camera) {
    camera_ = camera;
    emit CameraUpdated();
    emit HandleUpdated();
}

void TabletBridge::UpdateSketch() {
    if (SketchOpen()) {
        ClearSelection();
    }
    emit SketchUpdated();
    emit DocumentUpdated(); // Undo and Redo now belong to the sketch, or to the model again.
}

QString TabletBridge::SelectionKindString() const {
    if (!sketchId_.empty()) {
        return QStringLiteral("sketch");
    }
    switch (selection_.kind) {
    case SelectionKind::Face: return QStringLiteral("face");
    case SelectionKind::Edge: return QStringLiteral("edge");
    case SelectionKind::Body: return QStringLiteral("body");
    case SelectionKind::None: break;
    }
    return QStringLiteral("none");
}

QString TabletBridge::SelectionLabel() const {
    if (!sketchId_.empty()) {
        const auto sketch = session_.GetFeature(sketchId_);
        return sketch ? QString::fromStdString(sketch->name) : QString();
    }
    switch (selection_.kind) {
    case SelectionKind::Face: return tr("Face");
    case SelectionKind::Edge: return tr("Edge");
    case SelectionKind::Body: return tr("Body");
    case SelectionKind::None: break;
    }
    return {};
}

QVariantList TabletBridge::Actions() const {
    QVariantList out;
    const auto edit = [&](EditKind kind) {
        for (const auto& action : kEditActions) {
            if (action.kind == kind) {
                auto entry = MenuEntry(QLatin1String(action.id), tr(action.label), QLatin1String(action.icon));
                entry[QStringLiteral("active")] = edit_.Kind() == kind;
                out << entry;
            }
        }
    };
    const auto own = [&](const char* id, const QString& label, const char* icon) {
        out << MenuEntry(QLatin1String(id), label, QLatin1String(icon));
    };
    const auto desktop = [&](const char* id, const QString& label, const char* icon) {
        if (host_) {
            own(id, label, icon);
        }
    };

    if (!sketchId_.empty()) {
        edit(EditKind::ExtrudeSketch);
        desktop("revolveButton", tr("Revolve"), "revolve");
        desktop("tablet.edit_sketch", tr("Edit Sketch"), "edit-sketch");
        return out;
    }
    switch (selection_.kind) {
    case SelectionKind::Face: {
        const auto faces = session_.ListFaces(selection_.bodyId);
        const auto face = std::find_if(faces.begin(), faces.end(),
                                       [this](const auto& f) { return f.id == selection_.subId; });
        const bool flat = face != faces.end() && face->info.surfaceType == kernel::FaceSurfaceType::Plane;
        const bool round = face != faces.end() && face->info.surfaceType == kernel::FaceSurfaceType::Cylinder;
        if (flat || round) {
            edit(EditKind::OffsetFace);
        }
        if (flat) {
            edit(EditKind::Extrude);
            edit(EditKind::Shell);
            desktop("sketch.on_face", tr("Sketch"), "sketch");
            desktop("holeButton", tr("Hole"), "hole");
            desktop("draftButton", tr("Draft"), "draft");
        }
        if (round) {
            desktop("threadButton", tr("Thread"), "thread");
        }
        own("tablet.delete_face", tr("Delete Face"), "delete-face");
        if (flat) {
            own("tablet.look_at", tr("Look At"), "look-at");
        }
        break;
    }
    case SelectionKind::Edge:
        edit(EditKind::Fillet);
        edit(EditKind::Chamfer);
        break;
    case SelectionKind::Body:
        desktop("rectangularPatternButton", tr("Pattern"), "pattern-rect");
        desktop("circularPatternButton", tr("Circular"), "pattern-circ");
        desktop("mirrorButton", tr("Mirror"), "mirror");
        own("tablet.isolate", tr("Isolate"), "isolate");
        own("tablet.hide", tr("Hide"), "hide");
        break;
    case SelectionKind::None:
        break;
    }
    return out;
}

QVariantList TabletBridge::ViewAxes() const {
    const auto axes = viewport::AxesOf(camera_);
    QVariantList out;
    for (const auto& axis : {axes.right, axes.up, axes.forward}) {
        out << axis.x << axis.y << axis.z;
    }
    return out;
}

QVariantList TabletBridge::Items() const {
    QVariantList out;
    for (const auto& body : session_.ListBodies()) {
        const QString id = QString::fromStdString(body.id);
        out << QVariantMap{{QStringLiteral("id"), id},
                           {QStringLiteral("name"), body.name.empty() ? id : QString::fromStdString(body.name)},
                           {QStringLiteral("icon"), QStringLiteral("part")},
                           {QStringLiteral("isBody"), true},
                           {QStringLiteral("shown"), !hidden_.contains(body.id)}};
    }
    for (const auto& feature : session_.ListFeatures()) {
        if (feature.type == FeatureType::Sketch) {
            out << QVariantMap{{QStringLiteral("id"), QString::fromStdString(feature.id)},
                               {QStringLiteral("name"), QString::fromStdString(feature.name)},
                               {QStringLiteral("icon"), QStringLiteral("sketch")},
                               {QStringLiteral("isBody"), false},
                               {QStringLiteral("shown"), true}};
        }
    }
    return out;
}

QVariantList TabletBridge::History() const {
    namespace param = document::param;
    QVariantList out;
    for (const auto& feature : session_.ListFeatures()) {
        QVariantList parameters;
        for (const auto& [name, stored] : feature.parameters) {
            if (IsChoice(name)) {
                continue;
            }
            // Thickness is stored with a sign that says to which side the walls grow.
            const double value = name == param::kAngleRadians ? stored * 180.0 / std::numbers::pi
                                 : name == param::kThickness  ? std::abs(stored)
                                                              : stored;
            const bool isAngle = name.starts_with("angle") || name.ends_with("AngleDeg");
            const bool isCount = name.starts_with("count") || name == param::kKFactor;
            parameters << QVariantMap{{QStringLiteral("name"), QString::fromStdString(name)},
                                      {QStringLiteral("label"), ReadableName(name)},
                                      {QStringLiteral("unit"), isAngle ? tr("deg") : isCount ? QString() : tr("mm")},
                                      {QStringLiteral("value"), value}};
        }
        // Direct modeling steps are only named after their ID.
        const bool named = !feature.name.empty() && feature.name != feature.id;
        out << QVariantMap{{QStringLiteral("id"), QString::fromStdString(feature.id)},
                           {QStringLiteral("name"), named ? QString::fromStdString(feature.name) : NameOf(feature.type)},
                           {QStringLiteral("icon"), IconFor(feature)},
                           {QStringLiteral("isSketch"), feature.type == FeatureType::Sketch},
                           {QStringLiteral("parameters"), parameters}};
    }
    return out;
}

bool TabletBridge::CanUndo() const {
    return SketchOpen() || edit_.Value() != 0.0 || session_.CanUndo();
}

bool TabletBridge::CanRedo() const {
    return SketchOpen() || (edit_.Value() == 0.0 && session_.CanRedo());
}

QString TabletBridge::DisplayModeName() const {
    for (const auto& [name, mode] : kDisplayModes) {
        if (mode == displayMode_) {
            return QLatin1String(name);
        }
    }
    return {};
}

bool TabletBridge::SketchOpen() const {
    return host_ && host_->SketchState().open;
}

QVariantMap TabletBridge::Sketch() const {
    const auto state = host_ ? host_->SketchState() : shell::HostSketchState{};
    return {{QStringLiteral("open"), state.open},
            {QStringLiteral("tool"), QString::fromStdString(state.tool)},
            {QStringLiteral("construction"), state.construction},
            {QStringLiteral("hasSelection"), state.hasSelection},
            {QStringLiteral("status"), QString::fromStdString(state.constraintStatus)}};
}

void TabletBridge::PaintSketch(QPainter& painter, int width, int height) {
    if (host_ && shown_) {
        host_->PaintSketch(painter, width, height);
    }
}

// --- Selection ---

void TabletBridge::Select(const viewport::SelectionInfo& sel) {
    selection_ = sel;
    sketchId_.clear();
    StartDefaultEdit();
    emit SelectionUpdated();
}

void TabletBridge::UpdateSelection(const viewport::SelectionInfo& sel) {
    if (syncing_ || !shown_ || sel == selection_) {
        return;
    }
    CommitEdit();
    Select(sel);
}

void TabletBridge::Picked(const viewport::SelectionInfo& sel) {
    viewport::SelectionInfo wanted = sel;
    if (pickBody_ && sel.kind != SelectionKind::None) {
        wanted = {};
        wanted.kind = SelectionKind::Body;
        wanted.bodyId = sel.bodyId;
    }
    pickBody_ = false;
    if (viewport_) {
        viewport_->SetSelection(wanted); // Tells the desktop as well
    }
    if (wanted != selection_ || !sketchId_.empty()) {
        Select(wanted);
    }
}

void TabletBridge::ClearSelection() {
    pendingValue_.reset();
    edit_.Finish();
    selection_ = {};
    sketchId_.clear();
    if (viewport_) {
        viewport_->ClearSelection();
    }
    emit EditUpdated();
    emit HandleUpdated();
    emit SelectionUpdated();
}

void TabletBridge::SelectSketch(const std::string& id) {
    CommitEdit();
    ClearSelection();
    sketchId_ = id;
    StartDefaultEdit();
    emit SelectionUpdated();
}

void TabletBridge::selectItem(const QString& id) {
    const std::string wanted = id.toStdString();
    CommitEdit();
    if (session_.GetBodyShape(wanted)) {
        viewport::SelectionInfo body;
        body.kind = SelectionKind::Body;
        body.bodyId = wanted;
        Picked(body);
    } else if (session_.GetFeature(wanted)) {
        SelectSketch(wanted);
    }
}

// --- Values ---

void TabletBridge::StartDefaultEdit() {
    EditKind kind = EditKind::None;
    if (!sketchId_.empty()) {
        kind = EditKind::ExtrudeSketch;
    } else if (selection_.kind == SelectionKind::Edge) {
        kind = EditKind::Fillet;
    } else if (selection_.kind == SelectionKind::Face) {
        for (const auto& face : session_.ListFaces(selection_.bodyId)) {
            if (face.id == selection_.subId && (face.info.surfaceType == kernel::FaceSurfaceType::Plane ||
                                                face.info.surfaceType == kernel::FaceSurfaceType::Cylinder)) {
                kind = EditKind::OffsetFace;
            }
        }
    }
    StartEdit(kind);
}

void TabletBridge::StartEdit(EditKind kind) {
    if (kind == EditKind::None) {
        edit_.Finish();
    } else if (const auto error = edit_.Start(kind, {selection_.bodyId, selection_.subId, sketchId_});
               !error.empty()) {
        ShowToast(QString::fromStdString(error));
    }
    emit EditUpdated();
    emit HandleUpdated();
}

QString TabletBridge::EditText() const {
    return tr("%1 mm").arg(QLocale().toString(edit_.Value(), 'f', QLocale::FloatingPointShortest));
}

viewport::ScreenPoint TabletBridge::ScreenPerMm() const {
    const auto& [base, direction] = edit_.Handle();
    const double mmPerPixel = viewport::ModelPerPixel(camera_, viewSize_.height(), base);
    if (mmPerPixel <= 0.0) {
        return {};
    }
    const double reach = 10.0 * mmPerPixel;
    const kernel::Vec3 tip{base.x + reach * direction.x, base.y + reach * direction.y, base.z + reach * direction.z};
    const auto from = viewport::ProjectToScreen(camera_, viewSize_.width(), viewSize_.height(), base);
    const auto to = viewport::ProjectToScreen(camera_, viewSize_.width(), viewSize_.height(), tip);
    if (from && to) {
        const viewport::ScreenPoint perMm{(to->x - from->x) / reach, (to->y - from->y) / reach};
        // Along the line of sight the arrow would have no length, so it points up instead.
        constexpr double kShortest = 0.15;
        if (std::hypot(perMm.x, perMm.y) * mmPerPixel > kShortest) {
            return perMm;
        }
    }
    return {0.0, -1.0 / mmPerPixel};
}

QVariantMap TabletBridge::Handle() const {
    QVariantMap out{{QStringLiteral("visible"), false}, {QStringLiteral("x"), 0.0},
                    {QStringLiteral("y"), 0.0}, {QStringLiteral("angle"), 0.0}};
    if (!edit_.Active() || viewSize_.isEmpty()) {
        return out;
    }
    const auto& [base, direction] = edit_.Handle();
    const double value = edit_.Value();
    const kernel::Vec3 at{base.x + value * direction.x, base.y + value * direction.y, base.z + value * direction.z};
    const auto place = viewport::ProjectToScreen(camera_, viewSize_.width(), viewSize_.height(), at);
    if (!place) {
        return out;
    }
    const auto perMm = ScreenPerMm();
    out[QStringLiteral("visible")] = true;
    out[QStringLiteral("x")] = place->x;
    out[QStringLiteral("y")] = place->y;
    out[QStringLiteral("angle")] = std::atan2(perMm.y, perMm.x) * 180.0 / std::numbers::pi;
    return out;
}

void TabletBridge::handlePress(double x, double y) {
    pressAt_ = {x, y};
    pressScale_ = ScreenPerMm();
    pressValue_ = edit_.Value();
}

void TabletBridge::handleMove(double x, double y) {
    const double lengthSquared = pressScale_.x * pressScale_.x + pressScale_.y * pressScale_.y;
    if (!edit_.Active() || lengthSquared <= 0.0) {
        return;
    }
    const double moved = ((x - pressAt_.x) * pressScale_.x + (y - pressAt_.y) * pressScale_.y) / lengthSquared;
    pendingValue_ = RoundToStep(pressValue_ + moved, 1.0 / std::sqrt(lengthSquared));
    if (!previewTimer_->isActive()) {
        previewTimer_->start(0);
    }
}

void TabletBridge::setEditValue(double value) {
    if (!edit_.Active()) {
        ShowToast(tr("Tap a face or edge first."));
        return;
    }
    if (value < 0.0 && !edit_.AllowsNegative()) {
        ShowToast(tr("This value cannot be negative."));
        return;
    }
    pendingValue_ = value;
    ShowPendingValue();
}

bool TabletBridge::ShowPendingValue() {
    if (!pendingValue_ || !edit_.Active()) {
        pendingValue_.reset();
        return true;
    }
    const double value = *pendingValue_;
    const double before = edit_.Value();
    pendingValue_.reset();
    const auto error = edit_.SetValue(value);
    if (edit_.Value() != before) {
        SyncViews();
    }
    emit EditUpdated();
    emit HandleUpdated();
    emit DocumentUpdated();
    if (const QString reason = QString::fromStdString(error); !reason.isEmpty()) {
        ShowToast(reason);
        return false;
    }
    return true;
}

void TabletBridge::SyncViews() {
    syncing_ = true;
    if (viewport_) {
        viewport_->SyncDocument(session_);
    }
#if defined(SPARK3D_HAS_QUICK_VTK)
    if (quick_) {
        quick_->SyncDocument(session_);
    }
#endif
    syncing_ = false;
}

void TabletBridge::CommitEdit() {
    ShowPendingValue();
    if (!edit_.Finish()) {
        emit EditUpdated();
        emit HandleUpdated();
        return;
    }
    // The edge or sketch may be used up now, and the viewport knows.
    selection_ = viewport_ ? viewport_->CurrentSelection() : viewport::SelectionInfo{};
    sketchId_.clear();
    emit EditUpdated();
    emit HandleUpdated();
    emit SelectionUpdated();
    emit DocumentMutated();
    UpdateDocument();
}

void TabletBridge::finishEdit() {
    CommitEdit();
    ClearSelection();
}

void TabletBridge::cancelEdit() {
    pendingValue_.reset();
    const bool shown = edit_.Value() != 0.0;
    edit_.Cancel();
    if (shown) {
        SyncViews();
    }
    ClearSelection();
    emit DocumentUpdated();
}

// --- Gestures ---

void TabletBridge::setViewSize(double width, double height) {
    viewSize_ = {width, height};
    emit HandleUpdated();
}

void TabletBridge::tap(double x, double y) {
    if (SketchOpen()) {
        host_->TouchSketch(shell::SketchTouch::Tap, x, y);
        return;
    }
    CommitEdit();
    pickBody_ = false;
#if defined(SPARK3D_HAS_QUICK_VTK)
    if (quick_) {
        quick_->PickAt(x, y); // Answers through Picked
        return;
    }
#endif
    if (viewport_) {
        Picked(viewport_->PickAtPixel(static_cast<int>(std::lround(x)), static_cast<int>(std::lround(y))));
    }
}

void TabletBridge::doubleTap(double x, double y) {
    if (SketchOpen()) {
        host_->TouchSketch(shell::SketchTouch::DoubleTap, x, y);
        return;
    }
    CommitEdit();
    pickBody_ = true;
#if defined(SPARK3D_HAS_QUICK_VTK)
    if (quick_) {
        quick_->PickAt(x, y);
        return;
    }
#endif
    if (viewport_) {
        Picked(viewport_->PickAtPixel(static_cast<int>(std::lround(x)), static_cast<int>(std::lround(y))));
    }
}

void TabletBridge::orbit(double dx, double dy) {
    constexpr double kDegreesPerPixel = 0.35;
    if (!SketchOpen()) {
        OnView([=](auto& view) { view.OrbitBy(-dx * kDegreesPerPixel, dy * kDegreesPerPixel); });
    }
}

void TabletBridge::pan(double dx, double dy) {
    if (SketchOpen()) {
        host_->PanSketch(dx, dy);
        emit SketchUpdated();
    } else {
        OnView([=](auto& view) { view.PanByPixels(dx, dy); });
    }
}

void TabletBridge::zoom(double x, double y, double factor) {
    if (factor <= 0.0) {
        return;
    }
    if (SketchOpen()) {
        host_->ZoomSketch(x, y, factor);
        emit SketchUpdated();
    } else {
        OnView([=](auto& view) { view.ZoomAt(x, y, factor); });
    }
}

void TabletBridge::drawStart(double x, double y) {
    if (SketchOpen()) {
        host_->TouchSketch(shell::SketchTouch::DragStart, x, y);
    }
}

void TabletBridge::drawMove(double x, double y) {
    if (SketchOpen()) {
        host_->TouchSketch(shell::SketchTouch::DragMove, x, y);
        emit SketchUpdated();
    }
}

void TabletBridge::drawEnd(double x, double y) {
    if (SketchOpen()) {
        host_->TouchSketch(shell::SketchTouch::DragEnd, x, y);
    }
}

void TabletBridge::drawCancel(double x, double y) {
    if (SketchOpen()) {
        host_->TouchSketch(shell::SketchTouch::DragCancel, x, y);
    }
}

// --- Commands ---

void TabletBridge::Changed(const document::CommandResult& result, const QString& success) {
    ShowToast(result.ok ? success : QString::fromStdString(result.error));
    if (result.ok) {
        emit DocumentMutated();
        UpdateDocument();
    }
}

void TabletBridge::RunOnHost(const std::string& command) {
    if (!host_) {
        ShowToast(tr("This command is not available."));
        return;
    }
    // The command may open a dialog, which must not run inside the tap that asked for it.
    QTimer::singleShot(0, this, [this, command]() {
        if (host_ && !host_->RunCommand(command)) {
            ShowToast(tr("This command is not available now."));
        }
    });
}

void TabletBridge::run(const QString& command) {
    if (command == QLatin1String("help.manual")) {
        openManual();
        return;
    }
    if (command == QLatin1String("help.about")) {
        help::OpenAbout();
        return;
    }
    for (const auto& action : kEditActions) {
        if (command == QLatin1String(action.id)) {
            CommitEdit();
            StartEdit(action.kind);
            return;
        }
    }
    const std::string sketch = sketchId_;
    CommitEdit();
    if (command.startsWith(QLatin1String("add:"))) {
        AddPrimitive(command.mid(4));
    } else if (command.startsWith(QLatin1String("sketch:"))) {
        if (host_) {
            ClearSelection();
            host_->StartSketch(command.mid(7).toInt());
        }
    } else if (command == QLatin1String("tablet.delete_face")) {
        DeleteFace();
    } else if (command == QLatin1String("tablet.look_at")) {
        LookAtFace();
    } else if (command == QLatin1String("tablet.isolate")) {
        isolate(QString::fromStdString(selection_.bodyId));
    } else if (command == QLatin1String("tablet.hide")) {
        const auto body = QString::fromStdString(selection_.bodyId);
        ClearSelection();
        toggleVisible(body);
    } else if (command == QLatin1String("tablet.edit_sketch")) {
        if (host_) {
            ClearSelection();
            host_->EditSketch(sketch);
        }
    } else {
        RunOnHost(command.toStdString());
    }
}

void TabletBridge::showHelp(const QString& id, const QRectF& icon, bool held) {
    const auto* topic = help::Manual::Instance().Find(id);
    if (!topic || topic->summary.isEmpty()) {
        return;
    }
    helpTimer_->stop();
    helpHovers_ = 1;
    help_ = {{QStringLiteral("id"), topic->ids.first()},
             {QStringLiteral("title"), topic->title},
             {QStringLiteral("text"), help::ToHtml(topic->summary)},
             {QStringLiteral("held"), held},
             {QStringLiteral("x"), icon.x()},
             {QStringLiteral("y"), icon.y()},
             {QStringLiteral("width"), icon.width()},
             {QStringLiteral("height"), icon.height()}};
    emit HelpUpdated();
}

void TabletBridge::hoverHelp(const QString& id, bool over) {
    const auto* topic = help::Manual::Instance().Find(id);
    if (!topic || help_.value(QStringLiteral("held")).toBool() ||
        help_.value(QStringLiteral("id")).toString() != topic->ids.first()) {
        return;
    }
    helpHovers_ += over ? 1 : -1; // The mouse may enter the next part before it leaves the last one.
    if (helpHovers_ > 0) {
        helpTimer_->stop();
    } else {
        helpTimer_->start();
    }
}

void TabletBridge::hideHelp() {
    helpTimer_->stop();
    if (!help_.isEmpty()) {
        help_.clear();
        emit HelpUpdated();
    }
}

void TabletBridge::openManual() {
    const QString topic = help_.value(QStringLiteral("id")).toString();
    hideHelp();
    help::OpenManual(topic);
}

QString TabletBridge::IconFor(const document::FeatureNode& feature) {
    return QLatin1String(IconOf(feature));
}

QVariantList TabletBridge::menu(const QString& name) const {
    return MenuGroups(name, host_ ? host_->Commands() : std::vector<shell::HostCommand>{});
}

QVariantList TabletBridge::search(const QString& text) const {
    QVariantList out;
    for (const auto& entry : AllMenuEntries(host_ ? host_->Commands() : std::vector<shell::HostCommand>{})) {
        const auto command = entry.toMap();
        if (command.value(QStringLiteral("label")).toString().contains(text, Qt::CaseInsensitive) ||
            command.value(QStringLiteral("group")).toString().contains(text, Qt::CaseInsensitive)) {
            out << entry;
        }
    }
    return out;
}

void TabletBridge::Travel(bool redo) {
    if (SketchOpen()) {
        host_->RunCommand(redo ? "edit.redo" : "edit.undo");
        emit SketchUpdated();
        return;
    }
    if (edit_.Value() != 0.0) {
        if (!redo) {
            cancelEdit();
        }
        return;
    }
    Changed(redo ? session_.Redo() : session_.Undo(), redo ? tr("Redo") : tr("Undo"));
}

void TabletBridge::undo() {
    Travel(false);
}

void TabletBridge::redo() {
    Travel(true);
}

void TabletBridge::finishSketch() {
    if (!SketchOpen() || !host_->RunCommand("sketch.finish") || SketchOpen()) {
        return;
    }
    // Go on with the new sketch: its arrow makes a solid from it.
    const std::string id = host_->LastSketchId();
    const auto features = session_.ListFeatures();
    const bool used = std::any_of(features.begin(), features.end(),
                                  [&](const auto& f) { return f.referenceFeatureId == id; });
    if (!used && session_.GetFeature(id)) {
        SelectSketch(id);
    }
}

void TabletBridge::DeleteFace() {
    if (selection_.kind == SelectionKind::Face) {
        Changed(session_.DeleteFacesAndHeal(selection_.bodyId, {selection_.subId}), tr("Deleted the face."));
    }
}

void TabletBridge::LookAtFace() {
    const auto plane = session_.GetFacePlane(selection_.bodyId, selection_.subId);
    const auto box = session_.GetBodyBoundingBox(selection_.bodyId);
    if (!plane || !box) {
        return;
    }
    constexpr double kRoomAround = 1.6;
    const double height = kRoomAround * std::max({box.value.SizeX(), box.value.SizeY(), box.value.SizeZ()});
    OnView([camera = viewport::LookAt(camera_, plane.value, height)](auto& view) { view.RestoreCameraState(camera); });
    UpdateCamera(viewport::LookAt(camera_, plane.value, height));
}

void TabletBridge::AddPrimitive(const QString& kind) {
    constexpr double kSizeMm = 40.0;
    constexpr double kGapMm = 20.0;
    namespace param = document::param;

    // Start right of everything that exists, so the new body does not overlap another one.
    double left = 0.0;
    const auto bodies = session_.ListBodies();
    for (std::size_t i = 0; i < bodies.size(); ++i) {
        const double right = bodies[i].bounds.max.x + kGapMm;
        left = i == 0 ? right : std::max(left, right);
    }

    document::FeatureNode feature;
    if (kind == QLatin1String("box")) {
        feature.type = FeatureType::Box;
        feature.name = "Box";
        feature.origin = {left, 0.0, 0.0};
        feature.parameters = {{param::kDx, kSizeMm}, {param::kDy, kSizeMm}, {param::kDz, kSizeMm}};
    } else if (kind == QLatin1String("cylinder")) {
        feature.type = FeatureType::Cylinder;
        feature.name = "Cylinder";
        feature.origin = {left + kSizeMm / 2.0, kSizeMm / 2.0, 0.0};
        feature.parameters = {{param::kRadius, kSizeMm / 2.0}, {param::kHeight, kSizeMm}};
    } else if (kind == QLatin1String("sphere")) {
        feature.type = FeatureType::Sphere;
        feature.name = "Sphere";
        feature.origin = {left + kSizeMm / 2.0, kSizeMm / 2.0, kSizeMm / 2.0};
        feature.parameters = {{param::kRadius, kSizeMm / 2.0}};
    } else {
        ShowToast(tr("Unknown shape: %1").arg(kind));
        return;
    }
    const auto result = session_.AddFeature(feature);
    Changed(result, tr("%1 added").arg(QString::fromStdString(feature.name)));
    if (result.ok) {
        fitAll();
    }
}

void TabletBridge::setFeatureParameter(const QString& featureId, const QString& name, double value) {
    CommitEdit();
    const std::string feature = featureId.toStdString();
    const std::string parameter = name.toStdString();
    if (parameter == document::param::kAngleRadians) {
        value *= std::numbers::pi / 180.0;
    } else if (parameter == document::param::kThickness) {
        value = std::copysign(value, session_.GetParameter(feature, parameter).value_or(1.0));
    }
    Changed(session_.SetParameter(feature, parameter, value), tr("Changed %1.").arg(ReadableName(parameter).toLower()));
}

// --- View ---

void TabletBridge::fitAll() {
    if (SketchOpen()) {
        host_->RunCommand("view.fit_all");
        emit SketchUpdated();
    } else {
        OnView([](auto& view) { view.FitAll(); });
    }
}

void TabletBridge::setView(const QString& name) {
    for (const auto& [known, standard] : kViews) {
        if (name == QLatin1String(known)) {
            OnView([standard](auto& view) { view.SetStandardView(standard); });
        }
    }
}

void TabletBridge::setDisplayMode(const QString& name) {
    for (const auto& [known, mode] : kDisplayModes) {
        if (name == QLatin1String(known)) {
            displayMode_ = mode;
            OnEveryView([mode](auto& view) { view.SetDisplayMode(mode); });
            emit AppearanceUpdated();
        }
    }
}

QVariantList TabletBridge::appearances() const {
    QVariantList out;
    for (const auto& preset : viewport::GetMaterialPresets()) {
        const auto& [r, g, b] = preset.baseColorRgb;
        out << QVariantMap{{QStringLiteral("id"), QString::fromStdString(preset.id)},
                           {QStringLiteral("label"), QString::fromStdString(preset.displayName)},
                           {QStringLiteral("color"), QColor::fromRgbF(static_cast<float>(r), static_cast<float>(g),
                                                                      static_cast<float>(b))}};
    }
    return out;
}

void TabletBridge::applyAppearance(const QString& presetId) {
    const std::string id = presetId.toStdString();
    OnEveryView([&id](auto& view) { view.ApplyAppearancePreset(id); });
    if (host_) {
        host_->SetAppearance(id); // Saves it with the document
        quickAppearance_ = id;
    }
    const auto* preset = viewport::FindMaterialPreset(id);
    ShowToast(tr("Material: %1").arg(preset ? QString::fromStdString(preset->displayName) : tr("Plain")));
}

void TabletBridge::applyLighting(const QString& presetId) {
    viewport::LightingPreset preset{};
    if (presetId == QLatin1String("studio")) {
        preset = viewport::LightingPreset::StudioNeutral;
    } else if (presetId == QLatin1String("warm")) {
        preset = viewport::LightingPreset::WarmShowroom;
    } else if (presetId == QLatin1String("lab")) {
        preset = viewport::LightingPreset::HighContrastLab;
    } else {
        ShowToast(tr("Unknown lighting: %1").arg(presetId));
        return;
    }
    OnEveryView([preset](auto& view) { view.SetLighting(preset); });
    ShowToast(tr("Lighting: %1").arg(presetId));
}

void TabletBridge::ApplyHidden() {
    const std::vector<std::string> hidden(hidden_.begin(), hidden_.end());
#if defined(SPARK3D_HAS_QUICK_VTK)
    if (quick_) {
        quick_->SetHiddenBodies(hidden);
        emit DocumentUpdated();
        return;
    }
#endif
    if (viewport_) {
        // The desktop has no way to bring a hidden body back, so it shows them all.
        viewport_->SetHiddenBodies(shown_ ? hidden : std::vector<std::string>{});
    }
    emit DocumentUpdated();
}

void TabletBridge::toggleVisible(const QString& bodyId) {
    const std::string id = bodyId.toStdString();
    if (hidden_.erase(id) == 0) {
        hidden_.insert(id);
        if (selection_.bodyId == id) {
            finishEdit();
        }
    }
    ApplyHidden();
}

void TabletBridge::isolate(const QString& bodyId) {
    hidden_.clear();
    for (const auto& body : session_.ListBodies()) {
        if (body.id != bodyId.toStdString()) {
            hidden_.insert(body.id);
        }
    }
    ApplyHidden();
    fitAll();
}

void TabletBridge::showAll() {
    hidden_.clear();
    ApplyHidden();
}

} // namespace spark3d::ui::tablet
