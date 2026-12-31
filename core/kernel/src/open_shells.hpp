#pragma once

#include "occt_helpers.hpp"
#include "spark3d/kernel/kernel_types.hpp"
#include "time_limit.hpp"

#include <TopoDS_Shape.hxx>

// Private to core/kernel: hollow bodies with open faces.
namespace spark3d::kernel::detail {

inline constexpr const char* kNoWalls =
    "These walls cannot be made on this body. Try another thickness or other faces. If the body has a modeled thread, "
    "use Shell before the thread is cut";

inline constexpr const char* kNoRoomInside = "The wall is too thick for this body, so no room is left inside. Enter a thinner wall";

inline constexpr const char* kLoose =
    "The walls would fall into loose pieces when these faces are open. Leave a face closed that holds them together";

inline constexpr const char* kTooLong =
    "It takes too long to make these walls. Use Shell before small details such as teeth, threads or patterns are added";

/// Walls along the faces of `body` that are not in `open`. A negative thickness puts them inside the body, a positive one
/// around it. Refused when the library only makes walls that are not right.
[[nodiscard]] Result<Shape> HollowThrough(const TopoDS_Shape& body, const ShapeMap& open, double thickness, TopologyHistory* history,
                                          TimeLimit& limit);

} // namespace spark3d::kernel::detail
