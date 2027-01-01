#include "closing.hpp"

#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepLib.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Solid.hxx>

#include <algorithm>

namespace spark3d::recognition {

namespace {

/// The face without the loops that only led to `faces`. Null when its border changes in another way.
TopoDS_Shape WithoutLoopsTo(const FaceGraph& graph, int face, const std::set<int>& faces) {
    const GraphFace& own = graph.Face(face);
    ShapeMap lost;
    for (const int e : own.edges) {
        if (faces.contains(graph.Edge(e).Other(face))) {
            lost.Add(graph.Edge(e).edge);
        }
    }
    if (lost.IsEmpty()) {
        return own.face;
    }
    if (own.type != GeomAbs_Plane) {
        return {};
    }
    const TopoDS_Wire outer = BRepTools::OuterWire(own.face);
    TopoDS_Shape out = own.face.EmptyCopied();
    BRep_Builder builder;
    const TopoDS_Shape plain = own.face.Oriented(TopAbs_FORWARD);
    for (TopExp_Explorer it(plain, TopAbs_WIRE); it.More(); it.Next()) {
        const ShapeMap edges = SubShapes(it.Current(), TopAbs_EDGE);
        int gone = 0;
        for (int i = 1; i <= edges.Extent(); ++i) {
            gone += lost.Contains(edges.FindKey(i)) ? 1 : 0;
        }
        if (gone == 0) {
            TopoDS_Shape whole = out.Oriented(TopAbs_FORWARD);
            builder.Add(whole, it.Current());
            out = whole.Oriented(out.Orientation());
        } else if (gone != edges.Extent() || it.Current().IsSame(outer)) {
            return {};
        }
    }
    return out;
}

} // namespace

TopoDS_Shape ClosedWithout(const FaceGraph& graph, const std::set<int>& faces) {
    return Try(TopoDS_Shape(), [&]() -> TopoDS_Shape {
        BRepBuilderAPI_Sewing sewing(1.0e-5);
        for (int f = 0; f < graph.Count(); ++f) {
            if (faces.contains(f)) {
                continue;
            }
            const TopoDS_Shape kept = WithoutLoopsTo(graph, f, faces);
            if (kept.IsNull()) {
                return {};
            }
            sewing.Add(kept);
        }
        sewing.Perform();
        const ShapeMap shells = SubShapes(sewing.SewedShape(), TopAbs_SHELL);
        if (shells.Extent() != 1 || sewing.NbFreeEdges() != 0) {
            return {};
        }
        TopoDS_Solid solid = BRepBuilderAPI_MakeSolid(TopoDS::Shell(shells.FindKey(1))).Solid();
        BRepLib::OrientClosedSolid(solid);
        return Tidy(solid);
    });
}

} // namespace spark3d::recognition
