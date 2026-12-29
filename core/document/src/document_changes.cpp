#include "spark3d/document/document_changes.hpp"

#include <algorithm>

namespace spark3d::document {

FeaturePreview PreviewOfChanges(const ICommandSession& before, const ICommandSession& after) {
    FeaturePreview preview;
    preview.type = FeatureType::ExtrudeSketch; // Any that makes a solid
    const auto old = before.ListBodies();
    const auto now = after.ListBodies();
    for (const auto& body : now) {
        const auto shape = after.GetBodyShape(body.id);
        const auto was = before.GetBodyShape(body.id);
        // A copy shares the shapes that nobody has changed.
        if (shape && !(was && was.value.Impl() == shape.value.Impl())) {
            preview.bodies.push_back({body.id, shape.value});
        }
    }
    for (const auto& body : old) {
        if (std::none_of(now.begin(), now.end(), [&](const auto& other) { return other.id == body.id; })) {
            preview.removedBodyIds.push_back(body.id);
        }
    }
    return preview;
}

} // namespace spark3d::document
