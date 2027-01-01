#include "spark3d/kernel/faces_behind.hpp"

#include "kernel_helpers.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <BRepGProp_Face.hxx>
#include <IntCurvesFace_ShapeIntersector.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Dir.hxx>
#include <gp_Lin.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cstddef>
#include <optional>
#include <set>

namespace spark3d::kernel {

using namespace detail;

namespace {

/// Whether the face looks out of its body against the direction of the line there.
bool LooksAgainst(const TopoDS_Face& face, double u, double v, const gp_Lin& line) {
    gp_Pnt at;
    gp_Vec normal;
    BRepGProp_Face(face).Normal(u, v, at, normal);
    return normal.Dot(gp_Vec(line.Direction())) < 0.0;
}

std::optional<FaceBehind> NearestBehind(IntCurvesFace_ShapeIntersector& through, const SurfacePlace& place, const ShapeMap& known,
                                        const std::vector<int>& allowed, double reach) {
    constexpr double kTolerance = 1.0e-3; // Offsets of free surfaces are not exact.
    const gp_Lin line(ToPoint(place.at), gp_Dir(-place.normal.x, -place.normal.y, -place.normal.z));
    through.Perform(line, -kTolerance, reach + kTolerance);
    std::optional<FaceBehind> nearest;
    double distance = 0.0;
    for (int i = 1; through.IsDone() && i <= through.NbPnt(); ++i) {
        const int index = known.FindIndex(through.Face(i)) - 1;
        if (std::ranges::binary_search(allowed, index) && (!nearest || through.WParameter(i) < distance)) {
            // The line runs into the body, so it goes in through a face that looks the same way.
            nearest = FaceBehind{index, LooksAgainst(through.Face(i), through.UParameter(i), through.VParameter(i), line)};
            distance = through.WParameter(i);
        }
    }
    return nearest;
}

} // namespace

std::vector<std::vector<FaceBehind>> FacesBehind(const Shape& made, const std::vector<int>& faces, const Shape& from,
                                                 const std::vector<int>& allowed, double reach) {
    std::vector<std::vector<FaceBehind>> out(faces.size());
    try {
        ShapeMap known;
        TopExp::MapShapes(UnwrapShape(from), TopAbs_FACE, known);
        IntCurvesFace_ShapeIntersector through;
        through.Load(UnwrapShape(from), 1.0e-6);
        for (std::size_t i = 0; i < faces.size(); ++i) {
            auto places = KernelAdapter::SampleFace(made, faces[i], 3);
            if (places.empty()) {
                places = KernelAdapter::SampleFace(made, faces[i], 9); // A narrow face around a large opening
            }
            std::set<FaceBehind> found;
            for (const SurfacePlace& place : places) {
                if (const auto nearest = NearestBehind(through, place, known, allowed, reach)) {
                    found.insert(*nearest);
                }
            }
            out[i].assign(found.begin(), found.end());
        }
    } catch (const Standard_Failure&) {
        out.assign(faces.size(), {}); // The caller then goes by the order of the faces.
    }
    return out;
}

std::vector<std::vector<int>> FacesAtEdges(const Shape& shape) {
    ShapeMap faces;
    ShapeMap edges;
    NCollection_IndexedDataMap<TopoDS_Shape, ShapeList, TopTools_ShapeMapHasher> beside;
    TopExp::MapShapes(UnwrapShape(shape), TopAbs_FACE, faces);
    TopExp::MapShapes(UnwrapShape(shape), TopAbs_EDGE, edges);
    TopExp::MapShapesAndAncestors(UnwrapShape(shape), TopAbs_EDGE, TopAbs_FACE, beside);
    std::vector<std::vector<int>> out;
    for (int i = 1; i <= edges.Extent(); ++i) {
        std::set<int> around;
        if (const ShapeList* found = beside.Seek(edges(i))) {
            for (const TopoDS_Shape& face : *found) {
                around.insert(faces.FindIndex(face) - 1);
            }
        }
        out.emplace_back(around.begin(), around.end());
    }
    return out;
}

} // namespace spark3d::kernel
