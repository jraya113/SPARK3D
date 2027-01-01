#pragma once

#include "scene_body.hpp"
#include "spark3d/viewport/model_scene.hpp"

#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>

namespace spark3d::viewport {

/// The shape with its triangles where `copy` is.
[[nodiscard]] TopoDS_Shape MovedShape(const SharedLook& look, const kernel::Shape& copy);

/// Draws the part itself. `display` is from PrepareForDisplay or null. Null when the part cannot be drawn. For any thread.
[[nodiscard]] std::shared_ptr<const SharedLook> MakeLook(const kernel::Shape& original, const kernel::Shape& display);
/// What PrepareParts made for the part, or null.
[[nodiscard]] std::shared_ptr<const SharedLook> PreparedLook(const kernel::Shape& part);

/// Knows the parts that the document has several copies of.
class SharedLooks {
public:
    /// What the copies of a part have in common. The first one makes it.
    [[nodiscard]] std::shared_ptr<const SharedLook> Of(const BodyGeometry& body);
    /// Forgets the parts that no body uses any more.
    void DropUnused();
    /// The same for a preview, whose parts are kept for the next one, or for the bodies that it becomes.
    [[nodiscard]] std::vector<std::shared_ptr<const SharedLook>> StartPreview() { return std::exchange(latest_, {}); }
    void KeepForNext(std::shared_ptr<const SharedLook> look) { latest_.push_back(std::move(look)); }

private:
    std::vector<std::shared_ptr<const SharedLook>> latest_; // Of the last preview
    std::unordered_map<const kernel::ShapeImpl*, std::weak_ptr<const SharedLook>> known_; // By the original
};

} // namespace spark3d::viewport
