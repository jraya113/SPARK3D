#include "sheet_metal_support.hpp"

#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/sketch_data.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/sketch_profile.hpp"
#include "spark3d/sheetmetal/sheetmetal_engine.hpp"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace spark3d::document::sheet {

Outcome Fold(const FeatureNode& f, const FeatureContext& context) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f));
    }
    const auto* sketch = SketchOf(f, context);
    if (!sketch) {
        return Fail(kNoSketch);
    }
    const auto lines = ProfileOf(*sketch->sketch);
    if (lines.size() != 1 || lines.front().kind != kernel::SketchCurveKind::Line) {
        return Fail("The sketch must have exactly one line, where the sheet is folded");
    }
    const auto rule = RuleFor(f, context, *body.shape);
    if (!rule) {
        return Fail(rule.error);
    }
    sheetmetal::LineFoldSpec spec;
    spec.face = IndexOf(*body.faces, f.targetFaceId);
    if (spec.face < 0) {
        return Fail(FaceMissing(f.targetFaceId));
    }
    const int position = GetInt(f, param::kPosition, 0);
    if (position < 0 || position > static_cast<int>(sheetmetal::FoldLine::End)) {
        return Fail("Unknown place for the bend");
    }
    spec.start = InSpace(sketch->plane, lines.front().points[0]);
    spec.end = InSpace(sketch->plane, lines.front().points[1]);
    spec.angleDeg = Get(f, param::kAngleDeg, 90.0);
    spec.radiusMm = Get(f, param::kBendRadius, rule.value.bendRadiusMm);
    spec.kFactor = rule.value.kFactor;
    spec.line = static_cast<sheetmetal::FoldLine>(position);
    spec.down = GetInt(f, param::kFlipped, 0) != 0;
    spec.otherSide = GetInt(f, param::kOtherSide, 0) != 0;
    return Edited(SheetMetalEngine::FoldAtLine(*body.shape, spec));
}

Outcome Rip(const FeatureNode& f, const FeatureContext& context) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f));
    }
    const auto* sketch = SketchOf(f, context);
    if (!sketch) {
        return Fail(kNoSketch);
    }
    sheetmetal::RipSpec spec;
    spec.face = IndexOf(*body.faces, f.targetFaceId);
    if (spec.face < 0) {
        return Fail(FaceMissing(f.targetFaceId));
    }
    spec.plane = sketch->plane;
    spec.lines = ProfileOf(*sketch->sketch);
    spec.gapMm = Get(f, param::kGap, 0.5);
    const auto tool = SheetMetalEngine::RipTool(*body.shape, spec);
    return tool ? ApplySteps(*body.shape, {{BooleanOp::Cut, tool.value}}) : Fail(tool.error);
}

Outcome Corner(const FeatureNode& f, const FeatureContext& context) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f));
    }
    const int kind = GetInt(f, param::kKind, 0);
    if (f.targetFaceIds.size() != 2 || kind < 0 || kind > static_cast<int>(sheetmetal::CornerKind::SecondOverFirst)) {
        return Fail("Select the narrow end faces of the two walls that meet at the corner");
    }
    sheetmetal::CornerSpec spec;
    spec.firstFace = IndexOf(*body.faces, f.targetFaceIds[0]);
    spec.secondFace = IndexOf(*body.faces, f.targetFaceIds[1]);
    if (spec.firstFace < 0 || spec.secondFace < 0) {
        return Fail(FaceMissing(f.targetFaceIds[spec.firstFace < 0 ? 0 : 1]));
    }
    spec.kind = static_cast<sheetmetal::CornerKind>(kind);
    spec.gapMm = Get(f, param::kGap, 0.5);
    spec.overlap = Get(f, param::kOverlap, 1.0);
    const auto fold = SheetMetalEngine::CloseCorner(*body.shape, spec);
    return fold ? ApplySteps(*body.shape, {{BooleanOp::Fuse, fold.value.added}}) : Fail(fold.error);
}

Outcome Join(const FeatureNode& f, const FeatureContext& context) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f));
    }
    const bool isSame = f.toolBodyId == f.targetBodyId;
    const BodyView other = context.findBody(f.toolBodyId);
    if (f.targetEdgeIds.empty() || f.toolFaceId.empty() || !other.shape) {
        return Fail("Select an edge of each sheet");
    }
    sheetmetal::JoinSpec spec;
    spec.firstEdge = IndexOf(*body.edges, f.targetEdgeIds.front());
    spec.secondEdge = IndexOf(*other.edges, f.toolFaceId);
    if (spec.firstEdge < 0 || spec.secondEdge < 0) {
        return Fail("Edge not found: '" + (spec.firstEdge < 0 ? f.targetEdgeIds.front() : f.toolFaceId) + "'");
    }
    auto rule = RuleFor(f, context, *body.shape);
    if (!rule) {
        return Fail(rule.error);
    }
    const int kind = GetInt(f, param::kKind, 0);
    const int relief = GetInt(f, param::kRelief, 1);
    if (kind < 0 || kind > static_cast<int>(sheetmetal::JoinShape::FullRadius) || relief < 0 ||
        relief > static_cast<int>(sheetmetal::BendReliefType::Round)) {
        return Fail("Unknown option for a bend");
    }
    spec.shape = static_cast<sheetmetal::JoinShape>(kind);
    spec.relief = static_cast<sheetmetal::BendReliefType>(relief);
    spec.radiusMm = Get(f, param::kBendRadius, rule.value.bendRadiusMm);
    rule.value.reliefWidthMm = Get(f, param::kReliefWidth, rule.value.reliefWidthMm);
    rule.value.reliefDepthMm = Get(f, param::kReliefDepth, rule.value.reliefDepthMm);
    const auto join = SheetMetalEngine::JoinEdges(*body.shape, isSame ? Shape() : *other.shape, spec, rule.value);
    if (!join) {
        return Fail(join.error);
    }
    std::vector<ToolStep> steps;
    if (join.value.removedFirst) {
        steps.push_back({BooleanOp::Cut, join.value.removedFirst});
    }
    Shape rest = isSame ? Shape() : *other.shape;
    if (join.value.removedSecond) {
        if (isSame) {
            steps.push_back({BooleanOp::Cut, join.value.removedSecond});
        } else {
            const auto cut = KernelAdapter::Boolean(rest, join.value.removedSecond, BooleanOp::Cut);
            if (!cut) {
                return Fail(cut.error);
            }
            rest = cut.value;
        }
    }
    steps.push_back({BooleanOp::Fuse, join.value.added});
    if (rest) {
        steps.push_back({BooleanOp::Fuse, rest});
    }
    auto outcome = ApplySteps(*body.shape, std::move(steps));
    if (outcome && !isSame) {
        outcome.value.removedBodyIds = {f.toolBodyId};
    }
    return outcome;
}

Outcome Cut(const FeatureNode& f, const FeatureContext& context) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f));
    }
    const auto* sketch = SketchOf(f, context);
    if (!sketch) {
        return Fail(kNoSketch);
    }
    const auto face = std::find_if(body.faces->begin(), body.faces->end(), [&](const auto& ref) { return ref.id == f.targetFaceId; });
    if (face == body.faces->end()) {
        return Fail(FaceMissing(f.targetFaceId));
    }
    const auto& n = face->info.normal;
    const auto& s = sketch->plane.normal;
    if (face->info.surfaceType != kernel::FaceSurfaceType::Plane || std::abs(n.x * s.x + n.y * s.y + n.z * s.z) < 1.0 - 1.0e-6) {
        return Fail("Select a flat face that is parallel to the sketch");
    }
    const auto rule = RuleFor(f, context, *body.shape);
    if (!rule) {
        return Fail(rule.error);
    }
    enum class Depth { Thickness, Distance, All };
    const int extent = GetInt(f, param::kExtent, 0);
    if (extent < 0 || extent > static_cast<int>(Depth::All)) {
        return Fail("Unknown depth for a cut");
    }
    const auto depth = static_cast<Depth>(extent);
    const double t = rule.value.thicknessMm;
    const double margin = 0.01 * t; // Above the face, so that the cut opens it cleanly
    double distance = t + margin;
    if (depth == Depth::Distance) {
        distance = Get(f, param::kDepth, t);
        if (distance <= 0.0) {
            return Fail("The depth of the cut must be positive");
        }
    } else if (depth == Depth::All) {
        const auto box = KernelAdapter::ComputeBoundingBox(*body.shape);
        if (!box) {
            return Fail(box.error);
        }
        distance = 2.0 * std::hypot(box.value.SizeX(), box.value.SizeY(), box.value.SizeZ());
    }
    // The sketch, moved to just above the face
    kernel::Plane3 plane = sketch->plane;
    const auto& c = face->info.centroid;
    const double lift = (c.x - plane.origin.x) * n.x + (c.y - plane.origin.y) * n.y + (c.z - plane.origin.z) * n.z + margin;
    plane.origin = {plane.origin.x + n.x * lift, plane.origin.y + n.y * lift, plane.origin.z + n.z * lift};
    const auto profile = ProfileFaces(*sketch->sketch, plane, f.areas);
    if (!profile) {
        return Fail(profile.error);
    }
    const double way = -(distance + margin);
    const auto tool = kernel::ExtrudeFaces(profile.value, {n.x * way, n.y * way, n.z * way});
    if (!tool) {
        return Fail(tool.error);
    }
    const double before = KernelAdapter::ComputeVolume(*body.shape).value;
    auto outcome = Fail("");
    if (GetInt(f, param::kAcrossBends, 0) != 0 && depth == Depth::Thickness) {
        if (body.openBends) {
            return Fail("Some bends of this sheet lie flat already, so a plain cut goes across them. Refold the sheet first, "
                        "or turn off the cut across bends");
        }
        sheetmetal::UnfoldOptions options;
        options.kFactor = rule.value.kFactor;
        options.stationaryFace = face->currentIndex;
        outcome = Edited(SheetMetalEngine::CutAcrossBends(*body.shape, tool.value, options));
    } else {
        outcome = ApplySteps(*body.shape, {{BooleanOp::Cut, tool.value}});
    }
    if (outcome && KernelAdapter::ComputeVolume(outcome.value.shape).value > before - 1.0e-6 * before) {
        return Fail("The sketch does not lie on the sheet, so nothing would be cut");
    }
    return outcome;
}

Outcome Convert(const FeatureNode& f, const FeatureContext& context) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(f.targetBodyId.empty() ? "Select a face of a solid" : BodyMissing(f));
    }
    sheetmetal::ConvertSpec spec;
    spec.baseFace = IndexOf(*body.faces, f.targetFaceId);
    if (spec.baseFace < 0) {
        return Fail(FaceMissing(f.targetFaceId));
    }
    for (const auto& id : f.targetEdgeIds) {
        spec.bendEdges.push_back(IndexOf(*body.edges, id));
        if (spec.bendEdges.back() < 0) {
            return Fail("Edge not found: '" + id + "'");
        }
    }
    spec.thicknessMm = Get(f, param::kThickness, 2.0);
    spec.radiusMm = Get(f, param::kBendRadius, spec.thicknessMm);
    spec.gapMm = Get(f, param::kGap, 0.5);
    spec.outwards = GetInt(f, param::kFlipped, 0) != 0;
    return Edited(SheetMetalEngine::ConvertSolid(*body.shape, spec));
}

} // namespace spark3d::document::sheet
