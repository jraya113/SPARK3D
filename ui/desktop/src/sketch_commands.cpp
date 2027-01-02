#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "parameter_dialog.hpp"
#include "ribbon_builder.hpp"
#include "settings.hpp"
#include "sketch_canvas.hpp"
#include "sketch_command_parts.hpp"
#include "sketch_diagnostics.hpp"
#include "workspace_commands.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <QCheckBox>
#include <QLabel>

#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <utility>

namespace spark3d::ui::desktop {

using namespace detail;
using Tool = SketchCanvas::Tool;

namespace {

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

} // namespace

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
                                                  (sketchCanvas_->CurrentTool() == Tool::Constrain && id == commands_->sketchConstraints.Current()));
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

bool DesktopWorkspace::RunSketchToggle(const std::string& id) {
    auto& editor = sketchCanvas_->Editor();
    const auto selection = sketchCanvas_->Selection();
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
    return false;
}

bool DesktopWorkspace::ChangeSketchSelection(const std::string& id) {
    auto& editor = sketchCanvas_->Editor();
    const auto selection = sketchCanvas_->Selection();
    if (id == "sketch.delete") {
        if (EditedSketch(editor.Remove(selection), tr("Deleted the selection."))) {
            sketchCanvas_->ClearSelection();
        }
        return true;
    }
    if (id == "sketch.offset") {
        commands_->sketchShapes.OnSketchOffset();
        return true;
    }
    if (id == "sketch.move") {
        commands_->sketchShapes.OnSketchMove(false);
        return true;
    }
    if (id == "sketch.copy") {
        commands_->sketchShapes.OnSketchMove(true);
        return true;
    }
    if (id == "sketch.rotate") {
        commands_->sketchShapes.OnSketchRotate();
        return true;
    }
    if (id == "sketch.pattern_rect") {
        commands_->sketchShapes.OnSketchPatternRectangular();
        return true;
    }
    if (id == "sketch.pattern_circ") {
        commands_->sketchShapes.OnSketchPatternCircular();
        return true;
    }
    if (id == "sketch.mirror") {
        if (EditedSketch(editor.Mirror(selection), tr("Mirrored the selection."))) {
            sketchCanvas_->ClearSelection();
        }
        return true;
    }
    return false;
}

bool DesktopWorkspace::RunSketchCommand(const std::string& id) {
    if (id == "sketch.polygon") {
        commands_->sketchShapes.OnSketchPolygon();
        return true;
    }
    if (id == "sketch.fillet") {
        commands_->sketchShapes.OnSketchCorner(true);
        return true;
    }
    if (id == "sketch.chamfer") {
        commands_->sketchShapes.OnSketchCorner(false);
        return true;
    }
    if (id == "sketch.insert_drawing") {
        OnInsertDrawing();
        return true;
    }
    if (id == "sketch.insert_points") {
        OnInsertPoints();
        return true;
    }
    if (id == "sketch.mesh_section") {
        OnMeshSection();
        return true;
    }
    if (id == "sketch.auto_dimension") {
        commands_->sketchShapes.OnSketchAutoDimension();
        return true;
    }
    if (id == "sketch.stretch") {
        commands_->sketchShapes.OnSketchStretch();
        return true;
    }
    if (id == "sketch.insert_picture") {
        OnInsertPicture();
        return true;
    }
    if (id == "sketch.equation") {
        commands_->sketchShapes.OnSketchEquation(0);
        return true;
    }
    if (id == "sketch.dimension") {
        commands_->sketchConstraints.OnSketchDimension();
        return true;
    }
    if (id == "sketch.fix_conflict") {
        sketchCanvas_->findChild<SketchDiagnosticsController*>()->FixConflict();
        return true;
    }
    if (id == "sketch.check_profile") {
        sketchCanvas_->findChild<SketchDiagnosticsController*>()->CheckProfile();
        return true;
    }
    if (const auto tool = DrawingTools().find(id); tool != DrawingTools().end()) {
        sketchCanvas_->SetTool(tool->second);
        sketchCanvas_->setFocus();
        return true;
    }
    if (ConstraintTools().contains(id)) {
        commands_->sketchConstraints.OnSketchConstraint(id);
        return true;
    }
    if (RunSketchToggle(id)) {
        return true;
    }
    if (ChangeSketchSelection(id)) {
        return true;
    }
    return false;
}

std::string DesktopWorkspace::ResizeSketch(document::FeatureNode& sketch, int constraint, double value, const std::string& formula) {
    sketch::SketchEditor editor(*sketch.sketch);
    if (const std::string error = editor.SetDimension(constraint, value, formula); !error.empty()) {
        return error;
    }
    sketch.sketch = std::make_shared<const document::SketchData>(editor.Data());
    return {};
}

bool DesktopWorkspace::RequireSketchSelection() {
    const auto& selection = sketchCanvas_->Selection();
    if (selection.points.empty() && selection.curves.empty()) {
        Refuse(tr("Select lines, circles or points in the sketch first."));
        return false;
    }
    return true;
}

} // namespace spark3d::ui::desktop
