#include "spark3d/document/feature_params.hpp"

#include <algorithm>

namespace spark3d::document {

const std::vector<std::string_view>& AllowedParameters(FeatureType type) {
    using Names = std::vector<std::string_view>;
    static const Names kNone;

    switch (type) {
    case FeatureType::Box:
    case FeatureType::MoveFace: {
        static const Names kNames{param::kDx, param::kDy, param::kDz};
        return kNames;
    }
    case FeatureType::Cylinder: {
        static const Names kNames{param::kRadius, param::kHeight};
        return kNames;
    }
    case FeatureType::Fillet: {
        static const Names kNames{param::kRadius, param::kRadius2, param::kFlipped};
        return kNames;
    }
    case FeatureType::Sphere: {
        static const Names kNames{param::kRadius};
        return kNames;
    }
    case FeatureType::Cone:
    case FeatureType::LoftCircles: {
        static const Names kNames{param::kRadiusBottom, param::kRadiusTop, param::kHeight};
        return kNames;
    }
    case FeatureType::Torus: {
        static const Names kNames{param::kMajorRadius, param::kMinorRadius};
        return kNames;
    }
    case FeatureType::ExtrudeRect: {
        static const Names kNames{param::kWidth, param::kHeight, param::kDistance};
        return kNames;
    }
    case FeatureType::ExtrudeCircle: {
        static const Names kNames{param::kRadius, param::kDistance};
        return kNames;
    }
    case FeatureType::Chamfer: {
        static const Names kNames{param::kDistance, param::kDistance2, param::kAngleDeg, param::kFlipped};
        return kNames;
    }
    case FeatureType::ExtrudePolygon: {
        static const Names kNames{param::kDistance};
        return kNames;
    }
    case FeatureType::RevolveRect: {
        static const Names kNames{param::kWidth, param::kHeight, param::kAngleRadians};
        return kNames;
    }
    case FeatureType::PushPullFace:
    case FeatureType::OffsetFace: {
        static const Names kNames{param::kOffset};
        return kNames;
    }
    case FeatureType::Shell: {
        static const Names kNames{param::kThickness};
        return kNames;
    }
    case FeatureType::RotateFace: {
        static const Names kNames{param::kAngleDeg};
        return kNames;
    }
    case FeatureType::Hole: {
        static const Names kNames{param::kKind, param::kDiameter, param::kDepth, param::kThroughAll,
                                  param::kHeadDiameter, param::kHeadDepth, param::kHeadAngleDeg,
                                  param::kOffsetU, param::kOffsetV, param::kPointAngleDeg,
                                  param::kFlipped};
        return kNames;
    }
    case FeatureType::Thread: {
        static const Names kNames{param::kStandard, param::kPitch, param::kLength,
                                  param::kModeled, param::kLeftHanded, param::kFlipped};
        return kNames;
    }
    case FeatureType::Rib: {
        static const Names kNames{param::kLength, param::kThickness, param::kDepth, param::kAngleDeg};
        return kNames;
    }
    case FeatureType::Draft: {
        static const Names kNames{param::kAngleDeg, param::kAxis};
        return kNames;
    }
    case FeatureType::Sweep: {
        static const Names kNames{param::kRadius, param::kLength, param::kRise};
        return kNames;
    }
    case FeatureType::PatternRectangular: {
        static const Names kNames{param::kCountX, param::kSpacingX, param::kCountY, param::kSpacingY,
                                  param::kAxis, param::kAxis2};
        return kNames;
    }
    case FeatureType::PatternCircular: {
        static const Names kNames{param::kCount, param::kAngleDeg, param::kAxis};
        return kNames;
    }
    case FeatureType::Mirror: {
        static const Names kNames{param::kPlane};
        return kNames;
    }
    case FeatureType::WorkPlane: {
        static const Names kNames{param::kPlane, param::kOffset};
        return kNames;
    }
    case FeatureType::WorkAxis: {
        static const Names kNames{param::kAxis, param::kDx, param::kDy, param::kDz};
        return kNames;
    }
    case FeatureType::WorkPoint: {
        static const Names kNames{param::kDx, param::kDy, param::kDz};
        return kNames;
    }
    case FeatureType::Fastener: {
        static const Names kNames{param::kKind, param::kStandard, param::kDiameter, param::kLength,
                                  param::kOffsetU, param::kOffsetV};
        return kNames;
    }
    case FeatureType::Mate: {
        static const Names kNames{param::kKind, param::kOffset, param::kAngleDeg};
        return kNames;
    }
    case FeatureType::Joint: {
        static const Names kNames{param::kKind, param::kAngleDeg, param::kOffset};
        return kNames;
    }
    case FeatureType::SheetMetalFace: {
        static const Names kNames{param::kWidth, param::kLength, param::kThickness,
                                  param::kBendRadius, param::kKFactor, param::kFlipped};
        return kNames;
    }
    case FeatureType::SheetMetalContour: {
        static const Names kNames{param::kThickness, param::kWidth, param::kBendRadius, param::kKFactor,
                                  param::kSide, param::kSymmetric, param::kFlipped};
        return kNames;
    }
    case FeatureType::SheetMetalFold: {
        static const Names kNames{param::kAngleDeg, param::kBendRadius, param::kPosition, param::kFlipped,
                                  param::kOtherSide};
        return kNames;
    }
    case FeatureType::SheetMetalRip: {
        static const Names kNames{param::kGap};
        return kNames;
    }
    case FeatureType::SheetMetalCorner: {
        static const Names kNames{param::kKind, param::kGap};
        return kNames;
    }
    case FeatureType::SheetMetalConvert: {
        static const Names kNames{param::kThickness, param::kBendRadius, param::kKFactor, param::kGap,
                                  param::kFlipped};
        return kNames;
    }
    case FeatureType::SheetMetalPunch: {
        static const Names kNames{param::kKind, param::kLength, param::kWidth, param::kHeight, param::kFlipped};
        return kNames;
    }
    case FeatureType::SheetMetalRoll: {
        static const Names kNames{param::kAngleDeg, param::kAxisLine, param::kThickness, param::kBendRadius,
                                  param::kKFactor, param::kSide};
        return kNames;
    }
    case FeatureType::SheetMetalLoft: {
        static const Names kNames{param::kThickness, param::kBendRadius, param::kKFactor, param::kCount,
                                  param::kGap, param::kFlipped};
        return kNames;
    }
    case FeatureType::SheetMetalFlange: {
        static const Names kNames{param::kLength, param::kAngleDeg, param::kBendRadius, param::kFlipped,
                                  param::kPosition, param::kExtent, param::kWidth, param::kStartOffset,
                                  param::kEndOffset, param::kRelief, param::kReliefWidth,
                                  param::kReliefDepth, param::kMiterGap};
        return kNames;
    }
    case FeatureType::SheetMetalHem: {
        static const Names kNames{param::kKind, param::kLength, param::kGap, param::kRadius,
                                  param::kAngleDeg, param::kFlipped, param::kPosition, param::kExtent,
                                  param::kWidth, param::kStartOffset, param::kEndOffset, param::kRelief,
                                  param::kReliefWidth, param::kReliefDepth, param::kMiterGap};
        return kNames;
    }
    case FeatureType::LoftSurface: {
        static const Names kNames{param::kRadiusBottom, param::kRadiusTop, param::kHeight};
        return kNames;
    }
    case FeatureType::ExtendSurface: {
        static const Names kNames{param::kDistance};
        return kNames;
    }
    case FeatureType::OffsetSurface:
    case FeatureType::ExtendEdges: {
        static const Names kNames{param::kDistance};
        return kNames;
    }
    case FeatureType::RuledSurface: {
        static const Names kNames{param::kKind, param::kLength, param::kAngleDeg, param::kAxis,
                                  param::kFlipped, param::kOtherSide};
        return kNames;
    }
    case FeatureType::BoundaryPatch: {
        static const Names kNames{param::kTangent};
        return kNames;
    }
    case FeatureType::TrimSurface: {
        static const Names kNames{param::kPlane, param::kFlipped};
        return kNames;
    }
    case FeatureType::ThickenFace: {
        static const Names kNames{param::kThickness, param::kFlipped, param::kSymmetric};
        return kNames;
    }
    case FeatureType::Sketch: {
        static const Names kNames{param::kPlane, param::kOffset};
        return kNames;
    }
    case FeatureType::ExtrudeSketch: {
        static const Names kNames{param::kDistance, param::kSide, param::kDistance2,
                                  param::kExtent, param::kTaperDeg, param::kSurface};
        return kNames;
    }
    case FeatureType::RevolveSketch: {
        static const Names kNames{param::kAngleDeg, param::kAxisLine, param::kSurface};
        return kNames;
    }
    case FeatureType::SweepSketch: {
        static const Names kNames{param::kParallel, param::kSurface};
        return kNames;
    }
    case FeatureType::LoftSketch: {
        static const Names kNames{param::kRuled, param::kSurface};
        return kNames;
    }
    case FeatureType::RibSketch: {
        static const Names kNames{param::kThickness, param::kGrow, param::kFlipped};
        return kNames;
    }
    case FeatureType::CombineBodies: {
        static const Names kNames{param::kKeepTools};
        return kNames;
    }
    case FeatureType::SplitBody: {
        static const Names kNames{param::kPlane, param::kOffset, param::kKeep};
        return kNames;
    }
    case FeatureType::MoveBody: {
        static const Names kNames{param::kDx, param::kDy, param::kDz, param::kAxis, param::kAngleDeg};
        return kNames;
    }
    case FeatureType::ScaleBody: {
        static const Names kNames{param::kFactor};
        return kNames;
    }
    case FeatureType::PatternPath: {
        static const Names kNames{param::kCount, param::kSpacing, param::kParallel};
        return kNames;
    }
    case FeatureType::Coil: {
        static const Names kNames{param::kPitch, param::kTurns, param::kTaperDeg, param::kLeftHanded,
                                  param::kAxisLine};
        return kNames;
    }
    case FeatureType::Emboss: {
        static const Names kNames{param::kDepth, param::kEngrave};
        return kNames;
    }
    case FeatureType::Component: {
        static const Names kNames{param::kGrounded};
        return kNames;
    }
    case FeatureType::Constraint: {
        static const Names kNames{param::kKind, param::kOffset, param::kAngleDeg, param::kFlipped, param::kDriven,
                                  param::kSlideLimited, param::kSlideMin, param::kSlideMax,
                                  param::kTurnLimited, param::kTurnMin, param::kTurnMax};
        return kNames;
    }
    case FeatureType::SheetMetalUnfold:
    case FeatureType::SheetMetalRefold:
    case FeatureType::PatternSketch:
    case FeatureType::StitchSurfaces:
    case FeatureType::ReplaceFace:
    case FeatureType::Boolean:
    case FeatureType::DeleteFaces:
    case FeatureType::ImportedBody:
        return kNone;
    }
    return kNone;
}

bool IsKnownParameter(FeatureType type, std::string_view name) {
    const auto& names = AllowedParameters(type);
    return std::find(names.begin(), names.end(), name) != names.end();
}

BodyEffect BodyEffectOf(FeatureType type) {
    switch (type) {
    case FeatureType::Fillet:
    case FeatureType::Chamfer:
    case FeatureType::PushPullFace:
    case FeatureType::Shell:
    case FeatureType::DeleteFaces:
    case FeatureType::OffsetFace:
    case FeatureType::MoveFace:
    case FeatureType::RotateFace:
    case FeatureType::Hole:
    case FeatureType::Thread:
    case FeatureType::Rib:
    case FeatureType::Draft:
    case FeatureType::PatternRectangular:
    case FeatureType::PatternCircular:
    case FeatureType::Mirror:
    case FeatureType::Mate:
    case FeatureType::Joint:
    case FeatureType::SheetMetalFlange:
    case FeatureType::SheetMetalHem:
    case FeatureType::TrimSurface:
    case FeatureType::RibSketch:
    case FeatureType::CombineBodies:
    case FeatureType::MoveBody:
    case FeatureType::ScaleBody:
    case FeatureType::PatternSketch:
    case FeatureType::PatternPath:
    case FeatureType::Emboss:
    case FeatureType::SheetMetalFold:
    case FeatureType::SheetMetalRip:
    case FeatureType::SheetMetalCorner:
    case FeatureType::SheetMetalConvert:
    case FeatureType::SheetMetalUnfold:
    case FeatureType::SheetMetalRefold:
    case FeatureType::SheetMetalPunch:
    case FeatureType::ExtendEdges:
    case FeatureType::ReplaceFace:
        return BodyEffect::Changes;
    case FeatureType::WorkPlane:
    case FeatureType::WorkAxis:
    case FeatureType::WorkPoint:
    case FeatureType::Sketch:
    case FeatureType::Constraint:
        return BodyEffect::None;
    case FeatureType::Fastener:
    case FeatureType::BoundaryPatch:
    case FeatureType::ExtendSurface:
    case FeatureType::StitchSurfaces:
    case FeatureType::ThickenFace:
    case FeatureType::OffsetSurface:
    case FeatureType::RuledSurface:
    case FeatureType::SplitBody:
        return BodyEffect::AddsNew;
    case FeatureType::Box:
    case FeatureType::Cylinder:
    case FeatureType::Sphere:
    case FeatureType::Cone:
    case FeatureType::Torus:
    case FeatureType::ExtrudeRect:
    case FeatureType::ExtrudeCircle:
    case FeatureType::ExtrudePolygon:
    case FeatureType::RevolveRect:
    case FeatureType::LoftCircles:
    case FeatureType::Boolean:
    case FeatureType::Sweep:
    case FeatureType::SheetMetalFace:
    case FeatureType::LoftSurface:
    case FeatureType::ImportedBody:
    case FeatureType::ExtrudeSketch:
    case FeatureType::RevolveSketch:
    case FeatureType::SweepSketch:
    case FeatureType::LoftSketch:
    case FeatureType::Coil:
    case FeatureType::Component:
    case FeatureType::SheetMetalContour:
    case FeatureType::SheetMetalRoll:
    case FeatureType::SheetMetalLoft:
        return BodyEffect::Creates;
    }
    return BodyEffect::Creates;
}

} // namespace spark3d::document
