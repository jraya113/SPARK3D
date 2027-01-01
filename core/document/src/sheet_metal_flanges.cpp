#include "sheet_metal_support.hpp"

#include "spark3d/document/command_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/sheet_metal_body.hpp"
#include "spark3d/document/sketch_data.hpp"
#include "spark3d/sheetmetal/sheetmetal_engine.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numbers>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace spark3d::document::sheet {

namespace {

/// Flanges and hems from the first versions have no edges. They lie at the end of the sheet, on its
/// upper side.
int EndOfSheet(const FeatureNode& f, const FeatureContext& context, const BodyView& body) {
    const auto sheet = std::find_if(context.earlierFeatures.begin(), context.earlierFeatures.end(), [&](const auto& e) {
        return IsActive(e) && e.type == FeatureType::SheetMetalFace && e.outputBodyId == f.targetBodyId;
    });
    if (sheet == context.earlierFeatures.end()) {
        return -1;
    }
    const double x = sheet->origin.x + Get(*sheet, param::kLength, 120.0);
    const double z = sheet->origin.z + Get(*sheet, param::kThickness, 2.0);
    int best = -1;
    double longest = 0.0;
    for (const auto& edge : *body.edges) {
        const auto& info = edge.info;
        constexpr double kNear = 1.0e-3;
        const bool onLine = std::abs(info.start.x - x) < kNear && std::abs(info.end.x - x) < kNear &&
                            std::abs(info.start.z - z) < kNear && std::abs(info.end.z - z) < kNear;
        if (info.curveType == kernel::EdgeCurveType::Line && onLine && info.length > longest) {
            longest = info.length;
            best = edge.currentIndex;
        }
    }
    return best;
}

struct ReadyFold {
    sheetmetal::EdgeFoldSpec spec;
    SheetMetalRule rule;
};

/// The length of the flat piece of a flange that ends at a face.
kernel::Result<double> LegToFace(
    const FeatureNode& f, const FeatureContext& context, const Shape& sheet, sheetmetal::EdgeFoldSpec spec) {
    using Out = kernel::Result<double>;
    const BodyView other = context.findBody(f.toolBodyId);
    const int index = other.shape && other.faces ? IndexOf(*other.faces, f.toolFaceId) : -1;
    if (index < 0) {
        return Out::Failure("Select the flat face to end at");
    }
    const auto face = std::find_if(other.faces->begin(), other.faces->end(), [&](const auto& ref) { return ref.currentIndex == index; });
    if (face->info.surfaceType != kernel::FaceSurfaceType::Plane) {
        return Out::Failure("The flange can only end at a flat face");
    }
    spec.steps.front().legMm = 0.0;
    const auto path = SheetMetalEngine::PathOfFold(sheet, spec);
    if (!path) {
        return Out::Failure(path.error);
    }
    const auto& n = face->info.normal;
    const auto& at = face->info.centroid;
    const auto& way = path.value.way;
    const double along = way.x * n.x + way.y * n.y + way.z * n.z;
    if (std::abs(along) < 1.0e-6) {
        return Out::Failure("The flange runs along that face and never gets to it");
    }
    double leg = std::numeric_limits<double>::max();
    for (const auto& tip : {path.value.insideTip, path.value.outsideTip}) {
        leg = std::min(leg, ((at.x - tip.x) * n.x + (at.y - tip.y) * n.y + (at.z - tip.z) * n.z) / along);
    }
    return leg > 1.0e-3 ? Out::Success(leg) : Out::Failure("That face lies before the end of the bend");
}

kernel::Result<ReadyFold> ReadFold(const FeatureNode& f, const FeatureContext& context) {
    using Out = kernel::Result<ReadyFold>;
    const auto Fail = [](std::string message) { return Out::Failure(std::move(message)); };
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(f.targetBodyId.empty() ? "Select an edge of a sheet metal part first"
                                           : "Body not found: '" + f.targetBodyId + "'");
    }
    const bool isHem = f.type == FeatureType::SheetMetalHem;
    const auto known = FindSheetMetalRule(context.earlierFeatures, f.targetBodyId);
    sheetmetal::EdgeFoldSpec spec;
    for (const auto& id : f.targetEdgeIds) {
        const auto edge =
            std::find_if(body.edges->begin(), body.edges->end(), [&](const EdgeRef& e) { return e.id == id; });
        if (edge == body.edges->end()) {
            return Fail("Edge not found: '" + id + "'");
        }
        spec.edges.push_back(edge->currentIndex);
    }
    const bool atEnd = spec.edges.empty();
    if (atEnd) {
        const int end = known ? EndOfSheet(f, context, body) : -1;
        if (end < 0) {
            return Fail("Select a straight edge of the sheet to fold at");
        }
        spec.edges = {end};
        spec.cornerReliefs = true;
    }

    SheetMetalRule rule;
    if (known) {
        rule = *known;
        for (const int edge : spec.edges) {
            const auto depth = SheetMetalEngine::MeasureThickness(*body.shape, edge);
            if (depth && depth.value > rule.thicknessMm + 0.01) {
                return Fail("Select a long edge of the sheet, not one that crosses its thickness");
            }
        }
    } else {
        const auto thickness = SheetMetalEngine::MeasureThickness(*body.shape, spec.edges.front());
        if (!thickness) {
            return Fail(thickness.error);
        }
        const double t = thickness.value;
        rule = {t, t, 0.44, t, 1.5 * t};
    }
    const double t = rule.thicknessMm;
    rule.reliefWidthMm = Get(f, param::kReliefWidth, rule.reliefWidthMm);
    rule.reliefDepthMm = Get(f, param::kReliefDepth, rule.reliefDepthMm);
    const double radius = Get(f, param::kBendRadius, rule.bendRadiusMm);
    if (isHem) {
        const double gap = Get(f, param::kGap, 0.5);
        if (atEnd && !f.parameters.contains(param::kKind)) {
            // The first versions kept hems from being folded tighter than this.
            const auto step = SheetMetalEngine::FlangeStep(Get(f, param::kLength, 12.0), 180.0,
                                                           std::max(0.5 * gap, 0.25 * t), t);
            if (!step) {
                return Fail(step.error);
            }
            spec.steps = {step.value};
        } else {
            const int kind = GetInt(f, param::kKind, 0);
            if (kind < 0 || kind > static_cast<int>(sheetmetal::HemKind::Rope)) {
                return Fail("Unknown kind of hem");
            }
            auto steps = SheetMetalEngine::HemSteps(static_cast<sheetmetal::HemKind>(kind),
                                                    Get(f, param::kLength, 12.0), gap, Get(f, param::kRadius, t),
                                                    Get(f, param::kAngleDeg, 270.0), t);
            if (!steps) {
                return Fail(steps.error);
            }
            spec.steps = std::move(steps.value);
        }
    } else {
        const int from = GetInt(f, param::kHeightFrom, 0);
        if (from < 0 || from > static_cast<int>(sheetmetal::HeightFrom::BendEnd)) {
            return Fail("Unknown way to measure the height");
        }
        const double angle = Get(f, param::kAngleDeg, 90.0);
        double height = Get(f, param::kLength, 30.0);
        if (GetInt(f, param::kUpright, 0) != 0) {
            const double rise = std::sin(angle * std::numbers::pi / 180.0);
            if (rise < 0.01) {
                return Fail("A flange that lies flat has no height above the sheet. Measure it along the wall");
            }
            height /= rise;
        }
        const bool toFace = GetInt(f, param::kHeightExtent, 0) != 0;
        const auto step = toFace ? kernel::Result<sheetmetal::FoldStep>::Success({angle, radius, 0.0})
                                 : SheetMetalEngine::FlangeStep(height, angle, radius, t,
                                                                static_cast<sheetmetal::HeightFrom>(from));
        if (!step) {
            return Fail(step.error);
        }
        spec.steps = {step.value};
    }

    const int relief = GetInt(f, param::kRelief, atEnd && isHem ? 0 : 1);
    const int position = GetInt(f, param::kPosition, 0);
    const int extent = GetInt(f, param::kExtent, 0);
    if (relief < 0 || relief > 2 || position < 0 || position > 2 || extent < 0 || extent > 2) {
        return Fail("Unknown option for a fold");
    }
    spec.relief = static_cast<sheetmetal::BendReliefType>(relief);
    spec.position = static_cast<sheetmetal::BendPosition>(position);
    spec.width = static_cast<sheetmetal::FlangeWidth>(extent);
    spec.widthMm = Get(f, param::kWidth, 20.0);
    spec.startOffsetMm = Get(f, param::kStartOffset, 0.0);
    spec.endOffsetMm = Get(f, param::kEndOffset, 0.0);
    spec.miterGapMm = Get(f, param::kMiterGap, 0.5);
    const int corner = GetInt(f, param::kCornerRelief, 0);
    if (corner < 0 || corner > static_cast<int>(sheetmetal::CornerRelief::Square)) {
        return Fail("Unknown option for a fold");
    }
    spec.cornerRelief = static_cast<sheetmetal::CornerRelief>(corner);
    spec.cornerSizeMm = Get(f, param::kCornerSize, 4.0 * t);
    spec.flipped = GetInt(f, param::kFlipped, 0) != 0;
    if (!isHem && GetInt(f, param::kHeightExtent, 0) != 0) {
        const auto leg = LegToFace(f, context, *body.shape, spec);
        if (!leg) {
            return Fail(leg.error);
        }
        spec.steps.front().legMm = leg.value;
    }
    return Out::Success({std::move(spec), rule});
}

} // namespace

Outcome EdgeFold(const FeatureNode& f, const FeatureContext& context) {
    const auto read = ReadFold(f, context);
    if (!read) {
        return Fail(read.error);
    }
    const auto& [spec, rule] = read.value;
    const BodyView body = context.findBody(f.targetBodyId);
    const auto fold = SheetMetalEngine::FoldAtEdges(*body.shape, spec, rule);
    if (!fold) {
        return Fail(fold.error);
    }
    std::vector<ToolStep> steps;
    if (fold.value.removed) {
        steps.push_back({BooleanOp::Cut, fold.value.removed});
    }
    steps.push_back({BooleanOp::Fuse, fold.value.added});
    return ApplySteps(*body.shape, std::move(steps));
}

Outcome Contour(const FeatureNode& f, const FeatureContext& context) {
    const auto* sketch = SketchOf(f, context);
    if (!sketch) {
        return Fail(kNoSketch);
    }
    const int side = GetInt(f, param::kSide, 0);
    if (side < 0 || side > static_cast<int>(sheetmetal::SheetSide::Middle)) {
        return Fail("Unknown side for the sheet");
    }
    sheetmetal::ContourSpec spec;
    spec.thicknessMm = Get(f, param::kThickness, 2.0);
    spec.radiusMm = Get(f, param::kBendRadius, spec.thicknessMm);
    spec.side = static_cast<sheetmetal::SheetSide>(side);
    spec.widthMm = Get(f, param::kWidth, 50.0);
    spec.symmetric = GetInt(f, param::kSymmetric, 0) != 0;
    spec.flipped = GetInt(f, param::kFlipped, 0) != 0;
    const auto made = SheetMetalEngine::MakeContourFlange(ProfileOf(*sketch->sketch), sketch->plane, spec);
    if (!made) {
        return Fail(made.error);
    }
    FeatureOutcome outcome;
    outcome.shape = made.value;
    return Outcome::Success(std::move(outcome));
}

} // namespace spark3d::document::sheet

namespace spark3d::document {

using namespace sheet;

kernel::Result<sheetmetal::FoldPath> FoldPathOf(const ICommandSession& session, const FeatureNode& f) {
    using Out = kernel::Result<sheetmetal::FoldPath>;
    struct Parts {
        Shape shape;
        std::vector<FaceRef> faces;
        std::vector<EdgeRef> edges;
    };
    std::map<std::string, Parts, std::less<>> bodies;
    FeatureContext context;
    const auto features = session.ListFeatures();
    context.earlierFeatures = features;
    context.findBody = [&](std::string_view id) {
        auto it = bodies.find(id);
        if (it == bodies.end()) {
            const auto shape = session.GetBodyShape(id);
            if (!shape) {
                return BodyView{};
            }
            it = bodies.emplace(std::string(id), Parts{shape.value, session.ListFaces(id), session.ListEdges(id)}).first;
        }
        return BodyView{&it->second.shape, &it->second.faces, &it->second.edges};
    };
    const auto read = ReadFold(f, context);
    return read ? SheetMetalEngine::PathOfFold(*context.findBody(f.targetBodyId).shape, read.value.spec)
                : Out::Failure(read.error);
}

} // namespace spark3d::document
