#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "parameter_dialog.hpp"
#include "ribbon_builder.hpp"
#include "spark3d/document/feature_params.hpp"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QTabWidget>
#include <QToolButton>

#include <algorithm>
#include <numbers>

namespace spark3d::ui::desktop {

void DesktopWorkspace::BuildPartTab() {
    const auto large = [this](const char* name, const QString& text, const char* icon, auto onClick) {
        return MakeLargeButton(this, {QString::fromLatin1(name), text, QString::fromLatin1(icon), onClick});
    };
    ribbon_->addTab(
        MakeRibbonTab(
            ribbon_,
            {{tr("Sketch"),
              {large("startSketchButton", tr("Start 2D\nSketch"), "sketch", [this]() {
                  OnStartFaceSketch();
                  EnterContextualSketchTab();
              })}},
             {tr("Create"),
              {large("extrudeButton", tr("Extrude"), "extrude", [this]() { OnPushPullSelected(); }),
               large("revolveButton", tr("Revolve"), "revolve", [this]() { OnRevolve(); }),
               large("sweepButton", tr("Sweep"), "sweep", [this]() { OnSweep(); }),
               large("loftButton", tr("Loft"), "loft", [this]() { OnLoft(); }),
               large("boxButton", tr("Box"), "box", [this]() { OnAddBox(); }),
               large("cylinderButton", tr("Cylinder"), "cylinder", [this]() { OnAddCylinder(); })}},
             {tr("Modify"),
              {large("holeButton", tr("Hole"), "hole", [this]() { OnHoleWizard(); }),
               large("filletButton", tr("Fillet"), "fillet", [this]() { OnFilletSelected(); }),
               large("chamferButton", tr("Chamfer"), "chamfer", [this]() { OnChamferSelected(); }),
               large("shellButton", tr("Shell"), "shell", [this]() { OnShellSelected(); }),
               large("deleteFaceButton", tr("Delete\nFace"), "delete", [this]() { OnDeleteFaceHeal(); }),
               MakeSmallButtons(
                   this,
                   {{QStringLiteral("draftButton"), tr("Draft"), QStringLiteral("plane"), [this]() { OnDraft(); }},
                    {QStringLiteral("threadButton"), tr("Thread"), QStringLiteral("hole"), [this]() { OnThread(); }},
                    {QStringLiteral("ribButton"), tr("Rib"), QStringLiteral("box"), [this]() { OnRib(); }}})}},
             {tr("Work Features"),
              {MakeSmallButtons(
                  this,
                  {{QStringLiteral("workPlaneButton"), tr("Plane"), QStringLiteral("plane"), [this]() { OnWorkPlane(); }},
                   {QStringLiteral("workAxisButton"), tr("Axis"), QStringLiteral("axis"), [this]() { OnWorkAxis(); }},
                   {QStringLiteral("workPointButton"), tr("Point"), QStringLiteral("circle"), [this]() { OnWorkPoint(); }}})}},
             {tr("Pattern"),
              {MakeSmallButtons(
                  this,
                  {{QStringLiteral("rectangularPatternButton"), tr("Rectangular"), QStringLiteral("box"), [this]() { OnRectangularPattern(); }},
                   {QStringLiteral("circularPatternButton"), tr("Circular"), QStringLiteral("cylinder"), [this]() { OnCircularPattern(); }},
                   {QStringLiteral("mirrorButton"), tr("Mirror"), QStringLiteral("mirror"), [this]() { OnMirror(); }}})}},
             {tr("Manage"),
              {large("parametersButton", tr("fx\nParams"), "fx", [this]() { OnShowParameterTable(); }),
               large("exportStlButton", tr("Export\nSTL"), "stl", [this]() { OnExportStl(); })}},
             {tr("History"),
              {large("undoButton", tr("Undo"), "undo", [this]() { OnUndo(); }),
               large("redoButton", tr("Redo"), "redo", [this]() { OnRedo(); })}}}),
        tr("3D Model"));
}

void DesktopWorkspace::OnRevolve() {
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
    if (!RequireSelection(viewport::SelectionKind::Face, tr("Select a planar face first."))) {
        return;
    }
    Report(session_.PushPullFace(selection_.bodyId, selection_.subId, offsetSpin_->value()),
           tr("Face push/pull committed."));
}

void DesktopWorkspace::OnFilletSelected() {
    if (!RequireSelection(viewport::SelectionKind::Edge, tr("Select an edge first."))) {
        return;
    }
    Report(session_.FilletEdges(selection_.bodyId, {selection_.subId}, filletSpin_->value()),
           tr("Fillet committed."));
}

void DesktopWorkspace::OnChamferSelected() {
    if (!RequireSelection(viewport::SelectionKind::Edge, tr("Select an edge first."))) {
        return;
    }
    Report(session_.ChamferEdges(selection_.bodyId, {selection_.subId}, chamferSpin_->value()),
           tr("Chamfer committed."));
}

void DesktopWorkspace::OnShellSelected() {
    if (!RequireSelection(viewport::SelectionKind::Face, tr("Select an opening face first to Shell."))) {
        return;
    }
    ParameterDialog dlg(tr("Shell"), this);
    const auto* thickness = dlg.AddLength(QStringLiteral("thickness"), tr("Wall Thickness:"), 2.0, 0.2, 50.0);
    if (!dlg.Run()) {
        return;
    }
    Report(session_.ShellBody(selection_.bodyId, {selection_.subId}, -thickness->value()),
           tr("Shell applied (%1 mm wall thickness).").arg(thickness->value()));
}

void DesktopWorkspace::OnDeleteFaceHeal() {
    if (!RequireSelection(viewport::SelectionKind::Face,
                          tr("Select a face first, for example of a fillet or a hole."))) {
        return;
    }
    Report(session_.DeleteFacesAndHeal(selection_.bodyId, {selection_.subId}),
           tr("Deleted the face and healed the solid."));
}

void DesktopWorkspace::OnHoleWizard() {
    if (!RequireSelection(viewport::SelectionKind::Face, tr("Select a flat face for the hole first."))) {
        return;
    }
    ParameterDialog dlg(tr("Hole"), this);
    const auto* type = dlg.AddChoice(
        QStringLiteral("type"), tr("Type:"),
        {tr("Simple"), tr("Counterbore"), tr("Countersink"), tr("Clearance for a metric screw")});
    const auto* diameter = dlg.AddLength(QStringLiteral("diameter"), tr("Diameter or screw size:"), 6.0, 1.0, 100.0);
    const auto* extent = dlg.AddChoice(QStringLiteral("extent"), tr("Extent:"), {tr("To a depth"), tr("Through all")});
    const auto* depth = dlg.AddLength(QStringLiteral("depth"), tr("Depth:"), 12.0, 0.1, 1000.0);
    const auto* headDiameter = dlg.AddLength(QStringLiteral("headDiameter"), tr("Head diameter (bore or sink):"), 12.0, 1.0, 200.0);
    const auto* headDepth = dlg.AddLength(QStringLiteral("headDepth"), tr("Head depth (counterbore):"), 6.0, 0.1, 200.0);
    const auto* headAngle = dlg.AddAngle(QStringLiteral("headAngle"), tr("Head angle (countersink):"), 90.0, 20.0, 160.0);
    const auto* u = dlg.AddLength(QStringLiteral("offsetU"), tr("Offset from face center, 1st direction:"), 0.0, -1000.0, 1000.0);
    const auto* v = dlg.AddLength(QStringLiteral("offsetV"), tr("Offset from face center, 2nd direction:"), 0.0, -1000.0, 1000.0);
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
    if (!RequireSelection(viewport::SelectionKind::Face, tr("Select a flat side face to draft first."))) {
        return;
    }
    ParameterDialog dlg(tr("Face Draft"), this);
    const auto* angle = dlg.AddAngle(QStringLiteral("angle"), tr("Draft Angle:"), 3.0, 0.5, 45.0);
    const auto* axis = AddAxisChoice(dlg, tr("Pull Direction:"));
    if (!dlg.Run()) {
        return;
    }
    auto f = OnSelectedFace(document::FeatureType::Draft, "Draft");
    f.parameters = {{document::param::kAngleDeg, angle->value()},
                    {document::param::kAxis, axis->currentIndex()}};
    Commit(f, tr("Drafted the face by %1 deg.").arg(angle->value(), 0, 'f', 1));
}

void DesktopWorkspace::OnThread() {
    if (!RequireSelection(viewport::SelectionKind::Face,
                          tr("Select a cylindrical face, such as a hole or a shaft, first."))) {
        return;
    }
    ParameterDialog dlg(tr("Thread"), this);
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
    if (!RequireSelection(viewport::SelectionKind::Face, tr("Select the flat face the rib stands on first."))) {
        return;
    }
    ParameterDialog dlg(tr("Rib"), this);
    const auto* length = dlg.AddLength(QStringLiteral("length"), tr("Rib Length:"), 30.0, 1.0, 1000.0);
    const auto* thickness = dlg.AddLength(QStringLiteral("thickness"), tr("Rib Thickness:"), 4.0, 0.5, 50.0);
    const auto* height = dlg.AddLength(QStringLiteral("depth"), tr("Rib Height:"), 12.0, 1.0, 200.0);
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
    const auto body = TargetBody(tr("Select the body to pattern first."));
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
    const auto body = TargetBody(tr("Select the body to pattern first."));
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
    const auto body = TargetBody(tr("Select the body to mirror first."));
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
