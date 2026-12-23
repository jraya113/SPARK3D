#pragma once

#include "spark3d/document/document_state.hpp"

#include <map>
#include <string>
#include <vector>

namespace spark3d::document {

/// A place that a constraint holds on to.
struct ConstraintSide {
    std::string bodyId;
    std::string itemId; // A face, an edge or a joint origin
};

/// A constraint between a part that is copied and one that is not.
struct OutsideConstraint {
    std::string featureId;
    std::string name;
    ConstraintSide outside; // On the part that is not copied
};

/// The constraints that hold these parts to others. A copy needs a new place for each of them.
[[nodiscard]] std::vector<OutsideConstraint> OutsideConstraints(const std::vector<FeatureNode>& features,
                                                                const std::vector<std::string>& bodyIds);

/// Copies of placed parts, moved by `offset`, with the constraints, joints, links, groups and joint
/// origins among them. Those to other parts are copied only when `outside` has a new place for them,
/// by the ID of the constraint. Pass the result to AddFeatures.
[[nodiscard]] std::vector<FeatureNode> CopyWithConstraints(const DocumentState& state, const std::vector<std::string>& bodyIds,
                                                           const kernel::Vec3& offset,
                                                           const std::map<std::string, ConstraintSide>& outside = {});

} // namespace spark3d::document
