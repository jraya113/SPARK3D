#include "feature_evaluators.hpp"

#include "surface_operations.hpp"

#include "spark3d/kernel/shape_placement.hpp"

#include <vector>

namespace spark3d::document::evaluate {

/// Covers a whole face. Without one, the feature names the edges.
Outcome Patch(const FeatureNode& f, const FeatureContext& context) {
    if (f.targetFaceId.empty()) {
        return EvaluateSurface(f, context);
    }
    const auto target = FindTargetFace(context, f.targetBodyId, f.targetFaceId, false);
    if (!target.face) {
        return Fail(target.error);
    }
    const auto face = KernelAdapter::GetFaceSubShape(*target.body.shape, target.face->currentIndex);
    const auto loop = face ? kernel::OuterBoundary(face.value) : face;
    return loop ? Done(KernelAdapter::BoundaryPatch({loop.value})) : Fail(loop.error);
}

Outcome LoftSurface(const FeatureNode& f) {
    const double height = Get(f, param::kHeight, 30.0);
    if (height <= 0.0) {
        return Fail("The height must be positive");
    }
    Plane3 bottom;
    bottom.origin = f.origin;
    Plane3 top = bottom;
    top.origin.z += height;
    const auto first = KernelAdapter::MakeCircleFace(Get(f, param::kRadiusBottom, 20.0), bottom);
    const auto second = KernelAdapter::MakeCircleFace(Get(f, param::kRadiusTop, 12.0), top);
    if (!first || !second) {
        return Fail(!first ? first.error : second.error);
    }
    return Done(KernelAdapter::LoftedSurface({first.value, second.value}));
}

Outcome Extend(const FeatureNode& f, const FeatureContext& context) {
    const auto target = FindTargetFace(context, f.targetBodyId, f.targetFaceId, true);
    if (!target.face) {
        return Fail(target.error);
    }
    const auto face = KernelAdapter::GetFaceSubShape(*target.body.shape, target.face->currentIndex);
    if (!face) {
        return Fail(face.error);
    }
    return Done(KernelAdapter::ExtendSurface(face.value, Get(f, param::kDistance, 5.0)));
}

Outcome Stitch(const FeatureNode& f, const FeatureContext& context) {
    if (f.toolBodyIds.size() < 2) {
        return Fail("Stitch needs at least two surface bodies");
    }
    std::vector<Shape> faces;
    for (const auto& id : f.toolBodyIds) {
        const BodyView body = context.findBody(id);
        if (!body.shape) {
            return Fail(BodyMissing(id));
        }
        if (SolidCount(*body.shape) > 0) {
            return Fail("Stitch works on surfaces, and '" + id + "' is a solid");
        }
        for (const auto& face : *body.faces) {
            const auto shape = KernelAdapter::GetFaceSubShape(*body.shape, face.currentIndex);
            if (!shape) {
                return Fail(shape.error);
            }
            faces.push_back(shape.value);
        }
    }
    const auto stitched = KernelAdapter::StitchSurfaces(faces, 1.0e-3, true);
    if (!stitched) {
        return Fail(stitched.error);
    }
    if (kernel::CountConnectedParts(stitched.value) != 1) {
        return Fail("The surfaces do not meet along shared edges, so they cannot be stitched");
    }
    return Outcome::Success({stitched.value, f.toolBodyIds, false, {}, {}, {}, {}});
}

} // namespace spark3d::document::evaluate
