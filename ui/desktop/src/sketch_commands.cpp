#include "app_options.hpp"
#include "parameter_dialog.hpp"
#include "ribbon_builder.hpp"
#include "settings.hpp"
#include "sketch_canvas.hpp"
#include "sketch_diagnostics.hpp"
#include "text_outlines.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/hole_place.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/sketch/sketch_steps.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/ui/desktop/marking_menu_widget.hpp"
#include "spark3d/ui/desktop/view_cube_widget.hpp"

#include <QCheckBox>
#include <QTimer>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFontDatabase>
#include <QFontInfo>
#include <QLabel>
#include <QLineEdit>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

using document::SketchConstraintKind;
using sketch::EditError;
using sketch::SketchSelection;
using Tool = SketchCanvas::Tool;

const std::map<std::string, Tool>& DrawingTools() {
    static const std::map<std::string, Tool> kTools{
        {"sketch.select", Tool::Select}, {"sketch.line", Tool::Line},       {"sketch.circle", Tool::Circle},
        {"sketch.arc", Tool::Arc},       {"sketch.rect", Tool::Rect},       {"sketch.spline", Tool::Spline},
        {"sketch.project", Tool::Project}, {"sketch.trim", Tool::Trim},     {"sketch.extend", Tool::Extend},
        {"sketch.split", Tool::Split},   {"sketch.arc3", Tool::ArcThrough}, {"sketch.slot", Tool::Slot},
        {"sketch.ellipse", Tool::Ellipse}, {"sketch.point", Tool::Point},   {"sketch.text", Tool::Text},
        {"sketch.polygon", Tool::Polygon}, {"sketch.fillet", Tool::Fillet}, {"sketch.chamfer", Tool::Chamfer},
        {"sketch.circle_two_point", Tool::CircleTwoPoint},
        {"sketch.circle_three_point", Tool::CircleThreePoint},
        {"sketch.circle_tangent", Tool::CircleTangent},
        {"sketch.arc_tangent", Tool::ArcTangent},
        {"sketch.rect_three_point", Tool::RectThreePoint},
        {"sketch.rect_center", Tool::RectCenter},
        {"sketch.rect_center_three_point", Tool::RectThreePointCenter},
        {"sketch.slot_overall", Tool::SlotOverall},
        {"sketch.slot_center", Tool::SlotCenterPoint},
        {"sketch.slot_arc_three_point", Tool::SlotThreePointArc},
        {"sketch.slot_arc_center", Tool::SlotCenterArc},
        {"sketch.dimension", Tool::Dimension},
        {"sketch.spline_control", Tool::ControlSpline},
    };
    return kTools;
}

struct ConstraintTool {
    std::optional<SketchConstraintKind> kind; // Nothing for lines on one line, which several constraints keep there
    std::size_t needs;                        // The fewest things to pick
    const char* request;
};

const std::map<std::string, ConstraintTool>& ConstraintTools() {
    using Kind = SketchConstraintKind;
    static const std::map<std::string, ConstraintTool> kTools{
        {"sketch.coincident", {Kind::Coincident, 2, QT_TRANSLATE_NOOP("DesktopWorkspace", "Click two points, or a point and a curve.")}},
        {"sketch.collinear", {std::nullopt, 2, QT_TRANSLATE_NOOP("DesktopWorkspace", "Click two lines.")}},
        {"sketch.concentric", {Kind::Concentric, 2, QT_TRANSLATE_NOOP("DesktopWorkspace", "Click two circles or arcs.")}},
        {"sketch.fix", {Kind::Fixed, 1, QT_TRANSLATE_NOOP("DesktopWorkspace", "Click what has to stay where it is.")}},
        {"sketch.parallel", {Kind::Parallel, 2, QT_TRANSLATE_NOOP("DesktopWorkspace", "Click two lines.")}},
        {"sketch.perp", {Kind::Perpendicular, 2, QT_TRANSLATE_NOOP("DesktopWorkspace", "Click two lines.")}},
        {"sketch.horiz", {Kind::Horizontal, 1, QT_TRANSLATE_NOOP("DesktopWorkspace", "Click a line, or two points.")}},
        {"sketch.vert", {Kind::Vertical, 1, QT_TRANSLATE_NOOP("DesktopWorkspace", "Click a line, or two points.")}},
        {"sketch.tangent", {Kind::Tangent, 2, QT_TRANSLATE_NOOP("DesktopWorkspace", "Click a circle or an arc, and what it touches.")}},
        {"sketch.symmetric", {Kind::Symmetric, 3, QT_TRANSLATE_NOOP("DesktopWorkspace", "Click two points, lines or circles, then the line between them.")}},
        {"sketch.equal", {Kind::Equal, 2, QT_TRANSLATE_NOOP("DesktopWorkspace", "Click two lines, or two circles or arcs.")}},
        {"sketch.midpoint", {Kind::Midpoint, 2, QT_TRANSLATE_NOOP("DesktopWorkspace", "Click a point, then a line.")}},
    };
    return kTools;
}

/// The middle of what is selected, so that turning and scaling keep it in place.
kernel::Vec2 CenterOf(const document::SketchData& sketch, const SketchSelection& selection) {
    double low[2] = {1.0e300, 1.0e300};
    double high[2] = {-1.0e300, -1.0e300};
    const auto include = [&](const kernel::Vec2& p) {
        low[0] = std::min(low[0], p.u);
        low[1] = std::min(low[1], p.v);
        high[0] = std::max(high[0], p.u);
        high[1] = std::max(high[1], p.v);
    };
    for (const int id : selection.points) {
        include(document::FindPoint(sketch, id)->at);
    }
    for (const int id : selection.curves) {
        for (const auto& p : kernel::SampleCurve(document::GeometryOf(sketch, *document::FindCurve(sketch, id)))) {
            include(p);
        }
    }
    return {0.5 * (low[0] + high[0]), 0.5 * (low[1] + high[1])};
}

constexpr double kReach = 100000.0;

/// The switches of the Snaps panel, with the names of their settings
struct SnapSwitch {
    bool SketchSnaps::*on;
    const char* name;
    const char* text;
};
constexpr SnapSwitch kSnapSwitches[]{
    {&SketchSnaps::on, "on", QT_TRANSLATE_NOOP("DesktopWorkspace", "Snap while drawing")},
    {&SketchSnaps::ends, "ends", QT_TRANSLATE_NOOP("DesktopWorkspace", "Corners, ends and points")},
    {&SketchSnaps::middles, "middles", QT_TRANSLATE_NOOP("DesktopWorkspace", "Midpoints of lines")},
    {&SketchSnaps::centers, "centers", QT_TRANSLATE_NOOP("DesktopWorkspace", "Centers of circles and arcs")},
    {&SketchSnaps::quadrants, "quadrants", QT_TRANSLATE_NOOP("DesktopWorkspace", "Quadrants of circles and arcs")},
    {&SketchSnaps::crossings, "crossings", QT_TRANSLATE_NOOP("DesktopWorkspace", "Intersections")},
    {&SketchSnaps::curves, "curves", QT_TRANSLATE_NOOP("DesktopWorkspace", "Anywhere on a curve")},
    {&SketchSnaps::model, "model", QT_TRANSLATE_NOOP("DesktopWorkspace", "Also on edges of the model")},
};

SketchSnaps SavedSnaps() {
    SketchSnaps snaps;
    const auto settings = Settings();
    for (const auto& each : kSnapSwitches) {
        snaps.*each.on = settings.value(QStringLiteral("sketch/snaps/") + QLatin1String(each.name), snaps.*each.on).toBool();
    }
    return snaps;
}

} // namespace

bool DesktopWorkspace::SketchHasChanges() const {
    return inSketch_ && sketchCanvas_->Editor().CanUndo();
}

std::optional<double> DesktopWorkspace::AngleOfSelectedFace() const {
    const auto faces = session_.ListFaces(selection_.bodyId);
    const auto face = std::find_if(faces.begin(), faces.end(), [&](const auto& each) { return each.id == selection_.subId; });
    const auto shape = session_.GetBodyShape(selection_.bodyId);
    if (!shape || face == faces.end() || !document::PlaneOnRoundFace(shape.value, face->currentIndex, 0.0)) {
        return std::nullopt;
    }
    const auto at = viewport_ ? viewport_->ClickedPoint() : std::nullopt;
    const auto angle = at ? document::AngleOnRoundFace(shape.value, face->currentIndex, *at) : kernel::Result<double>::Success(0.0);
    return std::round(angle.value); // A click is not more exact than this.
}

void DesktopWorkspace::OnStartFaceSketch() {
    if (inSketch_) {
        return;
    }
    const bool onTablet = viewport_ && viewport_->parentWidget() != viewportHost_;
    document::FeatureNode place;
    const auto angle = selection_.kind == viewport::SelectionKind::Face ? AngleOfSelectedFace() : std::nullopt;
    if (selection_.kind == viewport::SelectionKind::Face &&
        (onTablet || angle || session_.GetFacePlane(selection_.bodyId, selection_.subId))) {
        place = OnSelectedFace(document::FeatureType::Sketch, "Sketch");
        if (angle) {
            place.parameters[document::param::kAngleDeg] = *angle;
        }
    } else if (SelectedPlane()) {
        place = NewFeature(document::FeatureType::Sketch, "Sketch");
        document::PlaceOnDatum(place, session_, selectedDatum_);
    } else if (!onTablet) {
        if (selection_.kind == viewport::SelectionKind::Face) {
            Refuse(tr("This face is not flat. Click a flat face, the outside of a round one, or a plane."));
            if (viewport_) {
                viewport_->ClearSelection();
            } else {
                OnSelectionChanged({});
            }
            ChoosePlane(true);
        } else {
            ChoosePlane(!choosingPlane_);
        }
        return;
    } else {
        ParameterDialog dlg(tr("Start 2D Sketch"), this);
        auto* base = dlg.AddChoice(QStringLiteral("base"), tr("Sketch on:"),
                                   {tr("YZ Plane"), tr("XZ Plane"), tr("XY Plane")});
        AddReferences(base, document::FeatureType::WorkPlane);
        base->setCurrentIndex(2);
        base->setToolTip(tr("To sketch on a body, cancel and select a flat face first."));
        if (!dlg.Run()) {
            return;
        }
        place = NewFeature(document::FeatureType::Sketch, "Sketch");
        if (base->currentIndex() < 3) {
            place.parameters[document::param::kPlane] = base->currentIndex();
        } else {
            place.referenceFeatureId = base->currentData().toString().toStdString();
        }
    }
    ChoosePlane(false);
    PlaceSketch(place);
}

void DesktopWorkspace::PlaceSketch(document::FeatureNode place) {
    const auto plane = session_.PlaneForSketch(place);
    if (!plane) {
        Refuse(QString::fromStdString(plane.error));
        return;
    }
    if (const auto moved = session_.GetFeature(std::exchange(redefineSketch_, {}))) {
        auto changed = place;
        changed.id = moved->id;
        changed.name = moved->name;
        changed.sketch = moved->sketch;
        ChangeFeature(changed, tr("Moved %1 to the plane.").arg(QString::fromStdString(moved->name)));
        return;
    }
    place.plane = plane.value;
    OpenSketch(place, {});
}

void DesktopWorkspace::EditSketch(const std::string& featureId) {
    const auto feature = session_.GetFeature(featureId);
    if (inSketch_ || !feature || !feature->sketch) {
        return;
    }
    ForgetStart();
    OpenSketch(*feature, *feature->sketch);
}

void DesktopWorkspace::OpenSketch(const document::FeatureNode& place, document::SketchData contents) {
    ChoosePlane(false);
    if (!sketchCanvas_) {
        sketchCanvas_ = new SketchCanvas(viewportHost_);
        sketchCanvas_->hide();
        sketchCanvas_->installEventFilter(this);
        sketchCanvas_->SetProjector([this](const viewport::CameraState& camera) { return InProjection(camera); });
        sketchCanvas_->SetConstraintsShown(Options().showConstraints);
        sketchCanvas_->SetFirstSizeScales(Options().scaleFirstSize);
        sketchCanvas_->SetRelationsKept(Settings().value(QStringLiteral("sketch/keepRelations"), false).toBool());
        PlaceSketchCanvas();
        connect(sketchCanvas_, &SketchCanvas::Changed, this, [this]() {
            ClearError();
            UpdateSketchDofStatus();
            UpdateDocumentTitle();
        });
        auto* diagnostics = new SketchDiagnosticsController(sketchCanvas_, statusBar());
        connect(diagnostics, &SketchDiagnosticsController::Message, this, &DesktopWorkspace::StatusMessage);
        connect(diagnostics, &SketchDiagnosticsController::Failed, this, &DesktopWorkspace::Refuse);
        connect(this, &DesktopWorkspace::SketchStateChanged, diagnostics, [this, diagnostics]() {
            if (!inSketch_) {
                diagnostics->Clear();
            }
        });
        sketchCanvas_->SetEvaluator(FormulaEvaluator());
        sketchCanvas_->SetSnaps(SavedSnaps());
        sketchCanvas_->SetFaceFinder([this](const QPointF& at) { return EdgesOfFaceAt(at); });
        connect(sketchCanvas_, &SketchCanvas::Picked, this, &DesktopWorkspace::OnSketchPicked);
        connect(sketchCanvas_, &SketchCanvas::ShapePlaced, this, [this]() {
            if (firstShape_ != FirstShape::None) {
                QTimer::singleShot(0, this, &DesktopWorkspace::FinishAndResume); // The canvas must return first.
            }
        });
        connect(sketchCanvas_, &SketchCanvas::ToolChanged, this, &DesktopWorkspace::UpdateSketchButtons);
        connect(sketchCanvas_, &SketchCanvas::Message, this, &DesktopWorkspace::StatusMessage);
        connect(sketchCanvas_, &SketchCanvas::DimensionActivated, this, &DesktopWorkspace::OnEditDimension);
        connect(sketchCanvas_, &SketchCanvas::TextPlaced, this,
                [this](const std::function<int()>& putAnchor) { OnSketchText(0, putAnchor); });
        connect(sketchCanvas_, &SketchCanvas::TextActivated, this, [this](int text) { OnSketchText(text, {}); });
        connect(sketchCanvas_, &SketchCanvas::EquationActivated, this, &DesktopWorkspace::OnSketchEquation);
        connect(sketchCanvas_, &SketchCanvas::ImageActivated, this, &DesktopWorkspace::OnSketchPicture);
        connect(sketchCanvas_, &SketchCanvas::MenuRequested, this, &DesktopWorkspace::ShowMarkingMenu);
    }
    openSketch_ = place;

    sketch::FaceSketch projection;
    projection.SetPlane(place.plane);
    auto model = projection.ProjectModel(session_);

    // Projected edges may have moved since the sketch was drawn, so bring them up to date.
    sketch::SketchEditor refreshed(std::move(contents));
    QStringList lost;
    for (const auto& curve : document::SketchData(refreshed.Data()).curves) {
        if (curve.sourceEdgeId.empty()) {
            continue;
        }
        const auto edge = std::find_if(model.begin(), model.end(), [&](const auto& e) {
            return e.bodyId == curve.sourceBodyId && e.edgeId == curve.sourceEdgeId;
        });
        if (edge == model.end() || !refreshed.Project(*edge).empty()) {
            lost << QString::fromStdString(curve.sourceEdgeId);
        }
    }
    if (surroundings_ && !hidesSurroundings_) {
        for (const auto& shape : surroundings_->shapes) {
            auto edges = projection.ProjectShape(shape);
            model.insert(model.end(), std::make_move_iterator(edges.begin()), std::make_move_iterator(edges.end()));
        }
    }
    std::vector<kernel::Vec3> corners;
    for (const auto& body : session_.ListBodies()) {
        const auto& box = body.bounds;
        for (int i = 0; i < 8; ++i) {
            corners.push_back({i & 1 ? box.max.x : box.min.x, i & 2 ? box.max.y : box.min.y, i & 4 ? box.max.z : box.min.z});
        }
    }
    sketchCanvas_->SetView(viewport_);
    sketchCanvas_->SetUnit(Unit());
    // The XZ plane of the origin, and the planes along it, face the back of the model.
    const bool fromBehind = place.targetFaceId.empty() && place.plane.normal.y > 0.99999;
    sketchCanvas_->Open(refreshed.Data(), place.plane, std::move(model), std::move(corners), fromBehind);
    UseParametersInSketch();
    if (viewport_) {
        viewport_->FinishTurn();
        viewBeforeSketch_ = viewport_->CaptureCameraState();
        viewport_->ClearSelection(); // Its highlight would cover the place to draw on.
        viewport_->SetOpenSketch(place.id);
        viewport_->SetGridPlane(place.plane);
        viewport_->SetDatumsVisible(false); // The sketch draws its own axes.
    }
    EnterSketchMode();
    if (Options().faceSketch) {
        sketchCanvas_->FaceSketch(viewOptions_.animate);
    }
    UpdateSketchDofStatus();
    sketchCanvas_->findChild<SketchDiagnosticsController*>()->Refresh(); // A parameter may have broken it.
    if (!lost.isEmpty()) {
        Refuse(tr("These projected edges no longer match the model and keep their old place: %1")
                   .arg(lost.join(QStringLiteral(", "))));
    }
    if (firstShape_ != FirstShape::None) {
        sketchCanvas_->SetTool(firstShape_ == FirstShape::Circle ? Tool::Circle : Tool::RectCenter);
    } else if (!resumeCommand_.isEmpty()) {
        emit StatusMessage(tr("Draw the profile, then click Finish Sketch. %1 goes on with it.").arg(CommandLabel(resumeCommand_)));
    }
}

bool DesktopWorkspace::OnFinishSketch() {
    if (!inSketch_) {
        return true;
    }
    const auto& editor = sketchCanvas_->Editor();
    const bool isNew = openSketch_.id.empty();
    sketch::StepLimits limits;
    if (isNew && editor.Data().points.empty()) {
        LeaveSketchView();
        ExitSketchMode();
        ForgetStart();
        emit StatusMessage(tr("Closed the empty sketch."));
        return true;
    }
    if (isNew) {
        openSketch_.sketch = std::make_shared<const document::SketchData>(editor.Data());
        if (!Commit(openSketch_, {})) {
            return false; // Keep the drawing open, so that nothing is lost.
        }
        openSketch_.id = session_.ListFeatures().back().id;
    } else if (editor.CanUndo()) {
        openSketch_.sketch = std::make_shared<const document::SketchData>(editor.Data());
        QElapsedTimer timer;
        timer.start();
        if (!ChangeFeature(openSketch_, {})) {
            return false;
        }
        limits.each = 0.001 * static_cast<double>(std::max<qint64>(timer.elapsed(), 1)); // It builds everything after the sketch.
    }
    // Undo then goes back edit by edit, as it did in the sketch.
    if (const auto steps = sketch::PutStepsInHistory(session_, openSketch_.id, editor.Steps(), limits); !steps.ok) {
        openSketch_.id = isNew ? std::string() : openSketch_.id;
        Refuse(QString::fromStdString(steps.error));
        return false; // The drawing is still open, so that nothing is lost.
    }
    const bool hasProfile = !document::ProfileOf(editor.Data()).empty();
    lastSketchId_ = openSketch_.id;
    LeaveSketchView();
    ExitSketchMode();
    if (viewport_) {
        viewport_->ClearSelection();
    }
    OnSelectionChanged({}); // Extrude and Revolve now use the sketch instead of the face below it.
    UpdateDocumentTitle();
    if (ribbon_->tabText(ribbon_->currentIndex()) == tr("Sheet Metal")) {
        emit StatusMessage(hasProfile ? tr("Finished the sketch. Use Face to make a sheet from it.")
                                      : tr("Finished the sketch. Use Contour Flange, Fold, Rip or Punch with it."));
    } else {
        emit StatusMessage(hasProfile ? tr("Finished the sketch. Use Extrude or Revolve to make a solid from it.")
                                      : tr("Finished the sketch. Use Hole or a sketch pattern to put something at its points."));
    }
    return true;
}

void DesktopWorkspace::OnCancelSketch() {
    if (inSketch_) {
        LeaveSketchView();
        ExitSketchMode();
        UpdateDocumentTitle();
        emit StatusMessage(tr("Closed the sketch without its changes."));
    }
}

void DesktopWorkspace::OnSketchEscape() {
    if (auto* panel = ParameterDialog::Current()) {
        panel->reject();
        return;
    }
    if (inSketch_ && viewport_ && viewport_->CurrentNavigationTool() != viewport::NavigationTool::None) {
        viewport_->SetNavigationTool(viewport::NavigationTool::None);
        return;
    }
    if (inSketch_) {
        sketchCanvas_->CancelTool(); // The sketch stays open, as in Inventor.
    }
}

void DesktopWorkspace::ShowSketchCanvas(bool show) {
    if (!sketchCanvas_) {
        return;
    }
    sketchCanvas_->setVisible(show);
    if (show) {
        sketchCanvas_->raise();
        PositionOverlays(); // Puts the view cube and the navigation bar back on top.
        sketchCanvas_->setFocus();
    } else if (viewport_) {
        viewport_->SetNavigationTool(viewport::NavigationTool::None);
        viewport_->SetOpenSketch({});
        if (viewport_->parentWidget() == viewportHost_) {
            viewport_->setFocus();
        }
    }
}

void DesktopWorkspace::PlaceSketchCanvas() {
    if (!sketchCanvas_) {
        return;
    }
    sketchCanvas_->SetReach(PointerReach());
    // PaintPage gives the canvas the size of the tablet's view.
    if (!byTouch_) {
        sketchCanvas_->setGeometry(viewportHost_->rect());
    }
}

void DesktopWorkspace::FaceSketch() {
    sketchCanvas_->FaceSketch(viewOptions_.animate);
}

bool DesktopWorkspace::FacesOpenSketch(const viewport::CameraState& camera) const {
    return inSketch_ && viewBeforeSketch_ && sketchCanvas_->FacesSketch(camera);
}

void DesktopWorkspace::LeaveSketchView() {
    if (viewport_ && viewBeforeSketch_) {
        viewport_->FinishTurn();
    }
    // Someone who turned the view while sketching wants to keep it.
    if (const auto before = std::exchange(viewBeforeSketch_, {}); viewport_ && before && sketchCanvas_->FacesSketch()) {
        viewport_->TurnTo(InProjection(sketchCanvas_->BackTo(*before)), viewOptions_.animate);
    }
    if (viewport_) {
        if (sketchSliced_) {
            viewport_->SetSectionView(sectionBeforeSketch_);
        }
        viewport_->SetDatumsVisible(true);
        viewport_->SetGridPlane({});
    }
    sketchSliced_ = false;
}

void DesktopWorkspace::OnSketchSlice() {
    if (!viewport_) {
        return;
    }
    if (sketchSliced_) {
        viewport_->SetSectionView(sectionBeforeSketch_);
        sketchSliced_ = false;
        emit StatusMessage(tr("The model is shown whole again."));
    } else {
        sectionBeforeSketch_ = viewport_->CurrentSectionView();
        kernel::Plane3 plane = openSketch_.plane;
        // Leave out the side that the view is on.
        const auto camera = viewport_->CaptureCameraState();
        const double side = (camera.position[0] - plane.origin.x) * plane.normal.x + (camera.position[1] - plane.origin.y) * plane.normal.y +
                            (camera.position[2] - plane.origin.z) * plane.normal.z;
        if (side < 0.0) {
            plane.normal = {-plane.normal.x, -plane.normal.y, -plane.normal.z};
        }
        viewport_->SetSection(plane);
        sketchSliced_ = true;
        emit StatusMessage(tr("Left out what lies in front of the sketch. F7 shows it again."));
    }
    UpdateSketchButtons();
}

void DesktopWorkspace::OnSketchSnaps() {
    ParameterDialog dlg(tr("Snaps"), this);
    SketchSnaps snaps = sketchCanvas_->Snaps();
    std::vector<QCheckBox*> checks;
    for (const auto& each : kSnapSwitches) {
        checks.push_back(dlg.AddCheck(QStringLiteral("snap.") + QLatin1String(each.name), tr(each.text), snaps.*each.on));
    }
    const auto enable = [&checks](bool on) {
        for (std::size_t i = 1; i < checks.size(); ++i) {
            checks[i]->setEnabled(on);
        }
    };
    connect(checks.front(), &QCheckBox::toggled, &dlg, enable);
    enable(snaps.on);
    dlg.AddNote(QStringLiteral("note"))->setText(tr("Hold Ctrl while drawing to click without snapping."));
    if (dlg.Run()) {
        auto settings = Settings();
        for (std::size_t i = 0; i < checks.size(); ++i) {
            snaps.*kSnapSwitches[i].on = checks[i]->isChecked();
            settings.setValue(QStringLiteral("sketch/snaps/") + QLatin1String(kSnapSwitches[i].name), checks[i]->isChecked());
        }
        sketchCanvas_->SetSnaps(snaps);
        emit StatusMessage(snaps.on ? tr("Clicks snap to the places you chose. Hold Ctrl to click without snapping.") : tr("Snaps are off."));
    }
    sketchCanvas_->setFocus();
    UpdateSketchButtons();
}

kernel::Result<double> DesktopWorkspace::EvaluateInOpenSketch(const std::string& formula) const {
    return sketchCanvas_->Editor().Evaluate(formula);
}

void DesktopWorkspace::UseParametersInSketch() {
    document::ParameterTable table;
    std::vector<document::ParameterInput> inputs;
    for (const auto& parameter : session_.ListGlobalParameters()) {
        inputs.push_back({parameter.name, parameter.expression});
    }
    if (!inputs.empty()) {
        static_cast<void>(table.SetExpressions(inputs)); // The document has checked them.
    }
    sketchCanvas_->Editor().SetParameters(std::move(table));
}

std::vector<std::pair<std::string, std::string>> DesktopWorkspace::EdgesOfFaceAt(const QPointF& at) const {
    std::vector<std::pair<std::string, std::string>> out;
    if (!viewport_) {
        return out;
    }
    const auto face = viewport_->ItemAt(at.x(), at.y(), viewport::SelectionFilter::Faces);
    if (face.kind != viewport::SelectionKind::Face) {
        return out;
    }
    const auto faces = session_.ListFaces(face.bodyId);
    const auto found = std::find_if(faces.begin(), faces.end(), [&](const auto& each) { return each.id == face.subId; });
    const auto shape = session_.GetBodyShape(face.bodyId);
    if (!shape || found == faces.end()) {
        return out;
    }
    const auto around = kernel::EdgesOfFace(shape.value, found->currentIndex);
    for (const auto& edge : session_.ListEdges(face.bodyId)) {
        if (std::find(around.begin(), around.end(), edge.currentIndex) != around.end()) {
            out.emplace_back(face.bodyId, edge.id);
        }
    }
    return out;
}

void DesktopWorkspace::SketchUndo(bool redo) {
    auto& editor = sketchCanvas_->Editor();
    redo ? editor.Redo() : editor.Undo();
    sketchCanvas_->AfterEdit();
}

void DesktopWorkspace::FitSketch() {
    sketchCanvas_->FitAll();
}

void DesktopWorkspace::UpdateSketchDofStatus() {
    const int ways = sketchCanvas_->Editor().WaysToMove();
    if (sketchCanvas_->Editor().Data().points.empty()) {
        dofStatusLabel_->clear();
        return;
    }
    dofStatusLabel_->setText(sketchCanvas_->Editor().IsFullyConstrained() ? tr("Sketch: Fully Constrained")
                             : ways == 1                                    ? tr("Sketch: 1 Dimension Needed")
                             : ways > 0                                     ? tr("Sketch: %1 Dimensions Needed").arg(ways)
                                                                            : tr("Sketch: Not Fully Constrained"));
    emit SketchStateChanged();
}

void DesktopWorkspace::UpdateSketchButtons() {
    const auto& tools = DrawingTools();
    for (auto* button : sketchButtons_) {
        if (auto* list = dynamic_cast<DropButton*>(button); list && inSketch_) {
            for (const auto& [command, tool] : tools) {
                if (tool == sketchCanvas_->CurrentTool() && list->Show(QString::fromStdString(command))) {
                    list->setProperty("command", QString::fromStdString(command));
                }
            }
        }
        const std::string id = button->property("command").toString().toStdString();
        const auto tool = tools.find(id);
        const bool isOn = inSketch_ && (tool != tools.end()
                                                      ? tool->second == sketchCanvas_->CurrentTool()
                                                      : (id == "sketch.construction" && sketchCanvas_->ConstructionMode()) ||
                                                            (id == "sketch.centerline" && sketchCanvas_->CenterlineMode()) ||
                                                            (id == "sketch.driven" && sketchCanvas_->DrivenMode()) ||
                                                            (id == "sketch.open_ends" && sketchCanvas_->OpenEndsShown()) ||
                                                            (id == "sketch.keep_relations" && sketchCanvas_->RelationsKept()) ||
                                                            (id == "sketch.slice" && sketchSliced_) ||
                                                            (id == "sketch.snaps" && sketchCanvas_->Snaps().on) ||
                                                            (sketchCanvas_->CurrentTool() == Tool::Constrain && id == constraintTool_));
        button->setChecked(isOn);
    }
    emit SketchStateChanged();
}

// --- For the tablet interface ---

void DesktopWorkspace::StartSketch(int standardPlane) {
    if (inSketch_) {
        return;
    }
    auto place = NewFeature(document::FeatureType::Sketch, "Sketch");
    place.parameters[document::param::kPlane] = standardPlane;
    PlaceSketch(std::move(place));
}

shell::HostSketchState DesktopWorkspace::SketchState() const {
    shell::HostSketchState state;
    if (!inSketch_) {
        return state;
    }
    state.open = true;
    state.id = openSketch_.id;
    for (const auto& [id, tool] : DrawingTools()) {
        if (tool == sketchCanvas_->CurrentTool()) {
            state.tool = id;
        }
    }
    state.construction = sketchCanvas_->ConstructionMode();
    state.hasSelection = !sketchCanvas_->Selection().Empty();
    if (!sketchCanvas_->Editor().Data().points.empty()) {
        state.constraintStatus = sketch::DofStatusLabel(sketchCanvas_->Editor().IsFullyConstrained() ? sketch::DofStatus::FullyConstrained
                                                                                                     : sketchCanvas_->Editor().Status().dofStatus);
    }
    return state;
}

bool DesktopWorkspace::EditedSketch(const std::string& error, const QString& success) {
    sketchCanvas_->AfterEdit();
    if (!error.empty()) {
        Refuse(QString::fromStdString(error));
        return false;
    }
    if (!success.isEmpty()) {
        emit StatusMessage(success);
    }
    return true;
}

bool DesktopWorkspace::RunSketchCommand(const std::string& id) {
    auto& editor = sketchCanvas_->Editor();
    const auto selection = sketchCanvas_->Selection();
    if (id == "sketch.polygon") { OnSketchPolygon(); return true; }
    if (id == "sketch.fillet") { OnSketchCorner(true); return true; }
    if (id == "sketch.chamfer") { OnSketchCorner(false); return true; }
    if (id == "sketch.insert_drawing") { OnInsertDrawing(); return true; }
    if (id == "sketch.insert_points") { OnInsertPoints(); return true; }
    if (id == "sketch.mesh_section") { OnMeshSection(); return true; }
    if (id == "sketch.auto_dimension") { OnSketchAutoDimension(); return true; }
    if (id == "sketch.stretch") { OnSketchStretch(); return true; }
    if (id == "sketch.insert_picture") { OnInsertPicture(); return true; }
    if (id == "sketch.equation") { OnSketchEquation(0); return true; }
    if (id == "sketch.dimension") { OnSketchDimension(); return true; }
    if (id == "sketch.fix_conflict") { sketchCanvas_->findChild<SketchDiagnosticsController*>()->FixConflict(); return true; }
    if (id == "sketch.check_profile") { sketchCanvas_->findChild<SketchDiagnosticsController*>()->CheckProfile(); return true; }
    if (const auto tool = DrawingTools().find(id); tool != DrawingTools().end()) {
        sketchCanvas_->SetTool(tool->second);
        sketchCanvas_->setFocus();
        return true;
    }
    if (ConstraintTools().contains(id)) { OnSketchConstraint(id); return true; }
    if (id == "sketch.construction") {
        if (selection.curves.empty()) {
            sketchCanvas_->SetConstructionMode(!sketchCanvas_->ConstructionMode());
            emit StatusMessage(sketchCanvas_->ConstructionMode() ? tr("New lines are construction lines.")
                                                                 : tr("New lines are part of the profile."));
        } else {
            EditedSketch(editor.ToggleConstruction(selection.curves), tr("Changed construction lines."));
        }
        UpdateSketchButtons();
        return true;
    }
    if (id == "sketch.centerline") {
        if (selection.curves.empty()) {
            sketchCanvas_->SetCenterlineMode(!sketchCanvas_->CenterlineMode());
            emit StatusMessage(sketchCanvas_->CenterlineMode() ? tr("New lines are centerlines.")
                                                               : tr("New lines are part of the profile."));
        } else {
            EditedSketch(editor.ToggleCenterline(selection.curves), tr("Changed centerlines."));
        }
        UpdateSketchButtons();
        return true;
    }
    if (id == "sketch.driven") {
        if (selection.constraints.empty()) {
            sketchCanvas_->SetDrivenMode(!sketchCanvas_->DrivenMode());
            emit StatusMessage(sketchCanvas_->DrivenMode() ? tr("New dimensions only show a size.")
                                                           : tr("New dimensions set a size."));
        } else {
            EditedSketch(editor.ToggleDriven(selection.constraints), tr("Changed driven dimensions."));
        }
        UpdateSketchButtons();
        return true;
    }
    if (id == "sketch.slice") { OnSketchSlice(); return true; }
    if (id == "sketch.snaps") { OnSketchSnaps(); return true; }
    if (id == "sketch.show_constraints" || id == "sketch.hide_constraints") {
        const bool on = id == "sketch.show_constraints";
        sketchCanvas_->SetConstraintsShown(on);
        emit StatusMessage(on ? tr("Constraints are shown.") : tr("Constraints are hidden. They still hold. F8 shows them again."));
        UpdateSketchButtons();
        return true;
    }
    if (id == "sketch.keep_relations") {
        const bool on = !sketchCanvas_->RelationsKept();
        sketchCanvas_->SetRelationsKept(on);
        Settings().setValue(QStringLiteral("sketch/keepRelations"), on);
        emit StatusMessage(on ? tr("Drags keep level, parallel, tangent and equal curves so, also without constraints.") : tr("Drags only keep the constraints."));
        UpdateSketchButtons();
        return true;
    }
    if (id == "sketch.open_ends") {
        const bool on = !sketchCanvas_->OpenEndsShown();
        sketchCanvas_->SetOpenEndsShown(on);
        const auto count = static_cast<int>(editor.OpenEnds().size());
        emit StatusMessage(!on          ? tr("Open ends are no longer marked.")
                           : count == 0 ? tr("The sketch has no open ends.")
                                        : tr("Open ends in the sketch: %1. Each has a red ring until it meets something.").arg(count));
        UpdateSketchButtons();
        return true;
    }
    if (id == "sketch.delete") {
        if (EditedSketch(editor.Remove(selection), tr("Deleted the selection."))) {
            sketchCanvas_->ClearSelection();
        }
        return true;
    }
    if (id == "sketch.offset") { OnSketchOffset(); return true; }
    if (id == "sketch.move") { OnSketchMove(false); return true; }
    if (id == "sketch.copy") { OnSketchMove(true); return true; }
    if (id == "sketch.rotate") { OnSketchRotate(); return true; }
    if (id == "sketch.pattern_rect") { OnSketchPatternRectangular(); return true; }
    if (id == "sketch.pattern_circ") { OnSketchPatternCircular(); return true; }
    if (id == "sketch.mirror") {
        if (EditedSketch(editor.Mirror(selection), tr("Mirrored the selection."))) {
            sketchCanvas_->ClearSelection();
        }
        return true;
    }
    return false;
}

bool DesktopWorkspace::RequireSketchSelection() {
    const auto& selection = sketchCanvas_->Selection();
    if (selection.points.empty() && selection.curves.empty()) {
        Refuse(tr("Select lines, circles or points in the sketch first."));
        return false;
    }
    return true;
}

void DesktopWorkspace::OnSketchConstraint(const std::string& id) {
    auto& editor = sketchCanvas_->Editor();
    const auto& tool = ConstraintTools().at(id);
    const auto selection = sketchCanvas_->Selection();
    const std::size_t count = selection.points.size() + selection.curves.size();
    const auto apply = [&]() { return tool.kind ? editor.ConstrainSelection(*tool.kind, selection) : editor.MakeCollinear(selection); };
    // One point is not enough for a level line, although one line is.
    const bool isShort = count < tool.needs || (tool.kind != SketchConstraintKind::Fixed && count == 1 && !selection.points.empty());
    if (!isShort) {
        if (EditedSketch(apply(), tr("Added the constraint."))) {
            sketchCanvas_->ClearSelection();
        } else if (sketchCanvas_->CurrentTool() == Tool::Constrain) {
            sketchCanvas_->ClearSelection(); // Start over with other picks.
        }
        return;
    }
    if (sketchCanvas_->CurrentTool() != Tool::Constrain || constraintTool_ != id) {
        constraintTool_ = id;
        sketchCanvas_->SetTool(Tool::Constrain);
        sketchCanvas_->setFocus();
        emit StatusMessage(tr(tool.request));
    }
}

void DesktopWorkspace::OnSketchPicked() {
    ClearError();
    OnSketchConstraint(constraintTool_);
}

void DesktopWorkspace::OnSketchDimension() {
    if (sketchCanvas_->Selection().points.empty() && sketchCanvas_->Selection().curves.empty()) {
        sketchCanvas_->SetTool(Tool::Dimension);
        sketchCanvas_->setFocus();
    } else if (!AskDimension()) {
        Refuse(tr("Select what to measure first: a line, a circle, an arc, two points, two lines, or a point and a line."));
    }
}

bool DesktopWorkspace::AskDimension() {
    auto& editor = sketchCanvas_->Editor();
    auto dimension = editor.DimensionOf(sketchCanvas_->Selection());
    if (!dimension) {
        return false;
    }
    const bool isAngle = dimension->constraint.kind == SketchConstraintKind::Angle;
    ParameterDialog dlg(tr("Dimension"), this);
    dlg.SetEvaluator(FormulaEvaluator());
    const QString label = QString::fromStdString(dimension->label) + QStringLiteral(":");
    auto* value =
        isAngle ? dlg.AddAngle(QStringLiteral("value"), label, dimension->constraint.value, 0.01, 179.99)
                : dlg.AddLength(QStringLiteral("value"), label, dimension->constraint.value, 0.01, kReach);
    sketchCanvas_->OfferNames([value](const QString& name) { value->TakeName(name); });
    const bool accepted = dlg.Run();
    sketchCanvas_->OfferNames({});
    if (!accepted) {
        return true;
    }
    dimension->constraint.value = value->value();
    dimension->constraint.formula = value->Formula().toStdString();
    if (EditedSketch(sketchCanvas_->AddSize(dimension->constraint), tr("Added the dimension. Double-click it to change it."))) {
        sketchCanvas_->ClearSelection();
    }
    return true;
}

void DesktopWorkspace::OnEditDimension(int constraintId) {
    auto& editor = sketchCanvas_->Editor();
    const auto& all = editor.Data().constraints;
    const auto found = std::find_if(all.begin(), all.end(), [&](const auto& c) { return c.id == constraintId; });
    if (found == all.end()) {
        return;
    }
    ParameterDialog dlg(tr("Dimension"), this);
    dlg.SetEvaluator(FormulaEvaluator());
    auto* value =
        found->kind == SketchConstraintKind::Angle
            ? dlg.AddAngle(QStringLiteral("value"), tr("Angle:"), found->value, 0.01, 179.99)
            : dlg.AddLength(QStringLiteral("value"), tr("Size:"), found->value, 0.01, kReach);
    if (!found->formula.empty()) {
        value->SetFormula(QString::fromStdString(found->formula));
    }
    sketchCanvas_->OfferNames([value](const QString& name) { value->TakeName(name); }, constraintId);
    const bool accepted = dlg.Run();
    sketchCanvas_->OfferNames({});
    if (accepted) {
        EditedSketch(sketchCanvas_->SetSize(constraintId, value->value(), value->Formula().toStdString()),
                     tr("Changed the dimension."));
    }
}

std::string DesktopWorkspace::ResizeSketch(document::FeatureNode& sketch, int constraint, double value, const std::string& formula) {
    sketch::SketchEditor editor(*sketch.sketch);
    if (const std::string error = editor.SetDimension(constraint, value, formula); !error.empty()) {
        return error;
    }
    sketch.sketch = std::make_shared<const document::SketchData>(editor.Data());
    return {};
}

void DesktopWorkspace::OnSketchPolygon() {
    ParameterDialog dlg(tr("Polygon"), this);
    const auto* sides = dlg.AddCount(QStringLiteral("sides"), tr("Number of sides:"), sketchCanvas_->Polygon().sides, 3, 120);
    auto* fit = dlg.AddChoice(QStringLiteral("fit"), tr("Circle through:"), {tr("The corners (inscribed)"), tr("The middles of the sides (circumscribed)")});
    fit->setCurrentIndex(sketchCanvas_->Polygon().circumscribed ? 1 : 0);
    if (dlg.Run()) {
        sketchCanvas_->SetPolygon(sides->value(), fit->currentIndex() == 1);
        sketchCanvas_->SetTool(Tool::Polygon);
        sketchCanvas_->setFocus();
    }
    UpdateSketchButtons();
}

void DesktopWorkspace::OnSketchCorner(bool round) {
    ParameterDialog dlg(round ? tr("Sketch Fillet") : tr("Sketch Chamfer"), this);
    dlg.SetEvaluator(FormulaEvaluator());
    const auto* size = dlg.AddLength(QStringLiteral("size"), round ? tr("Radius:") : tr("Distance:"),
                                     sketchCanvas_->CornerSize(), 0.01, kReach);
    if (!dlg.Run()) {
        UpdateSketchButtons();
        return;
    }
    sketchCanvas_->SetCornerSize(size->value());
    // Corners that are selected already are done at once. Otherwise the user clicks them next.
    const auto corners = sketchCanvas_->Selection().points;
    if (corners.empty()) {
        sketchCanvas_->SetTool(round ? Tool::Fillet : Tool::Chamfer);
    } else if (sketchCanvas_->CutCorners(corners, round)) {
        sketchCanvas_->ClearSelection();
    }
    sketchCanvas_->setFocus();
    UpdateSketchButtons();
}

void DesktopWorkspace::OnSketchText(int textId, const std::function<int()>& place) {
    auto& editor = sketchCanvas_->Editor();
    const auto& texts = editor.Data().texts;
    const auto found = std::find_if(texts.begin(), texts.end(), [&](const auto& t) { return t.id == textId; });
    document::SketchText text;
    if (found != texts.end()) {
        text = *found;
    } else if (!place) {
        return;
    }
    ParameterDialog dlg(tr("Text"), this);
    const auto* words = dlg.AddText(QStringLiteral("text"), tr("Text:"), QString::fromStdString(text.text));
    const QString usual = text.font.empty() ? QFontInfo(font()).family() : QString::fromStdString(text.font);
    auto* family = dlg.AddChoice(QStringLiteral("font"), tr("Font:"), QFontDatabase::families());
    if (family->findText(usual) < 0) {
        family->addItem(usual); // The font of a file from another computer
    }
    family->setCurrentText(usual);
    const auto* height = dlg.AddLength(QStringLiteral("height"), tr("Height of capitals:"), text.height, 0.1, 10000.0);
    const auto* angle = dlg.AddAngle(QStringLiteral("angle"), tr("Angle:"), text.angleDegrees, -360.0, 360.0);
    dlg.SetCheck([&]() { return words->text().trimmed().isEmpty() ? tr("Enter a text.") : QString(); });
    if (!dlg.Run()) {
        return;
    }
    const std::string oldText = std::exchange(text.text, words->text().toStdString());
    const std::string oldFont = std::exchange(text.font, family->currentText().toStdString());
    const double oldHeight = std::exchange(text.height, height->value());
    text.angleDegrees = angle->value();
    // Keep the saved outlines when only the angle changes, because the font may be missing here.
    if (text.outlines.empty() || oldText != text.text || oldFont != text.font || oldHeight != text.height) {
        text.outlines = TextOutlines(words->text(), family->currentText(), text.height);
    }
    EditedSketch(editor.Edit([&]() -> EditError {
        if (place) {
            text.anchor = place();
        }
        return editor.SetText(text);
    }),
                 place ? tr("Added the text. Double-click it to change it.") : tr("Changed the text."));
}

void DesktopWorkspace::OnSketchEquation(int curveId) {
    using Kind = document::CurveEquation::Kind;
    auto& editor = sketchCanvas_->Editor();
    const auto* drawn = document::FindCurve(editor.Data(), curveId);
    document::CurveEquation equation = drawn ? drawn->equation
                                             : document::CurveEquation{Kind::Parametric, "10 * t", "5 * sin(2 * pi * t)", "0", "1"};
    ParameterDialog dlg(tr("Equation Curve"), this);
    auto* kind = dlg.AddChoice(QStringLiteral("kind"), tr("Given by:"), {tr("x(t) and y(t)"), tr("Radius and angle, r(t) and a(t)"), tr("y(x)")});
    kind->setCurrentIndex(static_cast<int>(equation.kind));
    auto* first = dlg.AddText(QStringLiteral("first"), tr("x(t) in mm, or r(t):"), QString::fromStdString(equation.first));
    const auto* second = dlg.AddText(QStringLiteral("second"), tr("y in mm, or a(t) in degrees:"), QString::fromStdString(equation.second));
    const auto* from = dlg.AddText(QStringLiteral("from"), tr("Start of t or x:"), QString::fromStdString(equation.from));
    const auto* to = dlg.AddText(QStringLiteral("to"), tr("End of t or x:"), QString::fromStdString(equation.to));
    dlg.AddNote(QStringLiteral("note"))->setText(tr("Formulas may use parameters, sin, cos, sqrt, exp and pi. sin and cos take radians."));
    const auto typed = [&]() {
        const auto text = [](const QLineEdit* line) { return line->text().trimmed().toStdString(); };
        return document::CurveEquation{static_cast<Kind>(kind->currentIndex()), text(first), text(second), text(from), text(to)};
    };
    const auto enable = [first](int index) { first->setEnabled(index != static_cast<int>(Kind::Explicit)); };
    enable(kind->currentIndex());
    connect(kind, &QComboBox::currentIndexChanged, first, enable);
    dlg.SetCheck([&]() {
        const auto places = session_.EvaluateCurve(typed());
        return places ? QString() : QString::fromStdString(places.error);
    });
    if (!dlg.Run()) {
        return;
    }
    equation = typed();
    const auto places = session_.EvaluateCurve(equation);
    if (!places) {
        Refuse(QString::fromStdString(places.error));
        return;
    }
    EditedSketch(editor.SetEquation(curveId, equation, places.value, sketchCanvas_->ConstructionMode()),
                 drawn ? tr("Changed the curve.") : tr("Added the curve. Double-click it to change its equation."));
}

void DesktopWorkspace::OnSketchOffset() {
    if (!RequireSketchSelection()) {
        return;
    }
    ParameterDialog dlg(tr("Offset"), this);
    const auto* distance = dlg.AddLength(QStringLiteral("distance"), tr("Distance (negative goes inwards):"), 5.0, -1000.0, 1000.0);
    if (dlg.Run()) {
        EditedSketch(sketchCanvas_->Editor().Offset(sketchCanvas_->Selection().curves, distance->value()),
                     tr("Added the offset curves."));
    }
}

void DesktopWorkspace::OnSketchMove(bool copyByDefault) {
    if (!RequireSketchSelection()) {
        return;
    }
    ParameterDialog dlg(tr("Move or Copy"), this);
    const auto* u = dlg.AddLength(QStringLiteral("x"), tr("To the right:"), 10.0, -kReach, kReach);
    const auto* v = dlg.AddLength(QStringLiteral("y"), tr("Up:"), 0.0, -kReach, kReach);
    auto* copy = dlg.AddChoice(QStringLiteral("copy"), tr("Original:"), {tr("Move it"), tr("Keep it and add a copy")});
    copy->setCurrentIndex(copyByDefault ? 1 : 0);
    if (!dlg.Run()) {
        return;
    }
    sketch::SketchTransform t;
    t.shift = {u->value(), v->value()};
    EditedSketch(sketchCanvas_->Editor().Transform(sketchCanvas_->Selection(), t, copy->currentIndex() == 1),
                 copy->currentIndex() == 1 ? tr("Copied the selection.") : tr("Moved the selection."));
}

void DesktopWorkspace::OnSketchStretch() {
    if (!RequireSketchSelection()) {
        return;
    }
    ParameterDialog dlg(tr("Stretch"), this);
    const auto* u = dlg.AddLength(QStringLiteral("x"), tr("To the right:"), 10.0, -kReach, kReach);
    const auto* v = dlg.AddLength(QStringLiteral("y"), tr("Up:"), 0.0, -kReach, kReach);
    if (dlg.Run()) {
        EditedSketch(sketchCanvas_->Editor().Stretch(sketchCanvas_->Selection(), {u->value(), v->value()}),
                     tr("Stretched the sketch. Sizes in between follow."));
    }
}

void DesktopWorkspace::OnSketchAutoDimension() {
    auto& editor = sketchCanvas_->Editor();
    ParameterDialog dlg(tr("Auto Dimension"), this);
    const auto* dimensions = dlg.AddCheck(QStringLiteral("dimensions"), tr("Dimensions"), true);
    const auto* constraints = dlg.AddCheck(QStringLiteral("constraints"), tr("Constraints"), true);
    const auto* center = dlg.AddCheck(QStringLiteral("center"), tr("Place from the center point"), true);
    const auto& picked = sketchCanvas_->Selection();
    dlg.AddNote(QStringLiteral("note"))
        ->setText(picked.points.empty() && picked.curves.empty() ? tr("Applies to the whole sketch.") : tr("Applies to what is selected."));
    if (!dlg.Run()) {
        return;
    }
    int added = 0;
    const auto error = editor.AutoDimension(sketchCanvas_->Selection(), {constraints->isChecked(), dimensions->isChecked(), center->isChecked()}, &added);
    if (EditedSketch(error, {})) {
        const int left = editor.WaysToMove();
        emit StatusMessage(editor.IsFullyConstrained() ? tr("Added %1. The sketch is fully constrained.").arg(added)
                                     : tr("Added %1. The sketch can still move in %2 ways.").arg(added).arg(left));
    }
}

void DesktopWorkspace::OnSketchRotate() {
    if (!RequireSketchSelection()) {
        return;
    }
    const auto center = CenterOf(sketchCanvas_->Editor().Data(), sketchCanvas_->Selection());
    ParameterDialog dlg(tr("Rotate or Scale"), this);
    const auto* angle = dlg.AddAngle(QStringLiteral("angle"), tr("Angle:"), 45.0, -360.0, 360.0);
    const auto* scale = dlg.AddRatio(QStringLiteral("scale"), tr("Scale:"), 1.0, 0.01, 100.0);
    const auto* u = dlg.AddLength(QStringLiteral("x"), tr("Around X:"), center.u, -kReach, kReach);
    const auto* v = dlg.AddLength(QStringLiteral("y"), tr("Around Y:"), center.v, -kReach, kReach);
    const auto* copy = dlg.AddChoice(QStringLiteral("copy"), tr("Original:"), {tr("Change it"), tr("Keep it and add a copy")});
    if (!dlg.Run()) {
        return;
    }
    const sketch::SketchTransform t{{}, {u->value(), v->value()}, angle->value(), scale->value()};
    EditedSketch(sketchCanvas_->Editor().Transform(sketchCanvas_->Selection(), t, copy->currentIndex() == 1),
                 tr("Rotated or scaled the selection."));
}

void DesktopWorkspace::OnSketchPatternRectangular() {
    if (!RequireSketchSelection()) {
        return;
    }
    ParameterDialog dlg(tr("Rectangular Pattern"), this);
    const auto* columns = dlg.AddCount(QStringLiteral("countX"), tr("Columns:"), 3, 1, 100);
    const auto* wide = dlg.AddLength(QStringLiteral("spacingX"), tr("Column spacing:"), 20.0, -kReach, kReach);
    const auto* rows = dlg.AddCount(QStringLiteral("countY"), tr("Rows:"), 1, 1, 100);
    const auto* tall = dlg.AddLength(QStringLiteral("spacingY"), tr("Row spacing:"), 20.0, -kReach, kReach);
    if (dlg.Run()) {
        EditedSketch(sketchCanvas_->Editor().PatternRectangular(sketchCanvas_->Selection(), columns->value(), rows->value(),
                                                                wide->value(), tall->value()),
                     tr("Added the pattern."));
    }
}

void DesktopWorkspace::OnSketchPatternCircular() {
    if (!RequireSketchSelection()) {
        return;
    }
    ParameterDialog dlg(tr("Circular Pattern"), this);
    const auto* count = dlg.AddCount(QStringLiteral("count"), tr("Copies in all:"), 6, 2, 360);
    const auto* angle = dlg.AddAngle(QStringLiteral("angle"), tr("Total angle:"), 360.0, -360.0, 360.0);
    const auto* u = dlg.AddLength(QStringLiteral("x"), tr("Center X:"), 0.0, -kReach, kReach);
    const auto* v = dlg.AddLength(QStringLiteral("y"), tr("Center Y:"), 0.0, -kReach, kReach);
    if (dlg.Run()) {
        EditedSketch(sketchCanvas_->Editor().PatternCircular(sketchCanvas_->Selection(), {u->value(), v->value()},
                                                             count->value(), angle->value()),
                     tr("Added the pattern."));
    }
}

} // namespace spark3d::ui::desktop
