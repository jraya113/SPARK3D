#pragma once

#include "spark3d/document/document_types.hpp"

#include <string_view>
#include <vector>

namespace spark3d::document {

/// Names of the numeric feature parameters stored in FeatureNode::parameters.
/// Use these constants instead of string literals, so that a caller and the document cannot
/// silently disagree about a name.
namespace param {
inline constexpr char kDx[] = "dx";
inline constexpr char kDy[] = "dy";
inline constexpr char kDz[] = "dz";
inline constexpr char kWidth[] = "width";
inline constexpr char kHeight[] = "height";
inline constexpr char kDistance[] = "distance";
inline constexpr char kRadius[] = "radius";
inline constexpr char kRadiusBottom[] = "radiusBottom";
inline constexpr char kRadiusTop[] = "radiusTop";
inline constexpr char kMajorRadius[] = "majorRadius";
inline constexpr char kMinorRadius[] = "minorRadius";
inline constexpr char kAngleRadians[] = "angleRadians";
inline constexpr char kAngleDeg[] = "angleDeg";
inline constexpr char kOffset[] = "offset";
inline constexpr char kThickness[] = "thickness";
} // namespace param

/// Every parameter name that `type` reads. A name outside this list has no effect on the feature.
[[nodiscard]] const std::vector<std::string_view>& AllowedParameters(FeatureType type);

[[nodiscard]] bool IsKnownParameter(FeatureType type, std::string_view name);

} // namespace spark3d::document
