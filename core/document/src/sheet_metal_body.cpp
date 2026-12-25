#include "spark3d/document/sheet_metal_body.hpp"

#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/sheetmetal/sheetmetal_engine.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <span>
#include <string>

namespace spark3d::document {

namespace {

sheetmetal::SheetMetalRule RuleOf(const FeatureNode& f) {
    const auto get = [&](const char* name, double fallback) {
        const auto it = f.parameters.find(name);
        return it == f.parameters.end() ? fallback : it->second;
    };
    sheetmetal::SheetMetalRule rule;
    rule.thicknessMm = get(param::kThickness, 2.0);
    rule.bendRadiusMm = get(param::kBendRadius, rule.thicknessMm);
    rule.kFactor = get(param::kKFactor, 0.44);
    rule.reliefWidthMm = rule.thicknessMm;
    rule.reliefDepthMm = rule.thicknessMm * 1.5;
    return rule;
}

/// The feature that made a face. Its ID says so, see FaceRef::id. `sourceFeatureId` names the last
/// feature that touched the body.
std::optional<FeatureNode> MakerOf(const ICommandSession& session, std::string_view bodyId, const FaceRef& face) {
    const std::string start = std::string(bodyId) + "/face/";
    const auto end = face.id.find('/', start.size());
    if (face.id.starts_with(start) && end != std::string::npos) {
        return session.GetFeature(face.id.substr(start.size(), end - start.size()));
    }
    for (const auto& f : session.ListFeatures()) {
        if (IsActive(f) && f.outputBodyId == bodyId) {
            return f;
        }
    }
    return std::nullopt;
}

/// Where a punch was used and how large it is.
std::optional<sheetmetal::PunchMark> PunchMarkOf(const ICommandSession& session, const FeatureNode& f) {
    const auto sketch = session.GetFeature(f.referenceFeatureId);
    if (!sketch || !sketch->sketch) {
        return std::nullopt;
    }
    const auto get = [&](const char* name, double fallback) {
        const auto it = f.parameters.find(name);
        return it == f.parameters.end() ? fallback : it->second;
    };
    sheetmetal::PunchMark out;
    out.id = f.name.empty() ? f.id : f.name;
    out.kind = static_cast<sheetmetal::PunchKind>(static_cast<int>(get(param::kKind, 0.0)));
    out.lengthMm = get(param::kLength, 10.0);
    out.widthMm = get(param::kWidth, 5.0);
    out.heightMm = get(param::kHeight, 2.0);
    out.up = get(param::kFlipped, 0.0) == 0.0;
    out.normal = sketch->plane.normal;
    const auto& n = sketch->plane.normal;
    const auto& x = sketch->plane.xDir;
    const kernel::Vec3 y{n.y * x.z - n.z * x.y, n.z * x.x - n.x * x.z, n.x * x.y - n.y * x.x};
    const auto& o = sketch->plane.origin;
    for (const auto& p : LoosePointsOf(*sketch->sketch)) {
        out.places.push_back({o.x + p.u * x.x + p.v * y.x, o.y + p.u * x.y + p.v * y.y, o.z + p.u * x.z + p.v * y.z});
    }
    switch (out.kind) {
    case sheetmetal::PunchKind::Round:
    case sheetmetal::PunchKind::Dimple: out.reachMm = 0.5 * out.lengthMm; break;
    case sheetmetal::PunchKind::Rectangle: out.reachMm = 0.5 * std::hypot(out.lengthMm, out.widthMm); break;
    case sheetmetal::PunchKind::Slot: out.reachMm = 0.5 * std::max(out.lengthMm, out.widthMm); break;
    case sheetmetal::PunchKind::Outline:
        for (const auto& curve : f.sketch ? PunchOutline(*f.sketch) : std::vector<kernel::ProfileCurve>{}) {
            for (const auto& p : kernel::SampleCurve(curve, 90)) {
                out.reachMm = std::max(out.reachMm, std::hypot(p.u, p.v));
            }
        }
        break;
    }
    return out;
}

kernel::Result<sheetmetal::DevelopmentPtr> DevelopmentOf(const ICommandSession& session, std::string_view bodyId) {
    const auto shape = session.GetBodyShape(bodyId);
    if (!shape) {
        return kernel::Result<sheetmetal::DevelopmentPtr>::Failure(shape.error);
    }
    sheetmetal::UnfoldOptions options;
    if (const auto rule = FindSheetMetalRule(session.ListFeatures(), bodyId)) {
        options.kFactor = rule->kFactor;
    }
    for (const auto& f : session.ListFeatures()) {
        if (!IsActive(f) || f.targetBodyId != bodyId) {
            continue;
        }
        if (f.type == FeatureType::SheetMetalSide) {
            const auto faces = session.ListFaces(bodyId);
            const auto face = std::find_if(faces.begin(), faces.end(), [&](const FaceRef& ref) { return ref.id == f.targetFaceId; });
            options.stationaryFace = face == faces.end() ? -1 : face->currentIndex; // A later feature can remove the face.
        }
        if (f.type == FeatureType::SheetMetalPunch) {
            if (auto punch = PunchMarkOf(session, f)) {
                options.punches.push_back(std::move(*punch));
            }
        }
        if (f.type == FeatureType::SheetMetalMark) {
            const auto sketch = session.GetFeature(f.referenceFeatureId);
            if (!sketch || !sketch->sketch) {
                continue;
            }
            const auto get = [&](const char* name, double fallback) {
                const auto it = f.parameters.find(name);
                return it == f.parameters.end() ? fallback : it->second;
            };
            options.marks.push_back({f.name.empty() ? f.id : f.name, LinesOf(*sketch), get(param::kAngleDeg, 90.0),
                                     get(param::kBendRadius, 2.0), get(param::kFlipped, 0.0) == 0.0});
        }
    }
    return sheetmetal::SheetMetalEngine::Develop(shape.value, options);
}

} // namespace

std::optional<sheetmetal::SheetMetalRule> FindSheetMetalRule(
    std::span<const FeatureNode> features, std::string_view bodyId) {
    const auto* maker = SheetMakerOf(features, bodyId);
    return maker ? std::optional(RuleOf(*maker)) : std::nullopt;
}

const FeatureNode* SheetMakerOf(std::span<const FeatureNode> features, std::string_view bodyId) {
    // Backwards, because a later feature can make a new body from an earlier one.
    std::string body(bodyId);
    for (auto f = features.rbegin(); f != features.rend(); ++f) {
        // A conversion changes its body and makes no new one.
        const bool isConversion = f->type == FeatureType::SheetMetalConvert && f->targetBodyId == body;
        if (!IsActive(*f) || (f->outputBodyId != body && !isConversion)) {
            continue;
        }
        // A face with a target is a tab of a sheet that is there already.
        if ((f->type == FeatureType::SheetMetalFace && f->targetBodyId.empty()) ||
            f->type == FeatureType::SheetMetalContour || f->type == FeatureType::SheetMetalRoll ||
            f->type == FeatureType::SheetMetalLoft || isConversion) {
            return &*f;
        }
        if (!f->targetBodyId.empty()) {
            body = f->targetBodyId;
        }
    }
    return nullptr;
}

kernel::Result<sheetmetal::FlatPattern> FlatPatternOf(const ICommandSession& session, std::string_view bodyId) {
    using Out = kernel::Result<sheetmetal::FlatPattern>;
    const auto development = DevelopmentOf(session, bodyId);
    if (!development) {
        return Out::Failure(development.error);
    }
    auto pattern = sheetmetal::SheetMetalEngine::MakeFlatPattern(development.value);
    if (!pattern) {
        return pattern;
    }
    const auto faces = session.ListFaces(bodyId);
    std::map<std::string, int> used;
    for (auto& bend : pattern.value.bends) {
        const auto face = std::find_if(faces.begin(), faces.end(),
                                       [&](const FaceRef& f) { return f.currentIndex == bend.faceIndex; });
        const auto feature = face == faces.end() ? std::nullopt : MakerOf(session, bodyId, *face);
        if (!feature) {
            continue;
        }
        const std::string name = feature->name.empty() ? feature->id : feature->name;
        const int number = ++used[name];
        bend.id = number == 1 ? name : name + " (" + std::to_string(number) + ")";
    }
    return pattern;
}

kernel::Result<sheetmetal::SheetMotion> UnfoldingOf(const ICommandSession& session, std::string_view bodyId) {
    const auto development = DevelopmentOf(session, bodyId);
    return development ? sheetmetal::SheetMetalEngine::MakeMotion(development.value)
                       : kernel::Result<sheetmetal::SheetMotion>::Failure(development.error);
}

} // namespace spark3d::document
