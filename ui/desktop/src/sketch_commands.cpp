#include "parameter_dialog.hpp"
#include "sketch_canvas.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/ui/desktop/marking_menu_widget.hpp"
#include "spark3d/ui/desktop/view_cube_widget.hpp"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <map>
#include <memory>
#include <string>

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
        {"sketch.split", Tool::Split},
    };
    return kTools;
}

const std::map<std::string, SketchConstraintKind>& ConstraintTools() {
    static const std::map<std::string, SketchConstraintKind> kTools{
        {"sketch.coincident", SketchConstraintKind::Coincident},
        {"sketch.parallel", SketchConstraintKind::Parallel},
        {"sketch.perp", SketchConstraintKind::Perpendicular},
        {"sketch.tangent", SketchConstraintKind::Tangent},
        {"sketch.concentric", SketchConstraintKind::Concentric},
        {"sketch.equal", SketchConstraintKind::Equal},
        {"sketch.horiz", SketchConstraintKind::Horizontal},
        {"sketch.vert", SketchConstraintKind::Vertical},
        {"sketch.symmetric", SketchConstraintKind::Symmetric},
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

} // namespace

bool DesktopWorkspace::SketchHasChanges() const {
    return inSketch_ && sketchCanvas_->Editor().CanUndo();
}

void DesktopWorkspace::OnStartFaceSketch() {
    if (inSketch_) {
        return;
    }
    document::FeatureNode place;
    if (selection_.kind == viewport::SelectionKind::Face) {
        place = OnSelectedFace(document::FeatureType::Sketch, "Sketch");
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
    StartSketchAt(std::move(place));
}

void DesktopWorkspace::StartSketchAt(document::FeatureNode place) {
    const auto plane = session_.PlaneForSketch(place);
    if (!plane) {
        Refuse(QString::fromStdString(plane.error));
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
    OpenSketch(*feature, *feature->sketch);
}

void DesktopWorkspace::OpenSketch(const document::FeatureNode& place, document::SketchData contents) {
    if (!sketchCanvas_) {
        sketchCanvas_ = new SketchCanvas(viewportHost_);
        viewportLayout_->addWidget(sketchCanvas_);
        UseSketchByTouch(sketchByTouch_);
        connect(sketchCanvas_, &SketchCanvas::Changed, this, [this]() {
            errorLabel_->clear();
            UpdateSketchDofStatus();
            UpdateDocumentTitle();
        });
        connect(sketchCanvas_, &SketchCanvas::ToolChanged, this, &DesktopWorkspace::UpdateSketchButtons);
        connect(sketchCanvas_, &SketchCanvas::Message, this, &DesktopWorkspace::StatusMessage);
        connect(sketchCanvas_, &SketchCanvas::DimensionActivated, this, &DesktopWorkspace::OnEditDimension);
        connect(sketchCanvas_, &SketchCanvas::MenuRequested, this, [this](const QPoint& at) {
            markingMenu_->ShowAt(at, shell::SelectionContext::None, shell::WorkbenchContext::ActiveSketch);
        });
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
    sketchCanvas_->Open(refreshed.Data(), std::move(model));
    EnterSketchMode();
    UpdateSketchDofStatus();
    if (!lost.isEmpty()) {
        Refuse(tr("These projected edges no longer match the model and keep their old place: %1")
                   .arg(lost.join(QStringLiteral(", "))));
    }
}

bool DesktopWorkspace::OnFinishSketch() {
    if (!inSketch_) {
        return true;
    }
    const auto& editor = sketchCanvas_->Editor();
    const bool isNew = openSketch_.id.empty();
    if (isNew && editor.Data().curves.empty()) {
        ExitSketchMode();
        emit StatusMessage(tr("Closed the empty sketch."));
        return true;
    }
    if (isNew) {
        openSketch_.sketch = std::make_shared<const document::SketchData>(editor.Data());
        if (!Commit(openSketch_, {})) {
            return false; // Keep the drawing open, so that nothing is lost.
        }
        openSketch_.id = session_.ListFeatures().back().id;
    } else if (editor.CanUndo() && !Report(session_.SetSketch(openSketch_.id, editor.Data()), {})) {
        return false;
    }
    lastSketchId_ = openSketch_.id;
    ExitSketchMode();
    if (viewport_) {
        viewport_->ClearSelection();
    }
    OnSelectionChanged({}); // Extrude and Revolve now use the sketch instead of the face below it.
    UpdateDocumentTitle();
    emit StatusMessage(tr("Finished the sketch. Use Extrude or Revolve to make a solid from it."));
    return true;
}

void DesktopWorkspace::OnCancelSketch() {
    if (inSketch_) {
        ExitSketchMode();
        UpdateDocumentTitle();
        emit StatusMessage(tr("Closed the sketch without its changes."));
    }
}

void DesktopWorkspace::OnSketchEscape() {
    if (inSketch_ && !sketchCanvas_->CancelTool()) {
        OnFinishSketch();
    }
}

void DesktopWorkspace::ShowSketchCanvas(bool show) {
    if (sketchCanvas_) {
        sketchCanvas_->setVisible(show);
        if (show) {
            sketchCanvas_->setFocus();
        }
    }
    if (viewport_) {
        viewport_->setVisible(!show);
    }
    viewCube_->setVisible(!show);
    navBar_->setVisible(!show);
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
    const auto& status = sketchCanvas_->Editor().Status();
    if (sketchCanvas_->Editor().Data().points.empty()) {
        dofStatusLabel_->setText(tr("Sketch DOF: —"));
        return;
    }
    dofStatusLabel_->setText(tr("Sketch DOF: %1 (%2)")
                                 .arg(QString::fromLatin1(sketch::DofStatusLabel(status.dofStatus)))
                                 .arg(status.dof));
    emit SketchStateChanged();
}

void DesktopWorkspace::UpdateSketchButtons() {
    const auto& tools = DrawingTools();
    for (auto* button : sketchButtons_) {
        const std::string id = button->property("command").toString().toStdString();
        const auto tool = tools.find(id);
        const bool isOn = inSketch_ && (tool != tools.end()
                                                      ? tool->second == sketchCanvas_->CurrentTool()
                                                      : id == "sketch.construction" && sketchCanvas_->ConstructionMode());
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
    StartSketchAt(std::move(place));
}

shell::HostSketchState DesktopWorkspace::SketchState() const {
    shell::HostSketchState state;
    if (!inSketch_) {
        return state;
    }
    state.open = true;
    for (const auto& [id, tool] : DrawingTools()) {
        if (tool == sketchCanvas_->CurrentTool()) {
            state.tool = id;
        }
    }
    state.construction = sketchCanvas_->ConstructionMode();
    state.hasSelection = !sketchCanvas_->Selection().Empty();
    if (!sketchCanvas_->Editor().Data().points.empty()) {
        state.constraintStatus = sketch::DofStatusLabel(sketchCanvas_->Editor().Status().dofStatus);
    }
    return state;
}

void DesktopWorkspace::UseSketchByTouch(bool on) {
    sketchByTouch_ = on;
    if (!sketchCanvas_) {
        return;
    }
    constexpr double kFingerReach = 2.5;
    sketchCanvas_->SetReach(on ? kFingerReach : 1.0);
    // PaintSketch gives the canvas the size of the tablet's view, so no layout may change it.
    viewportLayout_->removeWidget(sketchCanvas_);
    if (!on) {
        viewportLayout_->addWidget(sketchCanvas_);
    }
}

void DesktopWorkspace::PaintSketch(QPainter& painter, int width, int height) {
    if (inSketch_ && width > 0 && height > 0) {
        sketchCanvas_->resize(width, height);
        sketchCanvas_->render(&painter);
    }
}

void DesktopWorkspace::TouchSketch(shell::SketchTouch touch, double x, double y) {
    if (!inSketch_) {
        return;
    }
    const QPointF at(x, y);
    switch (touch) {
    case shell::SketchTouch::Tap: sketchCanvas_->Tap(at); break;
    case shell::SketchTouch::DoubleTap: sketchCanvas_->DoubleTap(at); break;
    case shell::SketchTouch::DragStart: sketchCanvas_->DragStart(at); break;
    case shell::SketchTouch::DragMove: sketchCanvas_->DragMove(at); return;
    case shell::SketchTouch::DragEnd: sketchCanvas_->DragEnd(at); break;
    case shell::SketchTouch::DragCancel: sketchCanvas_->DragCancel(at); break;
    }
    emit SketchStateChanged(); // The selection may be another one now.
}

void DesktopWorkspace::PanSketch(double dx, double dy) {
    if (inSketch_) {
        sketchCanvas_->PanBy({dx, dy});
    }
}

void DesktopWorkspace::ZoomSketch(double x, double y, double factor) {
    if (inSketch_) {
        sketchCanvas_->ZoomAt({x, y}, factor);
    }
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
    if (const auto tool = DrawingTools().find(id); tool != DrawingTools().end()) {
        sketchCanvas_->SetTool(tool->second);
        sketchCanvas_->setFocus();
        return true;
    }
    if (const auto constraint = ConstraintTools().find(id); constraint != ConstraintTools().end()) {
        if (EditedSketch(editor.ConstrainSelection(constraint->second, selection), tr("Added the constraint."))) {
            sketchCanvas_->ClearSelection();
        }
        return true;
    }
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
    if (id == "sketch.delete") {
        if (EditedSketch(editor.Remove(selection), tr("Deleted the selection."))) {
            sketchCanvas_->ClearSelection();
        }
        return true;
    }
    if (id == "sketch.dimension") { OnSketchDimension(); return true; }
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

void DesktopWorkspace::OnSketchDimension() {
    auto& editor = sketchCanvas_->Editor();
    auto dimension = editor.DimensionOf(sketchCanvas_->Selection());
    if (!dimension) {
        Refuse(tr("Select what to measure first: a line, a circle, an arc, two points, two lines, or a point and a line."));
        return;
    }
    const bool isAngle = dimension->constraint.kind == SketchConstraintKind::Angle;
    ParameterDialog dlg(tr("Dimension"), this);
    const QString label = QString::fromStdString(dimension->label) + QStringLiteral(":");
    const auto* value =
        isAngle ? dlg.AddAngle(QStringLiteral("value"), label, dimension->constraint.value, 0.01, 179.99)
                : dlg.AddLength(QStringLiteral("value"), label, dimension->constraint.value, 0.01, kReach);
    if (!dlg.Run()) {
        return;
    }
    dimension->constraint.value = value->value();
    if (EditedSketch(editor.Constrain(dimension->constraint), tr("Added the dimension. Double-click it to change it."))) {
        sketchCanvas_->ClearSelection();
    }
}

void DesktopWorkspace::OnEditDimension(int constraintId) {
    auto& editor = sketchCanvas_->Editor();
    const auto& all = editor.Data().constraints;
    const auto found = std::find_if(all.begin(), all.end(), [&](const auto& c) { return c.id == constraintId; });
    if (found == all.end()) {
        return;
    }
    ParameterDialog dlg(tr("Dimension"), this);
    const auto* value =
        found->kind == SketchConstraintKind::Angle
            ? dlg.AddAngle(QStringLiteral("value"), tr("Angle:"), found->value, 0.01, 179.99)
            : dlg.AddLength(QStringLiteral("value"), tr("Size:"), found->value, 0.01, kReach);
    if (dlg.Run()) {
        EditedSketch(editor.SetDimension(constraintId, value->value()), tr("Changed the dimension."));
    }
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
