#include "print_features.hpp"

#include "feature_support.hpp"
#include "generated_features.hpp"
#include "mating_bodies.hpp"
#include "spark3d/kernel/print_features.hpp"
#include "spark3d/kernel/print_joints.hpp"
#include "spark3d/kernel/print_parts.hpp"

#include <cmath>

namespace spark3d::document {

namespace {

using namespace support;
using kernel::BodyChange;
using Change = kernel::Result<BodyChange>;

/// The kind of a feature as one of `count` choices, or nothing for a number that a newer version may have.
template <typename Kind> std::optional<Kind> KindOf(const FeatureNode& f, Kind last, const char* name = param::kKind) {
    const int kind = GetInt(f, name, 0);
    return kind < 0 || kind > static_cast<int>(last) ? std::nullopt : std::optional(static_cast<Kind>(kind));
}
Outcome UnknownKind() {
    return Fail("Unknown kind of this feature");
}

Change Adds(const kernel::Result<Shape>& shape) {
    return shape ? Change::Success({shape.value, {}, 0.0}) : Change::Failure(shape.error);
}
Change Cuts(const kernel::Result<Shape>& shape) {
    return shape ? Change::Success({{}, shape.value, 0.0}) : Change::Failure(shape.error);
}

Outcome Teardrop(const FeatureNode& f, const FeatureContext& context) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    const auto kind = KindOf(f, TeardropKind::Flat);
    if (!kind) {
        return UnknownKind();
    }
    kernel::TeardropSpec spec;
    for (const auto& id : f.targetFaceIds) {
        const auto* face = FindFace(body, id);
        if (!face) {
            return Fail(FaceMissing(id));
        }
        spec.faces.push_back(face->currentIndex);
    }
    spec.up = AxisDirection(GetInt(f, param::kAxis, static_cast<int>(StandardAxis::Z))) * (GetInt(f, param::kFlipped, 0) != 0 ? -1.0 : 1.0);
    spec.smallest = Get(f, param::kSmallest, 2.0);
    spec.flat = *kind == TeardropKind::Flat;
    return Apply(f, context, kernel::MakeTeardrops(*body.shape, spec));
}

Outcome Knurl(const FeatureNode& f, const FeatureContext& context) {
    const auto target = FindTargetFace(context, f.targetBodyId, f.targetFaceId, false);
    const auto kind = KindOf(f, KnurlKind::Straight);
    if (!target.face || !kind) {
        return target.face ? UnknownKind() : Fail(target.error);
    }
    kernel::KnurlSpec spec;
    spec.face = target.face->currentIndex;
    spec.diamond = *kind == KnurlKind::Diamond;
    spec.pitch = Get(f, param::kPitch, 1.5);
    spec.depth = Get(f, param::kDepth, 0.5);
    spec.angleDegrees = Get(f, param::kAngleDeg, 30.0);
    return Apply(f, context, kernel::MakeKnurl(*target.body.shape, spec));
}

Outcome Lightening(const FeatureNode& f, const FeatureContext& context) {
    const auto target = FindTargetFace(context, f.targetBodyId, f.targetFaceId, true);
    const auto kind = KindOf(f, kernel::WindowShape::Hexagon);
    if (!target.face || !kind) {
        return target.face ? UnknownKind() : Fail(target.error);
    }
    kernel::LighteningSpec spec;
    spec.face = target.face->currentIndex;
    spec.shape = *kind;
    spec.cell = Get(f, param::kWidth, 20.0);
    spec.web = Get(f, param::kWall, 3.0);
    spec.margin = Get(f, param::kMargin, 4.0);
    spec.corner = Get(f, param::kRadius, 2.0);
    spec.depth = Get(f, param::kDepth, 0.0);
    return Apply(f, context, kernel::MakeLightening(*target.body.shape, spec));
}

/// The first axis of the sketch, turned by the angle of the feature.
Vec3 SideOf(const FeatureNode& f, const Plane3& plane) {
    const double turn = Get(f, param::kAngleDeg, 0.0) / kDegrees;
    return plane.xDir * std::cos(turn) + Cross(plane.normal, plane.xDir) * std::sin(turn);
}

Outcome BoltPocket(const FeatureNode& f, const FeatureContext& context) {
    const auto places = PlacesOf(f, context);
    if (!places) {
        return Fail(places.error);
    }
    kernel::BoltPocketSpec spec;
    for (const auto& point : places.value.points) {
        spec.axes.push_back({point, places.value.toTarget});
    }
    spec.side = SideOf(f, places.value.plane);
    spec.bolt = Get(f, param::kDiameter, 5.0);
    spec.head = Get(f, param::kHeadDiameter, 8.5);
    spec.headHeight = Get(f, param::kHeight, 3.5);
    spec.depth = Get(f, param::kDepth, 3.0);
    spec.open = Get(f, param::kOpening, 15.0);
    spec.clearance = Get(f, param::kClearance, 0.25);
    return Apply(f, context, kernel::MakeBoltPockets(spec));
}

Outcome TwistLock(const FeatureNode& f, const FeatureContext& context) {
    const auto places = PlacesOf(f, context);
    const auto kind = KindOf(f, TwistLockKind::Socket);
    if (!places || !kind) {
        return places ? UnknownKind() : Fail(places.error);
    }
    const bool isPair = !f.toolBodyId.empty();
    const bool isPost = isPair || *kind == TwistLockKind::Post;
    kernel::TwistLockSpec spec;
    for (const auto& point : places.value.points) {
        spec.axes.push_back({point, places.value.toTarget * (isPost ? -1.0 : 1.0)});
    }
    spec.side = SideOf(f, places.value.plane);
    spec.diameter = Get(f, param::kDiameter, 20.0);
    spec.lugs = GetInt(f, param::kCount, 3);
    spec.lugWidth = Get(f, param::kWidth, 4.0);
    spec.lugReach = Get(f, param::kReach, 1.5);
    spec.lugHeight = Get(f, param::kHeight, 2.5);
    spec.lugStart = Get(f, param::kStartOffset, 4.0);
    spec.turnDegrees = Get(f, param::kTurnDeg, 30.0);
    spec.clearance = Get(f, param::kClearance, 0.25);
    if (!isPair) {
        return Apply(f, context, isPost ? Adds(kernel::MakeTwistPosts(spec)) : Cuts(kernel::MakeTwistSockets(spec)));
    }
    const auto socket = Cuts(kernel::MakeTwistSockets(spec));
    return Apply(f, context, Adds(kernel::MakeTwistPosts(spec)), &socket);
}

Outcome EdgeJoint(const FeatureNode& f, const FeatureContext& context) {
    const auto meeting = MeetingOf(f, context);
    const auto kind = KindOf(f, kernel::JointShape::Fingers);
    if (!meeting || !kind) {
        return meeting ? UnknownKind() : Fail(meeting.error);
    }
    const bool isPair = !f.toolBodyId.empty();
    const bool cuts = !isPair && GetInt(f, param::kMakes, 0) != 0;
    kernel::EdgeJointSpec spec;
    for (const auto& curve : ProfileOf(*FindReference(f, context, FeatureType::Sketch)->sketch)) {
        if (curve.kind == kernel::SketchCurveKind::Line) {
            spec.lines.push_back({InSpace(meeting.value.plane, curve.points[0]), InSpace(meeting.value.plane, curve.points[1])});
        }
    }
    spec.out = meeting.value.toTarget * (cuts ? 1.0 : -1.0);
    spec.shape = *kind;
    spec.count = GetInt(f, param::kCount, spec.shape == kernel::JointShape::Fingers ? 5 : 2);
    spec.width = Get(f, param::kWidth, 8.0);
    spec.height = Get(f, param::kHeight, 3.0);
    spec.thickness = Get(f, param::kThickness, 3.0);
    spec.angleDegrees = Get(f, param::kAngleDeg, 15.0);
    spec.clearance = Get(f, param::kClearance, 0.2);
    if (cuts) {
        return Apply(f, context, Cuts(kernel::MakeJointSlots(spec)));
    }
    const auto tabs = Adds(kernel::MakeJointTabs(spec));
    if (!isPair) {
        return Apply(f, context, tabs);
    }
    const auto slots = Cuts(kernel::MakeJointSlots(spec));
    return Apply(f, context, tabs, &slots);
}

Outcome BodyJoint(const FeatureNode& f, const FeatureContext& context) {
    const BodyView first = context.findBody(f.targetBodyId);
    const BodyView second = context.findBody(f.toolBodyId);
    if (!first.shape || !second.shape) {
        return Fail(BodyMissing(first.shape ? f.toolBodyId : f.targetBodyId));
    }
    if (f.targetBodyId == f.toolBodyId) {
        return Fail("Select two different bodies");
    }
    const auto kind = KindOf(f, kernel::BodyJointKind::TwistLock);
    if (!kind) {
        return UnknownKind();
    }
    kernel::BodyJointSpec spec;
    spec.kind = *kind;
    spec.count = GetInt(f, param::kCount, 5);
    spec.width = Get(f, param::kWidth, 10.0);
    spec.angleDegrees = Get(f, param::kAngleDeg, 10.0);
    spec.depth = Get(f, param::kDepth, 0.0);
    spec.diameter = Get(f, param::kDiameter, 0.0);
    spec.turnDegrees = Get(f, param::kTurnDeg, 30.0);
    spec.clearance = Get(f, param::kClearance, 0.15);
    const auto joint = kernel::MakeBodyJoint(*first.shape, *second.shape, spec);
    if (!joint) {
        return Fail(joint.error);
    }
    const auto other = Change::Success(joint.value.second);
    return Apply(f, context, Change::Success(joint.value.first), &other);
}

Outcome PrintHinge(const FeatureNode& f, const FeatureContext& context) {
    const auto frame = StandingFrameOf(f, context);
    if (!frame) {
        return Fail(frame.error);
    }
    kernel::PrintHingeSpec spec;
    spec.length = Get(f, param::kLength, 40.0);
    spec.knuckles = GetInt(f, param::kCount, 5);
    spec.diameter = Get(f, param::kDiameter, 8.0);
    spec.pin = Get(f, param::kInnerDiameter, 3.5);
    spec.leaf = Get(f, param::kWidth, 15.0);
    spec.thickness = Get(f, param::kThickness, 2.4);
    spec.clearance = Get(f, param::kClearance, 0.4);
    const auto hinge = kernel::MakePrintHinge(spec);
    if (!hinge) {
        return Fail(hinge.error);
    }
    const auto withPin = kernel::PlaceOnFrame(hinge.value.withPin, frame.value);
    const auto other = kernel::PlaceOnFrame(hinge.value.other, frame.value);
    if (!withPin || !other) {
        return Fail(withPin ? other.error : withPin.error);
    }
    FeatureOutcome outcome;
    outcome.shape = withPin.value;
    outcome.bodyName = "Hinge with pin";
    outcome.others.push_back({f.outputBodyId + ".mate", "Hinge", other.value, {}});
    return Outcome::Success(std::move(outcome));
}

Outcome SplitForBed(const FeatureNode& f, const FeatureContext& context) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    kernel::BedSplitSpec spec;
    spec.bedX = Get(f, param::kWidth, 220.0);
    spec.bedY = Get(f, param::kLength, 220.0);
    spec.height = Get(f, param::kHeight, 250.0);
    spec.up = GetInt(f, param::kAxis, static_cast<int>(StandardAxis::Z));
    spec.pin = Get(f, param::kDiameter, 4.0);
    spec.pinDepth = Get(f, param::kDepth, 6.0);
    spec.clearance = Get(f, param::kClearance, 0.15);
    auto split = kernel::SplitForBed(*body.shape, spec);
    if (!split) {
        return Fail(split.error);
    }
    auto& [pieces, pins, bare, history] = split.value;
    FeatureOutcome outcome;
    outcome.shape = pieces.front();
    outcome.history = std::move(history);
    const auto add = [&](const std::string& what, const std::string& name, std::size_t number, const Shape& shape) {
        outcome.others.push_back({f.id + "_" + what + std::to_string(number), name + " " + std::to_string(number), shape, std::nullopt});
    };
    for (std::size_t i = 1; i < pieces.size(); ++i) {
        add("piece", "Piece", i + 1, pieces[i]);
    }
    for (std::size_t i = 0; i < pins.size(); ++i) {
        add("pin", "Pin", i + 1, pins[i]);
    }
    return Outcome::Success(std::move(outcome));
}

Outcome FitCoupon(const FeatureNode& f, const FeatureContext& context) {
    const auto frame = StandingFrameOf(f, context);
    const auto kind = KindOf(f, CouponKind::Pegs);
    if (!frame || !kind) {
        return frame ? UnknownKind() : Fail(frame.error);
    }
    kernel::FitCouponSpec spec;
    spec.pegs = *kind == CouponKind::Pegs;
    spec.diameter = Get(f, param::kDiameter, 5.0);
    spec.first = Get(f, param::kShift, -0.2);
    spec.step = Get(f, param::kSpacing, 0.1);
    spec.count = GetInt(f, param::kCount, 7);
    spec.thickness = Get(f, param::kThickness, 3.0);
    const auto plate = kernel::MakeFitCoupon(spec);
    return Done(plate ? kernel::PlaceOnFrame(plate.value, frame.value) : plate);
}

} // namespace

kernel::Result<FeatureOutcome> EvaluatePrint(const FeatureNode& f, const FeatureContext& context) {
    // A damaged file can hold any number, and booleans with a huge and a small shape take for ever.
    constexpr double kFarthest = 100000.0;
    for (const auto& [name, value] : f.parameters) {
        if (!(std::abs(value) <= kFarthest)) {
            return Fail("A size of this feature is too large. Enter at most 100 m");
        }
    }
    switch (f.type) {
    case FeatureType::Teardrop: return Teardrop(f, context);
    case FeatureType::Knurl: return Knurl(f, context);
    case FeatureType::Lightening: return Lightening(f, context);
    case FeatureType::BoltPocket: return BoltPocket(f, context);
    case FeatureType::TwistLock: return TwistLock(f, context);
    case FeatureType::EdgeJoint: return EdgeJoint(f, context);
    case FeatureType::BodyJoint: return BodyJoint(f, context);
    case FeatureType::PrintHinge: return PrintHinge(f, context);
    case FeatureType::SplitForBed: return SplitForBed(f, context);
    case FeatureType::FitCoupon: return FitCoupon(f, context);
    default: return Fail("This is not a feature for 3D printing");
    }
}

} // namespace spark3d::document
