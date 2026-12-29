#include "mating_bodies.hpp"

#include "feature_support.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/solid_features.hpp"

namespace spark3d::document {

using namespace support;
using kernel::BodyChange;

Outcome Apply(const FeatureNode& f, const FeatureContext& context, const kernel::Result<BodyChange>& target,
              const kernel::Result<BodyChange>* tool, const std::optional<Plane3>& parting) {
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

kernel::Result<Places> MeetingOf(const FeatureNode& f, const FeatureContext& context) {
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
    const double above = kernel::ReachAlong(*body.shape, places.plane.origin, up);
    const double below = kernel::ReachAlong(*body.shape, places.plane.origin, up * -1.0);
    const bool isAbove = (above >= below) != (GetInt(f, param::kFlipped, 0) != 0);
    places.toTarget = up * (isAbove ? 1.0 : -1.0);
    return Out::Success(std::move(places));
}

kernel::Result<Places> PlacesOf(const FeatureNode& f, const FeatureContext& context) {
    auto places = MeetingOf(f, context);
    if (!places) {
        return places;
    }
    for (const auto& mark : MarkedPlaces(*FindReference(f, context, FeatureType::Sketch)->sketch)) {
        places.value.points.push_back(InSpace(places.value.plane, mark));
    }
    return places.value.points.empty() ? kernel::Result<Places>::Failure("The sketch has no points or circles that say where to put them") : places;
}

} // namespace spark3d::document
