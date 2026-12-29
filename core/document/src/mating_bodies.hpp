#pragma once

#include "feature_operations.hpp"
#include "spark3d/kernel/plastic_features.hpp"

#include <optional>
#include <vector>

// Features that shape the target body and, when there is one, the tool body that meets it.
namespace spark3d::document {

/// Changes the target body, and with it the tool body when `tool` is there.
[[nodiscard]] kernel::Result<FeatureOutcome> Apply(const FeatureNode& f, const FeatureContext& context,
                                                   const kernel::Result<kernel::BodyChange>& target,
                                                   const kernel::Result<kernel::BodyChange>* tool = nullptr,
                                                   const std::optional<kernel::Plane3>& parting = std::nullopt);

/// The points of the sketch, and which way the target body lies from its plane.
struct Places {
    std::vector<kernel::Vec3> points;
    kernel::Plane3 plane;
    kernel::Vec3 toTarget;
};
/// Without the points, for a sketch that has lines instead.
[[nodiscard]] kernel::Result<Places> MeetingOf(const FeatureNode& f, const FeatureContext& context);
[[nodiscard]] kernel::Result<Places> PlacesOf(const FeatureNode& f, const FeatureContext& context);

} // namespace spark3d::document
