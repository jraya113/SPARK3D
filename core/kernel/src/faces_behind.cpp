#include "spark3d/kernel/faces_behind.hpp"

#include "kernel_helpers.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <BRepGProp_Face.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRep_Tool.hxx>
#include <IntCurvesFace_ShapeIntersector.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <TopoDS_Vertex.hxx>
#include <gp_Dir.hxx>
#include <gp_Lin.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <set>
#include <utility>
#include <vector>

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

using FacesBeside = NCollection_IndexedDataMap<TopoDS_Shape, ShapeList, TopTools_ShapeMapHasher>;

/// The body in which the faces are looked for
struct Known {
    IntCurvesFace_ShapeIntersector through;
    ShapeMap faces;
    FacesBeside atEdges;
    std::vector<int> allowed; // Sorted

    Known(const TopoDS_Shape& body, std::vector<int> indices) : allowed(std::move(indices)) {
        TopExp::MapShapes(body, TopAbs_FACE, faces);
        TopExp::MapShapesAndAncestors(body, TopAbs_EDGE, TopAbs_FACE, atEdges);
        through.Load(body, 1.0e-6);
    }

    [[nodiscard]] std::optional<int> Allowed(const TopoDS_Shape& face) const {
        const int index = faces.FindIndex(face) - 1;
        return std::ranges::binary_search(allowed, index) ? std::optional(index) : std::nullopt;
    }
};

constexpr double kTolerance = 1.0e-3; // Offsets of free surfaces are not exact.

/// The faces that meet `face` at an edge through this place. A rounded strip around an edge lies over that edge with every
/// point, and rounding errors alone would decide which of its two faces the line hits.
std::set<int> MeetingAt(const gp_Pnt& at, const TopoDS_Face& face, const Known& known) {
    std::set<int> out;
    const TopoDS_Vertex place = BRepBuilderAPI_MakeVertex(at);
    for (TopExp_Explorer edge(face, TopAbs_EDGE); edge.More(); edge.Next()) {
        const ShapeList* beside = known.atEdges.Seek(edge.Current());
        if (!beside || BRep_Tool::Degenerated(TopoDS::Edge(edge.Current()))) {
            continue;
        }
        const BRepExtrema_DistShapeShape apart(place, edge.Current());
        if (!apart.IsDone() || apart.Value() > kTolerance) {
            continue;
        }
        for (const TopoDS_Shape& other : *beside) {
            if (const auto index = known.Allowed(other)) {
                out.insert(*index);
            }
        }
    }
    return out;
}

/// The nearest face behind the place, and those that meet it there.
std::vector<FaceBehind> NearestBehind(const SurfacePlace& place, Known& known, double reach) {
    const gp_Lin line(ToPoint(place.at), gp_Dir(-place.normal.x, -place.normal.y, -place.normal.z));
    auto& through = known.through;
    through.Perform(line, -kTolerance, reach + kTolerance);
    int nearest = 0;
    std::set<int> found;
    for (int i = 1; through.IsDone() && i <= through.NbPnt(); ++i) {
        const auto index = known.Allowed(through.Face(i));
        if (index && (nearest == 0 || through.WParameter(i) < through.WParameter(nearest))) {
            nearest = i;
            found = {*index};
        }
    }
    if (nearest == 0) {
        return {};
    }
    const TopoDS_Face& face = through.Face(nearest);
    // The line runs into the body, so it goes in through a face that looks the same way.
    const bool looksSameWay = LooksAgainst(face, through.UParameter(nearest), through.VParameter(nearest), line);
    found.merge(MeetingAt(through.Pnt(nearest), face, known));
    std::vector<FaceBehind> out;
    for (const int index : found) {
        out.push_back({index, looksSameWay});
    }
    return out;
}

} // namespace

std::vector<std::vector<FaceBehind>> FacesBehind(const Shape& made, const std::vector<int>& faces, const Shape& from,
                                                 const std::vector<int>& allowed, double reach) {
    std::vector<std::vector<FaceBehind>> out(faces.size());
    try {
        Known known(UnwrapShape(from), allowed);
        for (std::size_t i = 0; i < faces.size(); ++i) {
            auto places = KernelAdapter::SampleFace(made, faces[i], 3);
            if (places.empty()) {
                places = KernelAdapter::SampleFace(made, faces[i], 9); // A narrow face around a large opening
            }
            std::set<FaceBehind> found;
            for (const SurfacePlace& place : places) {
                const auto nearest = NearestBehind(place, known, reach);
                found.insert(nearest.begin(), nearest.end());
            }
            out[i].assign(found.begin(), found.end());
        }
    } catch (const Standard_Failure&) {
        out.assign(faces.size(), {}); // The caller then goes by the order of the faces.
    }
    return out;
}

std::vector<int> FacesAt(const Shape& body, const std::vector<SurfacePlace>& places) {
    std::vector<int> out(places.size(), -1);
    try {
        const TopoDS_Shape& shape = UnwrapShape(body);
        ShapeMap faces;
        TopExp::MapShapes(shape, TopAbs_FACE, faces);
        for (int i = 1; i <= faces.Extent(); ++i) {
            if (BRep_Tool::Surface(TopoDS::Face(faces(i))).IsNull()) {
                return out; // A body of triangles
            }
        }
        IntCurvesFace_ShapeIntersector through;
        through.Load(shape, 1.0e-6);
        for (std::size_t p = 0; p < places.size(); ++p) {
            const auto& [at, normal] = places[p];
            through.Perform(gp_Lin(ToPoint(at), gp_Dir(normal.x, normal.y, normal.z)), -kTolerance, kTolerance);
            double nearest = 2.0 * kTolerance;
            for (int i = 1; through.IsDone() && i <= through.NbPnt(); ++i) {
                if (std::abs(through.WParameter(i)) < nearest) {
                    nearest = std::abs(through.WParameter(i));
                    out[p] = faces.FindIndex(through.Face(i)) - 1;
                }
            }
        }
    } catch (const Standard_Failure&) {
        out.assign(places.size(), -1); // The caller then goes by the order of the faces.
    }
    return out;
}

std::vector<std::vector<int>> FacesAtEdges(const Shape& shape) {
    ShapeMap faces;
    ShapeMap edges;
    FacesBeside beside;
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
