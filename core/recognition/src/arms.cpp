#include "arms.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <TopoDS.hxx>
#include <gp_Circ.hxx>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace spark3d::recognition {

namespace {

constexpr int kFewestArms = 3;
constexpr int kMostArms = 24;
constexpr double kShortestArm = 0.5; // As a share of the radius of the hub

struct Ring {
    gp_Circ circle;
    gp_Pnt between; // Two arms
    int arcs = 0;
};

/// The smallest circle that the outline follows again and again.
std::optional<Ring> HubOf(const TopoDS_Face& face) {
    std::vector<Ring> rings;
    const ShapeMap edges = SubShapes(face, TopAbs_EDGE);
    for (int i = 1; i <= edges.Extent(); ++i) {
        const TopoDS_Edge edge = WithPlainCurve(TopoDS::Edge(edges.FindKey(i)));
        const BRepAdaptor_Curve curve(edge);
        if (curve.GetType() != GeomAbs_Circle || curve.LastParameter() - curve.FirstParameter() > std::numbers::pi) {
            continue;
        }
        const gp_Circ circle = curve.Circle();
        const auto same = std::find_if(rings.begin(), rings.end(), [&](const Ring& known) {
            return known.circle.Location().Distance(circle.Location()) < 1.0e-4 && std::abs(known.circle.Radius() - circle.Radius()) < 1.0e-4;
        });
        if (same == rings.end()) {
            rings.push_back({circle, PointOn(edge, 0.5), 1});
        } else {
            ++same->arcs;
        }
    }
    std::erase_if(rings, [](const Ring& ring) { return ring.arcs < kFewestArms || ring.arcs > kMostArms; });
    const auto smallest = std::min_element(rings.begin(), rings.end(), [](const Ring& a, const Ring& b) { return a.circle.Radius() < b.circle.Radius(); });
    return smallest == rings.end() ? std::nullopt : std::optional(*smallest);
}

double ReachFrom(const gp_Pnt& center, const TopoDS_Shape& face) {
    double reach = 0.0;
    const ShapeMap edges = SubShapes(face, TopAbs_EDGE);
    for (int i = 1; i <= edges.Extent(); ++i) {
        reach = std::max(reach, center.Distance(PointOn(TopoDS::Edge(edges.FindKey(i)), 0.5)));
    }
    return reach;
}

} // namespace

std::optional<HubAndArms> SplitArms(const PrismStep& step) {
    const ShapeMap faces = SubShapes(step.profile, TopAbs_FACE);
    if (step.op != kernel::BooleanOp::Fuse || step.taper != 0.0 || faces.Extent() != 1) {
        return std::nullopt;
    }
    const auto ring = HubOf(TopoDS::Face(faces.FindKey(1)));
    if (!ring) {
        return std::nullopt;
    }
    const gp_Pnt center = ring->circle.Location();
    const double radius = ring->circle.Radius();
    // The seam of the cylinder lies between two arms. It would divide an arm.
    const gp_Ax2 below(center.Translated(gp_Vec(step.direction) * -1.0), step.direction, gp_Dir(gp_Vec(center, ring->between)));
    const TopoDS_Shape round = BRepPrimAPI_MakeCylinder(below, radius, 2.0).Shape();
    const TopoDS_Edge outline = BRepBuilderAPI_MakeEdge(gp_Circ(gp_Ax2(center, step.direction), radius)).Edge();
    const TopoDS_Shape hub = BRepBuilderAPI_MakeFace(BRepBuilderAPI_MakeWire(outline).Wire(), true).Face();
    const TopoDS_Shape arms = Cut(step.profile, round);
    if (arms.IsNull()) {
        return std::nullopt;
    }
    const ShapeMap pieces = SubShapes(arms, TopAbs_FACE);
    const double area = AreaOf(step.profile);
    if (pieces.Extent() != ring->arcs || std::abs(AreaOf(hub) + AreaOf(arms) - area) > 1.0e-5 * area) {
        return std::nullopt;
    }
    std::vector<TopoDS_Shape> each;
    for (int i = 1; i <= pieces.Extent(); ++i) {
        if (ReachFrom(center, pieces.FindKey(i)) < (1.0 + kShortestArm) * radius) {
            return std::nullopt;
        }
        each.push_back(pieces.FindKey(i));
    }
    HubAndArms out{step, step};
    out.hub.profile = hub;
    out.arms.profile = MakeGroup(each);
    return out;
}

} // namespace spark3d::recognition
