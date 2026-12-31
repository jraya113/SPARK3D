#include "spark3d/ui/tablet/tablet_bridge.hpp"

#include "command_menu.hpp"
#include "spark3d/ui/shell/command_matching.hpp"
#include "spark3d/document/browser_notes.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/hole_place.hpp"
#include "spark3d/ui/help/about_window.hpp"
#include "spark3d/ui/help/ask_window.hpp"
#include "spark3d/ui/help/manual.hpp"
#include "spark3d/ui/help/manual_window.hpp"
#include "spark3d/ui/tablet/text_input_pause.hpp"
#include "spark3d/ui/tablet/touch_sizes.hpp"
#include "spark3d/viewport/exploded_view.hpp"
#include "spark3d/viewport/pbr_materials.hpp"

#if defined(SPARK3D_HAS_QUICK_VTK)
#include "spark3d/ui/tablet/quick_vtk_viewport.hpp"
#endif

#include <QApplication>
#include <QColor>
#include <QGuiApplication>
#include <QInputMethod>
#include <QLocale>
#include <QPainter>
#include <QRegion>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QStyleHints>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <utility>

namespace spark3d::ui::tablet {

namespace {

using document::FeatureType;
using viewport::SelectionKind;

struct EditAction {
    const char* id;
    const char* label;
    const char* icon;
    EditKind kind;
};

constexpr EditAction kEditActions[] = {
    {"edit.offset", QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Offset Face"), "offset-face", EditKind::OffsetFace},
    {"edit.extrude", QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Extrude"), "extrude", EditKind::Extrude},
    {"edit.tilt_face", QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Tilt Face"), "tilt-face", EditKind::TiltFace},
    {"edit.shell", QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Shell"), "shell", EditKind::Shell},
    {"edit.fillet", QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Fillet"), "fillet", EditKind::Fillet},
    {"edit.chamfer", QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Chamfer"), "chamfer", EditKind::Chamfer},
    {"edit.extrude_sketch", QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Extrude"), "extrude", EditKind::ExtrudeSketch},
    {"edit.move_body", QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Move / Rotate"), "move-body", EditKind::MoveBody},
    {"edit.scale_body", QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Scale"), "scale", EditKind::ScaleBody},
};

struct ViewName {
    const char* name;
    viewport::StandardView view;
};

constexpr ViewName kViews[] = {
    {"front", viewport::StandardView::Front},   {"back", viewport::StandardView::Back},
    {"left", viewport::StandardView::Left},     {"right", viewport::StandardView::Right},
    {"top", viewport::StandardView::Top},       {"bottom", viewport::StandardView::Bottom},
    {"home", viewport::StandardView::Isometric},
};

struct DisplayName {
    const char* name;
    viewport::DisplayMode mode;
};

struct CutName {
    const char* name;
    viewport::SectionCut::Base base;
};

constexpr CutName kCuts[] = {
    {"side", viewport::SectionCut::Base::Side},
    {"front", viewport::SectionCut::Base::Front},
    {"top", viewport::SectionCut::Base::Top},
    {"face", viewport::SectionCut::Base::Face},
};

constexpr DisplayName kDisplayModes[] = {
    {"edges", viewport::DisplayMode::ShadedWithEdges},
    {"shaded", viewport::DisplayMode::Shaded},
    {"wireframe", viewport::DisplayMode::Wireframe},
};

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
                             param::kSideFaces, param::kCopyNumber, param::kGrowth, param::kMakes}) {
        if (parameter == name) {
            return true;
        }
    }
    return false;
}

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
        {param::kFlanges, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Flanges")},
        {param::kTees, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Tees")},
        {param::kKeys, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Keys")}};
    return kSwitches;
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
        {param::kKFactor, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "K-Factor")},
        {param::kRadius2, QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Radius at the end")}};
    return kNames;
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

constexpr double kDegrees = 180.0 / std::numbers::pi;
constexpr double kTurnRadius = 140.0; // Of the turning knobs around the center, in view pixels

kernel::Vec3 Plus(const kernel::Vec3& a, const kernel::Vec3& b, double scale) {
    return {a.x + scale * b.x, a.y + scale * b.y, a.z + scale * b.z};
}

double Dot(const kernel::Vec3& a, const kernel::Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

kernel::Vec3 Cross(const kernel::Vec3& a, const kernel::Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

/// From the center to the turning knob of an axis. The three knobs lie apart from each other and
/// from the arrows in the home view.
kernel::Vec3 KnobDirection(const kernel::Vec3& axis, double degrees) {
    constexpr double kHalf = std::numbers::sqrt2 / 2.0;
    kernel::Vec3 start{kHalf, -kHalf, 0.0};
    if (std::abs(axis.x) > 0.999) {
        start = {0.0, -kHalf, kHalf};
    } else if (std::abs(axis.y) > 0.999) {
        start = {kHalf, 0.0, kHalf};
    } else if (std::abs(axis.z) < 0.999) {
        const double level = std::hypot(axis.x, axis.y);
        start = {axis.y / level, -axis.x / level, 0.0};
    }
    const double angle = degrees / kDegrees;
    return Plus(Plus({}, start, std::cos(angle)), Cross(axis, start), std::sin(angle));
}

/// The distance on the screen between a point and the line from `a` to `b`.
double DistanceTo(const viewport::ScreenPoint& at, const viewport::ScreenPoint& a, const viewport::ScreenPoint& b) {
    const double dx = b.x - a.x;
    const double dy = b.y - a.y;
    const double squared = dx * dx + dy * dy;
    const double along = squared > 0.0 ? std::clamp(((at.x - a.x) * dx + (at.y - a.y) * dy) / squared, 0.0, 1.0) : 0.0;
    return std::hypot(at.x - a.x - along * dx, at.y - a.y - along * dy);
}

/// The nearest round step that a finger can still hit at this zoom.
double RoundToStep(double value, double mmPerPixel) {
    constexpr double kPixelsPerStep = 1.5;
    double step = 0.01;
    for (const double wider : {0.05, 0.1, 0.5, 1.0, 5.0, 10.0, 50.0, 100.0}) {
        if (step >= mmPerPixel * kPixelsPerStep) {
            break;
        }
        step = wider;
    }
    return std::round(value / step) * step;
}

// In the order of shell::RenderPanel and shell::HostControl::Kind
constexpr const char* kRenderPanels[] = {"materials", "lighting", "background", "camera", "picture"};
constexpr const char* kControlKinds[] = {"text", "choice", "number", "slider", "switch", "color", "button"};

const std::map<QString, shell::SheetAction>& SheetActions() {
    static const std::map<QString, shell::SheetAction> actions{{QStringLiteral("tablet.drawing"), shell::SheetAction::Open},
                                                               {QStringLiteral("tablet.drawing_done"), shell::SheetAction::Close},
                                                               {QStringLiteral("tablet.drawing_select"), shell::SheetAction::Select},
                                                               {QStringLiteral("tablet.drawing_edit"), shell::SheetAction::Edit},
                                                               {QStringLiteral("tablet.drawing_delete"), shell::SheetAction::Delete}};
    return actions;
}

} // namespace

TabletBridge::TabletBridge(document::ICommandSession& session, QObject* parent)
    : QObject(parent),
      session_(session),
      edit_(session),
      previewTimer_(new QTimer(this)),
      helpTimer_(new QTimer(this)),
      picturesTimer_(new QTimer(this)) {
    // A drag asks for more values than the model can be rebuilt for, so only the last one counts.
    previewTimer_->setSingleShot(true);
    connect(previewTimer_, &QTimer::timeout, this, &TabletBridge::ShowPendingValue);
    // The pictures of the materials come one by one, and each time all of them are loaded again.
    constexpr int kPicturesMs = 400;
    picturesTimer_->setSingleShot(true);
    picturesTimer_->setInterval(kPicturesMs);
    connect(picturesTimer_, &QTimer::timeout, this, [this]() {
        ++renderPictures_;
        emit RenderPicturesUpdated();
    });
    constexpr int kHelpGraceMs = 450;
    helpTimer_->setSingleShot(true);
    helpTimer_->setInterval(kHelpGraceMs);
    connect(helpTimer_, &QTimer::timeout, this, &TabletBridge::hideHelp);
}

void TabletBridge::SetHost(shell::WorkspaceHost* host) {
    host_ = host;
    emit HostUpdated();
    UpdateSketch();
    UpdateSheet();
    UpdateRender(shell::RenderChange::State);
}

void TabletBridge::SetViewport(viewport::ViewportWidget* viewport) {
    viewport_ = viewport;
    if (viewport_) {
        if (viewport_->HasFramedCamera()) {
            UpdateCamera(viewport_->CaptureCameraState());
        }
        AdoptSelection();
    }
}

void TabletBridge::SetQuickViewport(QuickVtkViewport* viewport) {
    quick_ = viewport;
}

void TabletBridge::SetViewOnly(bool viewOnly) {
    viewOnly_ = viewOnly;
}

void TabletBridge::StartOver() {
    pendingValue_.reset();
    edit_.Cancel();
    measuring_ = false;
    lastTap_.reset();
    hidden_.clear();
    ClearSelection();
    setSpread(0.0);
    section_.reset();
    ApplySection();
    ApplyHidden();
}

void TabletBridge::SetShown(bool shown) {
    if (!shown) {
        CommitEdit();
        measuring_ = false;
    }
    if (section_ || (viewport_ && viewport_->Section())) {
        section_.reset(); // Each interface has its own.
        ApplySection();
        if (viewport_) {
            viewport_->SetSection(std::nullopt);
        }
    }
    shown_ = shown;
    if (host_) {
        host_->UseByTouch(shown);
    }
    if (viewport_) {
        viewport_->SetStyle(shown ? viewport::SceneStyle::Paper : viewport::SceneStyle::Backdrop);
        viewport_->SetPickRadius(shown ? PickRadius() : kMouseRadius);
    }
    ApplyHidden();
    if (shown && viewport_) {
        AdoptSelection();
    }
}

template <typename Change>
void TabletBridge::OnView(Change change) {
#if defined(SPARK3D_HAS_QUICK_VTK)
    // The sketch follows the camera of the shared viewport, which passes it on.
    if (quick_ && !(viewport_ && SketchOpen())) {
        change(*quick_);
        return;
    }
#endif
    if (viewport_) {
        change(*viewport_);
    }
}

template <typename Change>
void TabletBridge::OnEveryView(Change change) {
    OnView(change);
    if (quick_ && viewport_) {
        change(*viewport_);
    }
}

// --- State ---

void TabletBridge::UpdateTitle(const QString& title) {
    title_ = title;
    emit TitleUpdated();
}

namespace {

/// Leaves out what only helps with a keyboard.
QString ForTouch(QString message) {
    static const QRegularExpression kChoice(QStringLiteral(",? or (press Esc|type )[^.]*(?=\\.)"));
    static const QRegularExpression kSentence(QStringLiteral("[^.]*\\bEsc\\b[^.]*\\.?"));
    const QString whole = message;
    message = message.remove(kChoice).remove(kSentence).replace(QStringLiteral("from the Content Center"), QStringLiteral("with Standard part")).trimmed();
    return message.isEmpty() ? whole : message;
}

} // namespace

void TabletBridge::ShowToast(const QString& original) {
    const QString message = ForTouch(original);
    if (message.isEmpty()) {
        return;
    }
    toast_ = message;
    emit ToastUpdated();
    emit toastShown();
    emit StatusMessage(message);
}

void TabletBridge::UpdateDocument() {
    for (auto it = hidden_.begin(); it != hidden_.end();) {
        it = session_.GetBodyShape(*it) ? std::next(it) : hidden_.erase(it);
    }
    if ((!sketchId_.empty() && !session_.GetFeature(sketchId_)) || (!datumId_.empty() && !session_.GetFeature(datumId_))) {
        ClearSelection();
    }
    if (edit_.Active() && !edit_.HasResult() && !pendingValue_) {
        StartEdit(edit_.Kind()); // The arrow's place may have moved.
    }
    if (measuring_) {
        UpdateMeasurement();
    }
    emit SelectionUpdated(); // What is selected may have another size now.
#if defined(SPARK3D_HAS_QUICK_VTK)
    if (quick_ && host_ && quickAppearance_ != host_->Appearance()) {
        quickAppearance_ = host_->Appearance();
        quick_->ApplyAppearancePreset(quickAppearance_);
    }
#endif
    emit DocumentUpdated();
}

void TabletBridge::UpdateCamera(const viewport::CameraState& camera) {
    camera_ = camera;
    emit CameraUpdated();
    emit HandleUpdated();
}

void TabletBridge::UpdateSketch() {
    if (SketchOpen()) {
        ClearSelection();
    }
#if defined(SPARK3D_HAS_QUICK_VTK)
    if (quick_ && host_) {
        quick_->SetOpenSketch(host_->SketchState().id);
    }
#endif
    emit SketchUpdated();
    emit PageRedrawn();
    emit DocumentUpdated(); // Undo and Redo now belong to the sketch, or to the model again.
}

void TabletBridge::UpdatePanel() {
    emit SelectionUpdated();
    emit EditUpdated();
    emit HandleUpdated();
}

void TabletBridge::UpdateSheet() {
    if (SheetOpen() && (!items_.empty() || !sketchId_.empty())) {
        ClearSelection();
    }
    emit SheetUpdated();
    emit SketchUpdated(); // It may be covered now, or show again.
    emit PageRedrawn();
    emit DocumentUpdated();
}

void TabletBridge::UpdateRender(shell::RenderChange what) {
    const bool open = RenderOpen();
    if (open != renderOpen_) {
        renderOpen_ = open;
        if (open && (!items_.empty() || !sketchId_.empty())) {
            ClearSelection();
        }
        emit SketchUpdated(); // The picture covers everything else.
        emit PageRedrawn();
        emit DocumentUpdated();
        UpdateRender(shell::RenderChange::Materials);
        what = shell::RenderChange::State;
    }
    switch (what) {
    case shell::RenderChange::State:
        SetRenderPanel(renderPanel_);
        emit RenderProgressed();
        break;
    case shell::RenderChange::Progress: emit RenderProgressed(); break;
    case shell::RenderChange::Materials:
        renderMaterials_ = host_ ? host_->RenderMaterials() : std::vector<shell::HostMaterial>{};
        emit RenderMaterialsUpdated();
        break;
    case shell::RenderChange::Pictures:
        if (!picturesTimer_->isActive()) {
            picturesTimer_->start();
        }
        break;
    case shell::RenderChange::Look: emit PageRedrawn(); break;
    }
}

bool TabletBridge::RenderOpen() const {
    return host_ && host_->RenderState().open;
}

QVariantMap TabletBridge::Render() const {
    const auto state = host_ ? host_->RenderState() : shell::HostRenderState{};
    return {{QStringLiteral("open"), state.open},
            {QStringLiteral("canUndo"), state.canUndo},
            {QStringLiteral("canRedo"), state.canRedo},
            {QStringLiteral("material"), QString::fromStdString(state.material)}};
}

QVariantMap TabletBridge::RenderProgress() const {
    const auto state = host_ ? host_->RenderState() : shell::HostRenderState{};
    return {{QStringLiteral("text"), QString::fromStdString(state.progress)}, {QStringLiteral("saving"), state.saving}};
}

void TabletBridge::SetRenderPanel(const QString& name) {
    renderPanel_ = name;
    renderControls_.clear();
    const auto found = std::find_if(std::begin(kRenderPanels), std::end(kRenderPanels),
                                    [&name](const char* known) { return name == QLatin1String(known); });
    if (host_ && found != std::end(kRenderPanels)) {
        for (const auto& control : host_->RenderControls(static_cast<shell::RenderPanel>(found - std::begin(kRenderPanels)))) {
            QStringList choices;
            for (const auto& choice : control.choices) {
                choices << QString::fromStdString(choice);
            }
            renderControls_ << QVariantMap{{QStringLiteral("kind"), QLatin1String(kControlKinds[static_cast<std::size_t>(control.kind)])},
                                           {QStringLiteral("id"), QString::fromStdString(control.id)},
                                           {QStringLiteral("label"), QString::fromStdString(control.label)},
                                           {QStringLiteral("text"), QString::fromStdString(control.text)},
                                           {QStringLiteral("value"), control.value},
                                           {QStringLiteral("least"), control.least},
                                           {QStringLiteral("most"), control.most},
                                           {QStringLiteral("unit"), QString::fromStdString(control.unit)},
                                           {QStringLiteral("choices"), choices},
                                           {QStringLiteral("usable"), control.usable}};
        }
    }
    emit RenderUpdated();
}

QVariantList TabletBridge::RenderMaterials() const {
    QVariantList out;
    for (const auto& material : renderMaterials_) {
        out << QVariantMap{{QStringLiteral("id"), QString::fromStdString(material.id)},
                           {QStringLiteral("name"), QString::fromStdString(material.name)}};
    }
    return out;
}

QImage TabletBridge::MaterialPicture(int index) const {
    return host_ && index >= 0 && index < static_cast<int>(renderMaterials_.size())
               ? host_->RenderMaterialPicture(renderMaterials_[static_cast<std::size_t>(index)].id)
               : QImage();
}

void TabletBridge::setRenderControl(const QString& id, double value) {
    for (const auto& entry : std::as_const(renderControls_)) {
        const auto control = entry.toMap();
        if (control.value(QStringLiteral("id")).toString() != id) {
            continue;
        }
        const QString kind = control.value(QStringLiteral("kind")).toString();
        if (kind == QLatin1String("choice") || kind == QLatin1String("button") || value < control.value(QStringLiteral("least")).toDouble()) {
            // These may open a dialog.
            WithHost([name = id.toStdString(), value](shell::WorkspaceHost& host) { host.SetRenderControl(name, value); });
        } else if (host_) {
            host_->SetRenderControl(id.toStdString(), value);
        }
        return;
    }
    if (host_) { // In another panel, such as Cancel
        host_->SetRenderControl(id.toStdString(), value);
    }
}

void TabletBridge::searchMaterials(const QString& text) {
    if (host_) {
        host_->SearchRenderMaterials(text.toStdString());
    }
}

void TabletBridge::useMaterial(const QString& id) {
    if (host_) {
        host_->UseRenderMaterial(id.toStdString());
    }
}

void TabletBridge::setRenderMargins(double left, double top, double right, double bottom) {
    if (host_) {
        host_->SetRenderMargins(left, top, right, bottom);
    }
}

SelectionKind TabletBridge::Kind() const {
    return items_.empty() ? SelectionKind::None : items_.back().kind;
}

std::vector<std::string> TabletBridge::SelectedIds() const {
    std::vector<std::string> ids;
    for (const auto& item : items_) {
        ids.push_back(item.kind == SelectionKind::Body ? item.bodyId : item.subId);
    }
    return ids;
}

QString TabletBridge::SelectionKindString() const {
    if (!sketchId_.empty()) {
        return QStringLiteral("sketch");
    }
    if (!datumId_.empty()) {
        return QStringLiteral("datum");
    }
    switch (Kind()) {
    case SelectionKind::Face: return QStringLiteral("face");
    case SelectionKind::Edge: return QStringLiteral("edge");
    case SelectionKind::Body: return QStringLiteral("body");
    case SelectionKind::Area:
    case SelectionKind::Vertex:
    case SelectionKind::Sketch:
    case SelectionKind::Datum:
    case SelectionKind::None: break;
    }
    return QStringLiteral("none");
}

QString TabletBridge::SelectionLabel() const {
    if (!sketchId_.empty()) {
        const auto sketch = session_.GetFeature(sketchId_);
        return sketch ? QString::fromStdString(sketch->name) : QString();
    }
    if (const auto datum = session_.GetFeature(datumId_); datum && !datumId_.empty()) {
        return QString::fromStdString(datum->name);
    }
    const auto count = items_.size();
    switch (Kind()) {
    case SelectionKind::Face:
        return count == 1 ? tr("Face") : tr("%1 faces").arg(count);
    case SelectionKind::Edge:
        return count == 1 ? tr("Edge") : tr("%1 edges").arg(count);
    case SelectionKind::Body:
        if (viewOnly_ && count == 1) {
            for (const auto& body : session_.ListBodies()) {
                if (body.id == items_.front().bodyId) {
                    return QString::fromStdString(body.name.empty() ? body.id : body.name);
                }
            }
        }
        return count == 1 ? tr("Body") : tr("%1 bodies").arg(count);
    case SelectionKind::Area:
    case SelectionKind::Vertex:
    case SelectionKind::Sketch:
    case SelectionKind::Datum:
    case SelectionKind::None: break;
    }
    return {};
}

QString TabletBridge::SelectionBody() const {
    return items_.size() == 1 ? QString::fromStdString(items_.front().bodyId) : QString();
}

QString TabletBridge::SelectionSize() const {
    return items_.size() == 1 ? viewport::ShortSize(session_, items_.front()) : QString();
}

bool TabletBridge::PanelOpen() const {
    return hostBusy_ || (host_ && host_->WantsPicks());
}

QVariantList TabletBridge::Actions() const {
    QVariantList out;
    const auto edit = [&](EditKind kind) {
        for (const auto& action : kEditActions) {
            if (action.kind == kind) {
                auto entry = MenuEntry(QLatin1String(action.id), tr(action.label), QLatin1String(action.icon));
                entry[QStringLiteral("active")] = edit_.Kind() == kind;
                out << entry;
            }
        }
    };
    const auto own = [&](const char* id, const QString& label, const char* icon) {
        out << MenuEntry(QLatin1String(id), label, QLatin1String(icon));
    };
    const auto desktop = [&](const char* id, const QString& label, const char* icon) {
        if (host_) {
            own(id, label, icon);
        }
    };

    if (measuring_ || PanelOpen()) {
        return out;
    }
    if (viewOnly_) {
        if (Kind() == SelectionKind::Body) {
            own("tablet.isolate", tr("Isolate"), "isolate");
            own("tablet.hide", tr("Hide"), "hide");
        }
        return out;
    }
    if (!sketchId_.empty()) {
        edit(EditKind::ExtrudeSketch);
        desktop("revolveButton", tr("Revolve"), "revolve");
        desktop("tablet.edit_sketch", tr("Edit Sketch"), "edit-sketch");
        return out;
    }
    if (!datumId_.empty()) {
        if (const auto datum = session_.GetFeature(datumId_); datum && datum->type == FeatureType::WorkPlane) {
            desktop("sketch.on_face", tr("Sketch"), "sketch");
        }
        desktop("tablet.edit_datum", tr("Edit"), "edit-feature");
        return out;
    }
    switch (Kind()) {
    case SelectionKind::Face: {
        const bool one = items_.size() == 1;
        const auto faces = session_.ListFaces(items_.back().bodyId);
        const auto allAre = [&](kernel::FaceSurfaceType type) {
            return std::all_of(items_.begin(), items_.end(), [&](const auto& item) {
                return std::any_of(faces.begin(), faces.end(), [&](const auto& f) {
                    return f.id == item.subId && f.info.surfaceType == type;
                });
            });
        };
        const bool flat = allAre(kernel::FaceSurfaceType::Plane);
        const bool round = allAre(kernel::FaceSurfaceType::Cylinder);
        if (CanOffset()) {
            edit(EditKind::OffsetFace);
        }
        if (flat) {
            edit(EditKind::Extrude);
        }
        if (flat && one) {
            edit(EditKind::TiltFace);
        }
        if (flat) {
            edit(EditKind::Shell);
            desktop("draftButton", tr("Draft"), "draft");
        }
        if (flat && one) {
            desktop("sketch.on_face", tr("Sketch"), "sketch");
            desktop("holeButton", tr("Hole"), "hole");
        }
        if (round && one) {
            desktop("threadButton", tr("Thread"), "thread");
            const auto face = std::find_if(faces.begin(), faces.end(), [&](const auto& f) { return f.id == items_.back().subId; });
            const auto shape = session_.GetBodyShape(items_.back().bodyId);
            if (shape && document::PlaneOnRoundFace(shape.value, face->currentIndex, 0.0)) { // Not inside a hole
                desktop("sketch.on_face", tr("Sketch"), "sketch");
                desktop("holeButton", tr("Hole"), "hole");
            }
        }
        own("tablet.delete_face", one ? tr("Delete Face") : tr("Delete Faces"), "delete-face");
        if (flat && one) {
            own("tablet.look_at", tr("Look At"), "look-at");
        }
        break;
    }
    case SelectionKind::Edge:
        edit(EditKind::Fillet);
        edit(EditKind::Chamfer);
        break;
    case SelectionKind::Body:
        edit(EditKind::MoveBody);
        edit(EditKind::ScaleBody);
        if (items_.size() > 1) {
            own("tablet.union", tr("Union"), "union");
            own("tablet.subtract", tr("Subtract"), "subtract");
            own("tablet.intersect", tr("Intersect"), "intersect");
        } else {
            desktop("splitBodyButton", tr("Split"), "split-body");
        }
        desktop("rectangularPatternButton", tr("Pattern"), "pattern-rect");
        desktop("circularPatternButton", tr("Circular"), "pattern-circ");
        desktop("mirrorButton", tr("Mirror"), "mirror");
        own("tablet.isolate", tr("Isolate"), "isolate");
        own("tablet.hide", tr("Hide"), "hide");
        break;
    case SelectionKind::Area:
    case SelectionKind::Vertex:
    case SelectionKind::Sketch:
    case SelectionKind::Datum:
    case SelectionKind::None:
        break;
    }
    return out;
}

QVariantList TabletBridge::ViewAxes() const {
    const auto axes = viewport::AxesOf(camera_);
    QVariantList out;
    for (const auto& axis : {axes.right, axes.up, axes.forward}) {
        out << axis.x << axis.y << axis.z;
    }
    return out;
}

QVariantList TabletBridge::Items() const {
    QVariantList out;
    const auto bodies = session_.ListBodies();
    std::map<std::string, int> copies;
    for (const auto& body : bodies) {
        ++copies[body.name];
    }
    std::map<std::string, int> seen;
    for (const auto& body : bodies) {
        const QString id = QString::fromStdString(body.id);
        QString name = body.name.empty() ? id : QString::fromStdString(body.name);
        if (!body.name.empty() && copies[body.name] > 1) {
            name = tr("%1 (%2)").arg(name).arg(++seen[body.name]);
        }
        const bool selected = Kind() == SelectionKind::Body &&
                              std::any_of(items_.begin(), items_.end(), [&](const auto& item) { return item.bodyId == body.id; });
        out << QVariantMap{{QStringLiteral("id"), id},
                           {QStringLiteral("name"), name},
                           {QStringLiteral("selected"), selected},
                           {QStringLiteral("icon"), QStringLiteral("part")},
                           {QStringLiteral("isBody"), true},
                           {QStringLiteral("shown"), !hidden_.contains(body.id)}};
    }
    for (const auto& feature : session_.ListFeatures()) {
        if (feature.type == FeatureType::Sketch) {
            out << QVariantMap{{QStringLiteral("id"), QString::fromStdString(feature.id)},
                               {QStringLiteral("name"), QString::fromStdString(feature.name)},
                               {QStringLiteral("selected"), feature.id == sketchId_},
                               {QStringLiteral("icon"), QStringLiteral("sketch")},
                               {QStringLiteral("isBody"), false},
                               {QStringLiteral("shown"), true}};
        }
    }
    return out;
}

namespace {

bool IsAngle(const std::string& parameter) {
    return parameter.starts_with("angle") || parameter.ends_with("Deg");
}

bool IsCount(const std::string& parameter) {
    namespace param = document::param;
    for (const char* name : {param::kKFactor, param::kFactor, param::kTurns, param::kTeeth, param::kTeeth2, param::kShift,
                             param::kShift2, param::kPasses, param::kMotorTubes, param::kFirstCount, param::kSecondCount}) {
        if (parameter == name) {
            return true;
        }
    }
    return parameter.starts_with("count") || parameter.ends_with("Weight") || Switches().contains(parameter);
}

} // namespace

QVariantList TabletBridge::History() const {
    namespace param = document::param;
    const auto unit = document::UnitOf(session_);
    QVariantList out;
    const auto features = session_.ListFeatures();
    for (std::size_t i = 0; i < features.size(); ++i) {
        const auto& feature = features[i];
        QVariantList parameters;
        for (const auto& [name, stored] : feature.parameters) {
            if (IsChoice(name)) {
                continue;
            }
            // Thickness is stored with a sign that says to which side the walls grow.
            const double value = name == param::kAngleRadians ? stored * 180.0 / std::numbers::pi
                                 : name == param::kThickness  ? std::abs(stored)
                                                              : stored;
            const bool isAngle = IsAngle(name);
            const bool isCount = IsCount(name);
            parameters << QVariantMap{{QStringLiteral("name"), QString::fromStdString(name)},
                                      {QStringLiteral("label"), LabelOf(name)},
                                      {QStringLiteral("isSwitch"), Switches().contains(name)},
                                      {QStringLiteral("unit"), isAngle ? tr("deg") : isCount ? QString() : QString::fromLatin1(document::SymbolOf(unit))},
                                      {QStringLiteral("value"), isAngle || isCount ? value : value / document::MillimetersIn(unit)}};
        }
        // Direct modeling steps are only named after their ID.
        const bool named = !feature.name.empty() && feature.name != feature.id;
        out << QVariantMap{{QStringLiteral("id"), QString::fromStdString(feature.id)},
                           {QStringLiteral("name"), named ? QString::fromStdString(feature.name) : NameOf(feature.type)},
                           {QStringLiteral("icon"), IconFor(feature)},
                           {QStringLiteral("isSketch"), feature.type == FeatureType::Sketch},
                           {QStringLiteral("suppressed"), feature.suppressed},
                           {QStringLiteral("rolledBack"), feature.rolledBack},
                           {QStringLiteral("error"), QString::fromStdString(feature.error)},
                           {QStringLiteral("isFirst"), i == 0},
                           {QStringLiteral("isLast"), i + 1 == features.size()},
                           {QStringLiteral("parameters"), parameters}};
    }
    return out;
}

bool TabletBridge::CanUndo() const {
    return RenderOpen() ? host_->RenderState().canUndo : SheetOpen() ? host_->SheetState().canUndo : SketchOpen() || edit_.HasResult() || session_.CanUndo();
}

bool TabletBridge::CanRedo() const {
    return RenderOpen() ? host_->RenderState().canRedo : SheetOpen() ? host_->SheetState().canRedo : SketchOpen() || (!edit_.HasResult() && session_.CanRedo());
}

QString TabletBridge::DisplayModeName() const {
    for (const auto& [name, mode] : kDisplayModes) {
        if (mode == displayMode_) {
            return QLatin1String(name);
        }
    }
    return {};
}

bool TabletBridge::SketchOpen() const {
    return host_ && host_->SketchState().open && !SheetOpen() && !RenderOpen();
}

bool TabletBridge::SheetOpen() const {
    return host_ && host_->SheetState().open;
}

QVariantMap TabletBridge::Sheet() const {
    const auto state = host_ ? host_->SheetState() : shell::HostSheetState{};
    QStringList sheets;
    for (const auto& name : state.sheets) {
        sheets << QString::fromStdString(name);
    }
    return {{QStringLiteral("open"), state.open},
            {QStringLiteral("tool"), QString::fromStdString(state.tool)},
            {QStringLiteral("hasSelection"), state.hasSelection},
            {QStringLiteral("canUndo"), state.canUndo},
            {QStringLiteral("canRedo"), state.canRedo},
            {QStringLiteral("sheets"), sheets},
            {QStringLiteral("current"), state.current}};
}

QVariantMap TabletBridge::Sketch() const {
    const auto state = host_ ? host_->SketchState() : shell::HostSketchState{};
    return {{QStringLiteral("open"), SketchOpen()},
            {QStringLiteral("tool"), QString::fromStdString(state.tool)},
            {QStringLiteral("construction"), state.construction},
            {QStringLiteral("hasSelection"), state.hasSelection},
            {QStringLiteral("status"), QString::fromStdString(state.constraintStatus)}};
}

void TabletBridge::PaintPage(QPainter& painter, int width, int height) {
    if (host_ && shown_) {
        painter.setClipRegion(QRegion(0, 0, width, height) - covered_);
        host_->PaintPage(painter, width, height);
    }
}

void TabletBridge::SetCovered(const QRect& place) {
    if (covered_ != place) {
        covered_ = place;
        emit PageRedrawn();
    }
}

// --- Selection ---

void TabletBridge::Select(std::vector<viewport::SelectionInfo> items) {
    items_ = std::move(items);
    sketchId_.clear();
    datumId_.clear();
    if (viewport_) {
        const bool before = std::exchange(syncing_, true);
        viewport_->SetSelectedItems(items_); // Tells the desktop as well
        syncing_ = before;
    }
    UpdateMeasurement();
    StartDefaultEdit();
    emit SelectionUpdated();
}

void TabletBridge::AdoptSelection() {
    items_ = viewport_->SelectedItems();
    sketchId_.clear();
    datumId_.clear();
    UpdateMeasurement();
    StartDefaultEdit();
    emit SelectionUpdated();
}

void TabletBridge::UpdateSelection(const viewport::SelectionInfo&) {
    if (syncing_ || !shown_ || !viewport_ || viewport_->SelectedItems() == items_) {
        return;
    }
    if (!PanelOpen()) {
        CommitEdit();
    }
    AdoptSelection();
}

void TabletBridge::Picked(const viewport::SelectionInfo& item, double x, double y, bool twice) {
    // Looking up the item and showing it as selected takes a moment that is not the person's.
    const auto restart = qScopeGuard([this]() {
        if (lastTap_) {
            sinceTap_.restart();
        }
    });
    if (PanelOpen()) {
        if (!twice && viewport_) {
            viewport_->ClickItem(item);
        }
        return;
    }
    if (measuring_) {
        PickedForMeasuring(item, twice);
        return;
    }
    if (viewOnly_) {
        const bool again = !twice && items_ == std::vector{item};
        Select(item.kind == SelectionKind::None || again ? std::vector<viewport::SelectionInfo>{} : std::vector{item});
        return;
    }
    if (const auto sketch = twice ? std::string() : SketchAt(x, y, item); !sketch.empty()) {
        SelectSketch(sketch);
        return;
    }
    if (item.kind == SelectionKind::None) {
        ClearSelection();
        if (viewport_ && !twice) {
            viewport_->ClickColoredPart(x, y);
        }
        return;
    }
    // The first tap of two may have taken the body out again.
    if (!twice || std::find(items_.begin(), items_.end(), item) == items_.end()) {
        Select(viewport::Toggled(items_, item));
    }
}

void TabletBridge::DatumPicked(const std::string& id, const viewport::SelectionInfo& item, double x, double y) {
    if (PanelOpen() ? viewport_ && viewport_->DatumsPickable() : viewport_ && !measuring_ && !viewOnly_ && SketchAt(x, y, item).empty()) {
        const bool again = datumId_ == id;
        if (!PanelOpen()) {
            ClearSelection();
            if (again) {
                return;
            }
            datumId_ = id;
        }
        const bool before = std::exchange(syncing_, true);
        viewport_->PickDatum(id); // Tells the desktop, which offers it to an open panel
        syncing_ = before;
        emit SelectionUpdated();
        return;
    }
    Picked(item, x, y, false);
}

void TabletBridge::PickedForMeasuring(const viewport::SelectionInfo& item, bool twice) {
    if (item.kind == SelectionKind::None) {
        Select({});
        return;
    }
    auto items = items_;
    if (twice && !items.empty() && items.back().bodyId == item.bodyId) {
        items.pop_back(); // The face or edge that the first tap of the two picked
    }
    if (std::erase(items, item) == 0) {
        if (items.size() == 2) {
            items.erase(items.begin());
        }
        items.push_back(item);
    }
    Select(std::move(items));
}

std::string TabletBridge::SketchAt(double x, double y, const viewport::SelectionInfo& behind) const {
    if (behind.kind == SelectionKind::Edge || behind.kind == SelectionKind::Body) {
        return {};
    }
    const auto face = behind.kind == SelectionKind::Face ? session_.GetFacePlane(behind.bodyId, behind.subId)
                                                         : kernel::Result<kernel::Plane3>{};
    if (behind.kind == SelectionKind::Face && !face) {
        return {};
    }
    std::string nearest;
    double best = PickRadius();
    for (const auto& sketch : viewport::CaptureSketches(session_)) {
        const auto feature = session_.GetFeature(sketch.id);
        if (!feature || !feature->sketch) {
            continue;
        }
        if (face) {
            // In front of a body only a sketch that lies on the face shows for certain.
            const auto& [origin, normal, xDir] = feature->plane;
            const double off = Dot(Plus(origin, face.value.origin, -1.0), face.value.normal);
            if (std::abs(off) > 1.0e-4 || std::abs(Dot(normal, face.value.normal)) < 0.9999) {
                continue;
            }
        }
        const bool closed = document::IsClosedProfile(*feature->sketch);
        bool inside = false;
        double distance = 2.0 * PickRadius();
        for (const auto& line : sketch.lines) {
            for (std::size_t i = 1; i < line.size(); ++i) {
                const auto a = OnScreen(line[i - 1]);
                const auto b = OnScreen(line[i]);
                if (!a || !b) {
                    continue;
                }
                distance = std::min(distance, DistanceTo({x, y}, *a, *b));
                if ((a->y > y) != (b->y > y) && x < a->x + (y - a->y) / (b->y - a->y) * (b->x - a->x)) {
                    inside = !inside;
                }
            }
        }
        if (inside && closed) {
            distance = std::min(distance, 0.5 * PickRadius());
        }
        if (distance < best) {
            best = distance;
            nearest = sketch.id;
        }
    }
    return nearest;
}

void TabletBridge::ClearSelection() {
    pendingValue_.reset();
    Select({});
}

void TabletBridge::SelectSketch(const std::string& id) {
    CommitEdit();
    ClearSelection();
    sketchId_ = id;
    StartDefaultEdit();
    emit SelectionUpdated();
}

void TabletBridge::selectItem(const QString& id) {
    const std::string wanted = id.toStdString();
    CommitEdit();
    if (session_.GetBodyShape(wanted)) {
        const viewport::SelectionInfo body{SelectionKind::Body, wanted, {}, -1, wanted};
        if (PanelOpen() || viewOnly_) {
            Picked(body, 0.0, 0.0, false);
        } else {
            // The list picks bodies one after the other, like taps on the model.
            Select(Kind() == SelectionKind::Body && !measuring_ ? viewport::Toggled(items_, body)
                                                                : std::vector{body});
        }
    } else if (session_.GetFeature(wanted)) {
        SelectSketch(wanted);
    }
}

// --- Values ---

bool TabletBridge::CanOffset() const {
    const auto faces = session_.ListFaces(items_.back().bodyId);
    return std::all_of(items_.begin(), items_.end(), [&](const auto& item) {
        return std::any_of(faces.begin(), faces.end(), [&](const auto& face) {
            return face.id == item.subId && (face.info.surfaceType == kernel::FaceSurfaceType::Plane ||
                                             face.info.surfaceType == kernel::FaceSurfaceType::Cylinder);
        });
    });
}

void TabletBridge::StartDefaultEdit() {
    EditKind kind = EditKind::None;
    if (viewOnly_ || measuring_ || PanelOpen() || Exploded()) {
        kind = EditKind::None;
    } else if (!sketchId_.empty()) {
        kind = EditKind::ExtrudeSketch;
    } else if (Kind() == SelectionKind::Edge) {
        kind = EditKind::Fillet;
    } else if (Kind() == SelectionKind::Body) {
        kind = EditKind::MoveBody;
    } else if (Kind() == SelectionKind::Face && CanOffset()) {
        kind = EditKind::OffsetFace;
    }
    StartEdit(kind);
}

void TabletBridge::StartEdit(EditKind kind) {
    activeHandle_ = 0;
    if (kind != EditKind::None && Exploded()) {
        kind = EditKind::None;
        ShowToast(tr("Choose Exploded View again to put the parts together first."));
    }
    if (kind == EditKind::None) {
        edit_.Finish();
    } else {
        EditTarget target;
        target.sketchId = sketchId_;
        if (Kind() == SelectionKind::Body) {
            target.bodyIds = SelectedIds();
        } else if (!items_.empty()) {
            target.bodyId = items_.back().bodyId;
            target.subIds = SelectedIds();
        }
        if (const auto error = edit_.Start(kind, target); !error.empty()) {
            ShowToast(QString::fromStdString(error));
        }
    }
    emit EditUpdated();
    emit HandleUpdated();
}

namespace {

QString UnitText(EditHandle::Unit unit, double value, document::LengthUnit length) {
    switch (unit) {
    case EditHandle::Unit::Length:
        return viewport::LengthText(value, length);
    case EditHandle::Unit::Angle:
        return TabletBridge::tr("%1°").arg(viewport::NumberText(value, 2));
    case EditHandle::Unit::Factor:
        return TabletBridge::tr("%1 ×").arg(viewport::NumberText(value));
    }
    return {};
}

} // namespace

QString TabletBridge::EditText() const {
    return edit_.Active() ? UnitText(HandleAt(activeHandle_).unit, EditValue(), document::UnitOf(session_)) : QString();
}

int TabletBridge::HandleCount() const {
    return static_cast<int>(edit_.Handles().size()) + (section_ ? 1 : 0);
}

EditHandle TabletBridge::HandleAt(int handle) const {
    const auto index = static_cast<std::size_t>(handle);
    if (index < edit_.Handles().size()) {
        return edit_.Handles()[index];
    }
    if (section_ && index == edit_.Handles().size()) {
        // Beside the middle of the model, but on the plane
        const auto axis = section_->Axis();
        EditHandle out{{}, axis};
        kernel::Vec3 middle{};
        for (const auto base : {viewport::SectionCut::Base::Side, viewport::SectionCut::Base::Front,
                                viewport::SectionCut::Base::Top}) {
            const auto cut = viewport::MiddleCut(session_, base);
            middle = Plus(middle, cut.Axis(), cut.offset);
        }
        const kernel::Vec3 from = section_->base == viewport::SectionCut::Base::Face ? section_->face.origin : kernel::Vec3{};
        out.base = Plus(middle, axis, Dot(Plus(from, middle, -1.0), axis));
        return out;
    }
    return {};
}

double TabletBridge::HandleValue(int handle) const {
    const auto index = static_cast<std::size_t>(handle);
    return section_ && index == edit_.Handles().size() ? section_->offset : edit_.Value(index);
}

kernel::Vec3 TabletBridge::HandleBase(int handle) const {
    const auto own = HandleAt(handle);
    kernel::Vec3 at = own.base;
    if (static_cast<std::size_t>(handle) >= edit_.Handles().size()) {
        return Plus(at, own.direction, HandleValue(handle));
    }
    // All handles of an edit go where the arrows have moved to.
    for (std::size_t i = 0; i < edit_.Handles().size(); ++i) {
        const auto& other = edit_.Handles()[i];
        if (other.unit != EditHandle::Unit::Angle) {
            at = Plus(at, other.direction, other.perUnit * edit_.Value(i));
        }
    }
    return at;
}

std::optional<viewport::ScreenPoint> TabletBridge::OnScreen(const kernel::Vec3& point) const {
    return viewport::ProjectToScreen(camera_, viewSize_.width(), viewSize_.height(), point);
}

viewport::ScreenPoint TabletBridge::ScreenPerMm(const kernel::Vec3& base, const kernel::Vec3& direction) const {
    const double mmPerPixel = viewport::ModelPerPixel(camera_, viewSize_.height(), base);
    const double reach = 10.0 * mmPerPixel;
    const auto from = OnScreen(base);
    const auto to = OnScreen(Plus(base, direction, reach));
    if (mmPerPixel <= 0.0 || !from || !to) {
        return {};
    }
    const viewport::ScreenPoint perMm{(to->x - from->x) / reach, (to->y - from->y) / reach};
    constexpr double kShortest = 0.15;
    return std::hypot(perMm.x, perMm.y) * mmPerPixel > kShortest ? perMm : viewport::ScreenPoint{};
}

QVariantMap TabletBridge::ShowHandle(int handle) const {
    const auto index = static_cast<std::size_t>(handle);
    const bool isSection = index >= edit_.Handles().size();
    const auto own = HandleAt(handle);
    const double value = HandleValue(handle);
    const bool turns = own.unit == EditHandle::Unit::Angle;
    static const char* const kNames[] = {
        QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Move along X"),
        QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Move along Y"),
        QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Move along Z"),
        QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Turn around X"),
        QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Turn around Y"),
        QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Turn around Z")};
    const bool many = !isSection && edit_.Handles().size() > 1;
    const bool moves = edit_.Kind() == EditKind::MoveBody;
    QVariantMap out{{QStringLiteral("visible"), false},
                    {QStringLiteral("kind"), isSection ? QStringLiteral("section")
                                             : turns   ? QStringLiteral("turn")
                                                       : QStringLiteral("arrow")},
                    {QStringLiteral("x"), 0.0},
                    {QStringLiteral("y"), 0.0},
                    {QStringLiteral("angle"), 0.0},
                    {QStringLiteral("name"), isSection                                    ? tr("Section position")
                                             : many && moves && index < std::size(kNames) ? tr(kNames[index])
                                                                                          : tr("Exact value")},
                    {QStringLiteral("value"), own.unit == EditHandle::Unit::Length ? value / document::MillimetersIn(document::UnitOf(session_)) : value},
                    {QStringLiteral("unit"), turns                                  ? tr("deg")
                                             : own.unit == EditHandle::Unit::Factor ? tr("times")
                                                                                    : QString::fromLatin1(document::SymbolOf(document::UnitOf(session_)))},
                    {QStringLiteral("text"), UnitText(own.unit, value, document::UnitOf(session_))},
                    // Six labels at once would hide the model.
                    {QStringLiteral("labeled"), !many || (handle == activeHandle_ && edit_.HasResult())}};
    if (viewSize_.isEmpty() || PageOpen()) {
        return out;
    }
    auto at = HandleBase(handle);
    viewport::ScreenPoint along{};
    if (turns) {
        const auto knob = KnobDirection(own.direction, value);
        const double radius = kTurnRadius * viewport::ModelPerPixel(camera_, viewSize_.height(), at);
        const auto center = OnScreen(at);
        at = Plus(at, knob, radius);
        const auto place = OnScreen(at);
        if (!center || !place || std::hypot(place->x - center->x, place->y - center->y) < 0.35 * kTurnRadius) {
            return out; // It would cover the arrows.
        }
        along = ScreenPerMm(at, Cross(own.direction, knob));
        if (along.x == 0.0 && along.y == 0.0) {
            along = {-(place->y - center->y), place->x - center->x};
        }
    } else {
        along = ScreenPerMm(at, own.direction);
        if (along.x == 0.0 && along.y == 0.0) {
            if (many) {
                return out; // The other arrows and a turn of the view are better than a guess.
            }
            along = {0.0, -1.0};
        }
    }
    if (const auto place = OnScreen(at)) {
        out[QStringLiteral("visible")] = true;
        out[QStringLiteral("x")] = place->x;
        out[QStringLiteral("y")] = place->y;
        out[QStringLiteral("angle")] = std::atan2(along.y, along.x) * kDegrees;
    }
    return out;
}

QVariantList TabletBridge::Handles() const {
    QVariantList out;
    for (int i = 0; i < HandleCount(); ++i) {
        out << ShowHandle(i);
    }
    return out;
}

void TabletBridge::handlePress(int handle, double x, double y) {
    if (handle < 0 || handle >= HandleCount()) {
        pressHandle_ = -1;
        return;
    }
    ShowPendingValue(); // It belongs to the handle that was dragged before.
    pressHandle_ = handle;
    pressAt_ = {x, y};
    pressValue_ = HandleValue(handle);
    pressTurn_ = 0.0;
    const auto own = HandleAt(handle);
    const auto base = HandleBase(handle);
    if (own.unit != EditHandle::Unit::Angle) {
        pressScale_ = ScreenPerMm(base, own.direction);
        if (pressScale_.x == 0.0 && pressScale_.y == 0.0) {
            // Along the line of sight, dragging up counts.
            const double mmPerPixel = viewport::ModelPerPixel(camera_, viewSize_.height(), base);
            pressScale_ = {0.0, mmPerPixel > 0.0 ? -1.0 / mmPerPixel : 0.0};
        }
        return;
    }
    const auto center = OnScreen(base);
    const auto forward = viewport::AxesOf(camera_).forward;
    const double facing = Dot(forward, own.direction);
    constexpr double kEdgeOn = 0.3;
    if (center && std::abs(facing) > kEdgeOn) {
        pressCenter_ = *center;
        pressTurn_ = facing < 0.0 ? -1.0 : 1.0; // The angle on the screen grows clockwise.
        pressAngle_ = std::atan2(y - center->y, x - center->x) * kDegrees;
        return;
    }
    // Seen from the side, the finger drags the front of the turning body.
    auto along = ScreenPerMm(base, Cross(forward, own.direction));
    const double length = std::hypot(along.x, along.y);
    const double pixelsPerDegree = kTurnRadius / kDegrees;
    pressScale_ = length > 0.0 ? viewport::ScreenPoint{along.x / length * pixelsPerDegree, along.y / length * pixelsPerDegree}
                               : viewport::ScreenPoint{};
}

void TabletBridge::handleMove(double x, double y) {
    lastTap_.reset();
    if (pressHandle_ < 0 || pressHandle_ >= HandleCount()) {
        return;
    }
    const auto own = HandleAt(pressHandle_);
    double value = 0.0;
    if (pressTurn_ != 0.0) {
        const double angle = std::atan2(y - pressCenter_.y, x - pressCenter_.x) * kDegrees;
        pressValue_ += pressTurn_ * std::remainder(angle - pressAngle_, 360.0);
        pressAngle_ = angle;
        value = std::round(pressValue_);
    } else {
        const double lengthSquared = pressScale_.x * pressScale_.x + pressScale_.y * pressScale_.y;
        if (lengthSquared <= 0.0) {
            return;
        }
        const double moved = ((x - pressAt_.x) * pressScale_.x + (y - pressAt_.y) * pressScale_.y) / lengthSquared;
        value = own.unit == EditHandle::Unit::Angle
                    ? std::round(pressValue_ + moved)
                    : RoundToStep(pressValue_ + moved / own.perUnit, 1.0 / (std::sqrt(lengthSquared) * own.perUnit));
    }
    if (section_ && static_cast<std::size_t>(pressHandle_) == edit_.Handles().size()) {
        setHandleValue(pressHandle_, value);
        return;
    }
    activeHandle_ = pressHandle_;
    pendingValue_ = value;
    if (!previewTimer_->isActive()) {
        previewTimer_->start(0);
    }
}

void TabletBridge::setHandleValue(int handle, double value) {
    if (section_ && static_cast<std::size_t>(handle) == edit_.Handles().size()) {
        section_->offset = value;
        ApplySection();
        return;
    }
    if (handle >= 0 && handle < HandleCount()) {
        ShowPendingValue();
        activeHandle_ = handle;
    }
    setEditValue(value);
}

void TabletBridge::typeHandleValue(int handle, double value) {
    const bool isLength = HandleAt(handle).unit == EditHandle::Unit::Length;
    setHandleValue(handle, isLength ? value * document::MillimetersIn(document::UnitOf(session_)) : value);
}

void TabletBridge::setEditValue(double value) {
    if (!edit_.Active()) {
        ShowToast(tr("Tap a face or edge first."));
        return;
    }
    if (value < 0.0 && !edit_.AllowsNegative()) {
        ShowToast(tr("This value cannot be negative."));
        return;
    }
    pendingValue_ = value;
    ShowPendingValue();
}

bool TabletBridge::ShowPendingValue() {
    if (!pendingValue_ || !edit_.Active()) {
        pendingValue_.reset();
        return true;
    }
    const double value = *pendingValue_;
    const double before = EditValue();
    pendingValue_.reset();
    const auto error = edit_.SetValue(value, static_cast<std::size_t>(activeHandle_));
    if (EditValue() != before) {
        SyncViews();
    }
    emit EditUpdated();
    emit HandleUpdated();
    emit DocumentUpdated();
    if (const QString reason = QString::fromStdString(error); !reason.isEmpty()) {
        ShowToast(reason);
        return false;
    }
    return true;
}

void TabletBridge::SyncViews() {
    syncing_ = true;
    if (viewport_) {
        viewport_->SyncDocument(session_);
    }
#if defined(SPARK3D_HAS_QUICK_VTK)
    if (quick_) {
        quick_->SyncDocument(session_);
    }
#endif
    syncing_ = false;
}

void TabletBridge::CommitEdit() {
    ShowPendingValue();
    if (!edit_.Finish()) {
        emit EditUpdated();
        emit HandleUpdated();
        return;
    }
    // The edge or sketch may be used up now, and the viewport knows.
    items_ = viewport_ ? viewport_->SelectedItems() : std::vector<viewport::SelectionInfo>{};
    sketchId_.clear();
    emit EditUpdated();
    emit HandleUpdated();
    emit SelectionUpdated();
    emit DocumentMutated();
    UpdateDocument();
}

void TabletBridge::finishEdit() {
    CommitEdit();
    ClearSelection();
}

void TabletBridge::cancelEdit() {
    pendingValue_.reset();
    const bool shown = edit_.HasResult();
    edit_.Cancel();
    if (shown) {
        SyncViews();
    }
    ClearSelection();
    emit DocumentUpdated();
}

// --- Gestures ---

void TabletBridge::setViewSize(double width, double height) {
    viewSize_ = {width, height};
    emit HandleUpdated();
}

double TabletBridge::PickRadius() const { return finePointer_ ? kPenRadius : kFingerRadius; }

void TabletBridge::pointWith(bool fine) {
    if (finePointer_ == fine) {
        return;
    }
    finePointer_ = fine;
    if (host_) {
        host_->PointWith(fine ? shell::Pointer::Fine : shell::Pointer::Finger);
    }
    if (viewport_ && shown_) {
        viewport_->SetPickRadius(PickRadius());
    }
#if defined(SPARK3D_HAS_QUICK_VTK)
    if (quick_) {
        quick_->SetPickRadius(PickRadius());
    }
#endif
}

void TabletBridge::tap(double x, double y) {
    if (PageOpen()) {
        host_->TouchPage(shell::PageTouch::Tap, x, y);
        return;
    }
    lastTap_ = QPointF(x, y);
    sinceTap_.start();
    PickAt(x, y, false);
}

bool TabletBridge::secondTap(double x, double y) {
    const auto first = std::exchange(lastTap_, std::nullopt);
    if (!first || sinceTap_.elapsed() > QGuiApplication::styleHints()->mouseDoubleClickInterval() ||
        std::hypot(x - first->x(), y - first->y()) > kDoubleTapReach) {
        return false;
    }
    doubleTap(first->x(), first->y());
    return true;
}

void TabletBridge::doubleTap(double x, double y) {
    if (PageOpen()) {
        host_->TouchPage(shell::PageTouch::DoubleTap, x, y);
        return;
    }
    PickAt(x, y, true);
}

void TabletBridge::tapWhenLifted(double x, double y, bool twice, bool fine) {
    QTimer::singleShot(0, this, [this, x, y, twice, fine]() {
        pointWith(fine);
        if (twice) {
            doubleTap(x, y);
        } else {
            tap(x, y);
        }
    });
}

void TabletBridge::PickAt(double x, double y, bool twice) {
    using viewport::SelectionFilter;
    SelectionFilter filter = SelectionFilter::FacesAndEdges;
    if (PanelOpen()) {
        // Of two quick taps at one place, the second one ends a line, as with the mouse.
        if (viewport_ && viewport_->ClickPlace(x, y)) {
            QGuiApplication::inputMethod()->hide(); // The first field of the panel has the keyboard.
            return;
        }
        filter = viewport_ ? viewport_->CurrentSelectionFilter() : filter;
    } else {
        ShowPendingValue();
        if (edit_.HasResult()) {
            // A tap keeps the result and starts anew.
            finishEdit();
        }
        // Once a body is selected, taps pick more bodies.
        if (twice || (!measuring_ && (viewOnly_ || Kind() == SelectionKind::Body))) {
            filter = SelectionFilter::Bodies;
        }
    }
#if defined(SPARK3D_HAS_QUICK_VTK)
    if (quick_) {
        quick_->PickAt(x, y, filter, twice); // Answers through Picked
        return;
    }
#endif
    if (viewport_) {
        const auto item = viewport_->ItemAt(x, y, filter);
        if (const std::string datum = twice ? std::string() : viewport_->DatumAt(x, y, item); !datum.empty()) {
            DatumPicked(datum, item, x, y);
            return;
        }
        Picked(item, x, y, twice);
    }
}

namespace {
constexpr double kDegreesPerPixel = 0.35;
}

void TabletBridge::orbit(double dx, double dy) {
    if (RenderOpen()) {
        host_->TurnRender(dx, dy);
    } else if (!SheetOpen()) {
        OnView([=](auto& view) { view.OrbitUpright(-dx * kDegreesPerPixel, dy * kDegreesPerPixel); });
    }
}

bool TabletBridge::Exploded() const {
    return spread_ > 0.0 || (viewport_ && viewport_->ShowsExplodedView());
}

void TabletBridge::setSpread(double percent) {
    percent = std::max(0.0, percent);
    if (percent == spread_) {
        return;
    }
    const auto shifts = percent > 0.0 ? viewport::ExplodedShifts(session_, percent) : std::vector<viewport::BodyShift>{};
    if (percent > 0.0 && shifts.empty()) {
        ShowToast(tr("This model is a single part."));
        return;
    }
    if (section_ && percent > 0.0) {
        toggleSection(); // The plane belongs to the parts in their places.
    }
    spread_ = percent;
    OnView([&shifts](auto& view) { view.SetExplodedView(shifts); });
    if (shifts.empty()) {
        fitAll(); // The parts need less room again.
    }
    emit SpreadUpdated();
    emit HandleUpdated();
}

void TabletBridge::PutArrowsAway() {
    // They stand where the bodies are in the model, not where the exploded view draws them.
    if (Exploded() && edit_.Active() && !edit_.HasResult()) {
        StartEdit(EditKind::None);
    }
}

void TabletBridge::grab(double x, double y) {
    if (PageOpen()) {
        return;
    }
    std::vector<std::string> bodies;
    if (!viewOnly_ && Kind() == SelectionKind::Body && !measuring_ && !PanelOpen() && !edit_.HasResult()) {
        const auto features = session_.ListFeatures();
        for (const auto& id : SelectedIds()) {
            if (Exploded() || document::ComponentOfBody(features, id).component) {
                bodies.push_back(id);
            }
        }
    }
    OnView([&](auto& view) { view.GrabBody(x, y, bodies); });
}

void TabletBridge::dragTo(double x, double y, double dx, double dy) {
    if (RenderOpen()) {
        host_->TurnRender(dx, dy);
    } else if (!SheetOpen()) {
        OnView([=](auto& view) { view.DragOrOrbit(x, y, -dx * kDegreesPerPixel, dy * kDegreesPerPixel); });
    }
}

void TabletBridge::drop() {
    OnView([](auto& view) { view.DropBody(); });
}

void TabletBridge::pan(double dx, double dy) {
    if (PageOpen()) {
        host_->PanPage(dx, dy);
        emit PageRedrawn();
    } else {
        OnView([=](auto& view) { view.PanByPixels(dx, dy); });
    }
}

void TabletBridge::zoom(double x, double y, double factor) {
    if (factor <= 0.0) {
        return;
    }
    if (PageOpen()) {
        host_->ZoomPage(x, y, factor);
        emit PageRedrawn();
    } else {
        OnView([=](auto& view) { view.ZoomAt(x, y, factor); });
    }
}

void TabletBridge::drawStart(double x, double y) {
    if (PageOpen()) {
        host_->TouchPage(shell::PageTouch::DragStart, x, y);
    }
}

void TabletBridge::drawMove(double x, double y) {
    if (PageOpen()) {
        host_->TouchPage(shell::PageTouch::DragMove, x, y);
        emit PageRedrawn();
    }
}

void TabletBridge::drawEnd(double x, double y) {
    if (PageOpen()) {
        host_->TouchPage(shell::PageTouch::DragEnd, x, y);
    }
}

void TabletBridge::drawCancel(double x, double y) {
    if (PageOpen()) {
        host_->TouchPage(shell::PageTouch::DragCancel, x, y);
    }
}

// --- Commands ---

void TabletBridge::Changed(const document::CommandResult& result, const QString& success) {
    ShowToast(result.ok ? success : QString::fromStdString(result.error));
    if (result.ok) {
        emit DocumentMutated();
        UpdateDocument();
    }
}

void TabletBridge::RunOnHost(const std::string& command) {
    if (!host_) {
        ShowToast(tr("This command is not available."));
        return;
    }
    WithHost([this, command](shell::WorkspaceHost& host) {
        if (!host.RunCommand(command)) {
            ShowToast(tr("This command is not available now."));
        }
    });
}

void TabletBridge::WithHost(const std::function<void(shell::WorkspaceHost&)>& action) {
    if (!host_) {
        ShowToast(tr("This command is not available."));
        return;
    }
    if (measuring_) {
        toggleMeasure();
    }
    // The command may open a dialog, which must not run inside the tap that asked for it.
    RunWithoutKeyboard(this, [this, action]() {
        if (!host_) {
            return;
        }
        const bool before = std::exchange(hostBusy_, true);
        emit SelectionUpdated();
        emit EditUpdated();
        action(*host_); // Comes back when its panel is closed
        hostBusy_ = before;
        const auto features = session_.ListFeatures();
        if (!sketchId_.empty() && std::any_of(features.begin(), features.end(), [this](const auto& f) {
                return f.referenceFeatureId == sketchId_ || std::ranges::find(f.referenceFeatureIds, sketchId_) != f.referenceFeatureIds.end();
            })) {
            ClearSelection(); // It is used up, and the next command would open it again.
        }
        if (PanelOpen()) {
            return;
        }
        if (viewport_ && viewport_->SelectedItems() != items_) {
            AdoptSelection();
        } else {
            if (!edit_.Active()) {
                StartDefaultEdit();
            }
            emit SelectionUpdated();
            emit EditUpdated();
        }
    });
}

void TabletBridge::run(const QString& command) {
    if (command == QLatin1String("help.manual")) {
        openManual();
        return;
    }
    if (command == QLatin1String("help.about")) {
        help::OpenAbout();
        return;
    }
    for (const auto& action : kEditActions) {
        if (command == QLatin1String(action.id)) {
            CommitEdit();
            StartEdit(action.kind);
            return;
        }
    }
    const std::string sketch = sketchId_;
    const std::string datum = datumId_;
    CommitEdit();
    if (command.startsWith(QLatin1String("add:"))) {
        AddPrimitive(command.mid(4));
    } else if (command.startsWith(QLatin1String("sketch:"))) {
        if (host_) {
            ClearSelection();
            host_->StartSketch(command.mid(7).toInt());
        }
    } else if (command == QLatin1String("tablet.delete_face")) {
        DeleteFace();
    } else if (command == QLatin1String("tablet.look_at")) {
        LookAtFace();
    } else if (command == QLatin1String("tablet.union")) {
        Combine(kernel::BooleanOp::Fuse, tr("Joined the bodies."));
    } else if (command == QLatin1String("tablet.subtract")) {
        Combine(kernel::BooleanOp::Cut, tr("Cut the other bodies out of the first one."));
    } else if (command == QLatin1String("tablet.intersect")) {
        Combine(kernel::BooleanOp::Common, tr("Kept what the bodies have in common."));
    } else if (command == QLatin1String("measureButton")) {
        toggleMeasure();
    } else if (command == QLatin1String("sectionButton")) {
        toggleSection();
    } else if (command == QLatin1String("tablet.isolate") || command == QLatin1String("tablet.hide")) {
        const auto ids = SelectedIds();
        const std::set<std::string> bodies(ids.begin(), ids.end());
        if (command == QLatin1String("tablet.hide")) {
            hidden_.insert(bodies.begin(), bodies.end());
            ClearSelection();
        } else {
            hidden_.clear();
            for (const auto& body : session_.ListBodies()) {
                if (!bodies.contains(body.id)) {
                    hidden_.insert(body.id);
                }
            }
        }
        ApplyHidden();
        if (command == QLatin1String("tablet.isolate")) {
            fitAll();
        }
    } else if (command == QLatin1String("tablet.edit_sketch")) {
        if (host_) {
            ClearSelection();
            host_->EditSketch(sketch);
        }
    } else if (command == QLatin1String("tablet.edit_datum")) {
        editStep(QString::fromStdString(datum));
    } else if (const auto action = SheetActions().find(command); action != SheetActions().end()) {
        WithHost([this, wanted = action->second](shell::WorkspaceHost& host) {
            if (wanted == shell::SheetAction::Open) {
                ClearSelection();
            }
            host.OnSheet(wanted);
        });
    } else if (command == QLatin1String("tablet.render") || command == QLatin1String("tablet.render_done")) {
        WithHost([show = command == QLatin1String("tablet.render")](shell::WorkspaceHost& host) { host.ShowRenderPage(show); });
    } else {
        RunOnHost(command.toStdString());
    }
}

void TabletBridge::showHelp(const QString& id, const QRectF& icon, bool held) {
    const auto* topic = help::Manual::Instance().Find(id);
    if (!topic || topic->summary.isEmpty()) {
        return;
    }
    helpTimer_->stop();
    helpHovers_ = 1;
    help_ = {{QStringLiteral("id"), topic->ids.first()},
             {QStringLiteral("title"), topic->title},
             {QStringLiteral("text"), help::ToHtml(topic->summary)},
             {QStringLiteral("held"), held},
             {QStringLiteral("x"), icon.x()},
             {QStringLiteral("y"), icon.y()},
             {QStringLiteral("width"), icon.width()},
             {QStringLiteral("height"), icon.height()}};
    emit HelpUpdated();
}

void TabletBridge::hoverHelp(const QString& id, bool over) {
    const auto* topic = help::Manual::Instance().Find(id);
    if (!topic || help_.value(QStringLiteral("held")).toBool() ||
        help_.value(QStringLiteral("id")).toString() != topic->ids.first()) {
        return;
    }
    helpHovers_ += over ? 1 : -1; // The mouse may enter the next part before it leaves the last one.
    if (helpHovers_ > 0) {
        helpTimer_->stop();
    } else {
        helpTimer_->start();
    }
}

void TabletBridge::hideHelp() {
    helpTimer_->stop();
    if (!help_.isEmpty()) {
        help_.clear();
        emit HelpUpdated();
    }
}

void TabletBridge::openManual() {
    const QString topic = help_.value(QStringLiteral("id")).toString();
    hideHelp();
    help::OpenManual(topic);
}

void TabletBridge::askManual() {
    const QString topic = help_.value(QStringLiteral("id")).toString();
    hideHelp();
    help::AskManual(topic, QApplication::activeWindow());
}

bool TabletBridge::CanAsk() {
    return help::QuestionListener::Current() != nullptr;
}

QString TabletBridge::IconFor(const document::FeatureNode& feature) {
    return QLatin1String(IconOf(feature));
}

QVariantList TabletBridge::menu(const QString& name) const {
    return MenuGroups(name, host_ ? host_->Commands() : std::vector<shell::HostCommand>{});
}

QVariantList TabletBridge::search(const QString& text) const {
    const auto entries = AllMenuEntries(host_ ? host_->Commands() : std::vector<shell::HostCommand>{});
    if (text.trimmed().isEmpty()) {
        return entries;
    }
    std::vector<shell::SearchableCommand> commands;
    for (const auto& entry : entries) {
        const auto command = entry.toMap();
        commands.push_back({command.value(QStringLiteral("label")).toString().toStdString(),
                            command.value(QStringLiteral("group")).toString().toStdString(), {}, {}});
    }
    QVariantList out;
    for (const auto index : shell::FindCommands(text.toStdString(), commands, commands.size())) {
        out << entries[static_cast<qsizetype>(index)];
    }
    return out;
}

void TabletBridge::Travel(bool redo) {
    if (viewOnly_) {
        return;
    }
    if (PageOpen()) {
        host_->RunCommand(redo ? "edit.redo" : "edit.undo");
        emit PageRedrawn();
        return;
    }
    ShowPendingValue();
    if (edit_.HasResult()) {
        if (!redo) {
            cancelEdit();
        }
        return;
    }
    Changed(redo ? session_.Redo() : session_.Undo(), redo ? tr("Redo") : tr("Undo"));
}

void TabletBridge::undo() {
    Travel(false);
}

void TabletBridge::redo() {
    Travel(true);
}

void TabletBridge::finishSketch() {
    if (!SketchOpen() || !host_->RunCommand("sketch.finish") || SketchOpen()) {
        return;
    }
    // Go on with the new sketch: its arrow makes a solid from it.
    const std::string id = host_->LastSketchId();
    const auto features = session_.ListFeatures();
    const bool used = std::any_of(features.begin(), features.end(),
                                  [&](const auto& f) { return f.referenceFeatureId == id; });
    if (!used && session_.GetFeature(id)) {
        SelectSketch(id);
    }
}

void TabletBridge::showSheet(int index) {
    if (SheetOpen()) {
        host_->ShowSheet(index);
    }
}

void TabletBridge::DeleteFace() {
    if (Kind() == SelectionKind::Face) {
        Changed(session_.DeleteFacesAndHeal(items_.back().bodyId, SelectedIds()),
                items_.size() == 1 ? tr("Deleted the face.") : tr("Deleted the faces."));
    }
}

void TabletBridge::Combine(kernel::BooleanOp op, const QString& success) {
    if (Kind() != SelectionKind::Body || items_.size() < 2) {
        ShowToast(tr("Select two or more bodies first."));
        return;
    }
    const auto bodies = SelectedIds();
    document::FeatureNode f;
    f.type = FeatureType::CombineBodies;
    f.name = "Combine";
    f.booleanOp = op;
    f.targetBodyId = bodies.front();
    f.toolBodyIds.assign(bodies.begin() + 1, bodies.end());
    const auto result = session_.AddFeature(f);
    Changed(result, success);
    if (result.ok) {
        Select({{SelectionKind::Body, f.targetBodyId, {}, -1, f.targetBodyId}});
    }
}

// --- Looking into the model ---

void TabletBridge::toggleMeasure() {
    CommitEdit();
    measuring_ = !measuring_;
    if (measuring_) {
        auto items = items_;
        if (items.size() > 2) {
            items.erase(items.begin(), items.end() - 2);
        }
        Select(std::move(items));
    } else {
        ClearSelection();
    }
}

void TabletBridge::UpdateMeasurement() {
    measurement_ = measuring_ ? viewport::Measure(session_, items_) : viewport::Measurement{};
}

QVariantMap TabletBridge::MeasureState() const {
    QVariantList rows;
    for (const auto& row : measurement_.rows) {
        rows << QVariantMap{{QStringLiteral("label"), row.label}, {QStringLiteral("value"), row.value}};
    }
    return {{QStringLiteral("on"), measuring_},
            {QStringLiteral("hint"), items_.empty()       ? tr("Tap a face or an edge. Tap twice for a body.")
                                     : items_.size() == 1 ? tr("Tap a second item for the distance.")
                                                          : QString()},
            {QStringLiteral("error"), measurement_.error},
            {QStringLiteral("rows"), rows}};
}

QVariantMap TabletBridge::MeasureLine() const {
    const auto& between = measurement_.separation;
    // An exploded view draws the parts away from the places that were measured.
    const auto from = between && spread_ <= 0.0 && !viewSize_.isEmpty() ? OnScreen(between->from) : std::nullopt;
    const auto to = from ? OnScreen(between->to) : std::nullopt;
    if (!to || between->distance <= 1.0e-6) {
        return {{QStringLiteral("visible"), false}, {QStringLiteral("x1"), 0.0}, {QStringLiteral("y1"), 0.0}, {QStringLiteral("x2"), 0.0}, {QStringLiteral("y2"), 0.0}, {QStringLiteral("text"), QString()}};
    }
    return {{QStringLiteral("visible"), true},
            {QStringLiteral("x1"), from->x},
            {QStringLiteral("y1"), from->y},
            {QStringLiteral("x2"), to->x},
            {QStringLiteral("y2"), to->y},
            {QStringLiteral("text"), viewport::LengthText(between->distance, document::UnitOf(session_))}};
}

std::optional<viewport::SectionCut> TabletBridge::CutAtSelection() const {
    return items_.size() == 1 ? viewport::CutBelow(session_, items_.front()) : std::nullopt;
}

QVariantMap TabletBridge::SectionState() const {
    QString base;
    for (const auto& [name, known] : kCuts) {
        if (section_ && section_->base == known) {
            base = QLatin1String(name);
        }
    }
    const auto reach = section_ ? viewport::ReachOf(session_, *section_) : std::pair{0.0, 0.0};
    return {{QStringLiteral("low"), reach.first},
            {QStringLiteral("high"), reach.second},
            {QStringLiteral("on"), section_.has_value()},
            {QStringLiteral("base"), base},
            {QStringLiteral("offset"), section_ ? section_->offset : 0.0},
            {QStringLiteral("text"), section_ ? viewport::LengthText(section_->offset, document::UnitOf(session_)) : QString()},
            {QStringLiteral("flipped"), section_ && section_->flipped}};
}

void TabletBridge::toggleSection() {
    if (section_) {
        section_.reset();
    } else if (session_.ListBodies().empty()) {
        ShowToast(tr("Add a body first."));
        return;
    } else {
        setSpread(0.0);
        section_ = viewport::MiddleCut(session_, viewport::SectionCut::Base::Front);
        if (const auto cut = CutAtSelection()) {
            section_ = cut;
        }
    }
    ApplySection();
}

void TabletBridge::setSectionBase(const QString& base) {
    for (const auto& [name, known] : kCuts) {
        if (base != QLatin1String(name)) {
            continue;
        }
        if (known != viewport::SectionCut::Base::Face) {
            section_ = viewport::MiddleCut(session_, known);
        } else if (const auto cut = CutAtSelection()) {
            section_ = cut;
        } else {
            ShowToast(tr("Select a flat face first."));
        }
        ApplySection();
    }
}

void TabletBridge::flipSection() {
    if (section_) {
        section_->flipped = !section_->flipped;
        ApplySection();
    }
}

void TabletBridge::ApplySection() {
    const std::optional<kernel::Plane3> plane = section_ ? std::optional(section_->Plane()) : std::nullopt;
    OnView([&plane](auto& view) { view.SetSection(plane); });
    emit SectionUpdated();
    emit HandleUpdated();
}

// --- Steps of the history ---

void TabletBridge::editStep(const QString& featureId) {
    CommitEdit();
    ClearSelection();
    WithHost([id = featureId.toStdString()](shell::WorkspaceHost& host) { host.EditStep(id); });
}

void TabletBridge::deleteStep(const QString& featureId) {
    CommitEdit();
    WithHost([id = featureId.toStdString()](shell::WorkspaceHost& host) { host.DeleteStep(id); });
}

void TabletBridge::suppressStep(const QString& featureId) {
    CommitEdit();
    WithHost([id = featureId.toStdString()](shell::WorkspaceHost& host) { host.SuppressStep(id); });
}

void TabletBridge::moveStep(const QString& featureId, bool later) {
    CommitEdit();
    const std::string id = featureId.toStdString();
    const auto features = session_.ListFeatures();
    const auto count = static_cast<std::ptrdiff_t>(features.size());
    const auto at = std::find_if(features.begin(), features.end(), [&](const auto& f) { return f.id == id; }) - features.begin();
    if (at == count || (later ? at + 1 == count : at == 0)) {
        return;
    }
    const auto before = later ? at + 2 : at - 1;
    const std::string beforeId = before < count ? features[static_cast<std::size_t>(before)].id : std::string();
    WithHost([id, beforeId](shell::WorkspaceHost& host) { host.MoveStep(id, beforeId); });
}

void TabletBridge::rollBackTo(const QString& featureId) {
    CommitEdit();
    const auto features = session_.ListFeatures();
    std::string beforeId;
    for (std::size_t i = 0; i + 1 < features.size(); ++i) {
        if (features[i].id == featureId.toStdString()) {
            beforeId = features[i + 1].id;
        }
    }
    WithHost([beforeId](shell::WorkspaceHost& host) { host.MoveStep({}, beforeId); });
}

void TabletBridge::LookAtFace() {
    if (items_.empty()) {
        return;
    }
    const auto plane = session_.GetFacePlane(items_.back().bodyId, items_.back().subId);
    const auto box = session_.GetBodyBoundingBox(items_.back().bodyId);
    if (!plane || !box) {
        return;
    }
    constexpr double kRoomAround = 1.6;
    const double height = kRoomAround * std::max({box.value.SizeX(), box.value.SizeY(), box.value.SizeZ()});
    OnView([camera = viewport::LookAt(camera_, plane.value, height)](auto& view) { view.RestoreCameraState(camera); });
    UpdateCamera(viewport::LookAt(camera_, plane.value, height));
}

std::optional<document::FeatureNode> TabletBridge::PrimitiveOf(const QString& kind) const {
    constexpr double kSizeMm = 40.0;
    constexpr double kGapMm = 20.0;
    namespace param = document::param;

    // Start right of everything that exists, so the new body does not overlap another one.
    double left = 0.0;
    const auto bodies = session_.ListBodies();
    for (std::size_t i = 0; i < bodies.size(); ++i) {
        const double right = bodies[i].bounds.max.x + kGapMm;
        left = i == 0 ? right : std::max(left, right);
    }

    document::FeatureNode feature;
    if (kind == QLatin1String("box")) {
        feature.type = FeatureType::Box;
        feature.name = "Box";
        feature.origin = {left, 0.0, 0.0};
        feature.parameters = {{param::kDx, kSizeMm}, {param::kDy, kSizeMm}, {param::kDz, kSizeMm}};
    } else if (kind == QLatin1String("cylinder")) {
        feature.type = FeatureType::Cylinder;
        feature.name = "Cylinder";
        feature.origin = {left + kSizeMm / 2.0, kSizeMm / 2.0, 0.0};
        feature.parameters = {{param::kRadius, kSizeMm / 2.0}, {param::kHeight, kSizeMm}};
    } else if (kind == QLatin1String("sphere")) {
        feature.type = FeatureType::Sphere;
        feature.name = "Sphere";
        feature.origin = {left + kSizeMm / 2.0, kSizeMm / 2.0, kSizeMm / 2.0};
        feature.parameters = {{param::kRadius, kSizeMm / 2.0}};
    } else {
        return std::nullopt;
    }
    return feature;
}

void TabletBridge::AddPrimitive(const QString& kind) {
    const auto feature = PrimitiveOf(kind);
    if (!feature) {
        ShowToast(tr("Unknown shape: %1").arg(kind));
        return;
    }
    if (host_) {
        WithHost([this, kind](shell::WorkspaceHost& host) {
            const auto before = session_.ListBodies().size();
            host.AddStep([this, kind]() { return *PrimitiveOf(kind); });
            if (session_.ListBodies().size() > before) {
                QTimer::singleShot(0, this, &TabletBridge::fitAll); // When the panel is gone
            }
        });
        return;
    }
    const auto result = session_.AddFeature(*feature);
    Changed(result, tr("%1 added").arg(QString::fromStdString(feature->name)));
    if (result.ok) {
        fitAll();
    }
}

void TabletBridge::typeFeatureParameter(const QString& featureId, const QString& name, double value) {
    const std::string parameter = name.toStdString();
    const bool isLength = !IsAngle(parameter) && !IsCount(parameter);
    setFeatureParameter(featureId, name, isLength ? value * document::MillimetersIn(document::UnitOf(session_)) : value);
}

void TabletBridge::setFeatureParameter(const QString& featureId, const QString& name, double value) {
    CommitEdit();
    const std::string feature = featureId.toStdString();
    const std::string parameter = name.toStdString();
    if (parameter == document::param::kAngleRadians) {
        value *= std::numbers::pi / 180.0;
    } else if (parameter == document::param::kThickness) {
        value = std::copysign(value, session_.GetParameter(feature, parameter).value_or(1.0));
    }
    Changed(session_.SetParameter(feature, parameter, value), tr("Changed: %1.").arg(LabelOf(parameter)));
}

// --- View ---

void TabletBridge::fitAll() {
    if (PageOpen()) {
        host_->RunCommand("view.fit_all");
        emit PageRedrawn();
    } else {
        OnView([](auto& view) { view.FitAll(); });
        LeaveRoom();
    }
}

void TabletBridge::setCoveredRight(double width) {
    coveredRight_ = width;
}

void TabletBridge::LeaveRoom() {
    constexpr double kLeft = 92.0; // Of the main menu
    const double width = viewSize_.width();
    const double height = viewSize_.height();
    const double free = width - kLeft - coveredRight_;
    if (free < kLeft || height <= 0.0) {
        return;
    }
    // The model fills the smaller side of the view.
    const double factor = std::min(free, height) / std::min(width, height);
    const double aside = (kLeft - coveredRight_) / 2.0;
    OnView([&](auto& view) {
        view.ZoomAt(width / 2.0, height / 2.0, factor);
        view.PanByPixels(aside, 0.0);
    });
}

void TabletBridge::setView(const QString& name) {
    if (RenderOpen()) {
        host_->RunCommand("view.iso");
        return;
    }
    for (const auto& [known, standard] : kViews) {
        if (name == QLatin1String(known)) {
            OnView([standard](auto& view) { view.SetStandardView(standard); });
            LeaveRoom();
        }
    }
}

void TabletBridge::setDisplayMode(const QString& name) {
    for (const auto& [known, mode] : kDisplayModes) {
        if (name == QLatin1String(known)) {
            displayMode_ = mode;
            OnEveryView([mode](auto& view) { view.SetDisplayMode(mode); });
            emit AppearanceUpdated();
        }
    }
}

QVariantList TabletBridge::appearances() const {
    QVariantList out;
    for (const auto& preset : viewport::GetMaterialPresets()) {
        const auto& [r, g, b] = preset.baseColorRgb;
        out << QVariantMap{{QStringLiteral("id"), QString::fromStdString(preset.id)},
                           {QStringLiteral("label"), QString::fromStdString(preset.displayName)},
                           {QStringLiteral("color"), QColor::fromRgbF(static_cast<float>(r), static_cast<float>(g),
                                                                      static_cast<float>(b))}};
    }
    return out;
}

void TabletBridge::applyAppearance(const QString& presetId) {
    const std::string id = presetId.toStdString();
    OnEveryView([&id](auto& view) { view.ApplyAppearancePreset(id); });
    if (host_) {
        host_->SetAppearance(id); // Saves it with the document
        quickAppearance_ = id;
    }
    emit FinishChosen(presetId);
    const auto* preset = viewport::FindMaterialPreset(id);
    ShowToast(tr("Finish: %1").arg(preset ? QString::fromStdString(preset->displayName) : tr("Plain")));
}

void TabletBridge::applyLighting(const QString& presetId) {
    viewport::LightingPreset preset{};
    if (presetId == QLatin1String("studio")) {
        preset = viewport::LightingPreset::StudioNeutral;
    } else if (presetId == QLatin1String("warm")) {
        preset = viewport::LightingPreset::WarmShowroom;
    } else if (presetId == QLatin1String("lab")) {
        preset = viewport::LightingPreset::HighContrastLab;
    } else {
        ShowToast(tr("Unknown lighting: %1").arg(presetId));
        return;
    }
    OnEveryView([preset](auto& view) { view.SetLighting(preset); });
    ShowToast(tr("Lighting: %1").arg(presetId));
}

void TabletBridge::ApplyHidden() {
    const std::vector<std::string> hidden(hidden_.begin(), hidden_.end());
#if defined(SPARK3D_HAS_QUICK_VTK)
    if (quick_) {
        quick_->SetHiddenBodies(hidden);
        emit DocumentUpdated();
        return;
    }
#endif
    if (viewport_) {
        // The desktop has no way to bring a hidden body back, so it shows them all.
        viewport_->SetHiddenBodies(shown_ ? hidden : std::vector<std::string>{});
    }
    emit DocumentUpdated();
}

void TabletBridge::toggleVisible(const QString& bodyId) {
    const std::string id = bodyId.toStdString();
    if (hidden_.erase(id) == 0) {
        hidden_.insert(id);
        if (std::any_of(items_.begin(), items_.end(), [&](const auto& item) { return item.bodyId == id; })) {
            finishEdit();
        }
    }
    ApplyHidden();
}

void TabletBridge::isolate(const QString& bodyId) {
    hidden_.clear();
    for (const auto& body : session_.ListBodies()) {
        if (body.id != bodyId.toStdString()) {
            hidden_.insert(body.id);
        }
    }
    ApplyHidden();
    fitAll();
}

void TabletBridge::showAll() {
    hidden_.clear();
    ApplyHidden();
}

} // namespace spark3d::ui::tablet
