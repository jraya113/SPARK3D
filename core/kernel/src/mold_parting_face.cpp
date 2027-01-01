#include "mold_dividing.hpp"

#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_GTransform.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepFill.hxx>
#include <BRepFill_Filling.hxx>
#include <BRepTools.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <Geom_Curve.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <TopExp.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Vertex.hxx>
#include <gp_Dir.hxx>
#include <gp_GTrsf.hxx>
#include <gp_Pln.hxx>
#include <gp_Trsf.hxx>
#include <gp_XY.hxx>
#include <gp_XYZ.hxx>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <vector>

// The face between the halves, around the part and across its openings.
namespace spark3d::kernel::mold {

namespace {

const char* const kWindingLine = "The parting line goes up and down and winds too much for an automatic parting "
                                 "surface. Try another pull direction, or let the other half form the straight walls";

/// How far `center` stays from the outline, seen along the pull. Negative when the outline does not
/// run around it in one sweep, which a surface that fans out from there needs.
double Clearance(const std::vector<gp_XY>& outline, const gp_XY& center, double size) {
    double nearest = size;
    double turn = 0.0;
    int sign = 0;
    for (std::size_t i = 0; i + 1 < outline.size(); ++i) {
        const gp_XY a = outline[i] - center;
        const gp_XY b = outline[i + 1] - center;
        const gp_XY step = b - a;
        const double length = step.Modulus();
        if (length < 1.0e-9 * size) {
            continue; // An edge straight along the pull
        }
        const double cross = a.Crossed(b);
        // An edge that points at the center would give a surface without width.
        if (std::abs(cross) < 1.0e-3 * size * length || (sign != 0 && (cross > 0.0) != (sign > 0))) {
            return -1.0;
        }
        sign = cross > 0.0 ? 1 : -1;
        turn += std::atan2(cross, a.Dot(b));
        const double along = std::clamp(-a.Dot(step) / (length * length), 0.0, 1.0);
        nearest = std::min(nearest, (a + step * along).Modulus());
    }
    return std::abs(turn) < 2.0 * std::numbers::pi + 0.1 ? nearest : -1.0;
}

/// The face between an edge of the parting line and its copy far outside.
TopoDS_Face FanFace(const TopoDS_Edge& edge, const TopoDS_Edge& far) {
    TopoDS_Vertex a1;
    TopoDS_Vertex a2;
    TopoDS_Vertex b1;
    TopoDS_Vertex b2;
    TopExp::Vertices(edge, a1, a2);
    TopExp::Vertices(far, b1, b2);
    // Flat wherever possible: flat faces cut faster and more reliably than curved ones.
    BRepBuilderAPI_MakeEdge out(a2, b2);
    BRepBuilderAPI_MakeEdge back(b1, a1);
    if (out.IsDone() && back.IsDone()) {
        BRepBuilderAPI_MakeWire wire;
        wire.Add(edge);
        wire.Add(out.Edge());
        wire.Add(TopoDS::Edge(far.Reversed()));
        wire.Add(back.Edge());
        if (wire.IsDone()) {
            BRepBuilderAPI_MakeFace flat(wire.Wire(), true);
            if (flat.IsDone() && BRepCheck_Analyzer(flat.Face()).IsValid()) {
                return flat.Face();
            }
        }
    }
    return BRepFill::Face(edge, far);
}

} // namespace

TopoDS_Face FlatSurround(const Loop& loop, const Block& block) {
    // The plane is fitted to the loop: a traced silhouette is level only within its own accuracy.
    BRepBuilderAPI_MakeFace island(WireOf(loop), true);
    if (!island.IsDone()) {
        return {}; // Not level enough for a plane
    }
    const BRepAdaptor_Surface fitted(island.Face(), false);
    if (fitted.GetType() != GeomAbs_Plane) {
        return {};
    }
    const gp_Pln plane = fitted.Plane();
    const gp_Dir normal = plane.Axis().Direction();
    const gp_Pnt origin = plane.Location();
    if (std::abs(normal.Z()) < 0.9) {
        Fail(kNoHalves);
    }
    const double beyond = 0.05 * block.Size();
    BRepBuilderAPI_MakePolygon border;
    const double xs[] = {block.xLow - beyond, block.xHigh + beyond, block.xHigh + beyond, block.xLow - beyond};
    const double ys[] = {block.yLow - beyond, block.yLow - beyond, block.yHigh + beyond, block.yHigh + beyond};
    for (int i = 0; i < 4; ++i) {
        const double offset = normal.X() * (xs[i] - origin.X()) + normal.Y() * (ys[i] - origin.Y());
        border.Add(gp_Pnt(xs[i], ys[i], origin.Z() - offset / normal.Z()));
    }
    border.Close();
    BRepBuilderAPI_MakeFace sheet(plane, border.Wire(), true);
    if (!sheet.IsDone()) {
        Fail(kNoHalves);
    }
    // Which way around the hole must run depends on how the two faces came out, so try both.
    const TopoDS_Wire rim = BRepTools::OuterWire(island.Face());
    for (const bool reversed : {true, false}) {
        BRepBuilderAPI_MakeFace surround(sheet.Face());
        surround.Add(reversed ? TopoDS::Wire(rim.Reversed()) : rim);
        if (surround.IsDone() && BRepCheck_Analyzer(surround.Face()).IsValid()) {
            return surround.Face();
        }
    }
    Fail(kNoHalves);
}

std::vector<TopoDS_Shape> FanSurround(const Loop& loop, const Block& block) {
    const double size = block.Size();
    std::vector<gp_XY> outline;
    for (const gp_Pnt& p : loop.points) {
        outline.emplace_back(p.X(), p.Y());
    }
    // The middle must see the whole outline. Try the likely places first, then search.
    double area = 0.0;
    gp_XY centroid(0.0, 0.0);
    for (std::size_t i = 0; i + 1 < outline.size(); ++i) {
        const double cross = outline[i].Crossed(outline[i + 1]);
        area += cross;
        centroid += (outline[i] + outline[i + 1]) * cross;
    }
    std::vector<gp_XY> candidates;
    if (std::abs(area) > 1.0e-12 * size * size) {
        candidates.push_back(centroid / (3.0 * area));
    }
    candidates.emplace_back(0.5 * (loop.xLow + loop.xHigh), 0.5 * (loop.yLow + loop.yHigh));
    gp_XY center;
    double clearance = -1.0;
    for (const gp_XY& candidate : candidates) {
        if (clearance <= 0.0) {
            center = candidate;
            clearance = Clearance(outline, candidate, size);
        }
    }
    for (int i = 1; i < 12 && clearance <= 0.0; ++i) {
        for (int j = 1; j < 12; ++j) {
            const gp_XY candidate(loop.xLow + i / 12.0 * (loop.xHigh - loop.xLow),
                                  loop.yLow + j / 12.0 * (loop.yHigh - loop.yLow));
            if (const double here = Clearance(outline, candidate, size); here > clearance) {
                center = candidate;
                clearance = here;
            }
        }
    }
    if (clearance <= 1.0e-6 * size) {
        Fail(kWindingLine);
    }

    // Large enough that the copy lies around the whole block.
    double reach = 0.0;
    for (const double x : {block.xLow, block.xHigh}) {
        for (const double y : {block.yLow, block.yHigh}) {
            reach = std::max(reach, std::hypot(x - center.X(), y - center.Y()));
        }
    }
    const double factor = std::max(2.0, 1.3 * reach / clearance);

    std::vector<TopoDS_Edge> edges = loop.edges;
    if (edges.size() == 1) {
        // A face from a closed edge to its copy would need a seam. Two halves do not.
        const TopoDS_Edge whole = TopoDS::Edge(edges.front().Oriented(TopAbs_FORWARD));
        double first = 0.0;
        double last = 0.0;
        const occ::handle<Geom_Curve> curve = BRep_Tool::Curve(whole, first, last);
        if (curve.IsNull()) {
            Fail(kWindingLine);
        }
        BRepBuilderAPI_MakeEdge one(curve, first, 0.5 * (first + last));
        BRepBuilderAPI_MakeEdge two(curve, 0.5 * (first + last), last);
        if (!one.IsDone() || !two.IsDone()) {
            Fail(kWindingLine);
        }
        edges = {one.Edge(), two.Edge()};
    }

    std::vector<TopoDS_Shape> faces;
    for (const TopoDS_Edge& turned : edges) {
        const TopoDS_Edge edge = TopoDS::Edge(turned.Oriented(TopAbs_FORWARD));
        Bnd_Box box;
        BRepBndLib::AddOptimal(edge, box, false, false);
        const double zLow = box.CornerMin().Z();
        const double zHigh = box.CornerMax().Z();
        TopoDS_Shape far;
        if (zHigh - zLow < 1.0e-7 * size) {
            // A level edge keeps its kind of curve, and its face is flat.
            gp_Trsf scale;
            scale.SetScale(gp_Pnt(center.X(), center.Y(), 0.5 * (zLow + zHigh)), factor);
            far = BRepBuilderAPI_Transform(edge, scale, true).Shape();
        } else {
            gp_GTrsf stretch;
            stretch.SetValue(1, 1, factor);
            stretch.SetValue(2, 2, factor);
            stretch.SetTranslationPart(gp_XYZ((1.0 - factor) * center.X(), (1.0 - factor) * center.Y(), 0.0));
            far = BRepBuilderAPI_GTransform(edge, stretch, true).Shape();
        }
        if (far.IsNull() || far.ShapeType() != TopAbs_EDGE) {
            Fail(kWindingLine);
        }
        const TopoDS_Face face = FanFace(edge, TopoDS::Edge(far));
        if (face.IsNull()) {
            Fail(kWindingLine);
        }
        faces.push_back(face);
    }
    return faces;
}

TopoDS_Face ShutOff(const Loop& loop) {
    const char* const failure = "A hole through the part could not be closed off between the two halves. "
                                "Try another pull direction, or let the other half form the straight walls";
    BRepBuilderAPI_MakeFace flat(WireOf(loop), true);
    if (flat.IsDone() && BRepCheck_Analyzer(flat.Face()).IsValid()) {
        return flat.Face();
    }
    BRepFill_Filling filling;
    for (const TopoDS_Edge& edge : loop.edges) {
        filling.Add(edge, GeomAbs_C0);
    }
    filling.Build();
    if (!filling.IsDone() || filling.Face().IsNull() || !BRepCheck_Analyzer(filling.Face()).IsValid()) {
        Fail(failure);
    }
    return filling.Face();
}

TopoDS_Shape Join(const std::vector<TopoDS_Shape>& pieces, Budget& budget) {
    if (pieces.empty()) {
        Fail(kNoHalves);
    }
    TopoDS_Shape joined = pieces.front();
    for (std::size_t i = 1; i < pieces.size(); ++i) {
        ShapeList objects;
        ShapeList tools;
        objects.Append(joined);
        tools.Append(pieces[i]);
        BRepAlgoAPI_Fuse fuse;
        if (!Run(fuse, objects, tools, budget)) {
            Fail(kNoHalves);
        }
        joined = fuse.Shape();
    }
    if (pieces.size() > 1) {
        ShapeUpgrade_UnifySameDomain unify(joined, true, true, false);
        unify.Build();
        joined = unify.Shape();
    }
    const auto solids = SolidsOf(joined);
    if (solids.size() != 1) {
        Fail(kNoHalves);
    }
    return solids.front();
}

} // namespace spark3d::kernel::mold
