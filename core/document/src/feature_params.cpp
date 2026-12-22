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
    case FeatureType::Sphere:
    case FeatureType::Fillet: {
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
    case FeatureType::ExtrudePolygon:
    case FeatureType::Chamfer: {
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
    case FeatureType::Boolean:
    case FeatureType::DeleteFaces:
        return kNone;
    }
    return kNone;
}

bool IsKnownParameter(FeatureType type, std::string_view name) {
    const auto& names = AllowedParameters(type);
    return std::find(names.begin(), names.end(), name) != names.end();
}

} // namespace spark3d::document
