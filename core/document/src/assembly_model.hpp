#pragma once

#include "feature_operations.hpp"
#include "spark3d/assembly/constraint_solver.hpp"
#include "spark3d/document/assembly_state.hpp"
#include "spark3d/document/mechanism.hpp"

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::document {

/// The components and constraints of a document as the solver sees them.
class AssemblyModel {
public:
    /// `findBody` gives the bodies that were modeled in this document. They hold still.
    AssemblyModel(const std::vector<FeatureNode>& features, const std::function<BodyView(std::string_view)>& findBody);

    /// True when a constraint holds on to a body that was modeled in the document, so that the bodies
    /// have to be there first.
    [[nodiscard]] static bool NeedsBodies(const std::vector<FeatureNode>& features);

    void Solve();
    /// The components that are not where the document has them.
    [[nodiscard]] std::vector<ComponentPlace> Moved() const;
    /// The constraints that do not hold, with the reason.
    [[nodiscard]] std::map<std::string, std::string> Errors() const;
    /// How two linked joints stand to each other. Nothing for other constraints.
    [[nodiscard]] std::optional<double> PhaseOf(std::string_view featureId) const;
    /// Where the parts of new groups and as-built joints were to each other. See FeatureNode::frames.
    [[nodiscard]] const std::map<std::string, std::vector<kernel::Plane3>>& NewFrames() const { return newFrames_; }
    [[nodiscard]] AssemblyState State() const;
    [[nodiscard]] Mechanism AsMechanism() const;
    /// Null when the body is no component or cannot move.
    [[nodiscard]] static std::shared_ptr<ComponentDrag> Drag(std::shared_ptr<AssemblyModel> model,
                                                             std::string_view bodyId, const kernel::Vec3& grabbed);
    /// Null when the constraint does not hold on to a part that can move.
    [[nodiscard]] static std::shared_ptr<ConstraintDrive> Drive(std::shared_ptr<AssemblyModel> model, const FeatureNode& constraint,
                                                                assembly::DrivenValue what, bool stopAtContact);

private:
    friend class ConstraintReading; // Makes the constraints of an assembly from its features
    struct Part {
        std::string featureId; // Empty for what was modeled in the document
        std::string bodyId;
        kernel::Plane3 start{};
        std::shared_ptr<const ComponentPart> source;
        kernel::Shape shape{}; // In its own coordinates
    };
    struct Constraint {
        std::string featureId;
        bool isJoint = false;
        std::string error{};              // Of the faces, before the solver
        std::optional<std::size_t> index{}; // In the solver
        std::size_t second = 0;           // The part that was joined to the first one
        kernel::Vec3 axis{};              // In that part. Zero when there is none
        bool isExact = false;             // A bolt or a pin, not just a face
    };
    class Contacts;
    class Pull;
    class Driver;

    std::vector<Part> parts_;
    std::vector<Constraint> constraints_;
    std::map<std::string, std::string> names_; // Of the constraints, by their features
    std::map<std::string, std::vector<kernel::Plane3>> newFrames_;
    std::vector<std::vector<std::size_t>> contactSets_;
    std::unique_ptr<assembly::ConstraintSolver> solver_;
};

} // namespace spark3d::document
