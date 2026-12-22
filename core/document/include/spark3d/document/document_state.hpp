#pragma once

#include "spark3d/document/animation.hpp"
#include "spark3d/document/configuration_table.hpp"
#include "spark3d/document/design_rules.hpp"
#include "spark3d/document/document_types.hpp"

#include <map>
#include <string>
#include <vector>

namespace spark3d::document {

/// Everything that a saved document holds. The bodies are not in it: loading rebuilds them from
/// the features, which gives every face and edge the same ID again.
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
};

} // namespace spark3d::document
