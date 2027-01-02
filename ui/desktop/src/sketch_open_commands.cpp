// Opening and closing a sketch in the 3D view.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "app_options.hpp"
#include "datum_rows.hpp"
#include "parameter_dialog.hpp"
#include "settings.hpp"
#include "sketch_canvas.hpp"
#include "sketch_command_parts.hpp"
#include "sketch_diagnostics.hpp"
#include "view_cube_controller.hpp"
#include "workspace_commands.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/hole_place.hpp"
#include "spark3d/sketch/sketch_steps.hpp"

#include <QComboBox>
#include <QElapsedTimer>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace spark3d::ui::desktop {

using namespace detail;
using Tool = SketchCanvas::Tool;

namespace {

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

namespace {

/// The corners of the boxes around the bodies, which the view has to show
std::vector<kernel::Vec3> CornersOf(const std::vector<document::BodySummary>& bodies) {
    std::vector<kernel::Vec3> corners;
    for (const auto& body : bodies) {
        const auto& box = body.bounds;
        for (int i = 0; i < 8; ++i) {
            corners.push_back({i & 1 ? box.max.x : box.min.x, i & 2 ? box.max.y : box.min.y, i & 4 ? box.max.z : box.min.z});
        }
    }
    return corners;
}

} // namespace

void DesktopWorkspace::OpenSketch(const document::FeatureNode& place, document::SketchData contents) {
    ChoosePlane(false);
    if (!sketchCanvas_) {
        sketchCanvas_ = new SketchCanvas(viewportHost_);
        sketchCanvas_->hide();
        sketchCanvas_->installEventFilter(this);
        sketchCanvas_->SetProjector([this](const viewport::CameraState& camera) { return viewCube_->InProjection(camera); });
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
        connect(sketchCanvas_, &SketchCanvas::Picked, &commands_->sketchConstraints, &SketchConstraintCommands::OnSketchPicked);
        connect(sketchCanvas_, &SketchCanvas::ShapePlaced, this, [this]() {
            if (firstShape_ != FirstShape::None) {
                QTimer::singleShot(0, this, &DesktopWorkspace::FinishAndResume); // The canvas must return first.
            }
        });
        connect(sketchCanvas_, &SketchCanvas::ToolChanged, this, &DesktopWorkspace::UpdateSketchButtons);
        new DatumRows(*sketchCanvas_, *modelBrowser_);
        connect(sketchCanvas_, &SketchCanvas::Message, this, &DesktopWorkspace::StatusMessage);
        connect(sketchCanvas_, &SketchCanvas::DimensionActivated, &commands_->sketchConstraints, &SketchConstraintCommands::OnEditDimension);
        connect(sketchCanvas_, &SketchCanvas::TextPlaced, this,
                [this](const std::function<int()>& putAnchor) { commands_->sketchShapes.OnSketchText(0, putAnchor); });
        connect(sketchCanvas_, &SketchCanvas::TextActivated, this, [this](int text) { commands_->sketchShapes.OnSketchText(text, {}); });
        connect(sketchCanvas_, &SketchCanvas::EquationActivated, &commands_->sketchShapes, &SketchShapeCommands::OnSketchEquation);
        connect(sketchCanvas_, &SketchCanvas::ImageActivated, this, &DesktopWorkspace::OnSketchPicture);
        connect(sketchCanvas_, &SketchCanvas::MenuRequested, this, &DesktopWorkspace::ShowMarkingMenu);
    }
    openSketch_ = place;

    sketch::FaceSketch projection;
    projection.SetPlane(place.plane);
    auto model = projection.ProjectModel(session_);

    // Projected edges may have moved since the sketch was drawn, so bring them up to date.
    sketch::SketchEditor refreshed(std::move(contents));
    auto datums = sketch::ProjectDatums(session_, place);
    QStringList lost;
    for (const auto& name : sketch::RefreshProjections(refreshed, model, datums)) {
        lost << QString::fromStdString(name);
    }
    if (surroundings_ && !hidesSurroundings_) {
        for (const auto& shape : surroundings_->shapes) {
            auto edges = projection.ProjectShape(shape);
            model.insert(model.end(), std::make_move_iterator(edges.begin()), std::make_move_iterator(edges.end()));
        }
    }
    sketchCanvas_->SetView(viewport_);
    sketchCanvas_->SetUnit(Unit());
    // The XZ plane of the origin, and the planes along it, face the back of the model.
    const bool fromBehind = place.targetFaceId.empty() && place.plane.normal.y > 0.99999;
    sketchCanvas_->Open(refreshed.Data(), place.plane, std::move(model), CornersOf(session_.ListBodies()), fromBehind);
    sketchCanvas_->SetDatums(std::move(datums));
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
        sketchCanvas_->FaceSketch(viewCube_->Options().animate);
    }
    UpdateSketchDofStatus();
    sketchCanvas_->findChild<SketchDiagnosticsController*>()->Refresh(); // A parameter may have broken it.
    if (!lost.isEmpty()) {
        Refuse(tr("These projected edges, planes or axes no longer match the model and keep their old place: %1")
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
    sketchCanvas_->FaceSketch(viewCube_->Options().animate);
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
        viewport_->TurnTo(viewCube_->InProjection(sketchCanvas_->BackTo(*before)), viewCube_->Options().animate);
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

} // namespace spark3d::ui::desktop
