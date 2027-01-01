#include "generated_features.hpp"

#include "bolted_joints.hpp"
#include "feature_support.hpp"
#include "spark3d/document/generated_parts.hpp"
#include "spark3d/kernel/solid_features.hpp"
#include "thread_holes.hpp"

#include <limits>
#include <map>

namespace spark3d::document {

using namespace support;
using Frame = kernel::Result<Plane3>;

Frame StandingFrameOf(const FeatureNode& f, const FeatureContext& context) {
    Plane3 frame;
    if (f.targetFaceId.empty()) {
        frame.origin = f.origin;
        frame.normal = AxisDirection(GetInt(f, param::kAxis, static_cast<int>(StandardAxis::Z)));
        frame.xDir = std::abs(frame.normal.x) > 0.5 ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
    } else {
        const auto target = FindTargetFace(context, f.targetBodyId, f.targetFaceId, false);
        if (!target.face) {
            return Frame::Failure(target.error);
        }
        if (target.face->info.surfaceType == kernel::FaceSurfaceType::Plane) {
            frame = PlacePlaneOf(target.face->info, f.placedFromArea);
            frame.origin = PointOnFace(f, frame);
        } else {
            const auto cylinder = kernel::DescribeCylinderFace(*target.body.shape, target.face->currentIndex);
            if (!cylinder) {
                return Frame::Failure("Select a flat or a round face to put the part on");
            }
            const Vec3 along = UnitOr(cylinder.value.axis.direction, {0, 0, 1});
            frame = {cylinder.value.axis.origin, along, AnyPerpendicular(along)};
        }
    }
    if (GetInt(f, param::kFlipped, 0) != 0) {
        frame.normal = frame.normal * -1.0;
    }
    frame.origin = frame.origin + frame.normal * Get(f, param::kOffset, 0.0);
    const double turn = Get(f, param::kTurnDeg, 0.0) / kDegrees;
    frame.xDir = frame.xDir * std::cos(turn) + Cross(frame.normal, frame.xDir) * std::sin(turn);
    return Frame::Success(frame);
}

std::string Number(double value) {
    const auto tenths = std::lround(value * 10.0);
    return std::to_string(tenths / 10) + (tenths % 10 == 0 ? "" : "." + std::to_string(std::abs(tenths % 10)));
}

generators::GearBody HubOf(const FeatureNode& f, bool second) {
    return {Get(f, second ? param::kBore2 : param::kBore, 0.0),
            Get(f, second ? param::kHubDiameter2 : param::kHubDiameter, 0.0),
            Get(f, second ? param::kHubLength2 : param::kHubLength, 0.0),
            GetInt(f, second ? param::kKeyway2 : param::kKeyway, 0) != 0};
}

namespace {

/// Puts a part made around the origin where the feature says.
kernel::Result<Shape> Stand(const kernel::Result<Shape>& part, const Frame& frame) {
    if (!part) {
        return part;
    }
    return frame ? kernel::PlaceOnFrame(part.value, frame.value) : kernel::Result<Shape>::Failure(frame.error);
}

// --- Gears ---

Outcome GearPair(const FeatureNode& f, const FeatureContext& context) {
    const int kind = GetInt(f, param::kKind, 0);
    const int made = GetInt(f, param::kMake, 0);
    if (kind < 0 || kind > static_cast<int>(generators::GearKind::Worm) || made < 0 ||
        made > static_cast<int>(GearsMade::Second)) {
        return Fail("Unknown kind of gear");
    }
    const auto spec = GearsOf(f);
    const auto frame = StandingFrameOf(f, context);
    if (!frame) {
        return Fail(frame.error);
    }
    const auto which = static_cast<GearsMade>(made);
    const char* names[][2] = {{"Gear", "Gear"}, {"Gear", "Ring gear"}, {"Gear", "Rack"},
                              {"Bevel gear", "Bevel gear"}, {"Worm", "Worm wheel"}};
    const auto name = [&](int second) {
        const bool worm = spec.kind == generators::GearKind::Worm && second == 0;
        const int teeth = second ? spec.matingTeeth : spec.teeth;
        return std::string(names[kind][second]) + " " + std::to_string(teeth) +
               (!worm ? " teeth" : teeth == 1 ? " thread" : " threads");
    };
    FeatureOutcome outcome;
    if (which != GearsMade::Second) {
        const auto gear = Stand(generators::MakeGear(spec, HubOf(f, false)), frame);
        if (!gear) {
            return Fail(gear.error);
        }
        outcome.shape = gear.value;
        outcome.bodyName = name(0);
    }
    if (which != GearsMade::First) {
        const auto gear = Stand(generators::MakeMatingGear(spec, HubOf(f, true)), frame);
        if (!gear) {
            return Fail(gear.error);
        }
        if (which == GearsMade::Second) {
            outcome.shape = gear.value;
            outcome.bodyName = name(1);
        } else {
            outcome.others.push_back({f.outputBodyId + ".mate", name(1), gear.value, {}});
        }
    }
    return Outcome::Success(std::move(outcome));
}

// --- Shafts ---

Outcome Shaft(const FeatureNode& f, const FeatureContext& context) {
    const int count = GetInt(f, param::kCount, 1);
    if (count < 1 || count > param::kMostSections) {
        return Fail("A shaft can have 1 to " + std::to_string(param::kMostSections) + " sections");
    }
    const auto spec = ShaftOf(f);
    const auto frame = StandingFrameOf(f, context);
    auto outcome = Done(Stand(generators::MakeShaft(spec), frame));
    if (!outcome || GetInt(f, param::kKeys, 0) == 0) {
        return outcome;
    }
    const auto keys = generators::MakeShaftKeys(spec);
    if (!keys) {
        return Fail(keys.error);
    }
    for (std::size_t i = 0; i < keys.value.size(); ++i) {
        const auto key = kernel::PlaceOnFrame(keys.value[i], frame.value);
        if (!key) {
            return Fail(key.error);
        }
        outcome.value.others.push_back({f.outputBodyId + ".key" + std::to_string(i + 1), "Key", key.value, {}});
    }
    return outcome;
}

// --- Belts, chains and cams ---

Outcome BeltDrive(const FeatureNode& f, const FeatureContext& context) {
    using generators::DriveKind;
    const int kind = GetInt(f, param::kKind, 0);
    const int made = GetInt(f, param::kMake, 0);
    if (kind < 0 || kind > static_cast<int>(DriveKind::Chain) || made < 0 || made > static_cast<int>(DriveParts::OnlyBelt)) {
        return Fail("Unknown kind of drive");
    }
    const auto spec = DriveOf(f);
    const auto facts = generators::DescribeDrive(spec);
    if (!facts) {
        return Fail(facts.error);
    }
    const auto frame = StandingFrameOf(f, context);
    const auto parts = static_cast<DriveParts>(made);
    const bool isChain = spec.kind == DriveKind::Chain;
    const std::string size = generators::DriveSizes(spec.kind)[static_cast<std::size_t>(spec.size)];
    const auto wheelName = [&](bool second) {
        const std::string what = isChain ? "Sprocket " : "Pulley ";
        return what + size + (spec.kind == DriveKind::VBelt ? " x " + Number(second ? spec.matingDiameter : spec.diameter)
                                                            : ", " + std::to_string(second ? spec.matingTeeth : spec.teeth) + " teeth");
    };
    FeatureOutcome outcome;
    const auto belt = [&]() { return Stand(generators::MakeBeltOrChain(spec), frame); };
    const std::string beltName = isChain ? "Chain " + size + ", " + std::to_string(facts.value.pitches) + " links"
                                         : (spec.kind == DriveKind::VBelt ? "V-belt " : "Toothed belt ") + size + " x " + Number(facts.value.length);
    if (parts == DriveParts::OnlyBelt) {
        const auto shape = belt();
        if (!shape) {
            return Fail(shape.error);
        }
        outcome.shape = shape.value;
        outcome.bodyName = beltName;
        return Outcome::Success(std::move(outcome));
    }
    for (const bool second : {false, true}) {
        const auto wheel = Stand(generators::MakeDriveWheel(spec, second, HubOf(f, second)), frame);
        if (!wheel) {
            return Fail(wheel.error);
        }
        if (second) {
            outcome.others.push_back({f.outputBodyId + ".mate", wheelName(true), wheel.value, {}});
        } else {
            outcome.shape = wheel.value;
            outcome.bodyName = wheelName(false);
        }
    }
    if (parts == DriveParts::Everything) {
        const auto shape = belt();
        if (!shape) {
            return Fail(shape.error);
        }
        outcome.others.push_back({f.outputBodyId + ".belt", beltName, shape.value, {}});
    }
    return Outcome::Success(std::move(outcome));
}

Outcome Cam(const FeatureNode& f, const FeatureContext& context) {
    const int kind = GetInt(f, param::kKind, 0);
    const int motion = GetInt(f, param::kMethod, 0);
    if (kind < 0 || kind > static_cast<int>(generators::CamKind::Cylinder) || motion < 0 ||
        motion > static_cast<int>(generators::CamMotion::Uniform)) {
        return Fail("Unknown kind of cam");
    }
    return Done(Stand(generators::MakeCam(CamOf(f), HubOf(f, false)), StandingFrameOf(f, context)));
}

// --- Splines and seals on faces ---

/// A round face, seen from the end that the feature starts at.
struct RoundPlace {
    BodyView body;
    Plane3 start{};
    double radius = 0.0;
    double length = 0.0;
    bool isHole = false;
};
/// Nothing for a flat face.
kernel::Result<std::optional<RoundPlace>> RoundPlaceOf(const FeatureNode& f, const FeatureContext& context) {
    using Out = kernel::Result<std::optional<RoundPlace>>;
    const auto target = FindTargetFace(context, f.targetBodyId, f.targetFaceId, false);
    if (!target.face) {
        return Out::Failure(target.error);
    }
    if (target.face->info.surfaceType == kernel::FaceSurfaceType::Plane) {
        return Out::Success(std::nullopt);
    }
    const auto face = kernel::DescribeCylinderFace(*target.body.shape, target.face->currentIndex);
    if (!face) {
        return Out::Failure("Select a round face, of a shaft or of a hole");
    }
    RoundPlace place;
    place.body = target.body;
    place.radius = face.value.radius;
    place.length = face.value.length;
    place.isHole = kernel::IsHoleWall(*target.body.shape, target.face->currentIndex);
    Vec3 along = UnitOr(face.value.axis.direction, {0, 0, 1});
    Vec3 origin = face.value.axis.origin;
    if (GetInt(f, param::kFlipped, 0) != 0) {
        origin = origin + along * place.length;
        along = along * -1.0;
    }
    place.start = {origin, along, AnyPerpendicular(along)};
    return Out::Success(place);
}

Outcome SplineCut(const FeatureNode& f, const FeatureContext& context) {
    const int kind = GetInt(f, param::kKind, 0);
    if (kind < 0 || kind > static_cast<int>(generators::SplineKind::Involute)) {
        return Fail("Unknown kind of spline");
    }
    const auto found = RoundPlaceOf(f, context);
    if (!found) {
        return Fail(found.error);
    }
    if (!found.value) {
        return Fail("Select a round face, of a shaft or of a hole");
    }
    const auto& place = *found.value;
    const auto spec = SplineOf(f);
    const auto facts = generators::DescribeSpline(spec);
    if (!facts) {
        return Fail(facts.error);
    }
    const double offset = Get(f, param::kOffset, 0.0);
    const double room = place.length - offset;
    const double wanted = Get(f, param::kLength, 0.0);
    if (offset < 0.0 || room <= kTolerance || wanted < 0.0 || wanted > room + kTolerance) {
        return Fail("The spline is longer than the face, which is " + Number(place.length) + " mm long");
    }
    // Beyond an end of the face, so that no skin is left there
    const double length = wanted > 0.0 ? wanted : room;
    const double before = place.isHole && offset < kTolerance ? 0.1 : 0.0;
    const double after = place.isHole && room - length < kTolerance ? 0.1 : 0.0;
    auto frame = place.start;
    frame.origin = frame.origin + frame.normal * (offset - before);
    const double height = length + before + after;
    kernel::Result<Shape> tool;
    if (place.isHole) {
        if (2.0 * place.radius > facts.value.hubInner + 0.02) {
            return Fail("The hole is too wide. It must be at most " + Number(facts.value.hubInner) + " mm");
        }
        tool = generators::MakeSplineHole(spec, height);
    } else {
        if (2.0 * place.radius < facts.value.shaftOuter - 0.02) {
            return Fail("The shaft is too thin. It must be at least " + Number(facts.value.shaftOuter) + " mm");
        }
        const auto around = KernelAdapter::MakeCylinder(place.radius + 1.0, height, {{0, 0, 0}, {0, 0, 1}});
        const auto stays = generators::MakeSplineShaft(spec, height);
        tool = around && stays ? KernelAdapter::Boolean(around.value, stays.value, kernel::BooleanOp::Cut) : (around ? stays : around);
    }
    tool = Stand(tool, Frame::Success(frame));
    if (!tool) {
        return Fail(tool.error);
    }
    kernel::TopologyHistory history;
    auto outcome = Done(KernelAdapter::Boolean(*place.body.shape, tool.value, kernel::BooleanOp::Cut, &history));
    if (outcome) {
        outcome.value.history = std::move(history);
    }
    return outcome;
}

Outcome SealRing(const FeatureNode& f, const FeatureContext& context) {
    using generators::SealUse;
    const auto found = RoundPlaceOf(f, context);
    if (!found) {
        return Fail(found.error);
    }
    const double thickness = Get(f, param::kThickness, 3.53);
    const int use = GetInt(f, param::kKind, 0);
    if (use < 0 || use > static_cast<int>(SealUse::Moving)) {
        return Fail("Unknown use of an O-ring");
    }
    Plane3 frame;
    double diameter = 0.0;
    auto how = static_cast<SealUse>(use);
    bool isHole = false;
    BodyView body;
    if (found.value) {
        const auto& place = *found.value;
        const auto groove = generators::GrooveFor(thickness, how);
        if (!groove) {
            return Fail(groove.error);
        }
        const double offset = Get(f, param::kOffset, 0.0);
        const double at = offset > 0.0 ? offset : 0.5 * place.length;
        if (at - 0.5 * groove.value.width < 0.2 || at + 0.5 * groove.value.width > place.length - 0.2) {
            return Fail("The groove is " + Number(groove.value.width) + " mm wide and does not fit there on the face");
        }
        frame = place.start;
        frame.origin = frame.origin + frame.normal * at;
        diameter = 2.0 * place.radius;
        isHole = place.isHole;
        body = place.body;
    } else {
        const auto target = FindTargetFace(context, f.targetBodyId, f.targetFaceId, true);
        if (!target.face) {
            return Fail(target.error);
        }
        frame = PlacePlaneOf(target.face->info, f.placedFromArea);
        frame.origin = PointOnFace(f, frame);
        diameter = Get(f, param::kDiameter, 40.0);
        how = SealUse::Flat;
        body = target.body;
    }
    const auto groove = Stand(generators::MakeSealGroove(diameter, thickness, how, isHole), Frame::Success(frame));
    const auto ring = Stand(generators::MakeSealRing(diameter, thickness, how, isHole), Frame::Success(frame));
    if (!groove || !ring) {
        return Fail(groove ? ring.error : groove.error);
    }
    kernel::TopologyHistory history;
    const auto cut = KernelAdapter::Boolean(*body.shape, groove.value, kernel::BooleanOp::Cut, &history);
    if (!cut) {
        return Fail(cut.error);
    }
    const double inner = generators::RingFor(diameter, thickness, how, isHole);
    const auto hundredths = std::lround(thickness * 100.0);
    FeatureOutcome outcome;
    outcome.shape = ring.value;
    outcome.bodyName = "O-ring " + Number(inner) + " x " + std::to_string(hundredths / 100) + "." + (hundredths % 100 < 10 ? "0" : "") +
                       std::to_string(hundredths % 100);
    outcome.others.push_back({f.targetBodyId, {}, cut.value, std::move(history)});
    return Outcome::Success(std::move(outcome));
}

} // namespace

generators::GearSpec GearsOf(const FeatureNode& f) {
    generators::GearSpec s;
    s.kind = static_cast<generators::GearKind>(GetInt(f, param::kKind, 0));
    s.module = Get(f, param::kModule, s.module);
    s.teeth = GetInt(f, param::kTeeth, s.teeth);
    s.matingTeeth = GetInt(f, param::kTeeth2, s.matingTeeth);
    s.pressureAngle = Get(f, param::kPressureAngleDeg, s.pressureAngle);
    s.helixAngle = Get(f, param::kHelixAngleDeg, s.helixAngle);
    s.width = Get(f, param::kWidth, s.width);
    s.shift = Get(f, param::kShift, s.shift);
    s.matingShift = Get(f, param::kShift2, s.matingShift);
    s.backlash = Get(f, param::kBacklash, s.backlash);
    s.shaftAngle = Get(f, param::kShaftAngleDeg, s.shaftAngle);
    s.wormDiameter = Get(f, param::kWormDiameter, s.wormDiameter);
    s.wormLength = Get(f, param::kLength, s.wormLength);
    s.rim = Get(f, param::kRim, s.rim);
    return s;
}

generators::ShaftSpec ShaftOf(const FeatureNode& f) {
    generators::ShaftSpec s;
    s.endChamfer = Get(f, param::kChamfer, s.endChamfer);
    s.shoulderFillet = Get(f, param::kFillet, s.shoulderFillet);
    s.bore = Get(f, param::kBore, s.bore);
    const int count = std::clamp(GetInt(f, param::kCount, 1), 1, param::kMostSections);
    for (int i = 0; i < count; ++i) {
        s.sections.push_back({Get(f, param::kSectionDiameter[i], 20.0), Get(f, param::kSectionEndDiameter[i], 0.0),
                              Get(f, param::kSectionLength[i], 30.0), Get(f, param::kSectionKey[i], 0.0)});
    }
    return s;
}

generators::SpringSpec SpringOf(const FeatureNode& f) {
    generators::SpringSpec s;
    s.kind = static_cast<generators::SpringKind>(GetInt(f, param::kKind, 0));
    s.ends = static_cast<generators::SpringEnds>(GetInt(f, param::kEnds, static_cast<int>(s.ends)));
    s.material = static_cast<generators::SpringMaterial>(GetInt(f, param::kMaterial, 0));
    s.wire = Get(f, param::kWire, s.wire);
    s.outerDiameter = Get(f, param::kOuterDiameter, s.outerDiameter);
    s.coils = Get(f, param::kTurns, s.coils);
    s.length = Get(f, param::kLength, s.length);
    s.legLength = Get(f, param::kLegLength, s.legLength);
    s.leftHanded = GetInt(f, param::kLeftHanded, 0) != 0;
    s.innerDiameter = Get(f, param::kInnerDiameter, s.innerDiameter);
    s.thickness = Get(f, param::kThickness, s.thickness);
    s.discHeight = Get(f, param::kHeight, s.discHeight);
    return s;
}

generators::DriveSpec DriveOf(const FeatureNode& f) {
    generators::DriveSpec s;
    s.kind = static_cast<generators::DriveKind>(GetInt(f, param::kKind, 0));
    s.size = GetInt(f, param::kSize, s.size);
    s.diameter = Get(f, param::kDiameter, s.diameter);
    s.matingDiameter = Get(f, param::kMatingDiameter, s.matingDiameter);
    s.teeth = GetInt(f, param::kTeeth, s.teeth);
    s.matingTeeth = GetInt(f, param::kTeeth2, s.matingTeeth);
    s.centerDistance = Get(f, param::kDistance, s.centerDistance);
    s.standardLength = GetInt(f, param::kStandard, 1) != 0;
    s.strands = GetInt(f, param::kCount, s.strands);
    s.width = Get(f, param::kWidth, s.width);
    s.flanges = GetInt(f, param::kFlanges, 1) != 0;
    s.simple = GetInt(f, param::kLinks, 1) == 0;
    return s;
}

generators::CamSpec CamOf(const FeatureNode& f) {
    generators::CamSpec s;
    s.kind = static_cast<generators::CamKind>(GetInt(f, param::kKind, 0));
    s.motion = static_cast<generators::CamMotion>(GetInt(f, param::kMethod, 0));
    s.base = Get(f, param::kRadius, s.base);
    s.lift = Get(f, param::kHeight, s.lift);
    s.rise = Get(f, param::kRiseDeg, s.rise);
    s.hold = Get(f, param::kHoldDeg, s.hold);
    s.fall = Get(f, param::kFallDeg, s.fall);
    s.roller = Get(f, param::kRadius2, s.roller);
    s.offset = Get(f, param::kOffset2, s.offset);
    s.width = Get(f, param::kWidth, s.width);
    s.length = Get(f, param::kLength, s.length);
    s.depth = Get(f, param::kDepth, s.depth);
    return s;
}

generators::SplineSpec SplineOf(const FeatureNode& f) {
    generators::SplineSpec s;
    s.kind = static_cast<generators::SplineKind>(GetInt(f, param::kKind, 0));
    s.size = GetInt(f, param::kSize, s.size);
    s.module = Get(f, param::kModule, s.module);
    s.teeth = GetInt(f, param::kTeeth, s.teeth);
    s.play = Get(f, param::kClearance, s.play);
    return s;
}

kernel::Result<double> SpringGap(const Plane3& stand, const Plane3& end) {
    using Out = kernel::Result<double>;
    if (std::abs(Dot(stand.normal, end.normal)) < std::cos(0.1 / kDegrees)) {
        return Out::Failure("The face that presses the spring must be parallel to the one it stands on");
    }
    return Out::Success(Dot(end.origin - stand.origin, stand.normal));
}

namespace {

/// Between two faces, a spring gets as long as the gap. It follows when one of the parts moves.
Outcome Spring(const FeatureNode& f, const FeatureContext& context) {
    const auto kind = GetInt(f, param::kKind, 0);
    if (kind < 0 || kind > static_cast<int>(generators::SpringKind::Disc)) {
        return Fail("Unknown kind of spring");
    }
    const auto frame = StandingFrameOf(f, context);
    auto spec = SpringOf(f);
    if (!f.toolFaceId.empty()) {
        if (!frame) {
            return Fail(frame.error);
        }
        const auto end = FindTargetFace(context, f.toolBodyId, f.toolFaceId, true);
        if (!end.face) {
            return Fail(end.error);
        }
        const auto gap = SpringGap(frame.value, PlaneOfFace(end.face->info));
        if (!gap) {
            return Fail(gap.error);
        }
        const auto pressed = generators::PressInto(spec, gap.value);
        if (!pressed) {
            return Fail(pressed.error);
        }
        spec = pressed.value.spec;
    }
    return Done(Stand(generators::MakeSpring(spec), frame));
}

} // namespace

Outcome EvaluateGenerated(const FeatureNode& f, const FeatureContext& context) {
    switch (f.type) {
    case FeatureType::GearPair: return GearPair(f, context);
    case FeatureType::Shaft: return Shaft(f, context);
    case FeatureType::Spring: return Spring(f, context);
    case FeatureType::Bearing: {
        const auto kind = GetInt(f, param::kKind, 0);
        if (kind < 0 || kind > static_cast<int>(generators::BearingSeries::Thrust511)) {
            return Fail("Unknown bearing series");
        }
        const auto series = static_cast<generators::BearingSeries>(kind);
        const double bore = Get(f, param::kBore, 20.0);
        auto outcome = Done(Stand(generators::MakeBearing(series, bore), StandingFrameOf(f, context)));
        if (outcome) {
            outcome.value.bodyName = "Bearing " + generators::BearingName(series, bore);
        }
        return outcome;
    }
    case FeatureType::BoltedJoint: return EvaluateBoltedJoint(f, context);
    case FeatureType::BeltDrive: return BeltDrive(f, context);
    case FeatureType::Cam: return Cam(f, context);
    case FeatureType::SplineCut: return SplineCut(f, context);
    case FeatureType::ORing: return SealRing(f, context);
    default: return Fail("Not a generated part");
    }
}

} // namespace spark3d::document
