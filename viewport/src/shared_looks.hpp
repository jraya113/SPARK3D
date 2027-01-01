#pragma once

#include "scene_body.hpp"
#include "spark3d/viewport/model_scene.hpp"

#include <memory>
#include <unordered_map>

namespace spark3d::viewport {

/// Knows the parts that the document has several copies of.
class SharedLooks {
public:
    /// What the copies of a part have in common. The first one makes it.
    [[nodiscard]] std::shared_ptr<const SharedLook> Of(const BodyGeometry& body);
    /// Forgets the parts that no body uses any more.
    void DropUnused();

private:
    std::unordered_map<const kernel::ShapeImpl*, std::weak_ptr<const SharedLook>> known_; // By the original
};

} // namespace spark3d::viewport
