#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <TopoDS_Shape.hxx>

#include <optional>
#include <vector>

// Private to core/kernel: what Shell needs beside the hollowing of the library.
namespace spark3d::kernel::detail {

/// A body whose neighbouring faces in one plane or round surface are one face, and likewise its edges.
struct MergedBody {
    Shape shape;
    TopologyHistory history; // From the body before
};

/// Joining bodies leaves their flat sides in pieces, and the library cannot hollow out many of those.
/// `groups` says for each face what the command does with it: faces with different numbers stay
/// apart. Nothing when nothing could be merged.
[[nodiscard]] std::optional<MergedBody> MergeFaces(const Shape& body, const std::vector<int>& groups);

/// The faces that these became, each once.
[[nodiscard]] std::vector<int> FacesAfter(const MergedBody& merged, const std::vector<int>& faces);

/// The closed surface at this distance from the body, as a solid. Null when the library cannot make it.
[[nodiscard]] TopoDS_Shape OffsetSolid(const TopoDS_Shape& body, double distance);

/// A body with walls all around and a hollow space that no face opens. A negative thickness puts the
/// walls inside the body, a positive one around it.
[[nodiscard]] Result<Shape> HollowWithoutOpening(const TopoDS_Shape& body, double thickness, TopologyHistory* history);

} // namespace spark3d::kernel::detail
