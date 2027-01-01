#include "bolted_joints.hpp"

#include "feature_support.hpp"
#include "generated_features.hpp"
#include "spark3d/document/generated_parts.hpp"
#include "spark3d/kernel/solid_features.hpp"
#include "thread_holes.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::document {

using namespace support;

namespace {

using generators::BoltHead;
using generators::BoltSize;

constexpr std::size_t kMostBolts = 200;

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

} // namespace

Outcome EvaluateBoltedJoint(const FeatureNode& f, const FeatureContext& context) {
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

} // namespace spark3d::document
