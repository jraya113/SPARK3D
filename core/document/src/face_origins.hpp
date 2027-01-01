#pragma once

#include "body_record.hpp"
#include "feature_operations.hpp"

#include <span>
#include <vector>

namespace spark3d::document {

// What the new faces of a feature come from, so that they keep their names when the part changes its size. Private to
// core/document. See kept_names.hpp for why.
//
// A face that an extrusion or a turned sketch makes comes from a curve of the sketch, or is one of its two ends. A face of
// a hole comes from the point that it is drilled at. For the other features it is a face of what they join or cut away.

/// Gives the faces and edges that `f` has just made on `body` the names that they had at the last rebuild, and keeps those
/// that are new. `earlier` has the sketch of the feature, and `steps` what it joined or cut away.
void KeepOrigins(FeatureNode& f, std::span<const FeatureNode> earlier, const std::vector<ToolStep>& steps, BodyRecord& body);

/// The same for a feature that joins or cuts with another body, whose faces have names already.
void KeepToolNames(FeatureNode& f, const BodyRecord& tool, BodyRecord& body);

/// Takes the names from the finished bodies of a file whose features do not keep them yet. True when it found some. It
/// knows the features that come from a sketch. The others start to keep their names at their next rebuild.
bool ReadOrigins(std::vector<FeatureNode>& features, const std::vector<BodyRecord>& bodies);

} // namespace spark3d::document
