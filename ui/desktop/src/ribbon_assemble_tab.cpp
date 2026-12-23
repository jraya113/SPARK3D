#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "parameter_dialog.hpp"
#include "ribbon_builder.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/mesh_shape.hpp"

#ifdef SPARK3D_HAS_PRESENTATION
#include "spark3d/presentation/presentation_engine.hpp"
#endif

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QMessageBox>
#include <QTabWidget>
#include <QToolButton>

#include <optional>

namespace spark3d::ui::desktop {

void DesktopWorkspace::BuildAssembleTab() {
    const auto large = [this](const RibbonItem& item) -> QWidget* { return MakeLargeButton(this, item); };
    const auto small = [this](const std::vector<RibbonItem>& items) -> QWidget* { return MakeSmallButtons(this, items); };
    ribbon_->addTab(
        MakeRibbonTab(
            ribbon_,
            {{tr("Component"),
              {large(CommandItem("placeButton", tr("Place"), "asm.place", tr("Adds a part that is saved in its own file"))),
               large(CommandItem("createPartButton", tr("Create"), "asm.create", tr("Makes a new part here, with the assembly around it"))),
               large({QStringLiteral("fastenerButton"), tr("Content\nCenter"), QStringLiteral("fastener"),
                      [this]() { OnPlaceFastener(); }, tr("Adds a standard bolt, nut, washer, pin, rivet, steel section or bearing")}),
               large(CommandItem("editInPlaceButton", tr("Edit\nin Place"), "asm.edit_in_place",
                                 tr("Changes the selected part with the assembly around it"))),
               small({CommandItem("openPartButton", tr("Open Part"), "asm.open_part",
                                  tr("Opens the file of the selected part, to change it")),
                      CommandItem("returnToAssemblyButton", tr("Return"), "asm.return",
                                  tr("Goes back to the assembly that the part was opened from")),
                      CommandItem("replaceComponentButton", tr("Replace"), "asm.replace",
                                  tr("Puts another part in the place of the selected one"))}),
               small({CommandItem("makePartButton", tr("Make Part"), "asm.make_part",
                                  tr("Turns a body that was modeled here into a part with a file of its own")),
                      CommandItem("surroundingsButton", tr("Show Assembly"), "asm.surroundings",
                                  tr("Shows or hides the assembly around the part that you edit in place"))})}},
             {tr("Position"),
              {small({CommandItem("freeMoveButton", tr("Free Move"), "asm.free_move",
                                  tr("Takes a part out of the way, whatever holds it, until the next update")),
                      CommandItem("freeRotateButton", tr("Free Rotate"), "asm.free_rotate",
                                  tr("Turns a part by hand, whatever holds it, until the next update")),
                      CommandItem("gridSnapButton", tr("Grid Snap"), "asm.grid_snap",
                                  tr("Moves and turns the selected part in steps"))})}},
             {tr("Pattern"),
              {small({CommandItem("assemblyPatternButton", tr("Rectangular"), "model.pattern_rect",
                                  tr("Repeats a part in rows and columns")),
                      CommandItem("assemblyCircularButton", tr("Circular"), "model.pattern_circ",
                                  tr("Repeats a part around an axis")),
                      CommandItem("assemblyMirrorButton", tr("Mirror"), "model.mirror",
                                  tr("Adds the opposite hand of a part across a plane"))}),
               large(CommandItem("patternFollowButton", tr("Follow\nPattern"), "asm.pattern_follow",
                                 tr("Repeats a part at every place of a pattern in another part"))),
               large(CommandItem("copyWithJointsButton", tr("Copy with\nJoints"), "asm.copy_with_joints",
                                 tr("Copies the selected parts together with what holds them")))}},
             {tr("Relationships"),
              {large(CommandItem("assembleButton", tr("Assemble"), "asm.assemble", tr("Holds two parts together with two clicks"))),
               large({QStringLiteral("constrainButton"), tr("Constrain"), QStringLiteral("constrain"),
                      [this]() { ExecuteRegistryCommand(QStringLiteral("asm.align")); },
                      tr("Holds two parts together at their faces, axes or edges"), QStringLiteral("asm.align")}),
               large(CommandItem("jointButton", tr("Joint"), "asm.joint", tr("Connects two parts so that they can still move"))),
               large({QStringLiteral("motionButton"), tr("Motion"), QStringLiteral("motion"),
                      [this]() { OnMotion(); }, tr("Links the motion of parts: gears, racks, screws, cams and slots")}),
               small({CommandItem("asBuiltJointButton", tr("As-built Joint"), "asm.as_built_joint",
                                  tr("Joins two parts where they are, without moving them")),
                      CommandItem("rigidGroupButton", tr("Rigid Group"), "asm.rigid_group",
                                  tr("Keeps parts in their places to each other, so that they move as one")),
                      CommandItem("jointOriginButton", tr("Joint Origin"), "asm.joint_origin",
                                  tr("Adds a place for joints, also where there is no face or edge"))}),
               large(CommandItem("connectIMatesButton", tr("Connect\niMates"), "asm.connect_imates",
                                 tr("Holds parts together wherever their iMates have the same name"))),
               large(CommandItem("contactSetButton", tr("Contact\nSet"), "asm.contact_set",
                                 tr("Lets moving parts stop when they touch"))),
               small({CommandItem("showRelationsButton", tr("Show"), "asm.show_relationships",
                                  tr("Shows signs for the relationships of the selected parts, or of all")),
                      CommandItem("showSickButton", tr("Show Sick"), "asm.show_sick", tr("Shows only the relationships that are broken")),
                      CommandItem("hideRelationsButton", tr("Hide All"), "asm.hide_relationships", tr("Takes the signs away"))})}},
             {tr("Inspect"),
              {large(CommandItem("explodeButton", tr("Exploded\nView"), "asm.explode",
                                 tr("Draws the parts apart, to show how they go together"))),
               large({QStringLiteral("interferenceButton"), tr("Interference"), QStringLiteral("interference"),
                      [this]() { OnAnalyzeInterference(); }, tr("Finds bodies that overlap")}),
               large(CommandItem("fastenerStackButton", tr("Fastener\nStacks"), "asm.fastener_stack",
                                 tr("Checks the length, washers and nut of each screw")))}},
             {tr("Modify"),
              {large(CommandItem("cutPartsButton", tr("Cut\nParts"), "asm.cut_parts",
                                 tr("Drills or mills through several parts at once, such as after welding"))),
               large(CommandItem("adaptSizeButton", tr("Adapt\nSize"), "asm.adapt_size",
                                 tr("Lets a size of a part follow the parts around it")))}},
             {tr("Manage"),
              {large(CommandItem("updateComponentsButton", tr("Update\nParts"), "asm.update", tr("Takes over changes that were saved in the part files"))),
               large({QStringLiteral("bomButton"), tr("Bill of\nMaterials"), QStringLiteral("bill-of-materials"),
                      [this]() { OnShowBom(); }, tr("Lists the parts with their number and mass")}),
               small({CommandItem("newDesignViewButton", tr("New View"), "asm.new_view",
                                  tr("Keeps what is visible, its colors and the camera under a name")),
                      CommandItem("newPositionButton", tr("New Position"), "asm.new_position",
                                  tr("Keeps another position of the same parts, such as a door that is open"))}),
               large(CommandItem("simplifyButton", tr("Simplify"), "asm.simplify",
                                 tr("Saves one light part made from the assembly, without its inner details")))}}}),
        tr("Assemble"));
}

void DesktopWorkspace::OnConstrain() {
    if (HasComponents()) {
        HoldParts(document::ConstraintKind::Mate);
        return;
    }
    ParameterDialog dlg(tr("Place Constraint"), this);
    const auto* type = dlg.AddChoice(QStringLiteral("type"), tr("Constraint Type:"),
                                     {tr("Mate (face to face)"), tr("Flush (same direction)"), tr("Angle")});
    const auto faces = AddFacePair(dlg, true);
    if (!faces) {
        return;
    }
    const auto* offset = dlg.AddLength(QStringLiteral("offset"), tr("Offset (mate, flush):"), 0.0, -1000.0, 1000.0);
    const auto* angle = dlg.AddAngle(QStringLiteral("angle"), tr("Angle (angle):"), 0.0, 0.0, 180.0);
    if (!dlg.Run()) {
        return;
    }
    auto f = NewFeature(document::FeatureType::Mate, "Constraint");
    faces->ApplyTo(f);
    f.parameters = {{document::param::kKind, type->currentIndex()},
                    {document::param::kOffset, offset->value()},
                    {document::param::kAngleDeg, angle->value()}};
    Commit(f, tr("Moved %1 to meet the constraint.").arg(QString::fromStdString(f.targetBodyId)));
}

void DesktopWorkspace::OnMotion() {
    if (!HasComponents()) {
        Refuse(tr("Place parts and connect them with joints first."));
        return;
    }
    HoldParts(document::ConstraintKind::Gear);
}

void DesktopWorkspace::OnJoint() {
    if (HasComponents()) {
        HoldParts(document::ConstraintKind::Rotational);
        return;
    }
    ParameterDialog dlg(tr("Place Joint"), this);
    const auto* type = dlg.AddChoice(QStringLiteral("type"), tr("Joint Type:"),
                                     {tr("Rigid (0 DOF)"), tr("Rotational (1 DOF)"), tr("Slider (1 DOF)"), tr("Cylindrical (2 DOF)")});
    const auto faces = AddFacePair(dlg, false);
    if (!faces) {
        return;
    }
    const auto* offset = dlg.AddLength(QStringLiteral("offset"), tr("Slide (slider, cylindrical):"), 0.0, -1000.0, 1000.0);
    const auto* angle = dlg.AddAngle(QStringLiteral("angle"), tr("Turn (rotational, cylindrical):"), 0.0, -360.0, 360.0);
    if (!dlg.Run()) {
        return;
    }
    auto f = NewFeature(document::FeatureType::Joint, "Joint");
    faces->ApplyTo(f);
    f.parameters = {{document::param::kKind, type->currentIndex()},
                    {document::param::kOffset, offset->value()},
                    {document::param::kAngleDeg, angle->value()}};
    Commit(f, tr("Joined %1 to %2.")
                  .arg(QString::fromStdString(f.targetBodyId), QString::fromStdString(f.toolBodyId)));
}

void DesktopWorkspace::FacePair::ApplyTo(document::FeatureNode& f) const {
    const auto a = fixed->currentData().toStringList();
    const auto b = moving->currentData().toStringList();
    f.toolBodyId = a.at(0).toStdString();
    f.toolFaceId = a.at(1).toStdString();
    f.targetBodyId = b.at(0).toStdString();
    f.targetFaceId = b.at(1).toStdString();
}

std::optional<DesktopWorkspace::FacePair> DesktopWorkspace::AddFacePair(ParameterDialog& dialog, bool flatOnly) {
    const auto bodies = session_.ListBodies();
    if (bodies.size() < 2) {
        Refuse(tr("Add at least 2 bodies first."));
        return std::nullopt;
    }
    dialog.SetSection(ParameterDialog::Section::Input);
    FacePair pair{dialog.AddChoice(QStringLiteral("fixedFace"), tr("Face that stays:"), {}),
                  dialog.AddChoice(QStringLiteral("movingFace"), tr("Face that moves:"), {})};
    int firstOfSecondBody = 0;
    for (const auto& body : bodies) {
        const auto bodyId = QString::fromStdString(body.id);
        if (body.id == bodies[1].id) {
            firstOfSecondBody = pair.moving->count();
        }
        for (const auto& face : session_.ListFaces(body.id)) {
            const bool flat = face.info.surfaceType == kernel::FaceSurfaceType::Plane;
            const bool round = face.info.surfaceType == kernel::FaceSurfaceType::Cylinder;
            if (!flat && (flatOnly || !round)) {
                continue;
            }
            const auto faceId = QString::fromStdString(face.id);
            const auto& n = face.info.normal;
            const QString label =
                flat ? tr("%1: flat, facing (%2, %3, %4)")
                           .arg(faceId).arg(n.x, 0, 'f', 1).arg(n.y, 0, 'f', 1).arg(n.z, 0, 'f', 1)
                     : tr("%1: round").arg(faceId);
            pair.fixed->addItem(label, QStringList{bodyId, faceId});
            pair.moving->addItem(label, QStringList{bodyId, faceId});
        }
    }
    dialog.SetSection(ParameterDialog::Section::Behavior);
    pair.moving->setCurrentIndex(firstOfSecondBody);
    if (selection_.kind == viewport::SelectionKind::Face) {
        const int selected = pair.fixed->findData(
            QStringList{QString::fromStdString(selection_.bodyId), QString::fromStdString(selection_.subId)});
        if (selected >= 0) {
            pair.fixed->setCurrentIndex(selected);
            if (selection_.bodyId == bodies[1].id) {
                pair.moving->setCurrentIndex(0);
            }
        }
    }
    return pair;
}

void DesktopWorkspace::OnAnalyzeInterference() {
#ifdef SPARK3D_HAS_PRESENTATION
    const auto bodies = session_.ListBodies();
    if (bodies.size() < 2) {
        QMessageBox::information(this, tr("Analyze Interference"),
            tr("Add at least 2 solid bodies to check for interference."));
        return;
    }
    QString report;
    int collisions = 0;
    for (std::size_t i = 0; i < bodies.size(); ++i) {
        const auto si = session_.GetBodyShape(bodies[i].id);
        if (!si) continue;
        if (kernel::IsMesh(si.value)) {
            report += tr("%1 is a mesh and was not checked.").arg(QString::fromStdString(bodies[i].id)) + QLatin1Char('\n');
            continue;
        }
        for (std::size_t j = i + 1; j < bodies.size(); ++j) {
            const auto sj = session_.GetBodyShape(bodies[j].id);
            if (!sj || kernel::IsMesh(sj.value)) continue;
            const auto res = presentation::PresentationEngine::CheckClearance(
                si.value, sj.value, bodies[i].id, bodies[j].id, 0.0);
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
}

} // namespace spark3d::ui::desktop
