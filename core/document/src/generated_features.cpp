#include "generated_features.hpp"

#include "feature_support.hpp"
#include "spark3d/document/generated_parts.hpp"
#include "spark3d/kernel/solid_features.hpp"
#include "thread_holes.hpp"

#include <limits>
#include <map>

namespace spark3d::document {

namespace {

using namespace support;
using generators::BoltHead;
using generators::BoltSize;
using Frame = kernel::Result<Plane3>;

constexpr std::size_t kMostBolts = 200;

std::string Number(double value) {
    const auto tenths = std::lround(value * 10.0);
    return std::to_string(tenths / 10) + (tenths % 10 == 0 ? "" : "." + std::to_string(std::abs(tenths % 10)));
}

/// Where a generated part stands: upright on a flat face, around the axis of a round face, or free.
Frame FrameOf(const FeatureNode& f, const FeatureContext& context) {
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

/// Puts a part made around the origin where the feature says.
kernel::Result<Shape> Stand(const kernel::Result<Shape>& part, const Frame& frame) {
    if (!part) {
        return part;
    }
    return frame ? kernel::PlaceOnFrame(part.value, frame.value) : kernel::Result<Shape>::Failure(frame.error);
}

// --- Gears ---

generators::GearBody HubOf(const FeatureNode& f, bool second) {
    return {Get(f, second ? param::kBore2 : param::kBore, 0.0),
            Get(f, second ? param::kHubDiameter2 : param::kHubDiameter, 0.0),
            Get(f, second ? param::kHubLength2 : param::kHubLength, 0.0),
            GetInt(f, second ? param::kKeyway2 : param::kKeyway, 0) != 0};
}

Outcome GearPair(const FeatureNode& f, const FeatureContext& context) {
    const int kind = GetInt(f, param::kKind, 0);
    const int made = GetInt(f, param::kMake, 0);
    if (kind < 0 || kind > static_cast<int>(generators::GearKind::Worm) || made < 0 ||
        made > static_cast<int>(GearsMade::Second)) {
        return Fail("Unknown kind of gear");
    }
    const auto spec = GearsOf(f);
    const auto frame = FrameOf(f, context);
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
    const auto frame = FrameOf(f, context);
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
    const auto frame = FrameOf(f, context);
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
    return Done(Stand(generators::MakeCam(CamOf(f), HubOf(f, false)), FrameOf(f, context)));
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

// --- Bolted joints ---

struct BoltPlace {
    Vec3 at{};   // On the face under the head
    Vec3 into{}; // The way that the screw goes
    double hole = 0.0; // Diameter of the hole that is there already
};

kernel::Result<std::vector<BoltPlace>> BoltPlaces(const FeatureNode& f, const FeatureContext& context) {
    using Out = kernel::Result<std::vector<BoltPlace>>;
    const auto target = FindTargetFace(context, f.targetBodyId, f.targetFaceId, true);
    if (!target.face) {
        return Out::Failure(target.error);
    }
    const Plane3 plane = PlacePlaneOf(target.face->info, f.placedFromArea);
    const Vec3 into = plane.normal * -1.0;
    if (!f.targetFaceIds.empty()) {
        std::vector<BoltPlace> places;
        for (const auto& id : f.targetFaceIds) {
            const auto wall = FindTargetFace(context, f.targetBodyId, id, false);
            if (!wall.face) {
                return Out::Failure(wall.error);
            }
            const auto hole = kernel::DescribeCylinderFace(*target.body.shape, wall.face->currentIndex);
            if (!hole || std::abs(Dot(UnitOr(hole.value.axis.direction, into), into)) < 1.0 - 1.0e-6) {
                return Out::Failure("Select the walls of round holes that go straight into the face under the heads");
            }
            const Vec3 at = hole.value.axis.origin + into * Dot(plane.origin - hole.value.axis.origin, into);
            // Two halves of one wall are one hole.
            if (std::none_of(places.begin(), places.end(), [&](const auto& other) { return Length(other.at - at) < 1.0e-3; })) {
                places.push_back({at, into, 2.0 * hole.value.radius});
            }
        }
        if (places.size() > kMostBolts) {
            return Out::Failure("A bolted joint can have at most " + std::to_string(kMostBolts) + " bolts");
        }
        return Out::Success(std::move(places));
    }
    if (f.referenceFeatureId.empty()) {
        const auto at = PlaceHole(f, target.body, plane);
        return at ? Out::Success({{at.value, into}}) : Out::Failure(at.error);
    }
    const auto* sketch = FindReference(f, context, FeatureType::Sketch);
    if (!sketch) {
        return Out::Failure(SketchMissing(f.referenceFeatureId));
    }
    std::vector<kernel::Vec2> points = LoosePointsOf(*sketch->sketch);
    if (points.empty()) {
        for (const auto& curve : ProfileOf(*sketch->sketch)) {
            if (curve.kind == kernel::SketchCurveKind::Circle) {
                points.push_back(curve.points.front());
            }
        }
    }
    if (points.empty()) {
        return Out::Failure("The sketch has no points or circles that say where the bolts go");
    }
    if (points.size() > kMostBolts) {
        return Out::Failure("A bolted joint can have at most " + std::to_string(kMostBolts) + " bolts");
    }
    std::vector<BoltPlace> places;
    for (const auto& point : points) {
        const Vec3 at = InSpace(sketch->plane, point);
        places.push_back({at + into * Dot(plane.origin - at, into), into});
    }
    return Out::Success(std::move(places));
}

struct Span {
    double from = 0.0;
    double to = 0.0;
};
/// The depths between which a body has material around the screw, one span for each of its walls.
std::vector<Span> SpansUnder(const Shape& body, const BoltPlace& place, double diameter) {
    const double reach = kernel::ReachAlong(body, place.at, place.into);
    if (reach <= kTolerance) {
        return {};
    }
    const auto drill = KernelAdapter::MakeCylinder(0.5 * diameter, reach + 1.0, {place.at, place.into});
    if (!drill) {
        return {};
    }
    const auto core = KernelAdapter::Boolean(body, drill.value, kernel::BooleanOp::Common);
    if (!core || Volume(core.value) <= kTolerance) {
        return {};
    }
    std::vector<Span> out;
    for (const auto& [from, to] : kernel::StretchesAlong(core.value, place.at, place.into)) {
        out.push_back({from, to});
    }
    return out;
}

/// True when a body has next to nothing where this shape goes.
bool HasRoomFor(const Shape& body, const kernel::Result<Shape>& part, double diameter) {
    if (!part) {
        return false;
    }
    const auto shared = KernelAdapter::Boolean(body, part.value, kernel::BooleanOp::Common);
    return !shared || Volume(shared.value) < 1.0e-3 * diameter * diameter * diameter;
}

struct Clamped;

/// What one bolt holds of a body.
struct Layer {
    Span span;
    Clamped* body = nullptr;
    double free = 0.0; // The way to the next wall of the body, which the bolt leaves alone. 0 without one
};

struct Clamped {
    std::string id;
    BodyView body;
    std::vector<kernel::HoleSpec> holes;
    std::vector<kernel::HoleSpec> tapped; // Those of `holes` that get a cut thread
    bool isHeld = false;
};

/// The bodies under one bolt, from its head on. The bolt ends at the first wall of a beam, whose other
/// flange nobody wants to clamp. It goes on through a tube, where no hand gets at the nut, and to a
/// further wall when another body lies in between or behind.
std::vector<Layer> LayersUnder(std::vector<Clamped>& bodies, const BoltPlace& place, double diameter) {
    std::vector<std::pair<Clamped*, std::vector<Span>>> found;
    for (auto& body : bodies) {
        if (auto spans = SpansUnder(*body.body.shape, place, diameter); !spans.empty()) {
            found.push_back({&body, std::move(spans)});
        }
    }
    std::vector<Layer> stack;
    for (const auto& [body, spans] : found) {
        Layer layer{spans.front(), body};
        for (std::size_t next = 1; next < spans.size(); ++next) {
            const double end = layer.span.to;
            const bool isShared = std::any_of(found.begin(), found.end(), [&](const auto& other) {
                return other.first != body && other.second.front().from > end - kTolerance;
            });
            const Vec3 middle = place.at + place.into * (0.5 * (end + spans[next].from));
            if (!isShared && !kernel::IsWalledIn(*body->body.shape, middle, place.into)) {
                layer.free = spans[next].from - end;
                break;
            }
            layer.span.to = spans[next].to;
        }
        stack.push_back(layer);
    }
    std::sort(stack.begin(), stack.end(), [](const Layer& a, const Layer& b) { return a.span.from < b.span.from; });
    return stack;
}

Outcome BoltedJoint(const FeatureNode& f, const FeatureContext& context) {
    const BoltSize* size = generators::FindBoltSize(Get(f, param::kDiameter, 8.0));
    const int kind = GetInt(f, param::kKind, 0);
    if (!size) {
        return Fail("There is no standard bolt in this size");
    }
    if (kind < 0 || kind > static_cast<int>(BoltHead::Countersunk)) {
        return Fail("Unknown bolt head");
    }
    const auto head = static_cast<BoltHead>(kind);
    if (head == BoltHead::Countersunk && size->sinkKey <= 0.0) {
        return Fail("There is no standard countersunk screw in this size");
    }
    const bool threaded = GetInt(f, param::kEnd, 0) == static_cast<int>(BoltEnd::ThreadedHole);
    const bool headWasher = head != BoltHead::Countersunk && GetInt(f, param::kHeadWasher, 1) != 0;
    const bool nutWasher = !threaded && GetInt(f, param::kNutWasher, 1) != 0;
    const bool modeled = GetInt(f, param::kModeled, 0) != 0;
    const auto places = BoltPlaces(f, context);
    if (!places) {
        return Fail(places.error);
    }

    std::vector<Clamped> bodies;
    std::vector<std::string> ids{f.targetBodyId};
    ids.insert(ids.end(), f.toolBodyIds.begin(), f.toolBodyIds.end());
    for (const auto& id : ids) {
        if (std::any_of(bodies.begin(), bodies.end(), [&](const auto& b) { return b.id == id; })) {
            continue;
        }
        const BodyView body = context.findBody(id);
        if (!body.shape) {
            return Fail(BodyMissing(id));
        }
        bodies.push_back({id, body, {}, {}, false});
    }

    FeatureOutcome outcome;
    const char* headNames[] = {"Hex bolt", "Socket head screw", "Countersunk screw"};
    const std::string thread = generators::BoltThreadName(*size);
    const std::string screw = size->inch ? thread.substr(0, thread.rfind('-')) : thread; // "1/4", without its thread
    const double leastStep = size->inch ? 25.4 / 16.0 : 1.0;
    const auto add = [&](std::string id, std::string name, const kernel::Result<Shape>& part, const Plane3& at) {
        const auto placed = part ? kernel::PlaceOnFrame(part.value, at) : part;
        if (placed) {
            outcome.others.push_back({f.outputBodyId + "." + id, std::move(name), placed.value, {}});
        }
        return placed;
    };
    std::map<double, kernel::Result<Shape>> screws; // By length. Most are the same, and threads take long to cut.
    const auto screwOf = [&](double length) {
        const auto found = screws.find(length);
        return found != screws.end() ? found->second : screws.emplace(length, generators::MakeBolt(*size, head, length, modeled)).first->second;
    };
    const auto nut = threaded ? kernel::Result<Shape>{} : generators::MakeNut(*size, modeled);
    for (std::size_t i = 0; i < places.value.size(); ++i) {
        const BoltPlace& place = places.value[i];
        // Around a hole that is there, the material begins behind its wall.
        const double around = place.hole > 0.0 ? 1.15 * std::max(place.hole, size->clearance) : size->clearance;
        const auto stack = LayersUnder(bodies, place, around);
        if (stack.empty()) {
            return Fail("There is no material under one of the bolts");
        }
        if (threaded && stack.size() < 2 && bodies.size() > 1) {
            return Fail("One of the bolts reaches only one of the bodies");
        }
        const double washer = headWasher ? size->washerThickness : 0.0;
        const Span last = stack.back().span;
        double grip = 0.0;
        for (const auto& layer : stack) {
            grip = std::max(grip, layer.span.to);
        }
        const double wanted = Get(f, param::kEngagement, 0.0);
        const double engaged = wanted > 0.0 ? wanted : 1.25 * size->diameter;
        const double needed = threaded ? washer + last.from + engaged
                                       : washer + grip + (nutWasher ? size->washerThickness : 0.0) +
                                             size->nutHeight + 2.0 * size->pitch;
        double length = Get(f, param::kLength, 0.0);
        if (length <= 0.0) {
            length = generators::StandardBoltLength(*size, needed);
            if (threaded && wanted <= 0.0 && length - washer > last.to) {
                // A shorter one that still holds is better than one that sticks out.
                for (double shorter = needed - leastStep; shorter >= washer + last.from + size->diameter; shorter -= leastStep) {
                    if (const double other = generators::StandardBoltLength(*size, shorter); other - washer <= last.to) {
                        length = other;
                        break;
                    }
                }
            }
            if (length <= 0.0) {
                return Fail("The bodies are too thick for the longest standard bolt, " +
                            std::string(size->inch ? "12 in" : "300 mm"));
            }
        } else if (threaded ? length - washer <= last.from : length < needed - 2.0 * size->pitch - kTolerance) {
            return Fail("The bolt is too short. It must be at least " +
                        Number(threaded ? washer + last.from + size->diameter : needed) + " mm long");
        }

        const double thickness = last.to - last.from;
        for (const auto& [span, body, free] : stack) {
            const bool tapped = threaded && body == stack.back().body;
            kernel::HoleSpec hole;
            hole.axis = {place.at, place.into};
            hole.diameter = tapped ? generators::TapDrill(*size) : size->clearance;
            hole.throughAll = free <= 0.0;
            hole.depth = span.to + 0.5 * free; // Ends in the space before the next wall
            if (head == BoltHead::Countersunk && body == stack.front().body) {
                hole.type = kernel::HoleType::Countersink;
                // Wide enough for the straight edge of the head, which lies below the face.
                hole.csinkDiameter = 1.02 * size->sinkDiameter + 2.0 * generators::SinkRim(*size) *
                                                                     std::tan(0.5 * size->sinkAngle / kDegrees);
                hole.csinkAngleDeg = size->sinkAngle;
            }
            if (tapped) {
                const double depth = length - washer - last.from + 3.0 * size->pitch;
                hole.axis.origin = place.at + place.into * last.from;
                hole.depth = thickness + 0.5 * free;
                if (depth + 0.35 * hole.diameter < thickness) {
                    hole.throughAll = false;
                    hole.depth = depth;
                    hole.pointAngleDeg = 118.0;
                }
            }
            body->isHeld = true;
            if (place.hole > 0.0) {
                const Vec3 up = place.into * -1.0;
                const auto part = tapped ? KernelAdapter::MakeCylinder(0.49 * hole.diameter, length - washer - last.from,
                                                                       {place.at + place.into * last.from, place.into})
                                         : kernel::PlaceOnFrame(generators::MakeBolt(*size, head, length).value,
                                                                {place.at + up * washer, up, AnyPerpendicular(up)});
                if (HasRoomFor(*body->body.shape, part, size->diameter)) {
                    continue; // Its own hole fits already.
                }
            }
            body->holes.push_back(hole);
            if (tapped && modeled) {
                body->tapped.push_back(hole);
            }
        }

        const std::string number = std::to_string(i + 1);
        const Vec3 up = place.into * -1.0;
        const Vec3 side = AnyPerpendicular(up);
        const Plane3 top{place.at, up, side};
        const Plane3 underHead{place.at + up * washer, up, side};
        const auto bolt = kernel::Result<Shape>(screwOf(length));
        const std::string name = std::string(headNames[kind]) + " " + thread + " x " + generators::BoltLengthText(*size, length);
        kernel::Result<Shape> placed = bolt;
        if (i == 0) {
            placed = bolt ? kernel::PlaceOnFrame(bolt.value, underHead) : bolt;
            outcome.shape = placed.value;
            outcome.bodyName = name;
        } else {
            placed = add("bolt" + number, name, bolt, underHead);
        }
        if (placed && headWasher) {
            placed = add("washer" + number, "Washer " + screw, generators::MakeWasher(*size), top);
        }
        const Vec3 bottom = place.at + place.into * grip;
        if (placed && nutWasher) {
            placed = add("nutwasher" + number, "Washer " + screw, generators::MakeWasher(*size),
                         {bottom, place.into, side});
        }
        if (placed && !threaded) {
            const double below = nutWasher ? size->washerThickness : 0.0;
            placed = add("nut" + number, "Hex nut " + thread, nut,
                         {bottom + place.into * below, place.into, side});
        }
        if (!placed) {
            return Fail(placed.error);
        }
    }

    for (const auto& body : bodies) {
        if (!body.isHeld) {
            return Fail("No bolt goes through " + body.id);
        }
        if (body.holes.empty()) {
            continue;
        }
        kernel::TopologyHistory history;
        const auto drilled = KernelAdapter::MakeHoles(*body.body.shape, body.holes, &history);
        if (!drilled) {
            return Fail(drilled.error);
        }
        const auto made = ThreadHoles(drilled.value, body.tapped, size->pitch, 0.0, false, history);
        if (!made) {
            return Fail(made.error);
        }
        outcome.others.push_back({body.id, {}, made.value, std::move(history)});
    }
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
    const auto frame = FrameOf(f, context);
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
        auto outcome = Done(Stand(generators::MakeBearing(series, bore), FrameOf(f, context)));
        if (outcome) {
            outcome.value.bodyName = "Bearing " + generators::BearingName(series, bore);
        }
        return outcome;
    }
    case FeatureType::BoltedJoint: return BoltedJoint(f, context);
    case FeatureType::BeltDrive: return BeltDrive(f, context);
    case FeatureType::Cam: return Cam(f, context);
    case FeatureType::SplineCut: return SplineCut(f, context);
    case FeatureType::ORing: return SealRing(f, context);
    default: return Fail("Not a generated part");
    }
}

} // namespace spark3d::document
