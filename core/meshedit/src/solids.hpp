#pragma once

// The Manifold library, which only this module uses.

#include "spark3d/meshedit/distance_field.hpp"
#include "spark3d/meshedit/mesh_edit.hpp"

#include <manifold/manifold.h>

#include <string>

namespace spark3d::meshedit {

/// Fails with a text that says what to do when the mesh is not closed.
[[nodiscard]] Result<manifold::Manifold> ToManifold(const Triangles& mesh);
[[nodiscard]] Result<Triangles> FromManifold(const manifold::Manifold& solid, const std::string& whenEmpty);

/// The space deeper than `depth` inside of a mesh. A negative depth reaches outside.
[[nodiscard]] Result<manifold::Manifold> LevelOf(const DistanceField& field, double length, double depth);

} // namespace spark3d::meshedit
