#include "spark3d/document/sheet_metal_body.hpp"

#include "spark3d/document/feature_params.hpp"

namespace spark3d::document {

namespace {

double Get(const FeatureNode& f, const char* name, double fallback) {
    const auto it = f.parameters.find(name);
    return it == f.parameters.end() ? fallback : it->second;
}

} // namespace

kernel::Result<SheetMetalBody> DescribeSheetMetalBody(
    const std::vector<FeatureNode>& features, std::string_view bodyId) {
    using Out = kernel::Result<SheetMetalBody>;
    SheetMetalBody body;
    bool found = false;

    for (const auto& f : features) {
        if (f.suppressed) {
            continue;
        }
        if (f.type == FeatureType::SheetMetalFace && f.outputBodyId == bodyId) {
            found = true;
            body.bodyId = std::string(bodyId);
            body.widthMm = Get(f, param::kWidth, 80.0);
            body.lengthMm = Get(f, param::kLength, 120.0);
            body.origin = f.origin;
            body.rule.thicknessMm = Get(f, param::kThickness, 2.0);
            body.rule.bendRadiusMm = Get(f, param::kBendRadius, body.rule.thicknessMm);
            body.rule.kFactor = Get(f, param::kKFactor, 0.44);
            body.rule.reliefWidthMm = body.rule.thicknessMm;
            body.rule.reliefDepthMm = body.rule.thicknessMm * 1.5;
            continue;
        }
        if (!found) {
            continue;
        }
        const bool replacesBody = f.outputBodyId == bodyId;
        const bool changesBody =
            f.targetBodyId == bodyId && BodyEffectOf(f.type) == BodyEffect::Changes;
        if (!replacesBody && !changesBody) {
            continue;
        }
        switch (f.type) {
        case FeatureType::SheetMetalFlange: {
            sheetmetal::FlangeSpec flange;
            flange.id = f.id;
            flange.flangeLengthMm = Get(f, param::kLength, 30.0);
            flange.bendAngleDeg = Get(f, param::kAngleDeg, 90.0);
            body.flanges.push_back(flange);
            break;
        }
        case FeatureType::SheetMetalHem: {
            sheetmetal::FlangeSpec hem;
            hem.id = f.id;
            hem.isHem = true;
            hem.flangeLengthMm = Get(f, param::kLength, 12.0);
            hem.hemGapMm = Get(f, param::kGap, 0.5);
            hem.bendAngleDeg = 180.0;
            hem.reliefType = sheetmetal::BendReliefType::None;
            body.flanges.push_back(hem);
            break;
        }
        case FeatureType::Mate:
        case FeatureType::Joint:
            body.wasMoved = true;
            break;
        case FeatureType::Thread:
            break;
        default:
            if (body.otherFeature.empty()) {
                body.otherFeature = f.name.empty() ? f.id : f.name;
            }
            break;
        }
    }
    if (!found) {
        return Out::Failure("Body '" + std::string(bodyId) + "' is not a sheet metal part");
    }
    return Out::Success(std::move(body));
}

} // namespace spark3d::document
