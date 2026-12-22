#pragma once

#include "spark3d/render/scene.hpp"

#include <memory>
#include <string>

namespace spark3d::render {

/// Turns a body into triangles that are fine enough for a close picture. The shape itself is not
/// changed. Fails when the shape has no faces.
[[nodiscard]] kernel::Result<std::shared_ptr<const Mesh>> MeshOfShape(const std::string& bodyId, const kernel::Shape& shape);

} // namespace spark3d::render
