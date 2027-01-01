#include "building_controller.hpp"
#include "feature_form.hpp"
#include "numbered_name.hpp"
#include "parameter_units.hpp"
#include "picture_file.hpp"
#include "weld_commands.hpp"

#include "spark3d/document/constraint_items.hpp"
#include "spark3d/kernel/surface_heal.hpp"

#include <QComboBox>
#include <QFileInfo>
#include <QMessageBox>
#include <QTreeWidget>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace spark3d::ui::desktop {

using document::FeatureNode;
using document::FeatureType;

namespace {

struct FeatureCommand {
    FeatureType type;
    const char* name; // Of the new feature
};

/// The commands that open a panel for one type of feature.
const std::map<std::string, FeatureCommand>& FeatureCommands() {
    static const std::map<std::string, FeatureCommand> kCommands{
        {"model.form", {FeatureType::Freeform, "Form"}},
        {"model.coil", {FeatureType::Coil, "Coil"}},
        {"model.emboss", {FeatureType::Emboss, "Emboss"}},
        {"model.hole", {FeatureType::Hole, "Hole"}},
        {"model.fillet", {FeatureType::Fillet, "Fillet"}},
        {"model.chamfer", {FeatureType::Chamfer, "Chamfer"}},
        {"model.shell", {FeatureType::Shell, "Shell"}},
        {"model.draft", {FeatureType::Draft, "Draft"}},
        {"model.thread", {FeatureType::Thread, "Thread"}},
        {"model.offset_face", {FeatureType::EditFaces, "Direct"}},
        {"model.combine", {FeatureType::CombineBodies, "Combine"}},
        {"model.split_body", {FeatureType::SplitBody, "Split"}},
        {"model.split_face", {FeatureType::SplitFace, "Split Face"}},
        {"model.move_body", {FeatureType::MoveBody, "Move Body"}},
        {"model.align", {FeatureType::AlignBody, "Align"}},
        {"model.boss", {FeatureType::Boss, "Boss"}},
        {"model.snap_fit", {FeatureType::SnapFit, "Snap Fit"}},
        {"model.teardrop", {FeatureType::Teardrop, "Teardrop Holes"}},
        {"model.lightening", {FeatureType::Lightening, "Lightening"}},
        {"model.knurl", {FeatureType::Knurl, "Knurl"}},
        {"model.edge_joint", {FeatureType::EdgeJoint, "Edge Joint"}},
        {"model.body_joint", {FeatureType::BodyJoint, "Body Joint"}},
        {"model.twist_lock", {FeatureType::TwistLock, "Twist Lock"}},
        {"model.bolt_pocket", {FeatureType::BoltPocket, "Bolt Pocket"}},
        {"model.print_hinge", {FeatureType::PrintHinge, "Print Hinge"}},
        {"model.split_for_bed", {FeatureType::SplitForBed, "Split for Bed"}},
        {"model.fit_coupon", {FeatureType::FitCoupon, "Fit Coupon"}},
        {"model.lip", {FeatureType::Lip, "Lip"}},
        {"model.rest", {FeatureType::Rest, "Rest"}},
        {"asm.weld", {FeatureType::Weld, "Weld"}},
        {"asm.glue_joint", {FeatureType::GlueJoint, "Glue Joint"}},
        {"model.composite", {FeatureType::CompositeLayup, "Layup"}},
        {"model.molded_part", {FeatureType::MoldedPart, "Molded Part"}},
        {"model.molded_element", {FeatureType::MoldedElement, "Molded Element"}},
        {"model.slot", {FeatureType::Slot, "Slot"}},
        {"model.grill", {FeatureType::Grill, "Grill"}},
        {"model.rule_fillet", {FeatureType::RuleFillet, "Rule Fillet"}},
        {"model.sculpt", {FeatureType::Sculpt, "Sculpt"}},
        {"model.copy_object", {FeatureType::CopyObject, "Copy Object"}},
        {"model.bend_part", {FeatureType::BendPart, "Bend Part"}},
        {"model.unwrap", {FeatureType::Unwrap, "Unwrap"}},
        {"model.mark", {FeatureType::Mark, "Mark"}},
        {"model.lattice", {FeatureType::Lattice, "Lattice"}},
        {"model.face_pattern", {FeatureType::FacePattern, "Geometric Pattern"}},
        {"model.connect_faces", {FeatureType::ConnectFaces, "Connect Faces"}},
        {"model.finish", {FeatureType::Finish, "Finish"}},
        {"model.decal", {FeatureType::Decal, "Decal"}},
        {"asm.cut_parts", {FeatureType::CutParts, "Cut Parts"}},
        {"model.scale_body", {FeatureType::ScaleBody, "Scale"}},
        {"model.work_plane", {FeatureType::WorkPlane, "Work Plane"}},
        {"model.work_axis", {FeatureType::WorkAxis, "Work Axis"}},
        {"model.work_point", {FeatureType::WorkPoint, "Work Point"}},
        {"model.pattern_rect", {FeatureType::PatternRectangular, "Rectangular Pattern"}},
        {"model.pattern_circ", {FeatureType::PatternCircular, "Circular Pattern"}},
        {"asm.pattern_follow", {FeatureType::PatternFollow, "Follow Pattern"}},
        {"model.pattern_path", {FeatureType::PatternPath, "Path Pattern"}},
        {"model.pattern_sketch", {FeatureType::PatternSketch, "Sketch Pattern"}},
        {"model.mirror", {FeatureType::Mirror, "Mirror"}},
        {"surface.patch", {FeatureType::BoundaryPatch, "Patch"}},
        {"surface.stitch", {FeatureType::StitchSurfaces, "Stitch"}},
        {"surface.thicken", {FeatureType::ThickenFace, "Thicken"}},
        {"surface.extend", {FeatureType::ExtendEdges, "Extend Surface"}},
        {"surface.trim", {FeatureType::TrimSurface, "Trim Surface"}},
        {"surface.untrim", {FeatureType::Untrim, "Untrim"}},
        {"surface.unstitch", {FeatureType::Unstitch, "Unstitch"}},
        {"surface.reverse", {FeatureType::ReverseNormal, "Reverse Normal"}},
        {"surface.offset", {FeatureType::OffsetSurface, "Offset Surface"}},
        {"surface.ruled", {FeatureType::RuledSurface, "Ruled Surface"}},
        {"surface.replace_face", {FeatureType::ReplaceFace, "Replace Face"}},
        {"surface.blend", {FeatureType::BlendSurface, "Blend Surface"}},
        {"surface.match", {FeatureType::MatchSurface, "Match Surface"}},
        {"surface.heal", {FeatureType::HealSurfaces, "Heal Surfaces"}},
        {"surface.points", {FeatureType::ControlPoints, "Control Points"}},
        {"design.gears", {FeatureType::GearPair, "Gears"}},
        {"design.belt", {FeatureType::BeltDrive, "Belt or Chain"}},
        {"design.track", {FeatureType::Track, "Track"}},
        {"design.cam", {FeatureType::Cam, "Cam"}},
        {"design.spline", {FeatureType::SplineCut, "Spline"}},
        {"design.o_ring", {FeatureType::ORing, "O-Ring"}},
        {"design.shaft", {FeatureType::Shaft, "Shaft"}},
        {"design.spring", {FeatureType::Spring, "Spring"}},
        {"design.bearing", {FeatureType::Bearing, "Bearing"}},
        {"design.bolts", {FeatureType::BoltedJoint, "Bolted Joint"}},
        {"design.frame", {FeatureType::Frame, "Frame"}},
        {"design.trim_member", {FeatureType::TrimMember, "Trim Member"}},
        {"design.end_cap", {FeatureType::EndCap, "End Cap"}},
        {"design.gusset", {FeatureType::Gusset, "Gusset"}},
        {"design.pipe", {FeatureType::Pipe, "Pipe"}},
        {"design.harness", {FeatureType::Harness, "Harness"}},
        {"sheet.face", {FeatureType::SheetMetalFace, "Sheet Metal Face"}},
        {"sheet.flange", {FeatureType::SheetMetalFlange, "Flange"}},
        {"sheet.hem", {FeatureType::SheetMetalHem, "Hem"}},
        {"sheet.contour", {FeatureType::SheetMetalContour, "Contour Flange"}},
        {"sheet.fold", {FeatureType::SheetMetalFold, "Fold"}},
        {"sheet.join", {FeatureType::SheetMetalJoin, "Bend"}},
        {"sheet.cut", {FeatureType::SheetMetalCut, "Sheet Metal Cut"}},
        {"sheet.rip", {FeatureType::SheetMetalRip, "Rip"}},
        {"sheet.corner", {FeatureType::SheetMetalCorner, "Corner"}},
        {"sheet.convert", {FeatureType::SheetMetalConvert, "Convert to Sheet Metal"}},
        {"design.mold", {FeatureType::MoldSplit, "Mold"}},
        {"design.mold_cooling", {FeatureType::MoldCooling, "Mold Cooling"}},
        {"design.ejector_pins", {FeatureType::EjectorPins, "Ejector Pins"}},
        {"design.mold_base", {FeatureType::MoldBase, "Mold Base"}},
        {"sheet.unfold", {FeatureType::SheetMetalUnfold, "Unfold"}},
        {"sheet.refold", {FeatureType::SheetMetalRefold, "Refold"}},
        {"sheet.punch", {FeatureType::SheetMetalPunch, "Punch"}},
        {"sheet.side", {FeatureType::SheetMetalSide, "Front Side"}},
        {"sheet.mark", {FeatureType::SheetMetalMark, "Forming Line"}},
        {"sheet.roll", {FeatureType::SheetMetalRoll, "Contour Roll"}},
        {"sheet.loft", {FeatureType::SheetMetalLoft, "Lofted Flange"}},
        {"rocket.nose", {FeatureType::RocketNose, "Nose Cone"}},
        {"rocket.tube", {FeatureType::RocketTube, "Body Tube"}},
        {"rocket.transition", {FeatureType::RocketTransition, "Transition"}},
        {"rocket.fins", {FeatureType::RocketFins, "Fins"}},
        {"rocket.mount", {FeatureType::RocketMotorMount, "Motor Mount"}},
        {"rocket.lug", {FeatureType::RocketLug, "Launch Lug"}},
        {"rocket.load", {FeatureType::RocketLoad, "Load"}},
    };
    return kCommands;
}

bool NeedsSketch(FeatureType type) {
    switch (type) {
    case FeatureType::Coil:
    case FeatureType::Emboss:
    case FeatureType::Grill:
    case FeatureType::BoltPocket:
    case FeatureType::TwistLock:
    case FeatureType::EdgeJoint:
    case FeatureType::BendPart:
    case FeatureType::Mark:
    case FeatureType::SheetMetalContour:
    case FeatureType::SheetMetalFold:
    case FeatureType::SheetMetalRip:
    case FeatureType::SheetMetalCut:
    case FeatureType::SheetMetalPunch:
    case FeatureType::SheetMetalMark:
    case FeatureType::SheetMetalRoll:
    case FeatureType::SheetMetalLoft:
    case FeatureType::PatternPath:
    case FeatureType::PatternSketch: return true;
    default: return false;
    }
}

bool NeedsBody(FeatureType type) {
    switch (type) {
    case FeatureType::SplitBody:
    case FeatureType::BoltedJoint:
    case FeatureType::EndCap:
    case FeatureType::Gusset:
    case FeatureType::MoldSplit:
    case FeatureType::EjectorPins:
    case FeatureType::MoldBase:
    case FeatureType::BoundaryPatch:
    case FeatureType::BlendSurface:
    case FeatureType::StitchSurfaces:
    case FeatureType::HealSurfaces:
    case FeatureType::Unstitch:
    case FeatureType::ThickenFace:
    case FeatureType::OffsetSurface:
    case FeatureType::RuledSurface:
    case FeatureType::CopyObject:
    case FeatureType::Unwrap:
    case FeatureType::GlueJoint:
    case FeatureType::Weld:
    case FeatureType::CompositeLayup:
    case FeatureType::ConnectFaces:
    case FeatureType::CutParts:
    case FeatureType::Finish:
    case FeatureType::Decal: return true;
    default: return document::BodyEffectOf(type) == document::BodyEffect::Changes;
    }
}

bool NeedsRocket(FeatureType type) {
    return document::IsRocketPart(type) && type != FeatureType::RocketNose;
}

} // namespace

bool DesktopWorkspace::RunFeatureCommand(const std::string& id) {
    if (id == "rocket.sides") {
        CreateFeature(FeatureType::RocketNose, "Side Booster", {{document::param::kCount, 2.0}});
        return true;
    }
    if (id == "rocket.buttons") {
        CreateFeature(FeatureType::RocketLug, "Rail Buttons",
                      {{document::param::kKind, static_cast<double>(document::RocketGuideKind::Buttons)}});
        return true;
    }
    if (id == "model.decal") {
        if (RequireBodies()) {
            if (const auto file = AskForPicture(this, tr("Decal"), QFileInfo(documentPath_).path()); !file.isEmpty()) {
                AddDecal(file);
            }
        }
        return true;
    }
    if (id == "asm.weld_all") {
        WeldCommands(*this).WeldAll();
        return true;
    }
    using document::SpaceSource;
    static const std::map<std::string, std::pair<SpaceSource, const char*>> kSpaceSketches{
        {"sketch.space", {SpaceSource::Drawn, "3D Sketch"}},
        {"sketch.helix", {SpaceSource::Helix, "Helix"}},
        {"sketch.project_surface", {SpaceSource::Projected, "Projected Curve"}},
        {"sketch.crossing", {SpaceSource::Crossing, "Intersection Curve"}},
        {"sketch.bridge", {SpaceSource::Bridge, "Bridge Curve"}},
    };
    if (const auto space = kSpaceSketches.find(id); space != kSpaceSketches.end()) {
        const auto [source, name] = space->second;
        if (source == SpaceSource::Projected && !RequireBodies()) {
            return true;
        }
        if (source == SpaceSource::Projected && !HasSketch() && !HasSpaceSketch()) {
            Refuse(tr("Draw a sketch first."));
            return true;
        }
        if (source == SpaceSource::Crossing && session_.ListBodies().empty() && !HasSketch()) {
            Refuse(tr("Add a body, or draw two sketches first."));
            return true;
        }
        if (source == SpaceSource::Bridge && session_.ListBodies().empty() && !HasSketch() && !HasSpaceSketch()) {
            Refuse(tr("Add a body, or draw the lines to join first."));
            return true;
        }
        CreateFeature(FeatureType::Sketch3D, name, {{document::param::kKind, static_cast<double>(source)}});
        return true;
    }
    using document::MeshOperation;
    static const std::map<std::string, std::pair<MeshOperation, const char*>> kMeshCommands{
        {"mesh.combine", {MeshOperation::Combine, "Combine Meshes"}},
        {"mesh.cut", {MeshOperation::Cut, "Cut Mesh"}},
        {"mesh.shell", {MeshOperation::Shell, "Shell Mesh"}},
        {"mesh.smooth", {MeshOperation::Smooth, "Smooth Mesh"}},
        {"mesh.remesh", {MeshOperation::Remesh, "Remesh"}},
        {"mesh.reduce", {MeshOperation::Reduce, "Reduce Mesh"}},
        {"mesh.repair", {MeshOperation::Repair, "Repair Mesh"}},
        {"mesh.fill", {MeshOperation::EraseAndFill, "Erase and Fill"}},
        {"mesh.bridge", {MeshOperation::Bridge, "Bridge Openings"}},
        {"mesh.texture", {MeshOperation::Texture, "Mesh Texture"}},
        {"mesh.from_solid", {MeshOperation::FromSolid, "Convert to Mesh"}},
    };
    if (const auto change = kMeshCommands.find(id); change != kMeshCommands.end()) {
        CreateFeature(FeatureType::MeshEdit, change->second.second, {{document::param::kKind, static_cast<double>(change->second.first)}});
        return true;
    }
    const auto command = FeatureCommands().find(id);
    if (command == FeatureCommands().end()) {
        return false;
    }
    CreateFeature(command->second.type, command->second.name);
    return true;
}

bool DesktopWorkspace::AddDecal(const QString& path) {
    QString problem;
    auto picture = ReadPictureFile(path, problem);
    if (!picture) {
        Refuse(problem);
        return false;
    }
    const auto before = session_.ListFeatures().size();
    CreateFeature(FeatureType::Decal, "Decal", {}, std::move(picture));
    return session_.ListFeatures().size() > before;
}

void DesktopWorkspace::CreateFeature(FeatureType type, const char* name, const std::map<std::string, double>& values,
                                     std::shared_ptr<const document::PictureFile> picture) {
    const bool fromLine = HasSpaceSketch() && (type == FeatureType::BoundaryPatch || type == FeatureType::PatternPath);
    if (NeedsBody(type) && !(fromLine && type == FeatureType::BoundaryPatch) && !RequireBodies()) {
        return;
    }
    const bool isBeside = type == FeatureType::RocketNose && !values.empty();
    if ((NeedsRocket(type) || isBeside) && document::RocketsOf(session_.ListFeatures()).empty()) {
        Refuse(tr("Start the rocket with a nose cone."));
        return;
    }
    const bool followsLines = type == FeatureType::Frame || type == FeatureType::Pipe || type == FeatureType::Harness;
    const bool noLines = followsLines && session_.ListBodies().empty() && !HasSpaceSketch();
    if ((NeedsSketch(type) || noLines) && !HasSketch() && !fromLine) {
        if (!OnTablet() && (type == FeatureType::Coil || type == FeatureType::Emboss)) {
            StartWithSketch(type == FeatureType::Coil ? "model.coil" : "model.emboss");
        } else if (!OnTablet() && SheetSketchOf(type)) {
            StartWithSketch(SheetSketchOf(type)->command);
        } else {
            Refuse(tr("Draw a sketch first."));
        }
        return;
    }
    if (const auto wanted = SheetSketchOf(type); wanted && !OnTablet() && !HasSketchFor(*wanted)) {
        StartWithSketch(wanted->command);
        return;
    }
    if (type == FeatureType::SheetMetalConvert || type == FeatureType::SheetMetalFace || type == FeatureType::SheetMetalContour ||
        type == FeatureType::SheetMetalRoll || type == FeatureType::SheetMetalLoft) {
        UseRuleOfNewParts();
    }
    FeatureNode made;
    std::string hideAfter;
    std::vector<std::string> alsoFor;
    std::vector<FeatureNode> together;
    {
        ParameterDialog panel(QString::fromLatin1(name), this);
        auto start = NewFeature(type, name);
        for (const auto& [parameter, value] : values) {
            start.parameters[parameter] = value;
        }
        start.picture = std::move(picture);
        FeatureForm form(*this, panel, start);
        if (type == FeatureType::Sketch3D || type == FeatureType::Harness) { // Every point or wire in it was made by hand.
            panel.SetUnsaved([&form]() { return form.WasChanged(); });
        }
        if (!form.Build() || !form.Run()) {
            emit StatusMessage(tr("Ready"));
            return;
        }
        made = form.Read();
        hideAfter = form.HideAfter();
        alsoFor = form.AlsoFor();
        together = form.AlsoMake();
    }
    for (const auto& body : alsoFor) {
        together.push_back(made);
        together.back().targetBodyId = body;
    }
    if (!together.empty()) {
        together.insert(together.begin(), made);
        auto all = session_.ListFeatures();
        for (auto& feature : together) {
            feature.name = NumberedName(name, all);
            all.push_back(feature);
        }
        Report(session_.AddFeatures(together), tr("Added %1 to the history.").arg(QString::fromLatin1(name)));
        return;
    }
    const bool onlyNoted = type == FeatureType::Thread && made.parameters[document::param::kModeled] == 0.0;
    if (type == FeatureType::StitchSurfaces) {
        if (Commit(made, {})) {
            const bool closed = session_.ValidateBody(session_.ListFeatures().back().outputBodyId).solidCount > 0;
            emit StatusMessage((closed ? tr("Stitched %1 surfaces into a solid.") : tr("Stitched %1 surfaces into one open surface."))
                                   .arg(made.toolBodyIds.size()));
        }
        return;
    }
    if (type == FeatureType::HealSurfaces) {
        if (Commit(made, {})) {
            const auto shape = session_.GetBodyShape(session_.ListFeatures().back().outputBodyId);
            const auto faults = shape ? kernel::FindFaults({shape.value}, 0.0) : kernel::Result<std::vector<kernel::Fault>>{};
            const auto open = std::ranges::count(faults.value, kernel::FaultKind::OpenEdge, &kernel::Fault::kind);
            emit StatusMessage(open == 0 ? tr("The surfaces are closed. The result is a solid.")
                                         : tr("Open edges that are left: %1. Try a wider gap, or patch holes.").arg(open));
        }
        return;
    }
    if (type == FeatureType::Unwrap && !session_.ListFeatures().back().rolledBack) { // The new one will be the last.
        const auto areaOf = [this](const std::string& body, const std::vector<std::string>& only) {
            double sum = 0.0;
            for (const auto& face : session_.ListFaces(body)) {
                if (only.empty() || std::find(only.begin(), only.end(), face.id) != only.end()) {
                    sum += face.info.area;
                }
            }
            return sum;
        };
        const double curved = areaOf(made.targetBodyId, made.targetFaceIds);
        if (Commit(made, {})) {
            const double change = 100.0 * (areaOf(session_.ListFeatures().back().outputBodyId, {}) / curved - 1.0);
            emit StatusMessage(std::abs(change) < 0.05 ? tr("Flattened the faces. Their area is the same.")
                                                       : tr("Flattened the faces. They had to stretch: the area differs by %1 %.").arg(change, 0, 'f', 1));
        }
        return;
    }
    const bool added = Commit(made, onlyNoted ? tr("Added the thread to the history. The solid keeps its smooth face.")
                           : tr("Added %1 to the history.").arg(QString::fromLatin1(name)));
    if (added && !hideAfter.empty()) {
        auto hidden = hiddenBodies_;
        hidden.insert(hideAfter);
        SetHiddenBodies(std::move(hidden));
    }
}

void DesktopWorkspace::AddStep(const std::function<FeatureNode()>& start) {
    ParameterDialog::RunCommand(this, [this, start]() {
        FeatureNode made;
        {
            const auto first = start();
            ParameterDialog panel(QString::fromStdString(first.name), this);
            FeatureForm form(*this, panel, first);
            if (!form.Build() || !form.Run()) {
                emit StatusMessage(tr("Ready"));
                return;
            }
            made = form.Read();
        }
        Commit(made, tr("Added %1 to the history.").arg(QString::fromStdString(made.name)));
    });
}

void DesktopWorkspace::EditFeature(const QString& featureId, bool inSteps) {
    ChoosePlane(false);
    ParameterDialog::RunCommand(this, [this, featureId, inSteps]() {
        auto feature = session_.GetFeature(featureId.toStdString());
        if (!feature || inSketch_) {
            return;
        }
        LeaveDrawing();
        if (feature->type == FeatureType::Constraint) {
            ShowPosition(*feature);
        }
        if (feature->type == FeatureType::Sketch && !document::IsDerived(*feature)) {
            EditSketch(feature->id);
            return;
        }
        // The panel shows the model as the feature found it, so that its faces and edges are there.
        if (const auto begun = session_.BeginFeatureEdit(feature->id); !begun.ok) {
            Refuse(QString::fromStdString(begun.error));
            return;
        }
        ClearError();
        keptSelection_ = selectedItems_;
        Select({});
        emit DocumentMutated();
        std::optional<FeatureNode> edited;
        bool hasInputs = false;
        std::string seat;
        bool isTurned = false;
        {
            ParameterDialog panel((inSteps ? tr("Grid Snap %1") : tr("Edit %1")).arg(QString::fromStdString(feature->name)), this);
            FeatureForm form(*this, panel, *feature);
            form.MoveInSteps(inSteps);
            hasInputs = form.Build();
            panel.SetUnsaved([&form]() { return form.WasChanged(); });
            if (hasInputs && form.Run() && form.WasChanged()) {
                edited = form.Read();
                seat = form.SeatItems().empty() ? std::string() : form.SeatItems().front();
                isTurned = form.IsTurnedOver();
            }
        }
        keptSelection_.clear();
        session_.EndFeatureEdit();
        Select({});
        if (!edited) {
            emit DocumentMutated();
            if (!hasInputs) {
                Refuse(tr("%1 has no values to edit.").arg(QString::fromStdString(feature->name)));
            }
            return;
        }
        const QString changed = tr("Changed %1.").arg(QString::fromStdString(feature->name));
        if (seat.empty() && !isTurned ? !ChangeFeature(*edited, changed) : !PutOnSeat(*edited, seat, isTurned, changed)) {
            emit DocumentMutated();
        }
    });
}

QString DesktopWorkspace::NamesOf(const std::vector<std::string>& featureIds) const {
    constexpr std::size_t kMostNames = 5;
    QStringList names;
    for (const auto& id : featureIds) {
        const auto f = session_.GetFeature(id);
        names << QString::fromStdString(f && !f->name.empty() ? f->name : id);
        if (names.size() == kMostNames && featureIds.size() > kMostNames) {
            names << tr("%1 more").arg(featureIds.size() - kMostNames);
            break;
        }
    }
    return names.join(QStringLiteral(", "));
}

bool DesktopWorkspace::ChangeFeature(const FeatureNode& feature, const QString& success) {
    auto result = session_.UpdateFeature(feature);
    if (!result.ok && !result.failedFeatureIds.empty()) {
        const auto answer = QMessageBox::question(
            this, tr("Later Features Fail"),
            tr("After this change, these features no longer work: %1.\n\nKeep the change anyway? They stay in the "
               "history, marked with the reason, until you fix them.")
                .arg(NamesOf(result.failedFeatureIds)),
            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
        if (answer != QMessageBox::Yes) {
            emit StatusMessage(tr("Nothing was changed."));
            return false;
        }
        result = session_.UpdateFeature(feature, document::LaterFailures::Keep);
    }
    return Report(result, success);
}

FormulaReader DesktopWorkspace::FormulaEvaluator() const {
    const auto evaluate = [this](const QString& formula) -> std::optional<double> {
        const auto value = inSketch_ ? EvaluateInOpenSketch(formula.toStdString()) : session_.EvaluateFormula(formula.toStdString());
        return value ? std::optional(value.value) : std::nullopt;
    };
    // Finding out what the parameters are takes a look at every size of the model, so it is done once per change.
    struct Known {
        std::uint64_t content = 0;
        std::optional<ParameterUnits> parameters;
    };
    return {evaluate, [this, known = std::make_shared<Known>()](std::string_view name) {
                if (!known->parameters || known->content != session_.ContentId()) {
                    known->parameters.emplace(session_);
                    known->content = session_.ContentId();
                }
                return known->parameters->KindOf(std::string(name));
            }};
}

void DesktopWorkspace::ToggleSuppressed(const QString& featureId) {
    if (const auto f = session_.GetFeature(featureId.toStdString())) {
        const QString name = QString::fromStdString(f->name);
        Report(session_.SetSuppressed(f->id, !f->suppressed),
               f->suppressed ? tr("Brought back %1.").arg(name) : tr("Suppressed %1.").arg(name));
    }
}

void DesktopWorkspace::DeleteFeature(const QString& featureId) {
    const auto f = session_.GetFeature(featureId.toStdString());
    if (!f) {
        return;
    }
    auto result = session_.RemoveFeature(f->id);
    const auto isSeat = [&](const std::string& id) {
        const auto later = session_.GetFeature(id);
        return later && document::HoldsOnSeat(*later, f->outputBodyId);
    };
    if (!result.ok && !result.failedFeatureIds.empty() && std::ranges::all_of(result.failedFeatureIds, isSeat)) {
        result = session_.RemoveFeature(f->id, true); // What held a screw in its hole goes with it.
    }
    if (!result.ok && !result.failedFeatureIds.empty()) {
        const auto answer = QMessageBox::question(
            this, tr("Delete Feature"),
            tr("These features need %1: %2.\n\nDelete them too?")
                .arg(QString::fromStdString(f->name), NamesOf(result.failedFeatureIds)),
            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
        if (answer != QMessageBox::Yes) {
            return;
        }
        result = session_.RemoveFeature(f->id, true);
    }
    Report(result, tr("Deleted %1. Undo brings it back.").arg(QString::fromStdString(f->name)));
}

void DesktopWorkspace::MoveInHistory(const QString& featureId, const QString& beforeId) {
    const std::string before = beforeId.toStdString();
    if (featureId.isEmpty()) {
        Report(session_.MoveEndOfPart(before),
               before.empty() ? tr("The whole history is active.") : tr("Rolled the model back. New features go in here."));
        return;
    }
    if (const auto f = session_.GetFeature(featureId.toStdString())) {
        Report(session_.MoveFeature(f->id, before), tr("Moved %1 in the history.").arg(QString::fromStdString(f->name)));
    }
}

// --- Commands that depend on what there is ---

bool DesktopWorkspace::HasSpaceSketch() const {
    const auto features = session_.ListFeatures();
    return std::any_of(features.begin(), features.end(),
                       [](const auto& f) { return f.type == FeatureType::Sketch3D && document::IsActive(f); });
}

bool DesktopWorkspace::HasSketch() const {
    const auto features = session_.ListFeatures();
    return std::any_of(features.begin(), features.end(),
                       [](const auto& f) { return f.type == FeatureType::Sketch && document::IsActive(f); });
}

void DesktopWorkspace::OnExtrude() {
    if (!OnTablet()) {
        if (HasProfile()) {
            CreateFeature(FeatureType::ExtrudeSketch, "Extrude");
        } else {
            StartWithSketch("model.extrude");
        }
        return;
    }
    // Without a sketch, the command asks for a face to move.
    if (selection_.kind == viewport::SelectionKind::Face || !HasSketch()) {
        CreateFeature(FeatureType::PushPullFace, "Move Face");
    } else {
        CreateFeature(FeatureType::ExtrudeSketch, "Extrude");
    }
}

void DesktopWorkspace::OnRib() {
    const bool onFace = selection_.kind == viewport::SelectionKind::Face || !HasSketch();
    CreateFeature(onFace ? FeatureType::Rib : FeatureType::RibSketch, "Rib");
}

void DesktopWorkspace::OnDeleteFaceHeal() {
    if (auto* building = BuildingController::Of(*this); selection_.kind == viewport::SelectionKind::None && building && (building->IsTabOpen() || !building->SelectedPart().empty())) {
        building->Run("bim.delete"); // The Delete key is for what is selected.
        return;
    }
    if (selection_.kind != viewport::SelectionKind::Face) {
        CreateFeature(FeatureType::DeleteFaces, "Delete Face");
        return;
    }
    auto f = NewFeature(FeatureType::DeleteFaces, "Delete Face");
    f.targetBodyId = selection_.bodyId;
    f.targetFaceIds = SelectedIds();
    Commit(f, tr("Deleted the faces and closed the gap."));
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

void DesktopWorkspace::AddReferences(QComboBox* choice, FeatureType type) const {
    for (const auto& f : session_.ListFeatures()) {
        if (f.type == type && document::IsActive(f)) {
            choice->addItem(QString::fromStdString(f.name.empty() ? f.id : f.name), QString::fromStdString(f.id));
        }
    }
}

} // namespace spark3d::ui::desktop
