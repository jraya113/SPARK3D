#pragma once

#include <string>

namespace spark3d::document {

// What a feature says when a face or an edge that it works on is not there. The IDs mean nothing to people.
// Sizes that change can make one vanish, and the name of the feature comes in front of these sentences.

inline std::string FaceMissing(const std::string& id) {
    return id.empty() ? "Select a face first" : "A face that this feature works on is gone. Edit the feature and select its faces again";
}

inline std::string EdgeMissing(const std::string& id) {
    return id.empty() ? "Select an edge first" : "An edge that this feature works on is gone. Edit the feature and select its edges again";
}

} // namespace spark3d::document
