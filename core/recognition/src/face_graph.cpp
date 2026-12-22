#include "face_graph.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepGProp_Face.hxx>
#include <BRepTools.hxx>
#include <BRep_Tool.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <Geom2d_Curve.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_List.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gp_Circ.hxx>
#include <gp_Cone.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Lin.hxx>
#include <gp_Pnt2d.hxx>
#include <gp_Sphere.hxx>
#include <gp_Torus.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::recognition {

namespace {

constexpr double kSmoothSine = 0.02; // About one degree

gp_Dir NormalAt(const TopoDS_Face& face, double u, double v, gp_Pnt& at) {
    gp_Vec normal;
    BRepGProp_Face(face).Normal(u, v, at, normal);
    return normal.Magnitude() > 1.0e-12 ? gp_Dir(normal) : gp_Dir(0.0, 0.0, 1.0);
}

GraphFace Describe(const TopoDS_Face& face) {
    GraphFace out;
    out.face = face;
    out.area = AreaOf(face);
    const BRepAdaptor_Surface surface(face);
    out.type = surface.GetType();
    double u0 = 0.0;
    double u1 = 0.0;
    double v0 = 0.0;
    double v1 = 0.0;
    BRepTools::UVBounds(face, u0, u1, v0, v1);
    out.normal = NormalAt(face, 0.5 * (u0 + u1), 0.5 * (v0 + v1), out.middle);
    out.angle = u1 - u0;
    switch (out.type) {
    case GeomAbs_Cylinder:
        out.center = surface.Cylinder().Location();
        out.axis = surface.Cylinder().Axis().Direction();
        out.radius = surface.Cylinder().Radius();
        break;
    case GeomAbs_Cone:
        out.center = surface.Cone().Location();
        out.axis = surface.Cone().Axis().Direction();
        break;
    case GeomAbs_Sphere:
        out.center = surface.Sphere().Location();
        out.axis = surface.Sphere().Position().Direction();
        out.radius = surface.Sphere().Radius();
        break;
    case GeomAbs_Torus:
        out.center = surface.Torus().Location();
        out.axis = surface.Torus().Axis().Direction();
        out.radius = surface.Torus().MinorRadius();
        out.angle = v1 - v0;
        break;
    default: return out;
    }
    out.closed = u1 - u0 > 2.0 * std::numbers::pi - 1.0e-6;
    gp_Pnt core = out.center;
    if (out.type == GeomAbs_Torus) {
        const gp_Vec outward(out.center, out.middle);
        gp_Vec flat = outward - gp_Vec(out.axis) * outward.Dot(gp_Vec(out.axis));
        if (flat.Magnitude() > 1.0e-9) {
            core = out.center.Translated(flat.Normalized() * surface.Torus().MajorRadius());
        }
    } else if (out.type != GeomAbs_Sphere) {
        core = out.center.Translated(gp_Vec(out.axis) *
                                     gp_Vec(out.center, out.middle).Dot(gp_Vec(out.axis)));
    }
    out.concave = gp_Vec(core, out.middle).Dot(gp_Vec(out.normal)) < 0.0;
    return out;
}

/// The outward normal of `face` in the middle of one of its edges.
gp_Dir NormalOnEdge(const TopoDS_Face& face, const TopoDS_Edge& edge) {
    double first = 0.0;
    double last = 0.0;
    const Handle(Geom2d_Curve) curve = BRep_Tool::CurveOnSurface(edge, face, first, last);
    gp_Pnt at;
    if (curve.IsNull()) {
        return NormalAt(face, 0.0, 0.0, at); // Planes may leave their curves out.
    }
    const gp_Pnt2d uv = curve->Value(0.5 * (first + last));
    return NormalAt(face, uv.X(), uv.Y(), at);
}

TopoDS_Edge AsUsedBy(const TopoDS_Face& face, const TopoDS_Edge& edge) {
    for (TopExp_Explorer it(face, TopAbs_EDGE); it.More(); it.Next()) {
        if (it.Current().IsSame(edge)) {
            return TopoDS::Edge(it.Current());
        }
    }
    return edge;
}

void Describe(GraphEdge& out, const FaceGraph& graph) {
    const BRepAdaptor_Curve curve(out.edge);
    const double middle = 0.5 * (curve.FirstParameter() + curve.LastParameter());
    gp_Vec along;
    curve.D1(middle, out.middle, along);
    out.type = curve.GetType();
    out.length = GCPnts_AbscissaPoint::Length(curve);
    out.closed = BRep_Tool::IsClosed(out.edge);
    if (out.type == GeomAbs_Line) {
        out.direction = curve.Line().Direction();
    } else if (out.type == GeomAbs_Circle) {
        out.direction = curve.Circle().Axis().Direction();
        out.center = curve.Circle().Location();
        out.radius = curve.Circle().Radius();
    }
    const TopoDS_Face& a = graph.Face(out.faces[0]).face;
    const TopoDS_Face& b = graph.Face(out.faces[1]).face;
    out.normals[0] = NormalOnEdge(a, out.edge);
    out.normals[1] = NormalOnEdge(b, out.edge);
    out.smooth = out.normals[0].Dot(out.normals[1]) > 0.0 &&
                 out.normals[0].XYZ().Crossed(out.normals[1].XYZ()).Modulus() < kSmoothSine;
    if (AsUsedBy(a, out.edge).Orientation() == TopAbs_REVERSED) {
        along.Reverse();
    }
    // The inside of a face lies to the left of its edges.
    const gp_Vec into = gp_Vec(out.normals[0]).Crossed(along);
    out.convex = !out.smooth && into.Dot(gp_Vec(out.normals[1])) < 0.0;
}

} // namespace

FaceGraph::FaceGraph(const TopoDS_Shape& solid) {
    const ShapeMap faceMap = SubShapes(solid, TopAbs_FACE);
    const ShapeMap edgeMap = SubShapes(solid, TopAbs_EDGE);
    for (int i = 1; i <= faceMap.Extent(); ++i) {
        faces.push_back(Describe(TopoDS::Face(faceMap.FindKey(i))));
    }
    NCollection_IndexedDataMap<TopoDS_Shape, NCollection_List<TopoDS_Shape>, TopTools_ShapeMapHasher> owners;
    TopExp::MapShapesAndAncestors(solid, TopAbs_EDGE, TopAbs_FACE, owners);
    for (int i = 1; i <= edgeMap.Extent(); ++i) {
        GraphEdge edge;
        edge.edge = TopoDS::Edge(edgeMap.FindKey(i));
        int found = 0;
        for (const TopoDS_Shape& owner : owners.FindFromKey(edgeMap.FindKey(i))) {
            const int face = faceMap.FindIndex(owner) - 1;
            if (found < 2 && (found == 0 || edge.faces[0] != face)) {
                edge.faces[found++] = face;
            }
        }
        // A seam has only one face, and an edge at the tip of a cone has no length.
        if (found == 2 && !BRep_Tool::Degenerated(edge.edge)) {
            Describe(edge, *this);
            for (const int face : edge.faces) {
                faces[static_cast<std::size_t>(face)].edges.push_back(i - 1);
            }
        }
        edges.push_back(std::move(edge));
    }
}

std::vector<std::vector<int>> ConnectedGroups(const FaceGraph& graph, const std::vector<int>& faces) {
    std::vector<std::vector<int>> groups;
    std::vector<int> open = faces;
    while (!open.empty()) {
        std::vector<int> group{open.back()};
        open.pop_back();
        for (std::size_t i = 0; i < group.size(); ++i) {
            for (const int e : graph.Face(group[i]).edges) {
                const auto next = std::find(open.begin(), open.end(), graph.Edge(e).Other(group[i]));
                if (next != open.end()) {
                    group.push_back(*next);
                    open.erase(next);
                }
            }
        }
        std::sort(group.begin(), group.end());
        groups.push_back(std::move(group));
    }
    return groups;
}

} // namespace spark3d::recognition
