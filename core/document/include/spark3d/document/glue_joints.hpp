#pragma once

#include "spark3d/document/command_session.hpp"

#include <optional>
#include <string>
#include <vector>

namespace spark3d::document {

/// What a GlueJoint feature says and how much glue it needs.
struct GlueJointFacts {
    std::string featureId;
    std::string glue;       // What the user called it
    double area = 0.0;      // mm2 where the two bodies are close enough
    double layer = 0.0;     // mm
    double volume = 0.0;    // mm3 of glue, with the usual surplus of the user
    double shearLoad = 0.0; // N, when it is loaded evenly along the joint. 0 when the strength is not known
};

/// The joint as it is now. Fails when a face or a body is gone.
[[nodiscard]] kernel::Result<GlueJointFacts> DescribeGlueJoint(const ICommandSession& session, const FeatureNode& joint);

/// How far apart the bodies may be to count as glued: twice the layer, but not less than 0.1 mm.
[[nodiscard]] double WidestGlueGap(double layer);

} // namespace spark3d::document
