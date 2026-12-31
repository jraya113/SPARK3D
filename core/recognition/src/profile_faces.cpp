#include "profile_sketch.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <TopoDS.hxx>
#include <gp_Circ.hxx>

#include <algorithm>
#include <cmath>
#include <vector>

namespace spark3d::recognition {

using document::SketchCurve;
using kernel::SketchCurveKind;
using kernel::Vec2;

namespace {

double Distance(const Vec2& a, const Vec2& b) {
    return std::hypot(a.u - b.u, a.v - b.v);
}

} // namespace

void ProfileSketch::AddFaces(const TopoDS_Shape& faces) {
    const ShapeMap found = SubShapes(faces, TopAbs_EDGE);
    std::vector<TopoDS_Edge> arcs;
    std::vector<TopoDS_Edge> others;
    for (int i = 1; i <= found.Extent(); ++i) {
        const TopoDS_Edge edge = WithPlainCurve(TopoDS::Edge(found.FindKey(i)));
        (BRepAdaptor_Curve(edge).GetType() == GeomAbs_Circle ? arcs : others).push_back(edge);
    }
    // Arcs first, because they decide where their ends are. The ones around a common center can't give way.
    std::vector<gp_Pnt> centers;
    for (const auto& edge : arcs) {
        centers.push_back(BRepAdaptor_Curve(edge).Circle().Location());
    }
    std::stable_partition(arcs.begin(), arcs.end(), [&](const TopoDS_Edge& edge) {
        const gp_Pnt center = BRepAdaptor_Curve(edge).Circle().Location();
        return std::count_if(centers.begin(), centers.end(), [&](const gp_Pnt& c) { return c.Distance(center) < kSameEnd; }) > 1;
    });
    for (const auto* group : {&arcs, &others}) {
        for (const auto& edge : *group) {
            AddEdge(edge);
        }
    }
    CenterArcs();
}

void ProfileSketch::CenterArcs() {
    for (const auto& arc : data_.curves) {
        if (arc.kind != SketchCurveKind::Arc) {
            continue;
        }
        const int center = arc.points[0];
        const auto users = std::count_if(data_.curves.begin(), data_.curves.end(), [&](const SketchCurve& c) {
            return std::find(c.points.begin(), c.points.end(), center) != c.points.end();
        });
        const auto point = std::find_if(data_.points.begin(), data_.points.end(), [&](const auto& p) { return p.id == center; });
        const Vec2 a = document::FindPoint(data_, arc.points[1])->at;
        const Vec2 b = document::FindPoint(data_, arc.points[2])->at;
        const double chord = Distance(a, b);
        if (users > 1 || point->fixed || chord < kSameEnd || std::abs(Distance(point->at, a) - Distance(point->at, b)) < 1.0e-9) {
            continue;
        }
        // Along the chord, to the line that is as far from one end as from the other
        const Vec2 along{(b.u - a.u) / chord, (b.v - a.v) / chord};
        const double off = 0.5 * chord - ((point->at.u - a.u) * along.u + (point->at.v - a.v) * along.v);
        point->at = {point->at.u + off * along.u, point->at.v + off * along.v};
    }
}

} // namespace spark3d::recognition
