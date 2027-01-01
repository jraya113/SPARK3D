#pragma once

#include "body_record.hpp"

#include <vector>

namespace spark3d::document {

// The names of the faces and edges that a Shell makes. Private to core/document.
//
// New faces get numbers in the order in which the kernel lists them. That order can change with the size of the part, and
// a hole would then jump to another wall. So a Shell keeps which face lies behind each wall, see FeatureNode::madeNames.

/// Gives the walls of the Shell `f`, which has just changed `before` into `body`, the names that they had at the last
/// rebuild, and keeps those that are new.
void KeepWallNames(FeatureNode& f, const BodyRecord& before, BodyRecord& body);

/// Takes the names from the finished bodies of a file whose Shells do not keep them yet. True when it found some. A wall
/// whose outside is gone keeps the name by its order.
bool ReadWallNames(std::vector<FeatureNode>& features, const std::vector<BodyRecord>& bodies);

} // namespace spark3d::document
