#pragma once

#include "spark3d/bim/bim_types.hpp"

#include <optional>
#include <unordered_map>

namespace spark3d::bim {

/// Finds out how far parts reach into each other. It keeps the shapes that it has prepared, so the parts have to stay
/// where they are in memory while it is used.
class OverlapFinder {
public:
    /// The bounds of the space that both parts fill, or nothing when they are apart or only touch. Parts that reach
    /// less than a millimeter into each other count as touching.
    [[nodiscard]] std::optional<Aabb3> Find(const IfcElement& a, const IfcElement& b);

private:
    const ElementMesh& ShrunkOf(const IfcElement& element);

    std::unordered_map<const IfcElement*, ElementMesh> shrunk_;
};

} // namespace spark3d::bim
