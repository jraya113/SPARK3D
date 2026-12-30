#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "parameter_dialog.hpp"
#include "ribbon_builder.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/ui/shell/command_registry.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QTabWidget>
#include <QToolButton>

#include <algorithm>
#include <numbers>
#include <vector>

namespace spark3d::ui::desktop {

RibbonItem DesktopWorkspace::CommandItem(const char* name, const QString& text, const char* commandId,
                                         const QString& tip) {
    const auto* command = shell::CommandRegistry::Instance().FindById(commandId);
    const QString id = QString::fromLatin1(commandId);
    return {QString::fromLatin1(name), text, QString::fromStdString(command->iconName),
            [this, id]() { ExecuteRegistryCommand(id); }, tip, id}; // ApplyCustomization adds the keys.
}

void DesktopWorkspace::BuildPartTab() {
    const auto large = [this](const RibbonItem& item) -> QWidget* { return MakeLargeButton(this, item); };
    const auto small = [this](const std::vector<RibbonItem>& items) { return MakeSmallButtons(this, items); };
    ribbon_->addTab(
        MakeRibbonTab(
            ribbon_,
            {{tr("Sketch"),
              {large(CommandItem("startSketchButton", tr("Start 2D\nSketch"), "sketch.on_face",
                                 tr("Draws on a flat face or on a plane"))),
               new DropButton(this, tr("3D Sketch"),
                              {CommandItem("sketch3dButton", tr("3D Sketch"), "sketch.space", tr("Draws lines and curves anywhere in space")),
                               CommandItem("helixCurveButton", tr("Helical Curve"), "sketch.helix", tr("Adds a line that winds around an axis")),
                               CommandItem("projectSurfaceButton", tr("Project to Surface"), "sketch.project_surface",
                                           tr("Lays the lines of a sketch on the faces of a body")),
                               CommandItem("intersectionCurveButton", tr("Intersection Curve"), "sketch.crossing",
                                           tr("Adds the line where two shapes cross")),
                               CommandItem("bridgeCurveButton", tr("Bridge Curve"), "sketch.bridge",
                                           tr("Joins two edges or lines with a smooth curve"))})}},
             {tr("Primitives"),
              {small({{QStringLiteral("boxButton"), tr("Box"), QStringLiteral("box"), [this]() { OnAddBox(); },
                       tr("Click a plane, the center and a corner, then set the height")},
                      {QStringLiteral("cylinderButton"), tr("Cylinder"), QStringLiteral("cylinder"),
                       [this]() { OnAddCylinder(); }, tr("Click a plane, the center and the edge, then set the height")},
                      CommandItem("partFromDrawingButton", tr("From Drawing"), "model.from_drawing",
                                  tr("Makes a part from its front, top and side views in a sketch"))})}},
             {tr("Create"),
              {large(CommandItem("extrudeButton", tr("Extrude"), "model.extrude",
                                 tr("Gives a sketch depth. Without one, you draw it first"))),
               large(CommandItem("revolveButton", tr("Revolve"), "model.revolve", tr("Turns a sketch around an axis. Without one, you draw it first"))),
               small({CommandItem("sweepButton", tr("Sweep"), "model.sweep", tr("Moves a sketch along a path. Without a sketch, it uses a round profile")),
                      CommandItem("loftButton", tr("Loft"), "model.loft", tr("Blends sketches into each other. Without a sketch, it uses two circles")),
                      CommandItem("ribButton", tr("Rib"), "model.rib", tr("Adds a thin wall along a sketch line or on a flat face"))}),
               small({CommandItem("coilButton", tr("Coil"), "model.coil", tr("Winds a sketch around an axis")),
                      CommandItem("embossButton", tr("Emboss"), "model.emboss",
                                  tr("Raises or engraves a sketch or text on a face")),
                      CommandItem("deriveButton", tr("Derive"), "model.derive",
                                  tr("Takes over bodies, sketches or parameters of another file, and follows it"))})},
              true},
             {tr("Freeform"),
              {small({CommandItem("formButton", tr("Form"), "model.form", tr("Adds a smooth body that you pull into shape")),
                      CommandItem("editFormButton", tr("Edit Form"), "model.edit_form",
                                  tr("Moves, extrudes, sharpens or deletes faces and edges of a form")),
                      CommandItem("connectFacesButton", tr("Connect Faces"), "model.connect_faces",
                                  tr("Suggests shapes that join faces and go around other bodies"))})}},
             {tr("Modify"),
              {large(CommandItem("holeButton", tr("Hole"), "model.hole", tr("Drills into a flat face, or at the points of a sketch"))),
               large(CommandItem("pressPullButton", tr("Press Pull"), "model.press_pull",
                                 tr("Pulls a face, and changes the size that it comes from"))),
               large(CommandItem("filletButton", tr("Fillet"), "model.fillet", tr("Rounds edges"))),
               small({CommandItem("chamferButton", tr("Chamfer"), "model.chamfer", tr("Bevels edges")),
                      CommandItem("shellButton", tr("Shell"), "model.shell", tr("Hollows a body out, open at the picked faces")),
                      CommandItem("draftButton", tr("Draft"), "model.draft", tr("Tilts side faces"))}),
               small({CommandItem("threadButton", tr("Thread"), "model.thread", tr("Notes a thread on a round face, or cuts it")),
                      CommandItem("directEditButton", tr("Direct"), "model.offset_face", tr("Moves, turns, resizes, aligns or copies faces")),
                      CommandItem("deleteFaceButton", tr("Delete Face"), "model.delete_heal",
                                  tr("Removes faces and closes the gap"))}),
               small({CommandItem("splitFaceButton", tr("Split Face"), "model.split_face",
                                  tr("Divides faces at a plane, a face or a sketch")),
                      CommandItem("cutSlotButton", tr("Slot"), "model.slot",
                                  tr("Cuts slots into a flat face or along sketch lines")),
                      CommandItem("markButton", tr("Mark"), "model.mark",
                                  tr("Draws the lines of a sketch on faces, such as for laser marking"))})},
              true},
             {tr("Bodies"),
              {small({CommandItem("combineButton", tr("Combine"), "model.combine",
                                  tr("Joins bodies, or cuts one with others")),
                      CommandItem("splitBodyButton", tr("Split Body"), "model.split_body",
                                  tr("Cuts a body in two at a plane, a face or a sketch")),
                      CommandItem("alignButton", tr("Align"), "model.align",
                                  tr("Moves a body so that one of its faces meets a face of another body"))}),
               small({CommandItem("moveBodyButton", tr("Move Body"), "model.move_body", tr("Moves and turns a body")),
                      CommandItem("scaleBodyButton", tr("Scale Body"), "model.scale_body",
                                  tr("Makes a body larger or smaller")),
                      CommandItem("findFeaturesButton", tr("Find Features"), "model.find_features",
                                  tr("Turns an imported part, or a solid made from a scan, into features that you can edit"))}),
               small({CommandItem("copyObjectButton", tr("Copy Object"), "model.copy_object",
                                  tr("Copies a body, or faces as a surface, and follows the original")),
                      CommandItem("bendPartButton", tr("Bend Part"), "model.bend_part",
                                  tr("Bends a finished body along a sketch line")),
                      CommandItem("finishButton", tr("Finish"), "model.finish",
                                  tr("Notes paint, plating or another treatment, with its color"))}),
               small({CommandItem("decalButton", tr("Decal"), "model.decal", tr("Puts a picture or a logo on a face"))})}},
             {tr("Work Features"),
              {small({CommandItem("workPlaneButton", tr("Plane"), "model.work_plane", tr("Adds a helper plane")),
                      CommandItem("workAxisButton", tr("Axis"), "model.work_axis", tr("Adds a helper axis")),
                      CommandItem("workPointButton", tr("Point"), "model.work_point", tr("Adds a helper point"))})}},
             {tr("Pattern"),
              {small({CommandItem("rectangularPatternButton", tr("Rectangular"), "model.pattern_rect",
                                  tr("Repeats a body or features in rows and columns")),
                      CommandItem("circularPatternButton", tr("Circular"), "model.pattern_circ",
                                  tr("Repeats a body or features around an axis")),
                      CommandItem("mirrorButton", tr("Mirror"), "model.mirror", tr("Mirrors a body or features across a plane"))}),
               small({CommandItem("pathPatternButton", tr("Along Path"), "model.pattern_path",
                                  tr("Repeats a body or features along a sketch")),
                      CommandItem("sketchPatternButton", tr("At Points"), "model.pattern_sketch",
                                  tr("Repeats a body or features at the points of a sketch")),
                      CommandItem("facePatternButton", tr("Geometric"), "model.face_pattern",
                                  tr("Spreads small objects over a face that grow or shrink on the way"))}),
               small({CommandItem("latticeButton", tr("Lattice"), "model.lattice",
                                  tr("Fills a body with small cells instead of solid material"))})}},
             {tr("Plastic Part"),
              {small({CommandItem("bossButton", tr("Boss"), "model.boss",
                                  tr("Adds screw posts inside a shell, at the points of a sketch")),
                      CommandItem("snapFitButton", tr("Snap Fit"), "model.snap_fit",
                                  tr("Adds springy arms that hold two shells together")),
                      CommandItem("lipButton", tr("Lip"), "model.lip", tr("Adds a lip and its groove along a rim"))}),
               small({CommandItem("restButton", tr("Rest"), "model.rest", tr("Adds a flat landing on a wall that is not flat")),
                      CommandItem("grillButton", tr("Grill"), "model.grill",
                                  tr("Cuts an opening for air into a wall, with ribs across it")),
                      CommandItem("ruleFilletButton", tr("Rule Fillet"), "model.rule_fillet",
                                  tr("Rounds all edges that fit a rule, also those that come later"))}),
               small({CommandItem("plasticRuleButton", tr("Plastic Rule"), "model.plastic_rule",
                                  tr("Sets the wall thickness, draft angle and radius for the whole part")),
                      CommandItem("moldedPartButton", tr("Molded Part"), "model.molded_part",
                                  tr("Turns a solid into a part with thin walls. Elements can be added to it in any order")),
                      CommandItem("moldedElementButton", tr("Element"), "model.molded_element",
                                  tr("Adds a shape, pocket, rib, keep-out space or cutout to a molded part"))})}},
             {tr("3D Printing"),
              {small({CommandItem("teardropButton", tr("Teardrop"), "model.teardrop",
                                  tr("Gives lying holes a roof that prints without supports")),
                      CommandItem("lighteningButton", tr("Lightening"), "model.lightening",
                                  tr("Cuts windows into a flat face to save material and weight")),
                      CommandItem("knurlButton", tr("Knurl"), "model.knurl",
                                  tr("Cuts a grip into the outside of a round part"))}),
               small({CommandItem("edgeJointButton", tr("Edge Joint"), "model.edge_joint",
                                  tr("Joins two bodies along sketch lines with tabs and slots, a dovetail or fingers")),
                      CommandItem("bodyJointButton", tr("Body Joint"), "model.body_joint",
                                  tr("Joins two bodies where they meet, without a sketch")),
                      CommandItem("twistLockButton", tr("Twist Lock"), "model.twist_lock",
                                  tr("Adds a post and its socket that hold after a turn"))}),
               small({CommandItem("boltPocketButton", tr("Bolt Pocket"), "model.bolt_pocket",
                                  tr("Cuts pockets for bolt heads or nuts that slide in from the side")),
                      CommandItem("printHingeButton", tr("Print Hinge"), "model.print_hinge",
                                  tr("Adds a hinge that a 3D printer makes in one go")),
                      CommandItem("splitForBedButton", tr("Split for Bed"), "model.split_for_bed",
                                  tr("Cuts a body into pieces that fit the printer, with pins to line them up"))}),
               small({CommandItem("fitCouponButton", tr("Fit Coupon"), "model.fit_coupon",
                                  tr("Adds a test plate that shows which fits the printer makes"))})}},
             {tr("Surface"),
              {small({CommandItem("patchButton", tr("Patch"), "surface.patch", tr("Fills a loop of edges with a surface")),
                      CommandItem("stitchButton", tr("Stitch"), "surface.stitch", tr("Joins surfaces that meet")),
                      CommandItem("thickenButton", tr("Thicken"), "surface.thicken", tr("Makes a solid from faces"))}),
               small({CommandItem("offsetSurfaceButton", tr("Offset"), "surface.offset",
                                  tr("Makes a surface at a distance from faces")),
                      CommandItem("extendButton", tr("Extend"), "surface.extend", tr("Makes a surface larger at its open edges")),
                      CommandItem("trimButton", tr("Trim"), "surface.trim",
                                  tr("Cuts a part of a surface away"))}),
               small({CommandItem("ruledSurfaceButton", tr("Ruled"), "surface.ruled",
                                  tr("Makes a straight surface that starts at edges")),
                      CommandItem("replaceFaceButton", tr("Replace Face"), "surface.replace_face",
                                  tr("Gives a face of a solid the shape of a surface")),
                      {QStringLiteral("loftSurfaceButton"), tr("Loft Surface"), QStringLiteral("loft-surface"),
                       [this]() { OnLoftSurface(); }, tr("Blends one circle into another, without a solid")}}),
               small({CommandItem("sculptButton", tr("Sculpt"), "model.sculpt",
                                  tr("Fills the space between surfaces, or cuts with them")),
                      CommandItem("unwrapButton", tr("Unwrap"), "model.unwrap",
                                  tr("Flattens curved faces into a flat surface")),
                      CommandItem("untrimButton", tr("Untrim"), "surface.untrim",
                                  tr("Fills openings in a surface, or gives it back its outline"))}),
               small({CommandItem("compositeButton", tr("Layup"), "model.composite",
                                  tr("Puts layers of fiber cloth or tape on faces, each with its own angle and outline")),
                      CommandItem("plyPatternsButton", tr("Ply Patterns"), "model.ply_patterns",
                                  tr("Lists the layers of a composite part and lays them flat to cut them out"))}),
               small({CommandItem("blendSurfaceButton", tr("Blend"), "surface.blend",
                                  tr("Joins two edges with a smooth surface")),
                      CommandItem("matchSurfaceButton", tr("Match"), "surface.match",
                                  tr("Bends a surface so that it meets another one smoothly")),
                      CommandItem("healButton", tr("Heal"), "surface.heal",
                                  tr("Repairs imported surfaces: closes gaps and removes tiny faces"))}),
               small({CommandItem("controlPointsButton", tr("Control Points"), "surface.points",
                                  tr("Bends a face by moving points of a net over it")),
                      CommandItem("unstitchButton", tr("Unstitch"), "surface.unstitch",
                                  tr("Takes faces off a body as surfaces of their own")),
                      CommandItem("reverseNormalButton", tr("Reverse Normal"), "surface.reverse",
                                  tr("Turns a surface over, so that its front points the other way"))})}}}),
        tr("3D Model"));
}

void DesktopWorkspace::OnRevolve() {
    if (!OnTablet() && !HasProfile()) {
        StartWithSketch("model.revolve");
        return;
    }
    if (HasSketch()) {
        CreateFeature(document::FeatureType::RevolveSketch, "Revolve");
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
    if (!OnTablet() && !HasSketch()) {
        StartWithSketch("model.sweep");
        return;
    }
    if (HasSketch()) {
        CreateFeature(document::FeatureType::SweepSketch, "Sweep");
        return;
    }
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
    if (HasSketch() || session_.ListBodies().size() > 1) { // Two bodies can be bridged from face to face.
        CreateFeature(document::FeatureType::LoftSketch, "Loft");
        return;
    }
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
    Commit(f, tr("Created Loft feature (R %1 -> R %2, H %3).")
                  .arg(viewport::LengthText(bottom->value(), Unit()), viewport::LengthText(top->value(), Unit()), viewport::LengthText(height->value(), Unit())));
}

void DesktopWorkspace::OnAddBox() {
    ParameterDialog::RunCommand(this, [this]() {
        ClearError();
        ChoosePlane(false);
        ShowHome(false);
        StartWithSketch("model.extrude", FirstShape::Rectangle);
    });
}

void DesktopWorkspace::OnAddCylinder() {
    ParameterDialog::RunCommand(this, [this]() {
        ClearError();
        ChoosePlane(false);
        ShowHome(false);
        StartWithSketch("model.extrude", FirstShape::Circle);
    });
}

} // namespace spark3d::ui::desktop
