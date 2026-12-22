#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "parameter_dialog.hpp"
#include "ribbon_builder.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/ui/shell/command_registry.hpp"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QTabWidget>
#include <QToolButton>

#include <algorithm>
#include <numbers>
#include <vector>

namespace spark3d::ui::desktop {

namespace {

constexpr double kReach = 100000.0; // Farther than any part is large

} // namespace

RibbonItem DesktopWorkspace::CommandItem(const char* name, const QString& text, const char* commandId,
                                         const QString& tip) {
    const auto* command = shell::CommandRegistry::Instance().FindById(commandId);
    const QString id = QString::fromLatin1(commandId);
    QString help = tip;
    if (!command->shortcut.empty()) {
        help += tr("<br>Shortcut: %1").arg(QString::fromStdString(command->shortcut));
    }
    return {QString::fromLatin1(name), text, QString::fromStdString(command->iconName),
            [this, id]() { ExecuteRegistryCommand(id); }, help};
}

void DesktopWorkspace::BuildPartTab() {
    const auto large = [this](const RibbonItem& item) -> QWidget* { return MakeLargeButton(this, item); };
    const auto small = [this](const std::vector<RibbonItem>& items) { return MakeSmallButtons(this, items); };
    ribbon_->addTab(
        MakeRibbonTab(
            ribbon_,
            {{tr("Sketch"),
              {large(CommandItem("startSketchButton", tr("Start 2D\nSketch"), "sketch.on_face",
                                 tr("Draws on a flat face or on a plane")))}},
             {tr("Primitives"),
              {small({{QStringLiteral("boxButton"), tr("Box"), QStringLiteral("box"), [this]() { OnAddBox(); },
                       tr("Adds a block beside the model")},
                      {QStringLiteral("cylinderButton"), tr("Cylinder"), QStringLiteral("cylinder"),
                       [this]() { OnAddCylinder(); }, tr("Adds a cylinder beside the model")}})}},
             {tr("Create"),
              {large(CommandItem("extrudeButton", tr("Extrude"), "model.extrude",
                                 tr("Gives a sketch depth, or moves the selected face"))),
               large(CommandItem("revolveButton", tr("Revolve"), "model.revolve", tr("Turns a sketch around an axis"))),
               small({CommandItem("sweepButton", tr("Sweep"), "model.sweep", tr("Moves a round profile along a path")),
                      CommandItem("loftButton", tr("Loft"), "model.loft", tr("Blends one circle into another")),
                      CommandItem("ribButton", tr("Rib"), "model.rib", tr("Adds a thin wall on a flat face"))})}},
             {tr("Modify"),
              {large(CommandItem("holeButton", tr("Hole"), "model.hole", tr("Drills into a flat face"))),
               large(CommandItem("filletButton", tr("Fillet"), "model.fillet", tr("Rounds edges"))),
               small({CommandItem("chamferButton", tr("Chamfer"), "model.chamfer", tr("Bevels edges")),
                      CommandItem("shellButton", tr("Shell"), "model.shell", tr("Hollows a body out, open at the picked faces")),
                      CommandItem("draftButton", tr("Draft"), "model.draft", tr("Tilts a side face"))}),
               small({CommandItem("threadButton", tr("Thread"), "model.thread", tr("Notes a thread on a round face")),
                      CommandItem("directEditButton", tr("Direct"), "model.offset_face", tr("Moves a face in or out")),
                      CommandItem("deleteFaceButton", tr("Delete Face"), "model.delete_heal",
                                  tr("Removes faces and closes the gap"))})}},
             {tr("Work Features"),
              {small({CommandItem("workPlaneButton", tr("Plane"), "model.work_plane", tr("Adds a helper plane")),
                      CommandItem("workAxisButton", tr("Axis"), "model.work_axis", tr("Adds a helper axis")),
                      CommandItem("workPointButton", tr("Point"), "model.work_point", tr("Adds a helper point"))})}},
             {tr("Pattern"),
              {small({CommandItem("rectangularPatternButton", tr("Rectangular"), "model.pattern_rect",
                                  tr("Repeats a body in rows and columns")),
                      CommandItem("circularPatternButton", tr("Circular"), "model.pattern_circ",
                                  tr("Repeats a body around an axis")),
                      CommandItem("mirrorButton", tr("Mirror"), "model.mirror", tr("Mirrors a body across a plane"))})}},
             {tr("Surface"),
              {small({{QStringLiteral("patchButton"), tr("Patch"), QStringLiteral("boundary-patch"),
                       [this]() { OnBoundaryPatch(); }, tr("Fills a face or a round edge with a surface")},
                      {QStringLiteral("stitchButton"), tr("Stitch"), QStringLiteral("stitch"), [this]() { OnStitch(); },
                       tr("Joins all surfaces that meet")},
                      {QStringLiteral("thickenButton"), tr("Thicken"), QStringLiteral("thicken"),
                       [this]() { OnThicken(); }, tr("Makes a solid from a face")}}),
               small({{QStringLiteral("loftSurfaceButton"), tr("Loft Surface"), QStringLiteral("loft-surface"),
                       [this]() { OnLoftSurface(); }, tr("Blends one circle into another, without a solid")},
                      {QStringLiteral("extendButton"), tr("Extend"), QStringLiteral("extend-surface"),
                       [this]() { OnExtendSurface(); }, tr("Makes a larger surface from a flat face")},
                      {QStringLiteral("trimButton"), tr("Trim"), QStringLiteral("trim-surface"),
                       [this]() { OnTrimSurface(); }, tr("Cuts a surface with a body")}})}}}),
        tr("3D Model"));
}

void DesktopWorkspace::OnRevolve() {
    if (HasSketch()) {
        OnRevolveSketch();
        return;
    }
    ParameterDialog dlg(tr("Revolve"), this);
    const auto* width = dlg.AddLength(QStringLiteral("width"), tr("Profile Width:"), 12.0, 1.0, 500.0);
    const auto* height = dlg.AddLength(QStringLiteral("height"), tr("Profile Height:"), 24.0, 1.0, 500.0);
    const auto* angle = dlg.AddAngle(QStringLiteral("angle"), tr("Revolve Angle:"), 360.0, 1.0, 360.0);
    if (!dlg.Run()) {
        return;
    }
    auto f = NewFeature(document::FeatureType::RevolveRect, "Revolve");
    f.origin = FreeSpot(width->value());
    // The profile stands upright on the axis: width along +X, height along +Z.
    f.plane = {f.origin, {0.0, -1.0, 0.0}, {1.0, 0.0, 0.0}};
    f.parameters = {
        {document::param::kWidth, width->value()},
        {document::param::kHeight, height->value()},
        {document::param::kAngleRadians, angle->value() * std::numbers::pi / 180.0},
    };
    Commit(f, tr("Created Revolve feature (%1 deg).").arg(angle->value(), 0, 'f', 1));
}

void DesktopWorkspace::OnSweep() {
    ParameterDialog dlg(tr("Sweep Along 3D Path"), this);
    const auto* radius = dlg.AddLength(QStringLiteral("radius"), tr("Profile Radius:"), 5.0, 0.5, 100.0);
    const auto* length = dlg.AddLength(QStringLiteral("length"), tr("Path Length (X):"), 60.0, 5.0, 500.0);
    const auto* rise = dlg.AddLength(QStringLiteral("rise"), tr("Path Rise (Z):"), 30.0, 0.0, 500.0);
    if (!dlg.Run()) {
        return;
    }
    auto f = NewFeature(document::FeatureType::Sweep, "Sweep");
    f.origin = FreeSpot(radius->value());
    f.parameters = {{document::param::kRadius, radius->value()},
                    {document::param::kLength, length->value()},
                    {document::param::kRise, rise->value()}};
    Commit(f, tr("Created sweep."));
}

void DesktopWorkspace::OnLoft() {
    ParameterDialog dlg(tr("Loft"), this);
    const auto* bottom = dlg.AddLength(QStringLiteral("radiusBottom"), tr("Bottom Radius:"), 20.0, 1.0, 500.0);
    const auto* top = dlg.AddLength(QStringLiteral("radiusTop"), tr("Top Radius:"), 10.0, 1.0, 500.0);
    const auto* height = dlg.AddLength(QStringLiteral("height"), tr("Height:"), 35.0, 1.0, 500.0);
    if (!dlg.Run()) {
        return;
    }
    auto f = NewFeature(document::FeatureType::LoftCircles, "Loft");
    f.origin = FreeSpot(std::max(bottom->value(), top->value()));
    f.plane.origin = f.origin; // The document places a loft by its plane, not by its origin.
    f.parameters = {
        {document::param::kRadiusBottom, bottom->value()},
        {document::param::kRadiusTop, top->value()},
        {document::param::kHeight, height->value()},
    };
    Commit(f, tr("Created Loft feature (R%1 -> R%2, H%3 mm).")
                  .arg(bottom->value(), 0, 'f', 1)
                  .arg(top->value(), 0, 'f', 1)
                  .arg(height->value(), 0, 'f', 1));
}

void DesktopWorkspace::OnAddBox() {
    auto f = NewFeature(document::FeatureType::Box, "Box");
    f.parameters = {{document::param::kDx, 40.0}, {document::param::kDy, 40.0}, {document::param::kDz, 30.0}};
    f.origin = FreeSpot();
    Commit(f, tr("Created box."));
}

void DesktopWorkspace::OnAddCylinder() {
    auto f = NewFeature(document::FeatureType::Cylinder, "Cylinder");
    f.parameters = {{document::param::kRadius, 18.0}, {document::param::kHeight, 45.0}};
    f.origin = FreeSpot(18.0);
    Commit(f, tr("Created cylinder."));
}

void DesktopWorkspace::OnPushPullSelected() {
    ParameterDialog dlg(tr("Move Face"), this);
    AddPick(dlg, viewport::SelectionKind::Face, tr("Face:"), tr("Select a flat face"), false);
    const auto* offset = dlg.AddLength(QStringLiteral("offset"), tr("Distance (negative goes in):"), 5.0, -kReach, kReach);
    if (!dlg.Run()) {
        return;
    }
    auto f = OnSelectedFace(document::FeatureType::PushPullFace, "Move Face");
    f.parameters = {{document::param::kOffset, offset->value()}};
    Commit(f, tr("Moved the face by %1 mm.").arg(offset->value()));
}

void DesktopWorkspace::OnFilletSelected() {
    ParameterDialog dlg(tr("Fillet"), this);
    AddPick(dlg, viewport::SelectionKind::Edge, tr("Edges:"), tr("Select one or more edges"), true);
    const auto* radius = dlg.AddLength(QStringLiteral("radius"), tr("Radius:"), 2.0, 0.01, kReach);
    if (!dlg.Run()) {
        return;
    }
    auto f = NewFeature(document::FeatureType::Fillet, "Fillet");
    f.targetBodyId = selection_.bodyId;
    f.targetEdgeIds = SelectedIds();
    f.parameters = {{document::param::kRadius, radius->value()}};
    Commit(f, tr("Rounded %1 edges.").arg(f.targetEdgeIds.size()));
}

void DesktopWorkspace::OnChamferSelected() {
    ParameterDialog dlg(tr("Chamfer"), this);
    AddPick(dlg, viewport::SelectionKind::Edge, tr("Edges:"), tr("Select one or more edges"), true);
    const auto* distance = dlg.AddLength(QStringLiteral("distance"), tr("Distance:"), 2.0, 0.01, kReach);
    if (!dlg.Run()) {
        return;
    }
    auto f = NewFeature(document::FeatureType::Chamfer, "Chamfer");
    f.targetBodyId = selection_.bodyId;
    f.targetEdgeIds = SelectedIds();
    f.parameters = {{document::param::kDistance, distance->value()}};
    Commit(f, tr("Beveled %1 edges.").arg(f.targetEdgeIds.size()));
}

void DesktopWorkspace::OnShellSelected() {
    ParameterDialog dlg(tr("Shell"), this);
    AddPick(dlg, viewport::SelectionKind::Face, tr("Open faces:"), tr("Select one or more faces to leave open"), true);
    const auto* thickness = dlg.AddLength(QStringLiteral("thickness"), tr("Wall thickness:"), 2.0, 0.01, 1000.0);
    if (!dlg.Run()) {
        return;
    }
    auto f = NewFeature(document::FeatureType::Shell, "Shell");
    f.targetBodyId = selection_.bodyId;
    f.targetFaceIds = SelectedIds();
    f.parameters = {{document::param::kThickness, -thickness->value()}}; // Inwards
    Commit(f, tr("Hollowed the body out, with walls of %1 mm.").arg(thickness->value()));
}

void DesktopWorkspace::OnDeleteFaceHeal() {
    if (selection_.kind != viewport::SelectionKind::Face) {
        ParameterDialog dlg(tr("Delete Face"), this);
        AddPick(dlg, viewport::SelectionKind::Face, tr("Faces:"), tr("Select faces, for example of a fillet or a hole"), true);
        if (!dlg.Run()) {
            return;
        }
    }
    auto f = NewFeature(document::FeatureType::DeleteFaces, "Delete Face");
    f.targetBodyId = selection_.bodyId;
    f.targetFaceIds = SelectedIds();
    Commit(f, tr("Deleted the faces and closed the gap."));
}

void DesktopWorkspace::OnHoleWizard() {
    ParameterDialog dlg(tr("Hole"), this);
    AddPick(dlg, viewport::SelectionKind::Face, tr("Face:"), tr("Select a flat face"), false);
    const auto* type = dlg.AddChoice(
        QStringLiteral("type"), tr("Type:"),
        {tr("Simple"), tr("Counterbore"), tr("Countersink"), tr("Clearance for a metric screw")});
    const auto* extent = dlg.AddChoice(QStringLiteral("extent"), tr("Extent:"), {tr("To a depth"), tr("Through all")});
    const auto* diameter = dlg.AddLength(QStringLiteral("diameter"), tr("Diameter:"), 6.0, 0.1, 1000.0);
    auto* depth = dlg.AddLength(QStringLiteral("depth"), tr("Depth:"), 12.0, 0.1, kReach);
    auto* headDiameter = dlg.AddLength(QStringLiteral("headDiameter"), tr("Head diameter:"), 12.0, 0.1, 1000.0);
    auto* headDepth = dlg.AddLength(QStringLiteral("headDepth"), tr("Head depth:"), 6.0, 0.1, 1000.0);
    auto* headAngle = dlg.AddAngle(QStringLiteral("headAngle"), tr("Head angle:"), 90.0, 20.0, 160.0);
    const auto* u = dlg.AddLength(QStringLiteral("offsetU"), tr("Offset along 1:"), 0.0, -kReach, kReach);
    const auto* v = dlg.AddLength(QStringLiteral("offsetV"), tr("Offset along 2:"), 0.0, -kReach, kReach);
    // Only what the type of hole uses can be filled in.
    const auto update = [type, extent, depth, headDiameter, headDepth, headAngle]() {
        depth->setEnabled(extent->currentIndex() == 0);
        headDiameter->setEnabled(type->currentIndex() == 1 || type->currentIndex() == 2);
        headDepth->setEnabled(type->currentIndex() == 1);
        headAngle->setEnabled(type->currentIndex() == 2);
    };
    connect(&dlg, &ParameterDialog::ValueChanged, this, update);
    update();
    if (!dlg.Run()) {
        return;
    }
    auto f = OnSelectedFace(document::FeatureType::Hole, "Hole");
    f.parameters = {{document::param::kKind, type->currentIndex()},
                    {document::param::kDiameter, diameter->value()},
                    {document::param::kThroughAll, extent->currentIndex()},
                    {document::param::kDepth, depth->value()},
                    {document::param::kHeadDiameter, headDiameter->value()},
                    {document::param::kHeadDepth, headDepth->value()},
                    {document::param::kHeadAngleDeg, headAngle->value()},
                    {document::param::kOffsetU, u->value()},
                    {document::param::kOffsetV, v->value()}};
    Commit(f, tr("Created hole."));
}

void DesktopWorkspace::OnDraft() {
    ParameterDialog dlg(tr("Face Draft"), this);
    AddPick(dlg, viewport::SelectionKind::Face, tr("Face:"), tr("Select a flat side face"), false);
    const auto* angle = dlg.AddAngle(QStringLiteral("angle"), tr("Draft angle:"), 3.0, 0.5, 45.0);
    const auto* axis = AddAxisChoice(dlg, tr("Pull direction:"));
    if (!dlg.Run()) {
        return;
    }
    auto f = OnSelectedFace(document::FeatureType::Draft, "Draft");
    f.parameters = {{document::param::kAngleDeg, angle->value()},
                    {document::param::kAxis, axis->currentIndex()}};
    Commit(f, tr("Drafted the face by %1 deg.").arg(angle->value(), 0, 'f', 1));
}

void DesktopWorkspace::OnThread() {
    ParameterDialog dlg(tr("Thread"), this);
    AddPick(dlg, viewport::SelectionKind::Face, tr("Face:"), tr("Select a round face, such as a hole or a shaft"), false);
    const auto* standard = dlg.AddChoice(QStringLiteral("standard"), tr("Standard:"),
                                         {tr("ISO Metric Profile"), tr("ANSI Unified Screw Threads")});
    const auto* pitch = dlg.AddLength(QStringLiteral("pitch"), tr("Pitch:"), 1.25, 0.2, 10.0);
    const auto* length = dlg.AddLength(QStringLiteral("length"), tr("Length:"), 10.0, 0.5, 1000.0);
    if (!dlg.Run()) {
        return;
    }
    auto f = OnSelectedFace(document::FeatureType::Thread, "Thread");
    f.parameters = {{document::param::kStandard, standard->currentIndex()},
                    {document::param::kPitch, pitch->value()},
                    {document::param::kLength, length->value()}};
    Commit(f, tr("Added the thread to the history. The solid keeps its smooth face."));
}

void DesktopWorkspace::OnRib() {
    ParameterDialog dlg(tr("Rib"), this);
    AddPick(dlg, viewport::SelectionKind::Face, tr("Face:"), tr("Select the flat face the rib stands on"), false);
    const auto* length = dlg.AddLength(QStringLiteral("length"), tr("Length:"), 30.0, 1.0, 1000.0);
    const auto* thickness = dlg.AddLength(QStringLiteral("thickness"), tr("Thickness:"), 4.0, 0.5, 50.0);
    const auto* height = dlg.AddLength(QStringLiteral("depth"), tr("Height:"), 12.0, 1.0, 200.0);
    const auto* angle = dlg.AddAngle(QStringLiteral("angle"), tr("Turn on the face:"), 0.0, -180.0, 180.0);
    if (!dlg.Run()) {
        return;
    }
    auto f = OnSelectedFace(document::FeatureType::Rib, "Rib");
    f.parameters = {{document::param::kLength, length->value()},
                    {document::param::kThickness, thickness->value()},
                    {document::param::kDepth, height->value()},
                    {document::param::kAngleDeg, angle->value()}};
    Commit(f, tr("Created rib."));
}

void DesktopWorkspace::OnEditFeature() {
    const QString focused = FocusedFeature();
    const QString feature = focused.isEmpty() ? FeatureOfSelection() : focused;
    if (feature.isEmpty()) {
        Refuse(tr("Select a face or a feature in the browser first. It needs values to edit."));
        return;
    }
    EditFeature(feature);
}

void DesktopWorkspace::OnWorkPlane() {
    ParameterDialog dlg(tr("Work Plane"), this);
    const bool onFace = selection_.kind == viewport::SelectionKind::Face;
    QStringList bases{tr("YZ Plane"), tr("XZ Plane"), tr("XY Plane")};
    if (onFace) {
        bases << tr("The selected face");
    }
    auto* base = dlg.AddChoice(QStringLiteral("base"), tr("Parallel to:"), bases);
    base->setCurrentIndex(onFace ? 3 : 2);
    const auto* offset = dlg.AddLength(QStringLiteral("offset"), tr("Offset:"), 10.0, -1000.0, 1000.0);
    if (!dlg.Run()) {
        return;
    }
    auto f = base->currentIndex() == 3 ? OnSelectedFace(document::FeatureType::WorkPlane, "Work Plane")
                                       : NewFeature(document::FeatureType::WorkPlane, "Work Plane");
    if (base->currentIndex() < 3) {
        f.parameters[document::param::kPlane] = base->currentIndex();
    }
    f.parameters[document::param::kOffset] = offset->value();
    Commit(f, tr("Created work plane. Mirror can use it."));
}

void DesktopWorkspace::OnWorkAxis() {
    ParameterDialog dlg(tr("Work Axis"), this);
    const bool onFace = selection_.kind == viewport::SelectionKind::Face;
    QStringList bases{tr("X Axis"), tr("Y Axis"), tr("Z Axis")};
    if (onFace) {
        bases << tr("Axis of the selected round face");
    }
    auto* base = dlg.AddChoice(QStringLiteral("base"), tr("Direction:"), bases);
    base->setCurrentIndex(onFace ? 3 : 2);
    const auto* x = dlg.AddLength(QStringLiteral("x"), tr("Through X:"), 0.0, -10000.0, 10000.0);
    const auto* y = dlg.AddLength(QStringLiteral("y"), tr("Through Y:"), 0.0, -10000.0, 10000.0);
    const auto* z = dlg.AddLength(QStringLiteral("z"), tr("Through Z:"), 0.0, -10000.0, 10000.0);
    if (!dlg.Run()) {
        return;
    }
    auto f = base->currentIndex() == 3 ? OnSelectedFace(document::FeatureType::WorkAxis, "Work Axis")
                                       : NewFeature(document::FeatureType::WorkAxis, "Work Axis");
    if (base->currentIndex() < 3) {
        f.parameters = {{document::param::kAxis, base->currentIndex()},
                        {document::param::kDx, x->value()},
                        {document::param::kDy, y->value()},
                        {document::param::kDz, z->value()}};
    }
    Commit(f, tr("Created work axis. Circular Pattern can use it."));
}

void DesktopWorkspace::OnWorkPoint() {
    ParameterDialog dlg(tr("Work Point"), this);
    const auto* x = dlg.AddLength(QStringLiteral("x"), tr("X:"), 0.0, -10000.0, 10000.0);
    const auto* y = dlg.AddLength(QStringLiteral("y"), tr("Y:"), 0.0, -10000.0, 10000.0);
    const auto* z = dlg.AddLength(QStringLiteral("z"), tr("Z:"), 0.0, -10000.0, 10000.0);
    if (!dlg.Run()) {
        return;
    }
    auto f = NewFeature(document::FeatureType::WorkPoint, "Work Point");
    f.parameters = {{document::param::kDx, x->value()},
                    {document::param::kDy, y->value()},
                    {document::param::kDz, z->value()}};
    Commit(f, tr("Created work point."));
}

void DesktopWorkspace::OnRectangularPattern() {
    const auto body = TargetBody(tr("Select the body to pattern"));
    if (!body) {
        return;
    }
    ParameterDialog dlg(tr("Rectangular Pattern"), this);
    const auto* countX = dlg.AddCount(QStringLiteral("countX"), tr("Count X:"), 3, 1, 20);
    const auto* spacingX = dlg.AddLength(QStringLiteral("spacingX"), tr("Spacing X:"), 50.0, -1000.0, 1000.0);
    const auto* countY = dlg.AddCount(QStringLiteral("countY"), tr("Count Y:"), 2, 1, 20);
    const auto* spacingY = dlg.AddLength(QStringLiteral("spacingY"), tr("Spacing Y:"), 50.0, -1000.0, 1000.0);
    if (!dlg.Run()) {
        return;
    }
    auto f = NewFeature(document::FeatureType::PatternRectangular, "Rectangular Pattern");
    f.targetBodyId = *body;
    f.parameters = {{document::param::kCountX, countX->value()},
                    {document::param::kSpacingX, spacingX->value()},
                    {document::param::kCountY, countY->value()},
                    {document::param::kSpacingY, spacingY->value()}};
    Commit(f, tr("Patterned the body %1 × %2.").arg(countX->value()).arg(countY->value()));
}

void DesktopWorkspace::OnCircularPattern() {
    const auto body = TargetBody(tr("Select the body to pattern"));
    if (!body) {
        return;
    }
    ParameterDialog dlg(tr("Circular Pattern"), this);
    const auto* count = dlg.AddCount(QStringLiteral("count"), tr("Placement Count:"), 6, 2, 36);
    const auto* angle = dlg.AddAngle(QStringLiteral("angle"), tr("Total Angle:"), 360.0, 10.0, 360.0);
    auto* axis = AddAxisChoice(dlg, tr("Around:"));
    AddReferences(axis, document::FeatureType::WorkAxis);
    if (!dlg.Run()) {
        return;
    }
    auto f = NewFeature(document::FeatureType::PatternCircular, "Circular Pattern");
    f.targetBodyId = *body;
    f.referenceFeatureId = axis->currentData().toString().toStdString();
    f.parameters = {{document::param::kCount, count->value()},
                    {document::param::kAngleDeg, angle->value()}};
    if (f.referenceFeatureId.empty()) {
        f.parameters[document::param::kAxis] = axis->currentIndex();
    }
    Commit(f, tr("Patterned the body %1 times.").arg(count->value()));
}

void DesktopWorkspace::OnMirror() {
    const auto body = TargetBody(tr("Select the body to mirror"));
    if (!body) {
        return;
    }
    ParameterDialog dlg(tr("Mirror"), this);
    auto* plane = dlg.AddChoice(QStringLiteral("plane"), tr("Mirror Plane:"),
                                {tr("YZ Plane (X=0)"), tr("XZ Plane (Y=0)"), tr("XY Plane (Z=0)")});
    AddReferences(plane, document::FeatureType::WorkPlane);
    if (!dlg.Run()) {
        return;
    }
    auto f = NewFeature(document::FeatureType::Mirror, "Mirror");
    f.targetBodyId = *body;
    f.referenceFeatureId = plane->currentData().toString().toStdString();
    if (f.referenceFeatureId.empty()) {
        f.parameters[document::param::kPlane] = plane->currentIndex();
    }
    Commit(f, tr("Mirrored the body across %1.").arg(plane->currentText()));
}

QComboBox* DesktopWorkspace::AddAxisChoice(ParameterDialog& dialog, const QString& label) const {
    auto* axis = dialog.AddChoice(QStringLiteral("axis"), label, {tr("X Axis"), tr("Y Axis"), tr("Z Axis")});
    axis->setCurrentIndex(2);
    return axis;
}

void DesktopWorkspace::AddReferences(QComboBox* choice, document::FeatureType type) const {
    for (const auto& f : session_.ListFeatures()) {
        if (f.type == type && !f.suppressed) {
            choice->addItem(QString::fromStdString(f.name + " (" + f.id + ")"), QString::fromStdString(f.id));
        }
    }
}

} // namespace spark3d::ui::desktop
