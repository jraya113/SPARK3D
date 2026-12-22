#pragma once

#include "spark3d/document/document_types.hpp"

#include <map>
#include <string>
#include <vector>

namespace spark3d::document {

struct ParameterBinding {
    std::string featureId;
    std::string paramName;
    std::string globalParamName;
};

/// Everything that a saved document holds. The bodies are not in it: loading rebuilds them from
/// the features, which gives every face and edge the same ID again.
struct DocumentState {
    std::vector<FeatureNode> features;
    std::map<std::string, std::string> parameterExpressions;
    std::vector<ParameterBinding> parameterBindings;
    std::vector<BoundaryGroupBinding> boundaryGroups;
    int nextFeatureNum = 1;
    int nextBodyNum = 1;
    /// Volume of each body when it was saved, to notice when a rebuild gives another shape.
    std::map<std::string, double> bodyVolumes;
    /// Settings that the document keeps for the user interface, such as the material.
    std::map<std::string, std::string> properties;
};

} // namespace spark3d::document
