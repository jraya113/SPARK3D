#include "sheet_metal_features.hpp"

#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/sheet_metal_body.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/sheetmetal/sheetmetal_engine.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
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

// --- Face ---

Outcome BaseFace(const FeatureNode& f) {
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

Outcome EdgeFold(const FeatureNode& f, const FeatureContext& context) {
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
            if (kind < 0 || kind > static_cast<int>(sheetmetal::HemKind::Double)) {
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
        const auto step = SheetMetalEngine::FlangeStep(Get(f, param::kLength, 30.0), Get(f, param::kAngleDeg, 90.0),
                                                       radius, t);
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
    spec.flipped = GetInt(f, param::kFlipped, 0) != 0;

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

} // namespace

Outcome EvaluateSheetMetal(const FeatureNode& f, const FeatureContext& context) {
    switch (f.type) {
    case FeatureType::SheetMetalFace: return BaseFace(f);
    case FeatureType::SheetMetalFlange:
    case FeatureType::SheetMetalHem: return EdgeFold(f, context);
    default: return Fail("Not a sheet metal feature");
    }
}

} // namespace spark3d::document
