// The inputs of the features for 3D-printed parts.
#include "feature_form.hpp"
#include "spark3d/document/document_types.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/kernel/print_joints.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QToolButton>

#include <algorithm>
#include <array>
#include <cmath>

namespace spark3d::ui::desktop {

using document::FeatureNode;
namespace param = document::param;

bool FeatureForm::PrintInputs() {
    switch (start_.type) {
    case FeatureType::Teardrop: Teardrop(); return true;
    case FeatureType::Knurl: Knurl(); return true;
    case FeatureType::Lightening: Lightening(); return true;
    case FeatureType::BoltPocket: BoltPocket(); return true;
    case FeatureType::TwistLock: TwistLock(); return true;
    case FeatureType::EdgeJoint: EdgeJoint(); return true;
    case FeatureType::BodyJoint: BodyJoint(); return true;
    case FeatureType::PrintHinge: PrintHinge(); return true;
    case FeatureType::SplitForBed: SplitForBed(); return true;
    case FeatureType::FitCoupon: FitCoupon(); return true;
    default: return false;
    }
}

QComboBox* FeatureForm::UprightAxis() {
    return Choice(param::kAxis, "axis", Tr("Up in the printer:"), {Tr("X Axis"), Tr("Y Axis"), Tr("Z Axis")}, 2);
}

void FeatureForm::Teardrop() {
    const auto where = BodyOrFaces(Tr("Holes:"));
    auto* what = qobject_cast<QComboBox*>(where.front());
    what->setItemText(0, Tr("All that lie flat in the printer"));
    what->setItemText(1, Tr("Chosen walls of holes"));
    Choice(param::kKind, "kind", Tr("Roof:"), {Tr("Pointed"), Tr("Cut off level with the hole")}, 0);
    UprightAxis();
    Check(param::kFlipped, "flipped", Tr("The other way around"));
    auto* smallest = Length(param::kSmallest, "smallest", Tr("Smallest diameter:"), 2.0, 0.0);
    smallest->setToolTip(Tr("Smaller holes print well without a roof"));
    OnChange([=, this]() { panel_.SetShown(smallest, what->currentIndex() == 0); });
}

void FeatureForm::Knurl() {
    slowPreviewMs_ = 15000; // A fine grip takes some seconds
    TargetFace(Tr("Select the outside of a round part"));
    auto* kind = Choice(param::kKind, "kind", Tr("Grip:"), {Tr("Diamonds"), Tr("Straight grooves")}, 0);
    Positive(param::kPitch, "pitch", Tr("From groove to groove:"), 1.5);
    Positive(param::kDepth, "depth", Tr("Depth:"), 0.5);
    auto* angle = Angle(param::kAngleDeg, "angle", Tr("Angle to the axis:"), 30.0, 5.0, 80.0);
    OnChange([=, this]() { panel_.SetShown(angle, kind->currentIndex() == 0); });
}

void FeatureForm::Lightening() {
    auto* face = TargetFace(Tr("Select a flat face"));
    Choice(param::kKind, "kind", Tr("Windows:"), {Tr("Squares"), Tr("Triangles"), Tr("Hexagons")}, 0);
    Positive(param::kWidth, "width", Tr("Size of a window:"), 20.0);
    Positive(param::kWall, "wall", Tr("Material between them:"), 3.0);
    Length(param::kMargin, "margin", Tr("Material along the border and holes:"), 4.0, 0.0);
    Length(param::kRadius, "radius", Tr("Corner radius:"), 2.0, 0.0);
    auto* depth = Length(param::kDepth, "depth", Tr("Depth (0 is through):"), 0.0, 0.0);
    ArrowOnFace("depth", depth, face, -1.0);
}

void FeatureForm::BoltPocket() {
    Profile(Shape::Points);
    TargetBody(Tr("Select the body with the bolts"));
    Positive(param::kDiameter, "diameter", Tr("Bolt diameter:"), 5.0);
    Positive(param::kHeadDiameter, "headDiameter", Tr("Width of the head or nut:"), 8.5);
    Positive(param::kHeight, "height", Tr("Height of the head or nut:"), 3.5);
    Positive(param::kDepth, "depth", Tr("Material over the head:"), 3.0);
    Length(param::kOpening, "opening", Tr("Pocket goes on to the side by:"), 15.0, 0.0);
    Angle(param::kAngleDeg, "angle", Tr("Turn the opening:"), 0.0);
    Length(param::kClearance, "clearance", Tr("Clearance:"), 0.25, 0.0);
    Length(param::kOffset, "offset", Tr("Offset from the sketch:"), 0.0);
    Check(param::kFlipped, "flipped", Tr("Into the other side"));
}

void FeatureForm::TwistLock() {
    Profile(Shape::Points);
    const auto* body = TargetBody(Tr("Select the body with the post"));
    const auto* other = MatingBody(body, Tr("Body with the socket:"), Tr("Select the body that the post goes into, or none"));
    auto* kind = Choice(param::kKind, "kind", Tr("Make:"), {Tr("The post"), Tr("The socket")}, 0);
    Positive(param::kDiameter, "diameter", Tr("Post diameter:"), 20.0);
    auto* lugs = Count(param::kCount, "count", Tr("Lugs:"), 3);
    lugs->setRange(1, 12);
    Positive(param::kWidth, "width", Tr("Lug width:"), 4.0);
    Positive(param::kReach, "reach", Tr("Lugs stand out by:"), 1.5);
    Positive(param::kHeight, "height", Tr("Lug height:"), 2.5);
    Positive(param::kStartOffset, "start", Tr("Lugs start behind the face at:"), 4.0);
    auto* turn = Angle(param::kTurnDeg, "turn", Tr("Turn until it holds:"), 30.0);
    turn->setToolTip(Tr("A negative angle turns the other way"));
    Angle(param::kAngleDeg, "angle", Tr("Turn the first lug:"), 0.0);
    Length(param::kClearance, "clearance", Tr("Clearance:"), 0.25, 0.0);
    Length(param::kOffset, "offset", Tr("Offset from the sketch:"), 0.0);
    Check(param::kFlipped, "flipped", Tr("Swap the two sides"));
    OnChange([=, this]() { panel_.SetShown(kind, other->items.empty()); });
}

void FeatureForm::EdgeJoint() {
    using kernel::JointShape;
    Profile(Shape::Lines);
    const auto* body = TargetBody(Tr("Select the body with the tabs"));
    const auto* other = MatingBody(body, Tr("Other body:"), Tr("Select the body that the tabs go into, or none"));
    auto* kind = Choice(param::kKind, "kind", Tr("Type:"), {Tr("Tab and slot"), Tr("Dovetail"), Tr("Finger joint")}, 0);
    auto* makes = Choice(param::kMakes, "makes", Tr("Make:"), {Tr("The tabs"), Tr("The slots")}, 0);
    auto* count = Count(param::kCount, "count", Tr("Tabs on each line:"), 2);
    count->setToolTip(Tr("For a finger joint, fingers and gaps together"));
    auto* width = Positive(param::kWidth, "width", Tr("Width:"), 8.0);
    Positive(param::kHeight, "height", Tr("Height:"), 3.0);
    auto* thickness = Positive(param::kThickness, "thickness", Tr("Thickness across the line:"), 3.0);
    auto* angle = Angle(param::kAngleDeg, "angle", Tr("Angle of the sides:"), 15.0, 1.0, 45.0);
    Length(param::kClearance, "clearance", Tr("Clearance:"), 0.2, 0.0);
    Length(param::kOffset, "offset", Tr("Offset from the sketch:"), 0.0);
    Check(param::kFlipped, "flipped", Tr("Swap the two sides"));
    connect(kind, &QComboBox::currentIndexChanged, &panel_, [=](int index) {
        const bool isFingers = index == static_cast<int>(JointShape::Fingers);
        if (count->value() == (isFingers ? 2.0 : 5.0)) { // Not a number that the user has typed
            count->setValue(isFingers ? 5.0 : 2.0);
        }
    });
    OnChange([=, this]() {
        const auto shape = static_cast<JointShape>(kind->currentIndex());
        panel_.SetShown(makes, other->items.empty());
        panel_.SetShown(count, shape != JointShape::Dovetail);
        panel_.SetShown(width, shape != JointShape::Fingers);
        panel_.SetShown(thickness, shape != JointShape::Dovetail);
        panel_.SetShown(angle, shape == JointShape::Dovetail);
    });
}

void FeatureForm::BodyJoint() {
    using Joint = kernel::BodyJointKind;
    const auto* body = TargetBody(Tr("Select the first body"));
    auto* other = ToolBody("matingBody", Tr("Body that goes into it:"), Tr("Select the body that overlaps the first one or stands on it"));
    if (const auto bodies = workspace_.session_.ListBodies(); other->items.empty() && bodies.size() == 2 && !body->items.empty()) {
        Fill(other, Kind::Body, {}, {bodies[bodies.front().id == body->BodyId() ? 1 : 0].id});
    }
    auto* kind = Choice(param::kKind, "kind", Tr("Type:"), {Tr("Fingers"), Tr("Tabs"), Tr("Dovetails"), Tr("Twist lock")}, 0);
    auto* count = Count(param::kCount, "count", Tr("Number:"), 5);
    auto* width = Positive(param::kWidth, "width", Tr("Width of each:"), 10.0);
    auto* angle = Angle(param::kAngleDeg, "angle", Tr("Angle of the sides:"), 10.0, 1.0, 45.0);
    auto* depth = Length(param::kDepth, "depth", Tr("Depth (0 is through):"), 0.0, 0.0);
    auto* diameter = Length(param::kDiameter, "diameter", Tr("Post diameter (0 is one that fits):"), 0.0, 0.0);
    auto* turn = Angle(param::kTurnDeg, "turn", Tr("Turn until it holds:"), 30.0);
    Length(param::kClearance, "clearance", Tr("Clearance:"), 0.15, 0.0);
    connect(kind, &QComboBox::currentIndexChanged, &panel_, [=](int index) {
        constexpr std::array kUsual{5.0, 2.0, 3.0, 3.0};
        if (std::find(kUsual.begin(), kUsual.end(), count->value()) != kUsual.end()) { // Not a number that the user has typed
            count->setValue(kUsual[static_cast<std::size_t>(index)]);
        }
    });
    OnChange([=, this]() {
        const auto joint = static_cast<Joint>(kind->currentIndex());
        panel_.SetShown(width, joint == Joint::Tabs || joint == Joint::Dovetails);
        panel_.SetShown(angle, joint == Joint::Dovetails);
        panel_.SetShown(depth, joint != Joint::TwistLock);
        panel_.SetShown(diameter, joint == Joint::TwistLock);
        panel_.SetShown(turn, joint == Joint::TwistLock);
    });
}

void FeatureForm::PrintHinge() {
    Positive(param::kLength, "length", Tr("Length:"), 40.0);
    auto* knuckles = Count(param::kCount, "count", Tr("Knuckles (an odd number):"), 5);
    knuckles->setRange(3, 99);
    knuckles->setSingleStep(2);
    Positive(param::kDiameter, "diameter", Tr("Knuckle diameter:"), 8.0);
    Positive(param::kInnerDiameter, "pin", Tr("Pin diameter:"), 3.5);
    Positive(param::kWidth, "width", Tr("Width of a leaf:"), 15.0);
    Positive(param::kThickness, "thickness", Tr("Thickness of a leaf:"), 2.4);
    Positive(param::kClearance, "clearance", Tr("Gap between the moving parts:"), 0.4)
        ->setToolTip(Tr("Try a smaller one only if your printer keeps such gaps open"));
    Stand(Value(param::kLength, 40.0));
}

void FeatureForm::SplitForBed() {
    const auto* body = TargetBody(Tr("Select the body that is too large for the printer"));
    auto* axis = UprightAxis();
    auto* width = Positive(param::kWidth, "width", Tr("Printer width:"), 220.0);
    auto* length = Positive(param::kLength, "length", Tr("Printer depth:"), 220.0);
    auto* height = Positive(param::kHeight, "height", Tr("Printer height:"), 250.0);
    auto* pin = Length(param::kDiameter, "diameter", Tr("Pin diameter (0 is no pins):"), 4.0, 0.0);
    auto* depth = Positive(param::kDepth, "depth", Tr("Pin goes into each piece by:"), 6.0);
    auto* clearance = Length(param::kClearance, "clearance", Tr("Clearance of the pins:"), 0.15, 0.0);
    auto* note = panel_.AddNote(QStringLiteral("size"));
    OnChange([=, this]() {
        panel_.SetShown(depth, pin->value() > 0.0);
        panel_.SetShown(clearance, pin->value() > 0.0);
        const auto box = body->items.empty() ? kernel::Result<kernel::BoundingBox>::Failure({}) : workspace_.session_.GetBodyBoundingBox(body->BodyId());
        if (!box) {
            note->clear();
            return;
        }
        const std::array sizes{box.value.max.x - box.value.min.x, box.value.max.y - box.value.min.y, box.value.max.z - box.value.min.z};
        const auto up = static_cast<std::size_t>(std::clamp(axis->currentIndex(), 0, 2));
        const auto unit = document::UnitOf(workspace_.session_);
        const auto shown = [&](std::size_t which) {
            return QString::number(sizes[which] / document::MillimetersIn(unit), 'f', document::DecimalsFor(sizes[which], unit, 1));
        };
        note->setText(Tr("Size of the body in the printer: %1 x %2 x %3 %4")
                          .arg(shown((up + 1) % 3), shown((up + 2) % 3), shown(up), QString::fromLatin1(document::SymbolOf(unit))));
    });
    for (auto* box : {width, length, height}) {
        box->setToolTip(Tr("The largest piece that the printer can make this way"));
    }
}

void FeatureForm::FitCoupon() {
    Choice(param::kKind, "kind", Tr("Make:"), {Tr("Holes"), Tr("Pegs")}, 0);
    Positive(param::kDiameter, "diameter", Tr("Diameter:"), 5.0);
    Length(param::kShift, "shift", Tr("Difference of the first one:"), -0.2);
    Positive(param::kSpacing, "spacing", Tr("Step:"), 0.1);
    auto* count = Count(param::kCount, "count", Tr("Number:"), 7);
    count->setRange(2, 20);
    Positive(param::kThickness, "thickness", Tr("Thickness of the plate:"), 3.0);
    Stand(40.0);
}

} // namespace spark3d::ui::desktop
