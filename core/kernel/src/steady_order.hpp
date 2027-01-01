#pragma once

#include "kernel_helpers.hpp"

#include <TopAbs_ShapeEnum.hxx>
#include <TopExp.hxx>
#include <TopoDS_Shape.hxx>

#include <vector>

// Private to core/kernel: shapes whose faces are always listed in the same order.
namespace spark3d::kernel::detail {

/// The same faces, listed in the order of `known`, and then the others by the faces beside them and by their place. Gives
/// back shapes that are not a solid, a shell or a compound of them as they are, and all shapes while LibraryFaceOrder is on.
[[nodiscard]] TopoDS_Shape ListedLike(const TopoDS_Shape& made, const std::vector<TopoDS_Shape>& known);

/// An offset of `body` by the library. It lists the faces in another order each time, because it sorts them by their
/// places in memory. The names of faces and edges come from that order, so without this, a later feature would be on
/// another face after each rebuild.
template <typename Offset>
[[nodiscard]] TopoDS_Shape OffsetInSteadyOrder(const TopoDS_Shape& body, Offset& offset) {
    std::vector<TopoDS_Shape> known;
    ShapeMap faces;
    TopExp::MapShapes(body, TopAbs_FACE, faces);
    for (int i = 1; i <= faces.Extent(); ++i) {
        known.push_back(faces(i)); // A wall keeps the faces of the body.
    }
    for (const TopAbs_ShapeEnum type : {TopAbs_FACE, TopAbs_EDGE, TopAbs_VERTEX}) {
        ShapeMap parts;
        TopExp::MapShapes(body, type, parts);
        for (int i = 1; i <= parts.Extent(); ++i) {
            for (const TopoDS_Shape& image : offset.Generated(parts(i))) {
                known.push_back(image);
            }
        }
    }
    return ListedLike(offset.Shape(), known);
}

} // namespace spark3d::kernel::detail
