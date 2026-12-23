#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <vector>

namespace spark3d::kernel {

/// Faces of a body laid out flat, for a sticker, a piece of leather or a blank.
struct Unwrapped {
    Shape shape; // One flat face, or several that share edges
    double area = 0.0;
    double sourceArea = 0.0;
    /// The share by which a length changes at the worst place, such as 0.03. Planes, cylinders and
    /// cones lie flat without any.
    double largestStretch = 0.0;
};

/// Lays faces that hang together out flat on `place`, also doubly curved ones. The middle of the first
/// face comes to the origin of `place`, and the U direction of its surface runs along `xDir`: the one
/// in its middle, or the mean over a face that is doubly curved. Seen against the normal of `place`,
/// the result looks like the faces seen from outside the body. Faces are named by their index in the
/// body.
///
/// Planes, cylinders and cones lie flat exactly and stay one flat face each, beside the neighbor they
/// share an edge with. A full cylinder or cone is cut at its seam, and a ring of faces where it would
/// close. Anything else becomes one face that stretches as little as it can. Faces that go all the way
/// around, like a whole sphere, or that would lie on top of each other when flat, are refused.
[[nodiscard]] Result<Unwrapped> UnwrapFaces(const Shape& body, const std::vector<int>& faces, const Plane3& place);

} // namespace spark3d::kernel
