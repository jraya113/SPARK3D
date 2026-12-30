#pragma once

#include "spark3d/document/command_session.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace spark3d::document {

/// The one value of the history that moves a face, such as the distance of the extrusion whose end it is.
struct PullTarget {
    std::string bodyId;
    std::string featureId;
    std::string parameter; // Of the feature, or "dimension:7" for the dimension with this ID in a sketch
    double value = 0.0;    // As it is now, in mm
    double rate = 1.0;     // How far the face goes out of the body for each mm more
    bool isSigned = false; // The value may be 0 or less

    [[nodiscard]] double ValueAfter(double pull) const { return value + pull / rate; }
    [[nodiscard]] double PullTo(double newValue) const { return (newValue - value) * rate; }
};

/// Finds that value by trying it on a copy of the document. Nothing when no single value moves the face
/// alone: for an imported body, a side without a dimension, or a dimension that shifts the whole shape.
[[nodiscard]] std::optional<PullTarget> FindPullTarget(const ICommandSession& session, std::string_view bodyId, std::string_view faceId);

/// Moves the face out of the body by `pull`, in one undo step. A value that comes from a formula keeps
/// it, with the difference added.
CommandResult PullFace(ICommandSession& session, const PullTarget& target, double pull);

/// The bodies as PullFace would leave them.
[[nodiscard]] kernel::Result<FeaturePreview> PreviewPull(const ICommandSession& session, const PullTarget& target, double pull);

} // namespace spark3d::document
