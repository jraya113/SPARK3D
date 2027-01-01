#include "sheet_metal_support.hpp"

#include "sheet_metal_features.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/sheet_metal_body.hpp"
#include "spark3d/document/sketch_data.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/kernel/sketch_profile.hpp"

#include <algorithm>
#include <limits>
#include <utility>
#include <vector>

namespace spark3d::document {

using namespace sheet;

namespace {

// --- Face ---

/// A sheet with the outline of a sketch, or a tab that is joined to a sheet.
Outcome FaceFromSketch(const FeatureNode& f, const FeatureContext& context) {
    const auto* sketch = SketchOf(f, context);
    if (!sketch) {
        return Fail(kNoSketch);
    }
    BodyView body;
    double thickness = Get(f, param::kThickness, 2.0);
    bool against = GetInt(f, param::kFlipped, 0) != 0;
    if (!f.targetBodyId.empty()) {
        body = context.findBody(f.targetBodyId);
        if (!body.shape) {
            return Fail(BodyMissing(f));
        }
        const auto rule = RuleFor(f, context, *body.shape);
        if (!rule) {
            return Fail(rule.error);
        }
        thickness = rule.value.thicknessMm;
        against = !against; // The sketch lies on the sheet, so the tab goes into it.
    }
    if (thickness <= 0.0) {
        return Fail("The thickness must be positive");
    }
    const auto profile = kernel::MakeProfileFaces(ProfileOf(*sketch->sketch), sketch->plane);
    if (!profile) {
        return Fail(profile.error);
    }
    const double way = against ? -thickness : thickness;
    const auto& normal = sketch->plane.normal;
    const auto plate = kernel::ExtrudeFaces(profile.value, {normal.x * way, normal.y * way, normal.z * way});
    if (!plate) {
        return Fail(plate.error);
    }
    if (body.shape) {
        auto joined = ApplySteps(*body.shape, {{BooleanOp::Fuse, plate.value}});
        const auto before = KernelAdapter::ComputeVolume(*body.shape);
        const auto after = joined ? KernelAdapter::ComputeVolume(joined.value.shape) : before;
        if (joined && before && after && after.value <= before.value + 1.0e-6) {
            return Fail("The sketch lies inside the sheet, so nothing would change");
        }
        return joined;
    }
    if (KernelAdapter::Validate(plate.value).solidCount != 1) {
        return Fail("The sketch must enclose one connected area");
    }
    FeatureOutcome outcome;
    outcome.shape = plate.value;
    return Outcome::Success(std::move(outcome));
}

Outcome BaseFace(const FeatureNode& f, const FeatureContext& context) {
    if (!f.referenceFeatureId.empty()) {
        return FaceFromSketch(f, context);
    }
    const double thickness = Get(f, param::kThickness, 2.0);
    const double width = Get(f, param::kWidth, 80.0);
    const double length = Get(f, param::kLength, 120.0);
    if (thickness <= 0.0 || width <= 0.0 || length <= 0.0) {
        return Fail("The width, length and thickness must be positive");
    }
    const auto plate = KernelAdapter::MakeBox(length, width, thickness);
    const auto placed = plate ? kernel::TranslateShape(plate.value, f.origin) : plate;
    if (!placed) {
        return Fail(placed.error);
    }
    FeatureOutcome outcome;
    outcome.shape = placed.value;
    return Outcome::Success(std::move(outcome));
}

} // namespace

Outcome EvaluateSheetMetal(const FeatureNode& f, const FeatureContext& context) {
    switch (f.type) {
    case FeatureType::SheetMetalFace: return BaseFace(f, context);
    case FeatureType::SheetMetalFlange:
    case FeatureType::SheetMetalHem: return EdgeFold(f, context);
    case FeatureType::SheetMetalContour: return Contour(f, context);
    case FeatureType::SheetMetalFold: return Fold(f, context);
    case FeatureType::SheetMetalRip: return Rip(f, context);
    case FeatureType::SheetMetalCorner: return Corner(f, context);
    case FeatureType::SheetMetalConvert: return Convert(f, context);
    case FeatureType::SheetMetalUnfold: return Unfold(f, context);
    case FeatureType::SheetMetalRefold: return Refold(f, context);
    case FeatureType::SheetMetalPunch: return Punch(f, context);
    case FeatureType::SheetMetalRoll: return Roll(f, context);
    case FeatureType::SheetMetalLoft: return Loft(f, context);
    case FeatureType::SheetMetalJoin: return Join(f, context);
    case FeatureType::SheetMetalCut: return Cut(f, context);
    case FeatureType::SheetMetalSide: return Side(f, context);
    case FeatureType::SheetMetalMark: return Mark(f, context);
    default: return Fail("Not a sheet metal feature");
    }
}

std::vector<std::pair<kernel::Vec3, kernel::Vec3>> LinesOf(const FeatureNode& sketch) {
    std::vector<std::pair<kernel::Vec3, kernel::Vec3>> lines;
    for (const auto& curve : ProfileOf(*sketch.sketch)) {
        if (curve.kind == kernel::SketchCurveKind::Line) {
            lines.emplace_back(InSpace(sketch.plane, curve.points[0]), InSpace(sketch.plane, curve.points[1]));
        }
    }
    return lines;
}

std::vector<kernel::ProfileCurve> PunchOutline(const SketchData& sketch) {
    if (!IsClosedProfile(sketch)) {
        return {};
    }
    auto curves = ProfileOf(sketch);
    kernel::Vec2 center{};
    if (const auto points = LoosePointsOf(sketch); !points.empty()) {
        center = points.front();
    } else {
        kernel::Vec2 low{std::numeric_limits<double>::max(), std::numeric_limits<double>::max()};
        kernel::Vec2 high{std::numeric_limits<double>::lowest(), std::numeric_limits<double>::lowest()};
        for (const auto& curve : curves) {
            for (const auto& p : kernel::SampleCurve(curve, 180)) {
                low = {std::min(low.u, p.u), std::min(low.v, p.v)};
                high = {std::max(high.u, p.u), std::max(high.v, p.v)};
            }
        }
        center = {0.5 * (low.u + high.u), 0.5 * (low.v + high.v)};
    }
    for (auto& curve : curves) {
        for (auto& p : curve.points) {
            p = {p.u - center.u, p.v - center.v};
        }
    }
    return curves;
}
} // namespace spark3d::document
