#pragma once

#include "spark3d/document/animation.hpp"
#include "spark3d/document/configuration_table.hpp"
#include "spark3d/document/design_rules.hpp"
#include "spark3d/document/document_types.hpp"

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace spark3d::document {

struct FinishedBodies; // Private to this module

/// Everything that a saved document holds. The features are what counts: without `finished`, or when
/// they no longer fit to it, loading rebuilds the bodies, which gives every face and edge the same ID
/// again.
struct DocumentState {
    std::vector<FeatureNode> features;
    std::map<std::string, std::string> parameterExpressions;
    std::vector<BoundaryGroupBinding> boundaryGroups;
    int nextFeatureNum = 1;
    int nextBodyNum = 1;
    /// Volume of each body when it was saved, to notice when a rebuild gives another shape.
    std::map<std::string, double> bodyVolumes;
    ConfigurationTable configurations;
    std::vector<DesignRule> rules;
    /// Texts of other parts of the program by name, see ICommandSession::Record.
    std::map<std::string, std::string> records;
    Animation animation;
    /// Settings that the document keeps for the user interface, such as the material.
    std::map<std::string, std::string> properties;
    /// The bodies that the features made, so that opening the document does not have to make them again.
    /// Null for a document that was not in a session. Those of an assembly only go into its file, for programs that show
    /// it. Whoever changes the features can leave it, because it is only used with the features it was made from.
    std::shared_ptr<const FinishedBodies> finished;
};

} // namespace spark3d::document
