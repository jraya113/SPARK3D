#include "sheet_metal_features.hpp"

#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/sheet_metal_body.hpp"
#include "spark3d/document/sketch_data.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/kernel/sketch_profile.hpp"
#include "spark3d/sheetmetal/sheetmetal_engine.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numbers>
#include <utility>

namespace spark3d::document {

namespace {

using kernel::BooleanOp;
using kernel::KernelAdapter;
using kernel::Shape;
using sheetmetal::SheetMetalEngine;
using sheetmetal::SheetMetalRule;
using Outcome = kernel::Result<FeatureOutcome>;

double Get(const FeatureNode& f, const char* name, double fallback) {
    const auto it = f.parameters.find(name);
    return it == f.parameters.end() ? fallback : it->second;
}
int GetInt(const FeatureNode& f, const char* name, int fallback) {
    return static_cast<int>(std::lround(Get(f, name, fallback)));
}

Outcome Fail(std::string message) {
    return Outcome::Failure(std::move(message));
}

/// Applies steps to a body one after the other and keeps track of its faces.
Outcome ApplySteps(const Shape& body, std::vector<ToolStep> steps) {
    Shape current = body;
    std::optional<kernel::TopologyHistory> history;
    for (const auto& step : steps) {
        kernel::TopologyHistory now;
        const auto next = KernelAdapter::Boolean(current, step.tool, step.op, &now);
        if (!next) {
            return Fail(next.error);
        }
        history = history ? kernel::JoinHistories(*history, now) : std::move(now);
        current = next.value;
    }
    if (KernelAdapter::Validate(current).solidCount != 1) {
        return Fail("This would leave the sheet in several pieces");
    }
    FeatureOutcome outcome;
    outcome.shape = current;
    outcome.history = std::move(history);
    outcome.steps = std::move(steps);
    return Outcome::Success(std::move(outcome));
}

/// The sketch that the feature uses, or null.
const FeatureNode* SketchOf(const FeatureNode& f, const FeatureContext& context) {
    const auto it = std::find_if(context.earlierFeatures.begin(), context.earlierFeatures.end(), [&](const auto& e) {
        return IsActive(e) && e.id == f.referenceFeatureId && e.type == FeatureType::Sketch && e.sketch;
    });
    return it == context.earlierFeatures.end() ? nullptr : &*it;
}

kernel::Vec3 InSpace(const kernel::Plane3& plane, const kernel::Vec2& p) {
    const auto& [o, n, x] = plane;
    const kernel::Vec3 y{n.y * x.z - n.z * x.y, n.z * x.x - n.x * x.z, n.x * x.y - n.y * x.x};
    return {o.x + x.x * p.u + y.x * p.v, o.y + x.y * p.u + y.y * p.v, o.z + x.z * p.u + y.z * p.v};
}

constexpr char kNoSketch[] = "Select a sketch";

std::string BodyMissing(const FeatureNode& f) {
    return f.targetBodyId.empty() ? "Select a sheet metal part first" : "Body not found: '" + f.targetBodyId + "'";
}

/// The current index of a face or an edge of the body, -1 when it is gone.
template <typename Ref>
int IndexOf(const std::vector<Ref>& refs, const std::string& id) {
    const auto it = std::find_if(refs.begin(), refs.end(), [&](const Ref& ref) { return ref.id == id; });
    return it == refs.end() ? -1 : it->currentIndex;
}

std::string FaceMissing(const std::string& id) {
    return id.empty() ? "Select a face" : "Face not found: '" + id + "'";
}

/// The values of the sheet, measured when the body was not made as one.
kernel::Result<SheetMetalRule> RuleFor(const FeatureNode& f, const FeatureContext& context, const Shape& body) {
    using Out = kernel::Result<SheetMetalRule>;
    if (const auto known = FindSheetMetalRule(context.earlierFeatures, f.targetBodyId)) {
        return Out::Success(*known);
    }
    const auto thickness = SheetMetalEngine::SheetThickness(body);
    if (!thickness) {
        return Out::Failure(thickness.error);
    }
    const double t = thickness.value;
    return Out::Success({t, t, 0.44, t, 1.5 * t});
}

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

// --- Flange and hem ---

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

// --- Contour flange, fold, rip, corner and conversion ---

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

Outcome Edited(const kernel::Result<sheetmetal::SheetEdit>& edit) {
    if (!edit) {
        return Fail(edit.error);
    }
    FeatureOutcome outcome;
    outcome.shape = edit.value.shape;
    outcome.history = edit.value.history;
    return Outcome::Success(std::move(outcome));
}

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

// --- Contour roll, lofted flange, punch, unfold and refold ---

Outcome Made(const kernel::Result<Shape>& shape) {
    if (!shape) {
        return Fail(shape.error);
    }
    FeatureOutcome outcome;
    outcome.shape = shape.value;
    return Outcome::Success(std::move(outcome));
}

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
