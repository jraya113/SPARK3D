#include "slivers.hpp"

#include "kernel_helpers.hpp"

#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>

#include <cmath>

namespace spark3d::kernel::detail {

bool HasSlivers(const TopoDS_Shape& shape) {
    for (TopExp_Explorer face(shape, TopAbs_FACE); face.More(); face.Next()) {
        ShapeMap edges;
        TopExp::MapShapes(face.Current(), TopAbs_EDGE, edges);
        if (edges.Extent() > 6) {
            continue;
        }
        GProp_GProps border;
        BRepGProp::LinearProperties(face.Current(), border);
        GProp_GProps inside;
        BRepGProp::SurfaceProperties(face.Current(), inside);
        if (inside.Mass() < 0.5 * kNearly * border.Mass()) {
            return true;
        }
    }
    return false;
}

bool IsCleaner(const TopoDS_Shape& second, const TopoDS_Shape& first) {
    const double volume = VolumeOf(first);
    return !HasSlivers(second) && std::abs(VolumeOf(second) - volume) <= 1.0e-6 * std::abs(volume);
}

} // namespace spark3d::kernel::detail
