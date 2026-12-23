#include "molded_features.hpp"

#include "feature_support.hpp"
#include "part_commands.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/sketch_data.hpp"
#include "spark3d/kernel/solid_features.hpp"
#include "spark3d/kernel/solid_options.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace spark3d::document {

namespace {

using namespace support;
using kernel::MoldedRole;

Outcome Made(kernel::MoldedPart part) {
    const auto shape = kernel::MakeMoldedPart(part);
    if (!shape) {
        return Fail(shape.error);
    }
    auto outcome = Done(shape);
    if (outcome) {
        outcome.value.molded = std::make_shared<MoldedState>(MoldedState{std::move(part), outcome.value.shape});
    }
    return outcome;
}

Outcome StartPart(const FeatureNode& f, const FeatureContext& context) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    if (body.molded) {
        return Fail("This body is a molded part already. Change its first step in the browser");
    }
    if (f.targetFaceIds.empty()) {
        return Fail("Select the flat sides that stay open");
    }
    kernel::MoldedPart part;
    part.shape = *body.shape;
    part.wall = Get(f, param::kThickness, 2.0);
    for (const auto& id : f.targetFaceIds) {
        const auto face = FindTargetFace(context, f.targetBodyId, id, true);
        if (!face.face) {
            return Fail(face.error);
        }
        part.openings.push_back(PlaneOfFace(face.face->info));
    }
    return Made(std::move(part));
}

/// The solid of an element, from the profile or the lines of a sketch.
kernel::Result<Shape> FromSketch(const FeatureNode& f, const FeatureContext& context, MoldedRole role, const kernel::MoldedPart& part) {
    using Out = kernel::Result<Shape>;
    const auto* sketch = FindReference(f, context, FeatureType::Sketch);
    if (!sketch) {
        return Out::Failure(SketchMissing(f.referenceFeatureId));
    }
    const double thickness = Get(f, param::kThickness, 1.0);
    if (role == MoldedRole::Rib && thickness <= 0.0) {
        return Out::Failure("A rib needs a thickness");
    }
    auto faces = Out::Failure({});
    if (role != MoldedRole::Rib) {
        faces = ProfileFaces(*sketch->sketch, sketch->plane, f.areas);
    } else {
        // Lines in one chain get clean corners. Others may cross each other.
        faces = kernel::WallAlongLine(ProfileOf(*sketch->sketch), sketch->plane, thickness, kernel::WallSide::Middle);
        faces = faces ? faces : BandsOf(*sketch, thickness);
    }
    if (!faces) {
        return faces;
    }
    // A shape grows away from its sketch. Everything else goes into the part, where more of it lies.
    Vec3 way = sketch->plane.normal;
    const double ahead = kernel::ReachAlong(part.shape, sketch->plane.origin, way);
    const double behind = kernel::ReachAlong(part.shape, sketch->plane.origin, way * -1.0);
    if ((role != MoldedRole::Shape && behind > ahead) != (GetInt(f, param::kFlipped, 0) != 0)) {
        way = way * -1.0;
    }
    double distance = Get(f, param::kDistance, 10.0);
    if (GetInt(f, param::kExtent, 0) == static_cast<int>(MoldedExtent::Through)) {
        distance = kernel::ReachAlong(part.shape, sketch->plane.origin, way);
        for (const auto& other : part.elements) {
            distance = other.role == MoldedRole::Shape ? std::max(distance, kernel::ReachAlong(other.solid, sketch->plane.origin, way)) : distance;
        }
        distance += 1.0;
        if (distance <= 1.0) {
            return Out::Failure("The part does not lie on this side of the sketch. Try the other direction");
        }
    }
    if (distance <= 0.0) {
        return Out::Failure("The distance must be positive");
    }
    // The mold opens at the open side, so a rib gets wider towards the floor and a pocket narrower.
    const double draft = Get(f, param::kTaperDeg, 0.0);
    return kernel::ExtrudeTapered(faces.value, way * distance, role == MoldedRole::Rib ? -draft : draft);
}

Outcome AddElement(const FeatureNode& f, const FeatureContext& context) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    if (!body.molded) {
        return Fail("This body is not a molded part. Use Molded Part on it first");
    }
    if (body.molded->made.Impl() != body.shape->Impl()) {
        return Fail("Another feature changed the molded part before this one. Drag this one in front of it in the browser");
    }
    const int kind = GetInt(f, param::kKind, 0);
    if (kind < 0 || kind > static_cast<int>(MoldedRole::Cutout)) {
        return Fail("Unknown kind of element");
    }
    const auto role = static_cast<MoldedRole>(kind);
    auto part = body.molded->part;
    if (f.toolBodyId.empty()) {
        const auto solid = FromSketch(f, context, role, part);
        if (!solid) {
            return Fail(solid.error);
        }
        part.elements.push_back({role, solid.value});
        return Made(std::move(part));
    }
    if (f.toolBodyId == f.targetBodyId) {
        return Fail("Select two different bodies");
    }
    const BodyView tool = context.findBody(f.toolBodyId);
    if (!tool.shape) {
        return Fail(BodyMissing(f.toolBodyId));
    }
    part.elements.push_back({role, *tool.shape});
    auto outcome = Made(std::move(part));
    if (outcome && GetInt(f, param::kKeepTools, 0) == 0) {
        outcome.value.removedBodyIds.push_back(f.toolBodyId);
    }
    return outcome;
}

} // namespace

kernel::Result<FeatureOutcome> EvaluateMolded(const FeatureNode& f, const FeatureContext& context) {
    return f.type == FeatureType::MoldedPart ? StartPart(f, context) : AddElement(f, context);
}

MoldedPlace PlaceOfElement(const std::vector<FeatureNode>& features, const FeatureNode& element) {
    MoldedPlace place;
    const auto end = static_cast<std::size_t>(
        std::find_if(features.begin(), features.end(), [](const auto& f) { return f.rolledBack; }) - features.begin());
    place.index = end;
    const auto isElement = [&](const FeatureNode& f) {
        return (f.type == FeatureType::MoldedPart || f.type == FeatureType::MoldedElement) && f.targetBodyId == element.targetBodyId;
    };
    std::size_t last = end;
    for (std::size_t i = 0; i < end; ++i) {
        last = isElement(features[i]) ? i : last;
    }
    if (last == end) {
        return place; // The evaluation tells what is missing.
    }
    const auto changes = [&](const FeatureNode& f) {
        const auto effect = BodyEffectOf(f.type);
        return !f.suppressed && effect != BodyEffect::None &&
               ((f.targetBodyId == element.targetBodyId && (effect == BodyEffect::Changes || f.outputBodyId.empty())) ||
                f.toolBodyId == element.targetBodyId ||
                std::find(f.toolBodyIds.begin(), f.toolBodyIds.end(), element.targetBodyId) != f.toolBodyIds.end());
    };
    std::size_t first = last + 1;
    while (first < end && !changes(features[first])) {
        ++first;
    }
    if (first == end) {
        return place;
    }
    place.index = first;
    const auto isLater = [&](const std::string& id) {
        return !id.empty() && std::any_of(features.begin() + static_cast<std::ptrdiff_t>(first), features.begin() + static_cast<std::ptrdiff_t>(end),
                                          [&](const auto& f) { return f.id == id || f.outputBodyId == id; });
    };
    const std::string finisher = features[first].name;
    if (isLater(element.toolBodyId)) {
        place.error = "The body of this element was made after " + finisher + ". Drag it in front of that in the browser";
        return place;
    }
    for (std::size_t i = first; i < end; ++i) {
        const auto& f = features[i];
        if (f.id != element.referenceFeatureId) {
            continue;
        }
        if (isLater(f.referenceFeatureId) || isLater(f.targetBodyId) || isLater(f.toolBodyId)) {
            place.error = "The sketch of this element stands on something made after " + finisher + ". Drag both in front of that in the browser";
            return place;
        }
        place.sketches.push_back(i);
    }
    return place;
}

} // namespace spark3d::document
