#include "print_features.hpp"

#include "spark3d/document/feature_params.hpp"

namespace spark3d::document {

const std::vector<std::string_view>& PrintFeatureParameters(FeatureType type) {
    using Names = std::vector<std::string_view>;
    static const Names kNone;
    switch (type) {
    case FeatureType::Teardrop: {
        static const Names kNames{param::kKind, param::kAxis, param::kFlipped, param::kSmallest};
        return kNames;
    }
    case FeatureType::Knurl: {
        static const Names kNames{param::kKind, param::kPitch, param::kDepth, param::kAngleDeg};
        return kNames;
    }
    case FeatureType::Lightening: {
        static const Names kNames{param::kKind, param::kWidth, param::kWall, param::kMargin, param::kRadius,
                                  param::kDepth};
        return kNames;
    }
    case FeatureType::BoltPocket: {
        static const Names kNames{param::kFlipped, param::kOffset, param::kDiameter, param::kHeadDiameter,
                                  param::kHeight, param::kDepth, param::kOpening, param::kAngleDeg,
                                  param::kClearance};
        return kNames;
    }
    case FeatureType::TwistLock: {
        static const Names kNames{param::kKind, param::kFlipped, param::kOffset, param::kDiameter, param::kCount,
                                  param::kWidth, param::kReach, param::kHeight, param::kStartOffset, param::kTurnDeg,
                                  param::kAngleDeg, param::kClearance};
        return kNames;
    }
    case FeatureType::EdgeJoint: {
        static const Names kNames{param::kKind, param::kMakes, param::kFlipped, param::kOffset, param::kCount,
                                  param::kWidth, param::kHeight, param::kThickness, param::kAngleDeg,
                                  param::kClearance};
        return kNames;
    }
    case FeatureType::BodyJoint: {
        static const Names kNames{param::kKind, param::kCount, param::kWidth, param::kAngleDeg, param::kDepth,
                                  param::kDiameter, param::kTurnDeg, param::kClearance};
        return kNames;
    }
    case FeatureType::PrintHinge: {
        static const Names kNames{param::kLength, param::kCount, param::kDiameter, param::kInnerDiameter,
                                  param::kWidth, param::kThickness, param::kClearance, param::kAxis, param::kOffset,
                                  param::kOffsetU, param::kOffsetV, param::kTurnDeg, param::kFlipped};
        return kNames;
    }
    case FeatureType::SplitForBed: {
        static const Names kNames{param::kWidth, param::kLength, param::kHeight, param::kAxis, param::kDiameter,
                                  param::kDepth, param::kClearance};
        return kNames;
    }
    case FeatureType::FitCoupon: {
        static const Names kNames{param::kKind, param::kDiameter, param::kShift, param::kSpacing, param::kCount,
                                  param::kThickness, param::kAxis, param::kOffset, param::kOffsetU, param::kOffsetV,
                                  param::kTurnDeg, param::kFlipped};
        return kNames;
    }
    default: return kNone;
    }
}

} // namespace spark3d::document
