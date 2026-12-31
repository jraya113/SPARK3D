#include "feature_evaluators.hpp"

#include "spark3d/document/component.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <utility>

namespace spark3d::document::evaluate {

Outcome Imported(const FeatureNode& f) {
    if (!f.importedBrep) {
        return Fail("The imported body has no geometry");
    }
    return Done(KernelAdapter::DeserializeBrep(*f.importedBrep));
}

Outcome MakeForm(const FeatureNode& f) {
    if (!f.cage) {
        return Fail("The form has no points");
    }
    auto form = freeform::ShapeOf(*f.cage);
    if (!form) {
        return Fail(form.error);
    }
    return Done(kernel::Result<kernel::Shape>::Success(std::move(form.value.shape)));
}

Outcome Place(const FeatureNode& f, const FeatureContext& context) {
    for (const auto& id : f.toolBodyIds) {
        if (!context.findBody(id).shape) {
            return Fail(BodyMissing(id));
        }
    }
    if (!f.component) {
        return Fail("The component has no part file");
    }
    if (f.component->isEmpty) {
        return Outcome::Success({}); // It was made here and has no bodies yet.
    }
    if (f.component->shape.IsNull()) {
        return Fail(f.component->error);
    }
    auto placed = Done(context.placed ? kernel::Result<kernel::Shape>::Success(context.placed) : kernel::PlaceCopy(f.component->shape, f.plane));
    if (placed) {
        placed.value.faceIds = &f.component->faceIds;
        placed.value.edgeIds = &f.component->edgeIds;
        placed.value.removedBodyIds = f.toolBodyIds;
    }
    return placed;
}

Outcome Derive(const FeatureNode& f) {
    const auto body = FindSource(f, &ComponentPart::bodies, "body");
    if (!body) {
        return Fail(body.error);
    }
    FeatureOutcome outcome;
    outcome.shape = body.value->shape;
    outcome.faceIds = &body.value->faceIds;
    outcome.edgeIds = &body.value->edgeIds;
    return Outcome::Success(std::move(outcome));
}

Outcome CheckDerivedParameters(const FeatureNode& f) {
    if (!f.component || !IsUsable(*f.component)) {
        return Fail(f.component ? f.component->error : "It is not known which file this comes from");
    }
    for (const auto& [name, source] : f.derivedParameters) {
        if (!f.component->parameters.contains(source)) {
            return Fail(f.component->name + " no longer has the parameter " + source + ". " + name + " keeps its last value");
        }
    }
    return Outcome::Success({});
}

} // namespace spark3d::document::evaluate
