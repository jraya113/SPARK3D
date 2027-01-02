#pragma once

#include "spark3d/mbd/annotations.hpp"

#include <string>
#include <vector>

// What has changed on the model between two revisions of a part, apart from its shape.
namespace spark3d::mbd {

struct AnnotationChange {
    enum class Kind { Added,
                      Removed,
                      Changed,
                      Elsewhere }; // Says the same about another face
    Kind kind = Kind::Changed;
    int before = 0; // The ID in the earlier revision, or 0
    int after = 0;  // In the later one. Both are 0 for what is about the whole part
    std::string was;
    std::string is;
};

/// Of two revisions of one document. Where the annotations stand beside the part does not count. Sizes that have changed
/// because the part did are changes too.
[[nodiscard]] std::vector<AnnotationChange> CompareAnnotations(const AnnotationSet& before, const PartFeatures& partBefore,
                                                               const AnnotationSet& after, const PartFeatures& partAfter);

} // namespace spark3d::mbd
