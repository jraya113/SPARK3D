#include "sheet_metal_support.hpp"

#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/sheet_metal_body.hpp"
#include "spark3d/document/sketch_data.hpp"
#include "spark3d/kernel/sketch_profile.hpp"
#include "spark3d/sheetmetal/sheetmetal_engine.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

namespace spark3d::document::sheet {

namespace {

Outcome Made(const kernel::Result<Shape>& shape) {
    if (!shape) {
        return Fail(shape.error);
    }
    FeatureOutcome outcome;
    outcome.shape = shape.value;
    return Outcome::Success(std::move(outcome));
}

/// A flat face of the target body, for a feature that changes nothing but the flat pattern.
kernel::Result<kernel::Plane3> FlatFaceOf(const FeatureNode& f, const FeatureContext& context) {
    using Out = kernel::Result<kernel::Plane3>;
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Out::Failure(BodyMissing(f));
    }
    const auto face = std::find_if(body.faces->begin(), body.faces->end(), [&](const FaceRef& ref) { return ref.id == f.targetFaceId; });
    if (face == body.faces->end()) {
        return Out::Failure(FaceMissing(f.targetFaceId));
    }
    if (face->info.surfaceType != kernel::FaceSurfaceType::Plane) {
        return Out::Failure("Select a flat face of the sheet");
    }
    return Out::Success(PlaneOfFace(face->info));
}

} // namespace

Outcome Roll(const FeatureNode& f, const FeatureContext& context) {
    const auto* sketch = SketchOf(f, context);
    if (!sketch) {
        return Fail(kNoSketch);
    }
    const auto axis = SketchAxis(f, *sketch);
    if (!axis) {
        return Fail(axis.error);
    }
    const int side = GetInt(f, param::kSide, 0);
    if (side < 0 || side > static_cast<int>(sheetmetal::SheetSide::Middle)) {
        return Fail("Unknown side for the sheet");
    }
    sheetmetal::RollFlangeSpec spec;
    spec.thicknessMm = Get(f, param::kThickness, 2.0);
    spec.radiusMm = Get(f, param::kBendRadius, spec.thicknessMm);
    spec.side = static_cast<sheetmetal::SheetSide>(side);
    spec.axis = axis.value;
    spec.angleDeg = Get(f, param::kAngleDeg, 180.0);
    return Made(SheetMetalEngine::MakeContourRoll(ProfileOf(*sketch->sketch), sketch->plane, spec));
}

Outcome Loft(const FeatureNode& f, const FeatureContext& context) {
    if (f.referenceFeatureIds.size() != 2 || f.referenceFeatureIds[0] == f.referenceFeatureIds[1]) {
        return Fail("Select two different sketches, one for each end");
    }
    const FeatureNode* ends[2]{};
    for (std::size_t i = 0; i < 2; ++i) {
        FeatureNode one = f;
        one.referenceFeatureId = f.referenceFeatureIds[i];
        ends[i] = SketchOf(one, context);
        if (!ends[i]) {
            return Fail(kNoSketch);
        }
    }
    sheetmetal::LoftFlangeSpec spec;
    spec.thicknessMm = Get(f, param::kThickness, 2.0);
    spec.radiusMm = Get(f, param::kBendRadius, spec.thicknessMm);
    spec.facets = GetInt(f, param::kCount, 6);
    spec.gapMm = Get(f, param::kGap, 0.5);
    spec.outwards = GetInt(f, param::kFlipped, 0) != 0;
    return Made(SheetMetalEngine::MakeLoftedFlange(ProfileOf(*ends[0]->sketch), ends[0]->plane,
                                                   ProfileOf(*ends[1]->sketch), ends[1]->plane, spec));
}

Outcome Punch(const FeatureNode& f, const FeatureContext& context) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f));
    }
    const auto* sketch = SketchOf(f, context);
    if (!sketch) {
        return Fail(kNoSketch);
    }
    const int kind = GetInt(f, param::kKind, 0);
    if (kind < 0 || kind > static_cast<int>(sheetmetal::PunchKind::Outline)) {
        return Fail("Unknown kind of punch");
    }
    sheetmetal::PunchSpec spec;
    spec.face = IndexOf(*body.faces, f.targetFaceId);
    if (spec.face < 0) {
        return Fail(FaceMissing(f.targetFaceId));
    }
    for (const auto& point : LoosePointsOf(*sketch->sketch)) {
        spec.places.push_back(InSpace(sketch->plane, point));
    }
    spec.xDir = sketch->plane.xDir;
    spec.kind = static_cast<sheetmetal::PunchKind>(kind);
    spec.lengthMm = Get(f, param::kLength, 10.0);
    spec.widthMm = Get(f, param::kWidth, 5.0);
    spec.heightMm = Get(f, param::kHeight, 2.0);
    spec.down = GetInt(f, param::kFlipped, 0) != 0;
    spec.angleDeg = Get(f, param::kAngleDeg, 0.0);
    if (spec.kind == sheetmetal::PunchKind::Outline) {
        spec.outline = f.sketch ? PunchOutline(*f.sketch) : std::vector<kernel::ProfileCurve>{};
        if (spec.outline.empty()) {
            return Fail("Select the shape of the punch");
        }
    }
    const auto punch = SheetMetalEngine::Punch(*body.shape, spec);
    if (!punch) {
        return Fail(punch.error);
    }
    std::vector<ToolStep> steps{{BooleanOp::Cut, punch.value.removed}};
    if (!punch.value.added.IsNull()) {
        steps.push_back({BooleanOp::Fuse, punch.value.added});
    }
    return ApplySteps(*body.shape, std::move(steps));
}

Outcome Side(const FeatureNode& f, const FeatureContext& context) {
    const auto face = FlatFaceOf(f, context);
    if (!face) {
        return Fail(face.error);
    }
    FeatureOutcome outcome;
    outcome.plane = face.value;
    return Outcome::Success(std::move(outcome));
}

Outcome Mark(const FeatureNode& f, const FeatureContext& context) {
    const auto face = FlatFaceOf(f, context);
    if (!face) {
        return Fail(face.error);
    }
    const auto* sketch = SketchOf(f, context);
    if (!sketch) {
        return Fail(kNoSketch);
    }
    const auto lines = LinesOf(*sketch);
    if (lines.empty()) {
        return Fail("The sketch has no straight lines");
    }
    const auto& [origin, normal, x] = face.value;
    for (const auto& [a, b] : lines) {
        for (const auto& p : {a, b}) {
            const double off = (p.x - origin.x) * normal.x + (p.y - origin.y) * normal.y + (p.z - origin.z) * normal.z;
            if (std::abs(off) > 1.0e-3) {
                return Fail("The sketch must lie on the face");
            }
        }
    }
    FeatureOutcome outcome;
    outcome.plane = face.value;
    return Outcome::Success(std::move(outcome));
}

Outcome Unfold(const FeatureNode& f, const FeatureContext& context) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f));
    }
    const auto rule = RuleFor(f, context, *body.shape);
    if (!rule) {
        return Fail(rule.error);
    }
    sheetmetal::UnfoldOptions options;
    options.kFactor = rule.value.kFactor;
    options.stationaryFace = IndexOf(*body.faces, f.targetFaceId);
    if (options.stationaryFace < 0) {
        return Fail(FaceMissing(f.targetFaceId));
    }
    std::vector<int> bends;
    for (const auto& id : f.targetFaceIds) {
        bends.push_back(IndexOf(*body.faces, id));
        if (bends.back() < 0) {
            return Fail(FaceMissing(id));
        }
    }
    const auto flat = SheetMetalEngine::Unfold(*body.shape, options, bends, body.openBends);
    if (!flat) {
        return Fail(flat.error);
    }
    auto outcome = Edited(kernel::Result<sheetmetal::SheetEdit>::Success(flat.value.sheet));
    outcome.value.openBends = flat.value.bends;
    return outcome;
}

Outcome Refold(const FeatureNode& f, const FeatureContext& context) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f));
    }
    auto outcome = Edited(SheetMetalEngine::Refold(*body.shape, body.openBends));
    if (outcome) {
        outcome.value.openBends = sheetmetal::OpenBendsPtr{};
    }
    return outcome;
}

} // namespace spark3d::document::sheet
