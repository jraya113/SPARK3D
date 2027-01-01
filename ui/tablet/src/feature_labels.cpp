#include "feature_labels.hpp"

#include "spark3d/document/browser_notes.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/ui/tablet/tablet_bridge.hpp"

#include <QLatin1Char>

namespace spark3d::ui::tablet {

using document::FeatureType;

namespace {

/// "headDiameter" becomes "Head diameter".
QString ReadableName(const std::string& parameter) {
    QString out;
    for (const char c : parameter) {
        if (c >= 'A' && c <= 'Z') {
            out += QLatin1Char(' ');
        }
        out += out.isEmpty() ? QChar(QLatin1Char(c)).toUpper() : QChar(QLatin1Char(c)).toLower();
    }
    out.remove(QStringLiteral(" deg")).remove(QStringLiteral(" radians"));
    return out;
}

/// Names that say too little by themselves.
const std::map<std::string, const char*>& PlainNames() {
    namespace param = document::param;
    static const std::map<std::string, const char*> kNames{
        {param::kDx, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Length X")},
        {param::kDy, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Length Y")},
        {param::kDz, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Length Z")},
        {param::kOffsetU, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Offset, 1st direction")},
        {param::kOffsetV, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Offset, 2nd direction")},
        {param::kPlaceU, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Offset, 1st direction")},
        {param::kPlaceV, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Offset, 2nd direction")},
        {param::kPlaceDeg, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Turned by")},
        {param::kDistance2, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Distance, other side")},
        {param::kTaperDeg, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Taper")},
        {param::kPointAngleDeg, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Drill point angle")},
        {param::kLeg2, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Leg on the second part")},
        {param::kBulge, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Outward curve")},
        {param::kMostGap, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Largest gap")},
        {param::kKFactor, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "K-Factor")},
        {param::kRadius2, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Radius at the end")}};
    return kNames;
}

} // namespace

/// Parameters that pick one of several variants, so a bare number means nothing to the person.
bool IsChoice(const std::string& parameter) {
    namespace param = document::param;
    for (const char* name : {param::kKind, param::kStandard, param::kPlane, param::kAxis, param::kSide,
                             param::kAxisLine, param::kThroughAll, param::kAxis2, param::kExtent, param::kKeep,
                             param::kGrow, param::kWallSide, param::kStart, param::kFastener, param::kFit,
                             param::kScrew, param::kThreadClass, param::kMethod, param::kRule, param::kWhich,
                             param::kAlong, param::kColor, param::kRails, param::kPosition, param::kRelief,
                             param::kCornerRelief, param::kHeightFrom, param::kHeightExtent, param::kCorner,
                             param::kEnds, param::kEnd, param::kGrade, param::kMaterial, param::kMake,
                             param::kAlignU, param::kAlignV, param::kMiddleFaces,
                             param::kSideFaces, param::kCopyNumber, param::kGrowth, param::kMakes, param::kCuttingParts}) {
        if (parameter == name) {
            return true;
        }
    }
    return false;
}

/// Settings that are on or off, in words that say what "on" does.
const std::map<std::string, const char*>& Switches() {
    namespace param = document::param;
    static const std::map<std::string, const char*> kSwitches{
        {param::kBothSides, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "To both sides")},
        {param::kBothSides2, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "To both sides, 2nd way")},
        {param::kTotal, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Spacing is first to last")},
        {param::kTotal2, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Spacing 2 is first to last")},
        {param::kFlipped, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Turned around")},
        {param::kSymmetric, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Half to each side")},
        {param::kOtherSide, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Other side")},
        {param::kCentered, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Centered")},
        {param::kKeepTools, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Keep the cutting bodies")},
        {param::kTapped, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Tapped")},
        {param::kTaperThread, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Tapered pipe thread")},
        {param::kModeled, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Thread cut in the model")},
        {param::kLeftHanded, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Left-handed")},
        {param::kParallel, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Keep the direction")},
        {param::kRuled, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Straight between sections")},
        {param::kClosed, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Closed")},
        {param::kSurface, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Surface only")},
        {param::kChord, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Radius is the width")},
        {param::kSmooth, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Extra smooth")},
        {param::kAllRounds, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "All outer edges")},
        {param::kAllFillets, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "All inner edges")},
        {param::kEngrave, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Sunk into the face")},
        {param::kGrounded, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Fixed in place")},
        {param::kDriven, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Held in place")},
        {param::kSlideLimited, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Slide has limits")},
        {param::kTurnLimited, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Turn has limits")},
        {param::kPartFromEnd, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "From the other end")},
        {param::kHeadWasher, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Washer at the head")},
        {param::kNutWasher, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Washer at the nut")},
        {param::kThroat, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Size is the throat")},
        {param::kAllAround, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "All around")},
        {param::kStaggered, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Staggered")},
        {param::kSymbol, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Weld symbol")},
        {param::kCutsParts, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Cuts the groove")},
        {param::kFlanges, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Flanges")},
        {param::kTees, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Tees")},
        {param::kKeys, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Keys")}};
    return kSwitches;
}

/// How a setting is called.
QString LabelOf(const std::string& parameter) {
    for (const auto* names : {&Switches(), &PlainNames()}) {
        if (const auto known = names->find(parameter); known != names->end()) {
            return TabletBridge::tr(known->second);
        }
    }
    return ReadableName(parameter);
}

const char* IconOf(const document::FeatureNode& feature) {
    switch (feature.type) {
    case FeatureType::Box: return "box";
    case FeatureType::Cylinder: return "cylinder";
    case FeatureType::Sphere: return "sphere";
    case FeatureType::Cone: return "cone";
    case FeatureType::Torus: return "torus";
    case FeatureType::ExtrudeRect:
    case FeatureType::ExtrudeCircle:
    case FeatureType::ExtrudePolygon:
    case FeatureType::ExtrudeSketch: return "extrude";
    case FeatureType::SweepSketch:
        return "sweep";
    case FeatureType::LoftSketch:
        return "loft";
    case FeatureType::RibSketch:
        return "rib";
    case FeatureType::Coil:
        return "coil";
    case FeatureType::Emboss:
        return "emboss";
    case FeatureType::SplitBody:
        return "split-body";
    case FeatureType::MoveBody:
        return "move-body";
    case FeatureType::ScaleBody:
        return "scale";
    case FeatureType::PatternSketch:
        return "pattern-sketch";
    case FeatureType::PatternPath:
        return "pattern-path";
    case FeatureType::PatternFollow: return "pattern-follow";
    case FeatureType::PushPullFace: return "push-pull";
    case FeatureType::RevolveRect:
    case FeatureType::RevolveSketch: return "revolve";
    case FeatureType::LoftCircles: return "loft";
    case FeatureType::CombineBodies:
    case FeatureType::Boolean:
        switch (feature.booleanOp) {
        case kernel::BooleanOp::Fuse: return "union";
        case kernel::BooleanOp::Cut: return "subtract";
        case kernel::BooleanOp::Common: return "intersect";
        }
        return "union";
    case FeatureType::Fillet: return "fillet";
    case FeatureType::Chamfer: return "chamfer";
    case FeatureType::Shell: return "shell";
    case FeatureType::DeleteFaces: return "delete-face";
    case FeatureType::EditFaces:
    case FeatureType::OffsetFace: return "offset-face";
    case FeatureType::Hole: return "hole";
    case FeatureType::Thread: return "thread";
    case FeatureType::Rib: return "rib";
    case FeatureType::Draft: return "draft";
    case FeatureType::Sweep: return "sweep";
    case FeatureType::PatternRectangular: return "pattern-rect";
    case FeatureType::PatternCircular: return "pattern-circ";
    case FeatureType::Mirror: return "mirror";
    case FeatureType::WorkPlane: return "work-plane";
    case FeatureType::WorkAxis: return "work-axis";
    case FeatureType::WorkPoint: return "work-point";
    case FeatureType::Sketch: return "sketch";
    case FeatureType::ImportedBody: return "import";
    case FeatureType::Component: return "part";
    case FeatureType::Freeform: return "form";
    case FeatureType::Fastener: return "fastener";
    case FeatureType::GearPair: return "gear-pair";
    case FeatureType::BeltDrive: return "belt-drive";
    case FeatureType::Track: return "track";
    case FeatureType::Cam: return "cam";
    case FeatureType::SplineCut: return "spline-shaft";
    case FeatureType::ORing: return "o-ring";
    case FeatureType::CutParts: return "cut-parts";
    case FeatureType::Lattice: return "lattice";
    case FeatureType::FacePattern: return "face-pattern";
    case FeatureType::ConnectFaces: return "connect-faces";
    case FeatureType::FittedSurface: return "scan-surfaces";
    case FeatureType::ScanSolid: return "scan-solid";
    case FeatureType::FreeSurface: return "scan-freeform";
    case FeatureType::Shaft: return "shaft";
    case FeatureType::Spring: return "spring";
    case FeatureType::Bearing: return "bearing";
    case FeatureType::BoltedJoint: return "bolted-joint";
    case FeatureType::Frame: return "frame";
    case FeatureType::TrimMember: return "trim-member";
    case FeatureType::EndCap: return "end-cap";
    case FeatureType::Gusset: return "gusset";
    case FeatureType::Pipe: return "pipe";
    case FeatureType::Harness: return "harness";
    case FeatureType::MoldSplit: return "mold";
    case FeatureType::MoldCooling: return "mold-cooling";
    case FeatureType::EjectorPins: return "ejector-pins";
    case FeatureType::MoldBase: return "mold-base";
    case FeatureType::RocketNose: return "nose-cone";
    case FeatureType::RocketTube: return "body-tube";
    case FeatureType::RocketTransition: return "rocket-transition";
    case FeatureType::RocketFins: return "rocket-fins";
    case FeatureType::RocketMotorMount: return "motor-mount";
    case FeatureType::RocketLug: return "launch-lug";
    case FeatureType::RocketLoad: return "parachute";
    case FeatureType::Derive:
    case FeatureType::DerivedParameters: return "derive";
    case FeatureType::JointOrigin: return "joint-origin";
    case FeatureType::Mate: return "constrain";
    case FeatureType::Joint: return "joint";
    case FeatureType::Constraint: return "constrain";
    case FeatureType::SheetMetalFace: return "sheet-face";
    case FeatureType::SheetMetalFlange: return "sheet-flange";
    case FeatureType::SheetMetalHem: return "sheet-hem";
    case FeatureType::SheetMetalContour: return "sheet-contour";
    case FeatureType::SheetMetalFold: return "sheet-bend";
    case FeatureType::SheetMetalJoin: return "sheet-join";
    case FeatureType::SheetMetalCut: return "sheet-cut";
    case FeatureType::SheetMetalSide: return "sheet-side";
    case FeatureType::SheetMetalMark: return "sheet-mark";
    case FeatureType::SheetMetalRip: return "sheet-rip";
    case FeatureType::SheetMetalCorner: return "sheet-corner";
    case FeatureType::SheetMetalConvert: return "sheet-convert";
    case FeatureType::SheetMetalUnfold: return "sheet-unfold";
    case FeatureType::SheetMetalRefold: return "sheet-refold";
    case FeatureType::SheetMetalPunch: return "sheet-punch";
    case FeatureType::SheetMetalRoll: return "sheet-roll";
    case FeatureType::SheetMetalLoft: return "sheet-loft";
    case FeatureType::BoundaryPatch: return "boundary-patch";
    case FeatureType::LoftSurface: return "loft-surface";
    case FeatureType::OffsetSurface: return "offset-surface";
    case FeatureType::RuledSurface: return "ruled-surface";
    case FeatureType::ReplaceFace: return "replace-face";
    case FeatureType::BlendSurface: return "blend-surface";
    case FeatureType::MatchSurface: return "match-surface";
    case FeatureType::SplitFace: return "split-face";
    case FeatureType::AlignBody: return "align";
    case FeatureType::Boss: return "boss";
    case FeatureType::SnapFit: return "snap-fit";
    case FeatureType::Lip: return "lip";
    case FeatureType::Rest: return "rest";
    case FeatureType::Teardrop: return "teardrop";
    case FeatureType::Lightening: return "lightening";
    case FeatureType::Knurl: return "knurl";
    case FeatureType::EdgeJoint: return "edge-joint";
    case FeatureType::BodyJoint: return "body-joint";
    case FeatureType::TwistLock: return "twist-lock";
    case FeatureType::BoltPocket: return "bolt-pocket";
    case FeatureType::PrintHinge: return "print-hinge";
    case FeatureType::SplitForBed: return "split-for-bed";
    case FeatureType::FitCoupon: return "fit-coupon";
    case FeatureType::Weld: return "weld";
    case FeatureType::GlueJoint: return "glue-joint";
    case FeatureType::CompositeLayup: return "composite-layup";
    case FeatureType::MoldedPart: return "molded-part";
    case FeatureType::MoldedElement: return "molded-element";
    case FeatureType::Slot: return "cut-slot";
    case FeatureType::Grill: return "grill";
    case FeatureType::RuleFillet: return "rule-fillet";
    case FeatureType::Sculpt: return "sculpt";
    case FeatureType::CopyObject: return "copy-object";
    case FeatureType::BendPart: return "bend-part";
    case FeatureType::Unwrap: return "unwrap";
    case FeatureType::Mark: return "mark";
    case FeatureType::Finish: return "finish";
    case FeatureType::Decal: return "decal";
    case FeatureType::MeshEdit: return document::IconOfMeshEdit(feature);
    case FeatureType::Sketch3D: return document::IconOfSpaceSketch(feature);
    case FeatureType::ExtendEdges:
    case FeatureType::ExtendSurface: return "extend-surface";
    case FeatureType::TrimSurface: return "trim-surface";
    case FeatureType::ControlPoints: return "control-points";
    case FeatureType::HealSurfaces: return "heal-surfaces";
    case FeatureType::StitchSurfaces: return "stitch";
    case FeatureType::Untrim: return "untrim";
    case FeatureType::Unstitch: return "unstitch";
    case FeatureType::ReverseNormal: return "reverse-normal";
    case FeatureType::ThickenFace: return "thicken";
    case FeatureType::MoveFace:
        return "move";
    case FeatureType::RotateFace:
        return "tilt-face";
    default: return "feature";
    }
}

QString NameOf(FeatureType type) {
    switch (type) {
    case FeatureType::PushPullFace: return TabletBridge::tr("Extrude");
    case FeatureType::OffsetFace: return TabletBridge::tr("Offset Face");
    case FeatureType::MoveFace: return TabletBridge::tr("Move Face");
    case FeatureType::RotateFace: return TabletBridge::tr("Rotate Face");
    case FeatureType::DeleteFaces: return TabletBridge::tr("Delete Face");
    case FeatureType::Shell: return TabletBridge::tr("Shell");
    case FeatureType::Fillet: return TabletBridge::tr("Fillet");
    case FeatureType::Chamfer: return TabletBridge::tr("Chamfer");
    default: return TabletBridge::tr("Step");
    }
}

} // namespace spark3d::ui::tablet
