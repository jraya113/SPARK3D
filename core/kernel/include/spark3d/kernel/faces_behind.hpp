#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <compare>
#include <vector>

namespace spark3d::kernel {

struct FaceBehind {
    int face = -1;
    bool looksSameWay = false; // Out of the body to the same side, as for a wall that was added on the outside
    friend auto operator<=>(const FaceBehind&, const FaceBehind&) = default;
};

/// For each of `faces` of `made`, the faces of `from` that lie behind it, straight through the material and at most `reach` away, such as
/// the outside of a wall behind its inside. Of several that lie behind one place, only the nearest in `allowed` counts,
/// with those that meet it at an edge there.
/// `allowed` and what is found are sorted, and all faces are given by their index.
[[nodiscard]] std::vector<std::vector<FaceBehind>> FacesBehind(const Shape& made, const std::vector<int>& faces, const Shape& from,
                                                               const std::vector<int>& allowed, double reach);

/// The face of `body` on which each place lies, by its index, or -1 for a place that lies on none.
[[nodiscard]] std::vector<int> FacesAt(const Shape& body, const std::vector<SurfacePlace>& places);

/// The faces at each edge, by their index, sorted.
[[nodiscard]] std::vector<std::vector<int>> FacesAtEdges(const Shape& shape);

} // namespace spark3d::kernel
