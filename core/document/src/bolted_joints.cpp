#include "bolted_joints.hpp"

#include "feature_support.hpp"
#include "generated_features.hpp"
#include "hole_walls.hpp"
#include "spark3d/document/generated_parts.hpp"
#include "spark3d/kernel/solid_features.hpp"
#include "thread_holes.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::document {

using namespace support;
using hole_walls::Span;
using hole_walls::SpansUnder;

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
        if (auto spans = SpansUnder(*body.body.shape, {place.at, place.into}, diameter); !spans.empty()) {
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

namespace {

/// Makes the bolts of a joint and their holes
class BoltedJointMaking {
public:
    BoltedJointMaking(const FeatureNode& f, const FeatureContext& context) : f_(f), context_(context) {}

    Outcome Run();

private:
    std::optional<Outcome> FindBodies();
    kernel::Result<Shape> Add(std::string id, std::string name, const kernel::Result<Shape>& part, const Plane3& at);
    kernel::Result<Shape> ScrewOf(double length);
    std::optional<Outcome> ChooseLength(double washer, const Span& last, double grip, double& length);
    void DrillLayers(const Span& last, const std::vector<Layer>& stack, const BoltPlace& place, double length, double washer);
    std::optional<Outcome> PlaceParts(std::size_t i, const BoltPlace& place, double washer, double length, double grip);
    std::optional<Outcome> DrillBodies();

    const FeatureNode& f_;
    const FeatureContext& context_;
    const BoltSize* size_ = nullptr;
    int kind_ = 0;
    BoltHead head_{};
    bool threaded_ = false;
    bool headWasher_ = false;
    bool nutWasher_ = false;
    bool modeled_ = false;
    std::vector<Clamped> bodies_;
    FeatureOutcome outcome_;
    std::array<const char*, 3> headNames_{};
    std::string thread_;
    std::string screw_;
    double leastStep_ = 0.0;
    std::map<double, kernel::Result<Shape>> screws_; // By length. Most are the same, and threads take long to cut.
    kernel::Result<Shape> nut_;
};

Outcome BoltedJointMaking::Run() {
    size_ = generators::FindBoltSize(Get(f_, param::kDiameter, 8.0));
    kind_ = GetInt(f_, param::kKind, 0);
    if (!size_) {
        return Fail("There is no standard bolt in this size");
    }
    if (kind_ < 0 || kind_ > static_cast<int>(BoltHead::Countersunk)) {
        return Fail("Unknown bolt head");
    }
    head_ = static_cast<BoltHead>(kind_);
    if (head_ == BoltHead::Countersunk && size_->sinkKey <= 0.0) {
        return Fail("There is no standard countersunk screw in this size");
    }
    threaded_ = GetInt(f_, param::kEnd, 0) == static_cast<int>(BoltEnd::ThreadedHole);
    headWasher_ = head_ != BoltHead::Countersunk && GetInt(f_, param::kHeadWasher, 1) != 0;
    nutWasher_ = !threaded_ && GetInt(f_, param::kNutWasher, 1) != 0;
    modeled_ = GetInt(f_, param::kModeled, 0) != 0;
    const auto places = BoltPlaces(f_, context_);
    if (!places) {
        return Fail(places.error);
    }

    if (auto early = FindBodies()) {
        return std::move(*early);
    }

    headNames_ = {"Hex bolt", "Socket head screw", "Countersunk screw"};
    thread_ = generators::BoltThreadName(*size_);
    screw_ = size_->inch ? thread_.substr(0, thread_.rfind('-')) : thread_; // "1/4", without its thread
    leastStep_ = size_->inch ? 25.4 / 16.0 : 1.0;
    nut_ = threaded_ ? kernel::Result<Shape>{} : generators::MakeNut(*size_, modeled_);
    for (std::size_t i = 0; i < places.value.size(); ++i) {
        const BoltPlace& place = places.value[i];
        // Around a hole that is there, the material begins behind its wall.
        const double around = place.hole > 0.0 ? 1.15 * std::max(place.hole, size_->clearance) : size_->clearance;
        const auto stack = LayersUnder(bodies_, place, around);
        if (stack.empty()) {
            return Fail("There is no material under one of the bolts");
        }
        if (threaded_ && stack.size() < 2 && bodies_.size() > 1) {
            return Fail("One of the bolts reaches only one of the bodies");
        }
        const double washer = headWasher_ ? size_->washerThickness : 0.0;
        const Span last = stack.back().span;
        double grip = 0.0;
        for (const auto& layer : stack) {
            grip = std::max(grip, layer.span.to);
        }
        double length = 0.0;
        if (auto early = ChooseLength(washer, last, grip, length)) {
            return std::move(*early);
        }

        DrillLayers(last, stack, place, length, washer);

        if (auto early = PlaceParts(i, place, washer, length, grip)) {
            return std::move(*early);
        }
    }

    if (auto early = DrillBodies()) {
        return std::move(*early);
    }
    return Outcome::Success(std::move(outcome_));
}

std::optional<Outcome> BoltedJointMaking::FindBodies() {
    std::vector<std::string> ids{f_.targetBodyId};
    ids.insert(ids.end(), f_.toolBodyIds.begin(), f_.toolBodyIds.end());
    for (const auto& id : ids) {
        if (std::any_of(bodies_.begin(), bodies_.end(), [&](const auto& b) { return b.id == id; })) {
            continue;
        }
        const BodyView body = context_.findBody(id);
        if (!body.shape) {
            return Fail(BodyMissing(id));
        }
        bodies_.push_back({id, body, {}, {}, false});
    }
    return std::nullopt;
}

kernel::Result<Shape> BoltedJointMaking::Add(std::string id, std::string name, const kernel::Result<Shape>& part, const Plane3& at) {
    const auto placed = part ? kernel::PlaceOnFrame(part.value, at) : part;
    if (placed) {
        outcome_.others.push_back({f_.outputBodyId + "." + id, std::move(name), placed.value, {}});
    }
    return placed;
}

kernel::Result<Shape> BoltedJointMaking::ScrewOf(double length) {
    const auto found = screws_.find(length);
    return found != screws_.end() ? found->second : screws_.emplace(length, generators::MakeBolt(*size_, head_, length, modeled_)).first->second;
}

std::optional<Outcome> BoltedJointMaking::ChooseLength(double washer, const Span& last, double grip, double& length) {
    const double wanted = Get(f_, param::kEngagement, 0.0);
    const double engaged = wanted > 0.0 ? wanted : 1.25 * size_->diameter;
    const double needed = threaded_ ? washer + last.from + engaged
                                    : washer + grip + (nutWasher_ ? size_->washerThickness : 0.0) +
                                          size_->nutHeight + 2.0 * size_->pitch;
    length = Get(f_, param::kLength, 0.0);
    if (length <= 0.0) {
        length = generators::StandardBoltLength(*size_, needed);
        if (threaded_ && wanted <= 0.0 && length - washer > last.to) {
            // A shorter one that still holds is better than one that sticks out.
            for (double shorter = needed - leastStep_; shorter >= washer + last.from + size_->diameter; shorter -= leastStep_) {
                if (const double other = generators::StandardBoltLength(*size_, shorter); other - washer <= last.to) {
                    length = other;
                    break;
                }
            }
        }
        if (length <= 0.0) {
            return Fail("The bodies are too thick for the longest standard bolt, " +
                        std::string(size_->inch ? "12 in" : "300 mm"));
        }
    } else if (threaded_ ? length - washer <= last.from : length < needed - 2.0 * size_->pitch - kTolerance) {
        return Fail("The bolt is too short. It must be at least " +
                    Number(threaded_ ? washer + last.from + size_->diameter : needed) + " mm long");
    }
    return std::nullopt;
}

void BoltedJointMaking::DrillLayers(const Span& last, const std::vector<Layer>& stack, const BoltPlace& place, double length, double washer) {
    const double thickness = last.to - last.from;
    for (const auto& [span, body, free] : stack) {
        const bool tapped = threaded_ && body == stack.back().body;
        kernel::HoleSpec hole;
        hole.axis = {place.at, place.into};
        hole.diameter = tapped ? generators::TapDrill(*size_) : size_->clearance;
        hole.throughAll = free <= 0.0;
        hole.depth = span.to + 0.5 * free; // Ends in the space before the next wall
        if (head_ == BoltHead::Countersunk && body == stack.front().body) {
            hole.type = kernel::HoleType::Countersink;
            // Wide enough for the straight edge of the head, which lies below the face.
            hole.csinkDiameter = 1.02 * size_->sinkDiameter + 2.0 * generators::SinkRim(*size_) *
                                                                  std::tan(0.5 * size_->sinkAngle / kDegrees);
            hole.csinkAngleDeg = size_->sinkAngle;
        }
        if (tapped) {
            const double depth = length - washer - last.from + 3.0 * size_->pitch;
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
                                     : kernel::PlaceOnFrame(generators::MakeBolt(*size_, head_, length).value,
                                                            {place.at + up * washer, up, AnyPerpendicular(up)});
            if (HasRoomFor(*body->body.shape, part, size_->diameter)) {
                continue; // Its own hole fits already.
            }
        }
        body->holes.push_back(hole);
        if (tapped && modeled_) {
            body->tapped.push_back(hole);
        }
    }
}

std::optional<Outcome> BoltedJointMaking::PlaceParts(std::size_t i, const BoltPlace& place, double washer, double length, double grip) {
    const std::string number = std::to_string(i + 1);
    const Vec3 up = place.into * -1.0;
    const Vec3 side = AnyPerpendicular(up);
    const Plane3 top{place.at, up, side};
    const Plane3 underHead{place.at + up * washer, up, side};
    const auto bolt = kernel::Result<Shape>(ScrewOf(length));
    const std::string name = std::string(headNames_[kind_]) + " " + thread_ + " x " + generators::BoltLengthText(*size_, length);
    kernel::Result<Shape> placed = bolt;
    if (i == 0) {
        placed = bolt ? kernel::PlaceOnFrame(bolt.value, underHead) : bolt;
        outcome_.shape = placed.value;
        outcome_.bodyName = name;
    } else {
        placed = Add("bolt" + number, name, bolt, underHead);
    }
    if (placed && headWasher_) {
        placed = Add("washer" + number, "Washer " + screw_, generators::MakeWasher(*size_), top);
    }
    const Vec3 bottom = place.at + place.into * grip;
    if (placed && nutWasher_) {
        placed = Add("nutwasher" + number, "Washer " + screw_, generators::MakeWasher(*size_),
                     {bottom, place.into, side});
    }
    if (placed && !threaded_) {
        const double below = nutWasher_ ? size_->washerThickness : 0.0;
        placed = Add("nut" + number, "Hex nut " + thread_, nut_,
                     {bottom + place.into * below, place.into, side});
    }
    if (!placed) {
        return Fail(placed.error);
    }
    return std::nullopt;
}

std::optional<Outcome> BoltedJointMaking::DrillBodies() {
    for (const auto& body : bodies_) {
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
        const auto made = ThreadHoles(drilled.value, body.tapped, size_->pitch, 0.0, false, history);
        if (!made) {
            return Fail(made.error);
        }
        outcome_.others.push_back({body.id, {}, made.value, std::move(history)});
    }
    return std::nullopt;
}

} // namespace

Outcome EvaluateBoltedJoint(const FeatureNode& f, const FeatureContext& context) {
    return BoltedJointMaking(f, context).Run();
}

} // namespace spark3d::document
