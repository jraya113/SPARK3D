#include "browser_rows.hpp"

#include "spark3d/document/browser_notes.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/generators/library.hpp"

namespace spark3d::ui::desktop {

using document::FeatureType;

QString IconOf(const document::FeatureNode& feature) {
    switch (feature.type) {
    case FeatureType::Box: return QStringLiteral("box");
    case FeatureType::Sphere: return QStringLiteral("sphere");
    case FeatureType::Cone: return QStringLiteral("cone");
    case FeatureType::Torus: return QStringLiteral("torus");
    case FeatureType::Cylinder: return QStringLiteral("cylinder");
    case FeatureType::ExtrudeRect:
    case FeatureType::ExtrudeCircle:
    case FeatureType::ExtrudePolygon:
    case FeatureType::ExtrudeSketch: return QStringLiteral("extrude");
    case FeatureType::RevolveRect:
    case FeatureType::RevolveSketch: return QStringLiteral("revolve");
    case FeatureType::LoftCircles:
    case FeatureType::LoftSketch: return QStringLiteral("loft");
    case FeatureType::Fillet: return QStringLiteral("fillet");
    case FeatureType::Chamfer: return QStringLiteral("chamfer");
    case FeatureType::PushPullFace: return QStringLiteral("push-pull");
    case FeatureType::EditFaces:
    case FeatureType::OffsetFace: return QStringLiteral("offset-face");
    case FeatureType::MoveFace: return QStringLiteral("move-body");
    case FeatureType::RotateFace:
        return QStringLiteral("tilt-face");
    case FeatureType::Shell: return QStringLiteral("shell");
    case FeatureType::DeleteFaces: return QStringLiteral("delete-face");
    case FeatureType::Hole: return QStringLiteral("hole");
    case FeatureType::Thread: return QStringLiteral("thread");
    case FeatureType::Rib:
    case FeatureType::RibSketch: return QStringLiteral("rib");
    case FeatureType::Draft: return QStringLiteral("draft");
    case FeatureType::Sweep:
    case FeatureType::SweepSketch: return QStringLiteral("sweep");
    case FeatureType::PatternSketch: return QStringLiteral("pattern-sketch");
    case FeatureType::PatternPath: return QStringLiteral("pattern-path");
    case FeatureType::PatternFollow: return QStringLiteral("pattern-follow");
    case FeatureType::PatternRectangular: return QStringLiteral("pattern-rect");
    case FeatureType::PatternCircular: return QStringLiteral("pattern-circ");
    case FeatureType::Mirror: return QStringLiteral("mirror");
    case FeatureType::CombineBodies: return QStringLiteral("union");
    case FeatureType::SplitBody: return QStringLiteral("split-body");
    case FeatureType::SplitFace: return QStringLiteral("split-face");
    case FeatureType::AlignBody: return QStringLiteral("align");
    case FeatureType::Boss: return QStringLiteral("boss");
    case FeatureType::SnapFit: return QStringLiteral("snap-fit");
    case FeatureType::Lip: return QStringLiteral("lip");
    case FeatureType::Rest: return QStringLiteral("rest");
    case FeatureType::Teardrop: return QStringLiteral("teardrop");
    case FeatureType::Lightening: return QStringLiteral("lightening");
    case FeatureType::Knurl: return QStringLiteral("knurl");
    case FeatureType::EdgeJoint: return QStringLiteral("edge-joint");
    case FeatureType::BodyJoint: return QStringLiteral("body-joint");
    case FeatureType::TwistLock: return QStringLiteral("twist-lock");
    case FeatureType::BoltPocket: return QStringLiteral("bolt-pocket");
    case FeatureType::PrintHinge: return QStringLiteral("print-hinge");
    case FeatureType::SplitForBed: return QStringLiteral("split-for-bed");
    case FeatureType::FitCoupon: return QStringLiteral("fit-coupon");
    case FeatureType::Weld: return QStringLiteral("weld");
    case FeatureType::GlueJoint: return QStringLiteral("glue-joint");
    case FeatureType::CompositeLayup: return QStringLiteral("composite-layup");
    case FeatureType::MoldedPart: return QStringLiteral("molded-part");
    case FeatureType::MoldedElement: return QStringLiteral("molded-element");
    case FeatureType::Slot: return QStringLiteral("cut-slot");
    case FeatureType::Grill: return QStringLiteral("grill");
    case FeatureType::RuleFillet: return QStringLiteral("rule-fillet");
    case FeatureType::Sculpt: return QStringLiteral("sculpt");
    case FeatureType::CopyObject: return QStringLiteral("copy-object");
    case FeatureType::BendPart: return QStringLiteral("bend-part");
    case FeatureType::Unwrap: return QStringLiteral("unwrap");
    case FeatureType::Mark: return QStringLiteral("mark");
    case FeatureType::Finish: return QStringLiteral("finish");
    case FeatureType::Decal: return QStringLiteral("decal");
    case FeatureType::MeshEdit: return QString::fromLatin1(document::IconOfMeshEdit(feature));
    case FeatureType::Sketch3D: return QString::fromLatin1(document::IconOfSpaceSketch(feature));
    case FeatureType::MoveBody: return QStringLiteral("move-body");
    case FeatureType::ScaleBody: return QStringLiteral("scale");
    case FeatureType::Freeform: return QStringLiteral("form");
    case FeatureType::Coil: return QStringLiteral("coil");
    case FeatureType::Emboss: return QStringLiteral("emboss");
    case FeatureType::WorkPlane: return QStringLiteral("work-plane");
    case FeatureType::WorkAxis: return QStringLiteral("work-axis");
    case FeatureType::WorkPoint: return QStringLiteral("work-point");
    case FeatureType::Fastener: return QStringLiteral("fastener");
    case FeatureType::Mate: return QStringLiteral("constrain");
    case FeatureType::Joint: return QStringLiteral("joint");
    case FeatureType::SheetMetalFace: return QStringLiteral("sheet-face");
    case FeatureType::SheetMetalFlange: return QStringLiteral("sheet-flange");
    case FeatureType::SheetMetalHem: return QStringLiteral("sheet-hem");
    case FeatureType::SheetMetalContour: return QStringLiteral("sheet-contour");
    case FeatureType::SheetMetalFold: return QStringLiteral("sheet-bend");
    case FeatureType::SheetMetalJoin: return QStringLiteral("sheet-join");
    case FeatureType::SheetMetalCut: return QStringLiteral("sheet-cut");
    case FeatureType::SheetMetalSide: return QStringLiteral("sheet-side");
    case FeatureType::SheetMetalMark: return QStringLiteral("sheet-mark");
    case FeatureType::SheetMetalRip: return QStringLiteral("sheet-rip");
    case FeatureType::SheetMetalCorner: return QStringLiteral("sheet-corner");
    case FeatureType::SheetMetalConvert: return QStringLiteral("sheet-convert");
    case FeatureType::SheetMetalUnfold: return QStringLiteral("sheet-unfold");
    case FeatureType::SheetMetalRefold: return QStringLiteral("sheet-refold");
    case FeatureType::SheetMetalPunch: return QStringLiteral("sheet-punch");
    case FeatureType::SheetMetalRoll: return QStringLiteral("sheet-roll");
    case FeatureType::SheetMetalLoft: return QStringLiteral("sheet-loft");
    case FeatureType::BoundaryPatch: return QStringLiteral("boundary-patch");
    case FeatureType::LoftSurface: return QStringLiteral("loft-surface");
    case FeatureType::OffsetSurface: return QStringLiteral("offset-surface");
    case FeatureType::RuledSurface: return QStringLiteral("ruled-surface");
    case FeatureType::ReplaceFace: return QStringLiteral("replace-face");
    case FeatureType::BlendSurface: return QStringLiteral("blend-surface");
    case FeatureType::MatchSurface: return QStringLiteral("match-surface");
    case FeatureType::ExtendEdges:
    case FeatureType::ExtendSurface: return QStringLiteral("extend-surface");
    case FeatureType::TrimSurface: return QStringLiteral("trim-surface");
    case FeatureType::ControlPoints: return QStringLiteral("control-points");
    case FeatureType::HealSurfaces: return QStringLiteral("heal-surfaces");
    case FeatureType::StitchSurfaces: return QStringLiteral("stitch");
    case FeatureType::Untrim: return QStringLiteral("untrim");
    case FeatureType::Unstitch: return QStringLiteral("unstitch");
    case FeatureType::ReverseNormal: return QStringLiteral("reverse-normal");
    case FeatureType::ThickenFace: return QStringLiteral("thicken");
    case FeatureType::Sketch: return QStringLiteral("sketch");
    case FeatureType::Boolean:
        switch (feature.booleanOp) {
        case kernel::BooleanOp::Fuse: return QStringLiteral("union");
        case kernel::BooleanOp::Cut: return QStringLiteral("subtract");
        case kernel::BooleanOp::Common: return QStringLiteral("intersect");
        }
        break;
    case FeatureType::ImportedBody: return QStringLiteral("import");
    case FeatureType::GearPair: return QStringLiteral("gear-pair");
    case FeatureType::BeltDrive: return QStringLiteral("belt-drive");
    case FeatureType::Track: return QStringLiteral("track");
    case FeatureType::Cam: return QStringLiteral("cam");
    case FeatureType::SplineCut: return QStringLiteral("spline-shaft");
    case FeatureType::ORing: return QStringLiteral("o-ring");
    case FeatureType::CutParts: return QStringLiteral("cut-parts");
    case FeatureType::Lattice: return QStringLiteral("lattice");
    case FeatureType::FacePattern: return QStringLiteral("face-pattern");
    case FeatureType::ConnectFaces: return QStringLiteral("connect-faces");
    case FeatureType::FittedSurface: return QStringLiteral("scan-surfaces");
    case FeatureType::ScanSolid: return QStringLiteral("scan-solid");
    case FeatureType::FreeSurface: return QStringLiteral("scan-freeform");
    case FeatureType::Shaft: return QStringLiteral("shaft");
    case FeatureType::Spring: return QStringLiteral("spring");
    case FeatureType::Bearing: return QStringLiteral("bearing");
    case FeatureType::BoltedJoint: return QStringLiteral("bolted-joint");
    case FeatureType::Frame: return QStringLiteral("frame");
    case FeatureType::TrimMember: return QStringLiteral("trim-member");
    case FeatureType::EndCap: return QStringLiteral("end-cap");
    case FeatureType::Gusset: return QStringLiteral("gusset");
    case FeatureType::Pipe: return QStringLiteral("pipe");
    case FeatureType::Harness: return QStringLiteral("harness");
    case FeatureType::MoldSplit: return QStringLiteral("mold");
    case FeatureType::MoldCooling: return QStringLiteral("mold-cooling");
    case FeatureType::EjectorPins: return QStringLiteral("ejector-pins");
    case FeatureType::MoldBase: return QStringLiteral("mold-base");
    case FeatureType::Constraint: {
        const auto kind = feature.parameters.find(document::param::kKind);
        const int value = kind == feature.parameters.end() ? 0 : static_cast<int>(kind->second);
        if (document::IsSetOfParts(feature)) {
            return static_cast<document::ConstraintKind>(value) == document::ConstraintKind::RigidGroup ? QStringLiteral("rigid-group")
                                                                                                        : QStringLiteral("contact-set");
        }
        if (assembly::IsMotion(static_cast<document::ConstraintKind>(value))) {
            return QStringLiteral("motion");
        }
        switch (static_cast<document::ConstraintKind>(value)) {
        case document::ConstraintKind::Flush: return QStringLiteral("relation-flush");
        case document::ConstraintKind::Angle: return QStringLiteral("relation-angle");
        case document::ConstraintKind::Tangent: return QStringLiteral("relation-tangent");
        case document::ConstraintKind::Insert: return QStringLiteral("relation-insert");
        case document::ConstraintKind::Symmetry: return QStringLiteral("relation-symmetry");
        case document::ConstraintKind::Mate: return QStringLiteral("constrain");
        default: return QStringLiteral("joint");
        }
    }
    case FeatureType::RocketNose:
        return feature.toolBodyId.empty() ? QStringLiteral("nose-cone") : QStringLiteral("side-boosters");
    case FeatureType::RocketTube: return QStringLiteral("body-tube");
    case FeatureType::RocketTransition: return QStringLiteral("rocket-transition");
    case FeatureType::RocketFins: return QStringLiteral("rocket-fins");
    case FeatureType::RocketMotorMount: return QStringLiteral("motor-mount");
    case FeatureType::RocketLug: {
        const auto kind = feature.parameters.find(document::param::kKind);
        const bool buttons = kind != feature.parameters.end() && kind->second == static_cast<double>(document::RocketGuideKind::Buttons);
        return buttons ? QStringLiteral("rail-buttons") : QStringLiteral("launch-lug");
    }
    case FeatureType::RocketLoad: return QStringLiteral("parachute");
    case FeatureType::Derive:
    case FeatureType::DerivedParameters: return QStringLiteral("derive");
    case FeatureType::JointOrigin: return QStringLiteral("joint-origin");
    case FeatureType::Component:
        if (const auto item = generators::ReadLibraryKey(feature.componentFile)) {
            const auto* family = generators::FindLibraryFamily(item->family);
            const auto group = family ? family->group : generators::LibraryGroup::Bolts;
            switch (group) {
            case generators::LibraryGroup::Steel:
            case generators::LibraryGroup::Extrusions:
            case generators::LibraryGroup::Lumber: return QStringLiteral("frame");
            case generators::LibraryGroup::Bearings:
            case generators::LibraryGroup::LinearMotion: return QStringLiteral("bearing");
            case generators::LibraryGroup::HobbyMotors:
            case generators::LibraryGroup::HobbyServos:
            case generators::LibraryGroup::HobbyPower:
            case generators::LibraryGroup::HobbyAirframe:
            case generators::LibraryGroup::HobbyElectronics: return QStringLiteral("part");
            default: return QStringLiteral("fastener");
            }
        }
        return feature.component && !feature.component->children.empty() ? QStringLiteral("assembly") : QStringLiteral("part");
    }
    return QStringLiteral("part");
}

} // namespace spark3d::ui::desktop
