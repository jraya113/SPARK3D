#pragma once

#include "spark3d/assembly/constraint_types.hpp"
#include "spark3d/document/document_types.hpp"

#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::document {

/// Where a component is, or would be.
struct ComponentPlace {
    std::string featureId;
    std::string bodyId;
    kernel::Plane3 place{}; // As FeatureNode::plane
};

/// How the parts of an assembly can move now.
struct AssemblyState {
    /// By the ID of the Component feature: in how many ways it can still move, from 0 to 6.
    std::map<std::string, int> freedom;
    /// By the ID of the Constraint feature, for the joints among them.
    std::map<std::string, assembly::JointPosition> joints;
    /// By the ID of the Component feature: the line along which it is put in, from its constraints.
    std::map<std::string, kernel::Vec3> axes;
};

/// Moves a component by a point on it, together with the parts that are joined to it. The document
/// does not change: pass the last places to SetComponentPlaces when the user lets go.
class ComponentDrag {
public:
    ComponentDrag() = default;
    virtual ~ComponentDrag() = default;
    ComponentDrag(const ComponentDrag&) = delete;
    ComponentDrag& operator=(const ComponentDrag&) = delete;
    ComponentDrag(ComponentDrag&&) = delete;
    ComponentDrag& operator=(ComponentDrag&&) = delete;

    /// Brings the point as near to `target` as the constraints let it. Returns every component that
    /// is not where it was when the drag began.
    /// Parts of a contact set stop when they touch.
    virtual std::vector<ComponentPlace> To(const kernel::Vec3& target) = 0;

    /// The bodies of two parts, one of which stopped the other one in the last step.
    [[nodiscard]] virtual std::optional<std::pair<std::string, std::string>> StoppedBy() const = 0;
    /// Parts of a contact set that ran into each other before the drag began. They do not stop each other.
    [[nodiscard]] virtual std::vector<std::pair<std::string, std::string>> OverlappedBefore() const = 0;
};

} // namespace spark3d::document
