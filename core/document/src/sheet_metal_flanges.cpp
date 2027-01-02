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
#include <optional>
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

/// Reads the values of a flange or hem
class FoldReading {
public:
    FoldReading(const FeatureNode& f, const FeatureContext& context) : f_(f), context_(context) {}

    kernel::Result<ReadyFold> Run();

private:
    using Out = kernel::Result<ReadyFold>;

    static kernel::Result<ReadyFold> Refuse(std::string message);
    std::optional<kernel::Result<ReadyFold>> ReadHem();
    std::optional<kernel::Result<ReadyFold>> ReadFlange();
    kernel::Result<ReadyFold> ReadEnds();

    const FeatureNode& f_;
    const FeatureContext& context_;
    BodyView body_;
    bool isHem_ = false;
    sheetmetal::EdgeFoldSpec spec_;
    bool atEnd_ = false;
    SheetMetalRule rule_;
    double t_ = 0.0;
    double radius_ = 0.0;
};

kernel::Result<ReadyFold> FoldReading::Run() {
    body_ = context_.findBody(f_.targetBodyId);
    if (!body_.shape) {
        return Refuse(f_.targetBodyId.empty() ? "Select an edge of a sheet metal part first"
                                              : "Body not found: '" + f_.targetBodyId + "'");
    }
    isHem_ = f_.type == FeatureType::SheetMetalHem;
    const auto known = FindSheetMetalRule(context_.earlierFeatures, f_.targetBodyId);
    for (const auto& id : f_.targetEdgeIds) {
        const auto edge =
            std::find_if(body_.edges->begin(), body_.edges->end(), [&](const EdgeRef& e) { return e.id == id; });
        if (edge == body_.edges->end()) {
            return Refuse("Edge not found: '" + id + "'");
        }
        spec_.edges.push_back(edge->currentIndex);
    }
    atEnd_ = spec_.edges.empty();
    if (atEnd_) {
        const int end = known ? EndOfSheet(f_, context_, body_) : -1;
        if (end < 0) {
            return Refuse("Select a straight edge of the sheet to fold at");
        }
        spec_.edges = {end};
        spec_.cornerReliefs = true;
    }

    if (known) {
        rule_ = *known;
        for (const int edge : spec_.edges) {
            const auto depth = SheetMetalEngine::MeasureThickness(*body_.shape, edge);
            if (depth && depth.value > rule_.thicknessMm + 0.01) {
                return Refuse("Select a long edge of the sheet, not one that crosses its thickness");
            }
        }
    } else {
        const auto thickness = SheetMetalEngine::MeasureThickness(*body_.shape, spec_.edges.front());
        if (!thickness) {
            return Refuse(thickness.error);
        }
        const double t = thickness.value;
        rule_ = {t, t, 0.44, t, 1.5 * t};
    }
    t_ = rule_.thicknessMm;
    rule_.reliefWidthMm = Get(f_, param::kReliefWidth, rule_.reliefWidthMm);
    rule_.reliefDepthMm = Get(f_, param::kReliefDepth, rule_.reliefDepthMm);
    radius_ = Get(f_, param::kBendRadius, rule_.bendRadiusMm);
    if (isHem_) {
        if (auto early = ReadHem()) {
            return std::move(*early);
        }
    } else {
        if (auto early = ReadFlange()) {
            return std::move(*early);
        }
    }

    return ReadEnds();
}

kernel::Result<ReadyFold> FoldReading::Refuse(std::string message) {
    return Out::Failure(std::move(message));
}

std::optional<kernel::Result<ReadyFold>> FoldReading::ReadHem() {
    const double gap = Get(f_, param::kGap, 0.5);
    if (atEnd_ && !f_.parameters.contains(param::kKind)) {
        // The first versions kept hems from being folded tighter than this.
        const auto step = SheetMetalEngine::FlangeStep(Get(f_, param::kLength, 12.0), 180.0,
                                                       std::max(0.5 * gap, 0.25 * t_), t_);
        if (!step) {
            return Refuse(step.error);
        }
        spec_.steps = {step.value};
    } else {
        const int kind = GetInt(f_, param::kKind, 0);
        if (kind < 0 || kind > static_cast<int>(sheetmetal::HemKind::Rope)) {
            return Refuse("Unknown kind of hem");
        }
        auto steps = SheetMetalEngine::HemSteps(static_cast<sheetmetal::HemKind>(kind),
                                                Get(f_, param::kLength, 12.0), gap, Get(f_, param::kRadius, t_),
                                                Get(f_, param::kAngleDeg, 270.0), t_);
        if (!steps) {
            return Refuse(steps.error);
        }
        spec_.steps = std::move(steps.value);
    }
    return std::nullopt;
}

std::optional<kernel::Result<ReadyFold>> FoldReading::ReadFlange() {
    const int from = GetInt(f_, param::kHeightFrom, 0);
    if (from < 0 || from > static_cast<int>(sheetmetal::HeightFrom::BendEnd)) {
        return Refuse("Unknown way to measure the height");
    }
    const double angle = Get(f_, param::kAngleDeg, 90.0);
    double height = Get(f_, param::kLength, 30.0);
    if (GetInt(f_, param::kUpright, 0) != 0) {
        const double rise = std::sin(angle * std::numbers::pi / 180.0);
        if (rise < 0.01) {
            return Refuse("A flange that lies flat has no height above the sheet. Measure it along the wall");
        }
        height /= rise;
    }
    const bool toFace = GetInt(f_, param::kHeightExtent, 0) != 0;
    const auto step = toFace ? kernel::Result<sheetmetal::FoldStep>::Success({angle, radius_, 0.0})
                             : SheetMetalEngine::FlangeStep(height, angle, radius_, t_,
                                                            static_cast<sheetmetal::HeightFrom>(from));
    if (!step) {
        return Refuse(step.error);
    }
    spec_.steps = {step.value};
    return std::nullopt;
}

kernel::Result<ReadyFold> FoldReading::ReadEnds() {
    const int relief = GetInt(f_, param::kRelief, atEnd_ && isHem_ ? 0 : 1);
    const int position = GetInt(f_, param::kPosition, 0);
    const int extent = GetInt(f_, param::kExtent, 0);
    if (relief < 0 || relief > 2 || position < 0 || position > 2 || extent < 0 || extent > 2) {
        return Refuse("Unknown option for a fold");
    }
    spec_.relief = static_cast<sheetmetal::BendReliefType>(relief);
    spec_.position = static_cast<sheetmetal::BendPosition>(position);
    spec_.width = static_cast<sheetmetal::FlangeWidth>(extent);
    spec_.widthMm = Get(f_, param::kWidth, 20.0);
    spec_.startOffsetMm = Get(f_, param::kStartOffset, 0.0);
    spec_.endOffsetMm = Get(f_, param::kEndOffset, 0.0);
    spec_.miterGapMm = Get(f_, param::kMiterGap, 0.5);
    const int corner = GetInt(f_, param::kCornerRelief, 0);
    if (corner < 0 || corner > static_cast<int>(sheetmetal::CornerRelief::Square)) {
        return Refuse("Unknown option for a fold");
    }
    spec_.cornerRelief = static_cast<sheetmetal::CornerRelief>(corner);
    spec_.cornerSizeMm = Get(f_, param::kCornerSize, 4.0 * t_);
    spec_.flipped = GetInt(f_, param::kFlipped, 0) != 0;
    if (!isHem_ && GetInt(f_, param::kHeightExtent, 0) != 0) {
        const auto leg = LegToFace(f_, context_, *body_.shape, spec_);
        if (!leg) {
            return Refuse(leg.error);
        }
        spec_.steps.front().legMm = leg.value;
    }
    return Out::Success({std::move(spec_), rule_});
}

kernel::Result<ReadyFold> ReadFold(const FeatureNode& f, const FeatureContext& context) {
    return FoldReading(f, context).Run();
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
