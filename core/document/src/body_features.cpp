#include "feature_evaluators.hpp"

#include "part_commands.hpp"
#include "surface_operations.hpp"

#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/kernel/solid_features.hpp"

#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::document::evaluate {

Outcome CombineBodies(const FeatureNode& f, const FeatureContext& context) {
    if (f.targetBodyId.empty() || f.toolBodyIds.empty()) {
        return Fail("Select a body and at least one other body to combine it with");
    }
    std::vector<Shape> tools;
    for (const auto& id : f.toolBodyIds) {
        const BodyView tool = context.findBody(id);
        if (!tool.shape) {
            return Fail(BodyMissing(id));
        }
        if (id == f.targetBodyId) {
            return Fail("A body cannot be combined with itself");
        }
        tools.push_back(*tool.shape);
    }
    auto outcome = Combine(f, context, kernel::UniteSolids(tools));
    if (outcome && GetInt(f, param::kKeepTools, 0) == 0) {
        outcome.value.removedBodyIds = f.toolBodyIds;
    }
    return outcome;
}

Outcome SplitBody(const FeatureNode& f, const FeatureContext& context) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    kernel::Result<Shape> front;
    if (const auto* sketch = f.toolFaceId.empty() ? SketchOf(f, context) : nullptr) {
        front = kernel::SideOfCurves(ProfileOf(*sketch->sketch), sketch->plane, *body.shape);
    } else {
        auto plane = ToolPlane(f, context, StandardPlane::XY);
        if (!plane) {
            return Fail(plane.error);
        }
        plane.value.origin = plane.value.origin + plane.value.normal * Get(f, param::kOffset, 0.0);
        front = kernel::SideOfPlane(plane.value, *body.shape);
    }
    if (!front) {
        return Fail(front.error);
    }
    const auto keep = static_cast<KeepSide>(GetInt(f, param::kKeep, 0));
    const auto kept = keep == KeepSide::Back ? kernel::BooleanOp::Cut : kernel::BooleanOp::Common;
    const auto other = keep == KeepSide::Back ? kernel::BooleanOp::Common : kernel::BooleanOp::Cut;
    kernel::TopologyHistory history;
    const auto target = KernelAdapter::Boolean(*body.shape, front.value, kept, &history);
    const auto rest = KernelAdapter::Boolean(*body.shape, front.value, other);
    if (!target || !rest || Volume(target.value) <= kTolerance || Volume(rest.value) <= kTolerance) {
        return Fail("The cut does not go through the body");
    }
    FeatureOutcome outcome;
    outcome.changedTarget = target.value;
    outcome.history = std::move(history);
    if (keep == KeepSide::Both) {
        outcome.shape = rest.value;
    } else {
        outcome.steps = {{kept, front.value}};
    }
    return Outcome::Success(std::move(outcome));
}

Outcome Draft(const FeatureNode& f, const FeatureContext& context) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    kernel::DraftSpec spec;
    const auto kind = static_cast<DraftKind>(GetInt(f, param::kKind, 0));
    if (kind == DraftKind::FromBase) {
        const auto bounds = KernelAdapter::ComputeBoundingBox(*body.shape);
        if (!bounds) {
            return Fail(bounds.error);
        }
        const Vec3 pull = AxisDirection(GetInt(f, param::kAxis, static_cast<int>(StandardAxis::Z)));
        spec.neutralPlane = {bounds.value.min, pull, AnyPerpendicular(pull)};
    } else {
        const auto plane = ToolPlane(f, context, StandardPlane::XY);
        if (!plane) {
            return Fail(plane.error);
        }
        spec.neutralPlane = plane.value;
        spec.neutralPlane.origin = plane.value.origin + plane.value.normal * Get(f, param::kOffset, 0.0);
        if (GetInt(f, param::kFlipped, 0) != 0) {
            spec.neutralPlane.normal = plane.value.normal * -1.0;
        }
    }
    spec.pullDirection = spec.neutralPlane.normal;
    spec.angleDegrees = Get(f, param::kAngleDeg, 3.0);
    if (kind == DraftKind::BothSides) {
        spec.angleBehindDegrees = Get(f, param::kAngle2Deg, spec.angleDegrees);
        if (spec.angleBehindDegrees == 0.0) {
            return Fail("The faces need an angle on both sides. Select one side only instead");
        }
    }
    std::vector<std::string> ids = f.targetFaceIds;
    if (!f.targetFaceId.empty()) {
        ids.push_back(f.targetFaceId);
    }
    if (ids.empty()) {
        return Fail("Select a face first");
    }
    for (const auto& id : ids) {
        const auto target = FindTargetFace(context, f.targetBodyId, id, false);
        if (!target.face) {
            return Fail(target.error);
        }
        if (target.face->info.surfaceType == kernel::FaceSurfaceType::Plane &&
            std::abs(Dot(spec.pullDirection, target.face->info.normal)) > 0.999) {
            return Fail("The face is at a right angle to the pull direction, so it cannot be drafted. "
                        "Select a side face or another direction");
        }
        spec.faceIndices.push_back(target.face->currentIndex);
    }

    kernel::TopologyHistory history;
    const auto drafted = KernelAdapter::ApplyDraft(*body.shape, spec, &history);
    if (drafted && std::abs(Volume(drafted.value) - Volume(*body.shape)) <= kTolerance) {
        const auto same = kernel::KernelAdapter::ComputeSurfaceArea(*body.shape);
        const auto now = kernel::KernelAdapter::ComputeSurfaceArea(drafted.value);
        if (!same || !now || std::abs(same.value - now.value) <= kTolerance) {
            return Fail("The draft does not change the body");
        }
    }
    return Done(drafted, std::move(history));
}

Outcome SplitFace(const FeatureNode& f, const FeatureContext& context) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    std::vector<int> faces;
    for (const auto& id : f.targetFaceIds) {
        const auto target = FindTargetFace(context, f.targetBodyId, id, false);
        if (!target.face) {
            return Fail(target.error);
        }
        faces.push_back(target.face->currentIndex);
    }
    if (faces.empty()) {
        return Fail("Select the faces to split");
    }
    kernel::Result<Shape> sheet;
    if (const auto* sketch = f.toolFaceId.empty() ? SketchOf(f, context) : nullptr) {
        sheet = kernel::SheetOfCurves(ProfileOf(*sketch->sketch), sketch->plane, *body.shape);
    } else {
        auto plane = ToolPlane(f, context, StandardPlane::XY);
        if (!plane) {
            return Fail(plane.error);
        }
        plane.value.origin = plane.value.origin + plane.value.normal * Get(f, param::kOffset, 0.0);
        sheet = kernel::SheetOfPlane(plane.value, *body.shape);
    }
    if (!sheet) {
        return Fail(sheet.error);
    }
    kernel::TopologyHistory history;
    const auto divided = KernelAdapter::SplitFaces(*body.shape, faces, sheet.value, &history);
    return Done(divided, std::move(history));
}

Outcome MoveWholeBody(const FeatureNode& f, const FeatureContext& context) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    auto axis = TurnAxis(f, context);
    if (!axis) {
        return Fail(axis.error);
    }
    if (f.toolFaceId.empty() && f.referenceFeatureId.empty()) {
        axis.value.origin = f.origin; // A standard axis gives the direction only.
        if (GetInt(f, param::kFreeAxis, 0) != 0) {
            axis.value.direction = f.direction;
        }
    }
    const auto turned = kernel::RotateShape(*body.shape, axis.value, Get(f, param::kAngleDeg, 0.0));
    if (!turned) {
        return Fail(turned.error);
    }
    auto outcome = Done(kernel::TranslateShape(
        turned.value, {Get(f, param::kDx, 0.0), Get(f, param::kDy, 0.0), Get(f, param::kDz, 0.0)}));
    outcome.value.onlyMoved = true;
    return outcome;
}

Outcome ScaleBody(const FeatureNode& f, const FeatureContext& context) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    auto outcome = Done(kernel::ScaleShape(*body.shape, f.origin, Get(f, param::kFactor, 1.0)));
    outcome.value.onlyMoved = true;
    return outcome;
}

} // namespace spark3d::document::evaluate
