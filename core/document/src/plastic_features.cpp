#include "plastic_features.hpp"

#include "feature_support.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/sketch_data.hpp"
#include "spark3d/kernel/plastic_features.hpp"
#include "spark3d/kernel/solid_features.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

namespace spark3d::document {

namespace {

using namespace support;
using kernel::BodyChange;

/// Changes the target body, and with it the tool body when there is one.
Outcome Apply(const FeatureNode& f, const FeatureContext& context, const kernel::Result<BodyChange>& target,
              const kernel::Result<BodyChange>* tool = nullptr,
              const std::optional<Plane3>& parting = std::nullopt) {
    if (!target) {
        return Fail(target.error);
    }
    const auto within = [&](BodyChange change) {
        change.parting = parting;
        return change;
    };
    kernel::TopologyHistory history;
    const auto changed = kernel::ApplyChange(*context.findBody(f.targetBodyId).shape, within(target.value), &history);
    auto outcome = Done(changed, std::move(history));
    if (!outcome || !tool) {
        return outcome;
    }
    if (!*tool) {
        return Fail("The other body: " + tool->error);
    }
    kernel::TopologyHistory otherHistory;
    const auto other = kernel::ApplyChange(*context.findBody(f.toolBodyId).shape, within(tool->value), &otherHistory);
    if (!other) {
        return Fail("The other body: " + other.error);
    }
    outcome.value.others.push_back({f.toolBodyId, {}, other.value, std::move(otherHistory)});
    return outcome;
}

/// The points of the sketch, and which way the target body lies from its plane.
struct Places {
    std::vector<Vec3> points;
    Plane3 plane;
    Vec3 toTarget;
};
kernel::Result<Places> PlacesOf(const FeatureNode& f, const FeatureContext& context) {
    using Out = kernel::Result<Places>;
    const auto* sketch = FindReference(f, context, FeatureType::Sketch);
    if (!sketch) {
        return Out::Failure(SketchMissing(f.referenceFeatureId));
    }
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Out::Failure(BodyMissing(f.targetBodyId));
    }
    if (!f.toolBodyId.empty()) {
        if (f.toolBodyId == f.targetBodyId) {
            return Out::Failure("Select two different bodies");
        }
        if (!context.findBody(f.toolBodyId).shape) {
            return Out::Failure(BodyMissing(f.toolBodyId));
        }
    }
    Places places;
    places.plane = sketch->plane;
    const Vec3 up = sketch->plane.normal;
    const Vec3 lift = up * Get(f, param::kOffset, 0.0);
    places.plane.origin = places.plane.origin + lift;
    for (const auto& mark : MarkedPlaces(*sketch->sketch)) {
        places.points.push_back(InSpace(places.plane, mark));
    }
    if (places.points.empty()) {
        return Out::Failure("The sketch has no points or circles that say where to put them");
    }
    const double above = kernel::ReachAlong(*body.shape, places.plane.origin, up);
    const double below = kernel::ReachAlong(*body.shape, places.plane.origin, up * -1.0);
    const bool isAbove = (above >= below) != (GetInt(f, param::kFlipped, 0) != 0);
    places.toTarget = up * (isAbove ? 1.0 : -1.0);
    return Out::Success(std::move(places));
}

Outcome Boss(const FeatureNode& f, const FeatureContext& context) {
    const auto places = PlacesOf(f, context);
    if (!places) {
        return Fail(places.error);
    }
    kernel::BossSpec head;
    head.draftDegrees = Get(f, param::kTaperDeg, 0.5);
    head.fillet = Get(f, param::kFillet, 0.0);
    head.ribs.count = GetInt(f, param::kCount, 0);
    head.ribs.thickness = Get(f, param::kThickness, 1.0);
    head.ribs.length = Get(f, param::kLength, 3.0);
    head.ribs.start = Get(f, param::kStartOffset, 3.0);
    head.ribs.turnDegrees = Get(f, param::kAngleDeg, 0.0);
    const double collar = Get(f, param::kCollar, 0.0);
    const double clearance = Get(f, param::kClearance, 0.1);
    if (collar < 0.0 || clearance < 0.0 || head.fillet < 0.0) {
        return Fail("The sizes of a boss cannot be negative");
    }
    kernel::BossSpec thread = head;

    head.diameter = Get(f, param::kDiameter, 8.0);
    head.hole = Get(f, param::kBore, 3.4);
    const int seat = GetInt(f, param::kSeat, static_cast<int>(kernel::ScrewSeat::Flat));
    if (seat < 0 || seat > static_cast<int>(kernel::ScrewSeat::Countersunk)) {
        return Fail("Unknown screw head");
    }
    head.seat = static_cast<kernel::ScrewSeat>(seat);
    head.seatDiameter = Get(f, param::kHeadDiameter, 6.0);
    head.seatDistance = Get(f, param::kHeadDepth, 3.0);

    thread.diameter = Get(f, param::kDiameterEnd, 8.0);
    thread.hole = Get(f, param::kBore2, 2.4);
    thread.holeDepth = Get(f, param::kDepth, 10.0);

    const bool isPair = !f.toolBodyId.empty();
    if (collar > 0.0 && isPair) {
        // Halfway between the holes and the outside of the thinner boss.
        const double middle = 0.5 * (std::max(head.hole, thread.hole) + std::min(head.diameter, thread.diameter));
        thread.collar = collar;
        thread.collarDiameter = middle;
        head.collar = -collar - clearance;
        head.collarDiameter = middle + 2.0 * clearance;
    }
    for (const auto& point : places.value.points) {
        head.axes.push_back({point, places.value.toTarget});
        thread.axes.push_back({point, isPair ? places.value.toTarget * -1.0 : places.value.toTarget});
    }
    const Shape& target = *context.findBody(f.targetBodyId).shape;
    if (!isPair) {
        const bool isThread = GetInt(f, param::kKind, 0) == static_cast<int>(BossKind::Thread);
        return Apply(f, context, kernel::MakeBosses(target, isThread ? thread : head));
    }
    const auto other = kernel::MakeBosses(*context.findBody(f.toolBodyId).shape, thread);
    return Apply(f, context, kernel::MakeBosses(target, head), &other, places.value.plane);
}

/// Which way a hook at `point` faces: away from the middle of the body, along the closest side.
Vec3 Outwards(const Vec3& point, const kernel::BoundingBox& box, const Plane3& plane) {
    const Vec3 across = Cross(plane.normal, plane.xDir);
    const Vec3 from = point - (box.min + box.max) * 0.5;
    const Vec3 size = box.max - box.min;
    const auto share = [&](const Vec3& axis) {
        const double half = 0.5 * (std::abs(size.x * axis.x) + std::abs(size.y * axis.y) + std::abs(size.z * axis.z));
        return half > kTolerance ? Dot(from, axis) / half : 0.0;
    };
    const double u = share(plane.xDir);
    const double v = share(across);
    return std::abs(u) >= std::abs(v) ? plane.xDir * (u < 0.0 ? -1.0 : 1.0) : across * (v < 0.0 ? -1.0 : 1.0);
}

Outcome SnapFit(const FeatureNode& f, const FeatureContext& context) {
    const auto places = PlacesOf(f, context);
    if (!places) {
        return Fail(places.error);
    }
    const Shape& target = *context.findBody(f.targetBodyId).shape;
    const auto box = KernelAdapter::ComputeBoundingBox(target);
    if (!box) {
        return Fail(box.error);
    }
    kernel::SnapSpec spec;
    spec.width = Get(f, param::kWidth, 6.0);
    spec.thickness = Get(f, param::kThickness, 1.5);
    spec.reach = Get(f, param::kReach, 6.0);
    spec.catchDepth = Get(f, param::kDepth, 1.0);
    spec.landing = Get(f, param::kLanding, 0.5);
    spec.entryDegrees = Get(f, param::kEntryDeg, 30.0);
    spec.retentionDegrees = Get(f, param::kHoldDeg, 90.0);
    spec.clearance = Get(f, param::kClearance, 0.2);
    spec.fillet = Get(f, param::kFillet, 0.5);
    const double turn = Get(f, param::kAngleDeg, 0.0) * std::numbers::pi / 180.0;
    const bool same = GetInt(f, param::kParallel, 0) != 0;
    const Plane3& plane = places.value.plane;
    for (const auto& point : places.value.points) {
        const Vec3 base = same ? plane.xDir : Outwards(point, box.value, plane);
        const Vec3 side = base * std::cos(turn) + Cross(plane.normal, base) * std::sin(turn);
        spec.places.push_back({point, places.value.toTarget * -1.0, side});
    }
    const bool isLoop = GetInt(f, param::kKind, 0) == static_cast<int>(SnapKind::Loop);
    const auto arm = isLoop ? kernel::MakeSnapLoops(target, spec) : kernel::MakeSnapHooks(target, spec);
    if (f.toolBodyId.empty()) {
        return Apply(f, context, arm);
    }
    const auto other = isLoop ? kernel::MakeSnapWedges(*context.findBody(f.toolBodyId).shape, spec) : kernel::MakeSnapGrooves(spec);
    return Apply(f, context, arm, &other, plane);
}

Outcome Lip(const FeatureNode& f, const FeatureContext& context) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    kernel::LipSpec spec;
    for (const auto& id : f.targetEdgeIds) {
        const auto edge = std::find_if(body.edges->begin(), body.edges->end(), [&](const auto& e) { return e.id == id; });
        if (edge == body.edges->end()) {
            return Fail("Edge not found: '" + id + "'");
        }
        spec.edges.push_back(edge->currentIndex);
    }
    if (!f.targetFaceId.empty()) {
        const auto rim = FindTargetFace(context, f.targetBodyId, f.targetFaceId, true);
        if (!rim.face) {
            return Fail(rim.error);
        }
        spec.rim = rim.face->currentIndex;
    }
    spec.outside = GetInt(f, param::kOutside, 0) != 0;
    spec.width = Get(f, param::kWidth, 1.0);
    spec.height = Get(f, param::kHeight, 1.0);
    spec.draftDegrees = Get(f, param::kTaperDeg, 0.0);
    spec.clearance = Get(f, param::kClearance, 0.1);
    const auto shapes = kernel::MakeLip(*body.shape, spec);
    if (!shapes) {
        return Fail(shapes.error);
    }
    const auto as = [](const Shape& add, const Shape& cut) { return kernel::Result<BodyChange>::Success({add, cut, 0.0}); };
    if (GetInt(f, param::kKind, 0) == static_cast<int>(LipKind::Groove)) {
        return Apply(f, context, as({}, shapes.value.ownGroove));
    }
    const auto lip = as(shapes.value.lip, {});
    if (f.toolBodyId.empty()) {
        return Apply(f, context, lip);
    }
    if (f.toolBodyId == f.targetBodyId) {
        return Fail("Select two different bodies");
    }
    if (!context.findBody(f.toolBodyId).shape) {
        return Fail(BodyMissing(f.toolBodyId));
    }
    const auto groove = as({}, shapes.value.groove);
    return Apply(f, context, lip, &groove);
}

Outcome Rest(const FeatureNode& f, const FeatureContext& context) {
    const auto* sketch = FindReference(f, context, FeatureType::Sketch);
    if (!sketch) {
        return Fail(SketchMissing(f.referenceFeatureId));
    }
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    Plane3 plane = sketch->plane;
    plane.origin = plane.origin + plane.normal * Get(f, param::kOffset, 0.0);
    const auto faces = ProfileFaces(*sketch->sketch, plane, f.areas);
    if (!faces) {
        return Fail(faces.error);
    }
    kernel::RestSpec spec;
    spec.faces = faces.value;
    spec.direction = plane.normal * (GetInt(f, param::kFlipped, 0) != 0 ? 1.0 : -1.0);
    spec.thickness = Get(f, param::kThickness, 2.0);
    spec.draftDegrees = Get(f, param::kTaperDeg, 0.0);
    spec.hollow = GetInt(f, param::kHollow, 1) != 0;
    spec.clearAbove = GetInt(f, param::kClearAbove, 1) != 0;
    return Apply(f, context, kernel::MakeRest(*body.shape, spec));
}

} // namespace

kernel::Result<FeatureOutcome> EvaluatePlastic(const FeatureNode& f, const FeatureContext& context) {
    switch (f.type) {
    case FeatureType::Boss: return Boss(f, context);
    case FeatureType::SnapFit: return SnapFit(f, context);
    case FeatureType::Lip: return Lip(f, context);
    case FeatureType::Rest: return Rest(f, context);
    default: return Fail("This is not a feature of a plastic part");
    }
}

} // namespace spark3d::document
