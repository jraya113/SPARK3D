#include "geometry.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepLib.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <GeomConvert.hxx>
#include <GeomConvert_CurveToAnaCurve.hxx>
#include <GeomConvert_SurfToAnaSurf.hxx>
#include <Geom_BSplineSurface.hxx>
#include <Geom_Curve.hxx>
#include <Geom_RectangularTrimmedSurface.hxx>
#include <Geom_Surface.hxx>
#include <NCollection_DataMap.hxx>
#include <Precision.hxx>
#include <ShapeAnalysis_Surface.hxx>
#include <ShapeFix_Shape.hxx>
#include <TopExp.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Iterator.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Pnt2d.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>

namespace spark3d::recognition {

namespace {

constexpr double kDeviation = 1.0e-4; // How far a plain surface may be from the one in the file

struct Bounds {
    double u0 = 0.0;
    double u1 = 0.0;
    double v0 = 0.0;
    double v1 = 0.0;
};

bool IsPlain(GeomAbs_SurfaceType type) {
    return type == GeomAbs_Plane || type == GeomAbs_Cylinder || type == GeomAbs_Cone || type == GeomAbs_Sphere ||
           type == GeomAbs_Torus;
}

/// The plane, cylinder, cone, sphere or torus that a face lies on. Null when there is none.
occ::handle<Geom_Surface> PlainSurfaceOf(const TopoDS_Face& face, const Bounds& b) {
    return Try(occ::handle<Geom_Surface>(), [&]() -> occ::handle<Geom_Surface> {
        const occ::handle<Geom_Surface> patch =
            new Geom_RectangularTrimmedSurface(BRep_Tool::Surface(face), b.u0, b.u1, b.v0, b.v1);
        GeomConvert_SurfToAnaSurf convert(GeomConvert::SurfaceToBSplineSurface(patch));
        const occ::handle<Geom_Surface> found = convert.ConvertToAnalytical(kDeviation);
        return !found.IsNull() && convert.Gap() <= kDeviation && GeomConvert_SurfToAnaSurf::IsCanonical(found)
                   ? found
                   : occ::handle<Geom_Surface>();
    });
}

/// An edge with a line, circle or ellipse in place of a spline that has the same shape. It only
/// has its curve in space, so that it fits on every surface.
TopoDS_Edge PlainEdgeOf(const TopoDS_Edge& edge, bool& changed, double deviation = kDeviation) {
    double first = 0.0;
    double last = 0.0;
    occ::handle<Geom_Curve> curve = BRep_Tool::Curve(edge, first, last);
    const auto type = BRepAdaptor_Curve(edge).GetType();
    const bool plainAlready = type == GeomAbs_Line || type == GeomAbs_Circle || type == GeomAbs_Ellipse;
    GeomConvert_CurveToAnaCurve convert(curve);
    occ::handle<Geom_Curve> plain;
    double from = 0.0;
    double to = 0.0;
    if (!plainAlready && Try(false, [&] { return convert.ConvertToAnalytical(deviation, plain, first, last, from, to); }) &&
        !plain.IsNull() && to > from) {
        curve = plain;
        first = from;
        last = to;
        changed = true;
    }
    const BRep_Builder builder;
    TopoDS_Edge out;
    builder.MakeEdge(out, curve, std::max(BRep_Tool::Tolerance(edge), Precision::Confusion()));
    TopoDS_Vertex start;
    TopoDS_Vertex end;
    TopExp::Vertices(TopoDS::Edge(edge.Oriented(TopAbs_FORWARD)), start, end);
    if (!start.IsNull()) {
        builder.Add(out, start.Oriented(TopAbs_FORWARD));
    }
    if (!end.IsNull()) {
        builder.Add(out, end.Oriented(TopAbs_REVERSED));
    }
    builder.Range(out, first, last);
    return out;
}

/// Whether the normals of both surfaces are on the same side.
bool FaceTheSameWay(const TopoDS_Face& face, const occ::handle<Geom_Surface>& plain, const Bounds& b) {
    gp_Pnt p;
    gp_Vec du;
    gp_Vec dv;
    BRepAdaptor_Surface(face).D1(b.u0 + 0.47 * (b.u1 - b.u0), b.v0 + 0.53 * (b.v1 - b.v0), p, du, dv);
    const gp_Vec before = du.Crossed(dv);
    const gp_Pnt2d uv = ShapeAnalysis_Surface(plain).ValueOfUV(p, Precision::Confusion());
    plain->D1(uv.X(), uv.Y(), p, du, dv);
    return before.Dot(du.Crossed(dv)) > 0.0;
}

using EdgeMap = NCollection_DataMap<TopoDS_Shape, TopoDS_Edge, TopTools_ShapeMapHasher>;

TopoDS_Face PlainFaceOf(const TopoDS_Face& face, EdgeMap& edges, bool& changed) {
    Bounds b;
    BRepTools::UVBounds(face, b.u0, b.u1, b.v0, b.v1);
    const TopoDS_Face forward = TopoDS::Face(face.Oriented(TopAbs_FORWARD));
    occ::handle<Geom_Surface> surface;
    if (!IsPlain(BRepAdaptor_Surface(face, false).GetType())) {
        surface = PlainSurfaceOf(forward, b);
    }
    changed = changed || !surface.IsNull();
    const bool turned = !surface.IsNull() && !FaceTheSameWay(forward, surface, b);
    if (surface.IsNull()) {
        surface = BRep_Tool::Surface(face);
    }
    const BRep_Builder builder;
    TopoDS_Face out;
    builder.MakeFace(out, surface, std::max(BRep_Tool::Tolerance(face), Precision::Confusion()));
    for (TopoDS_Iterator wires(forward); wires.More(); wires.Next()) {
        if (wires.Value().ShapeType() != TopAbs_WIRE) {
            continue;
        }
        TopoDS_Wire wire;
        builder.MakeWire(wire);
        for (TopoDS_Iterator it(wires.Value()); it.More(); it.Next()) {
            const TopoDS_Edge edge = TopoDS::Edge(it.Value());
            double first = 0.0;
            double last = 0.0;
            if (BRep_Tool::Degenerated(edge) || BRep_Tool::Curve(edge, first, last).IsNull()) {
                continue; // A pole or tip. The healing puts it where the new surface needs one.
            }
            const TopoDS_Shape key = edge.Oriented(TopAbs_FORWARD);
            if (!edges.IsBound(key)) {
                edges.Bind(key, PlainEdgeOf(edge, changed));
            }
            builder.Add(wire, edges.Find(key).Oriented(edge.Orientation()));
        }
        wire.Closed(true);
        builder.Add(out, turned ? wire.Reversed() : TopoDS_Shape(wire));
    }
    out.Orientation(turned ? TopAbs::Reverse(face.Orientation()) : face.Orientation());
    return out;
}

} // namespace

TopoDS_Edge WithPlainCurve(const TopoDS_Edge& edge) {
    constexpr double kSectionDeviation = 1.0e-5;
    bool changed = false;
    const TopoDS_Edge plain = Try(edge, [&] { return PlainEdgeOf(edge, changed, kSectionDeviation); });
    return changed ? TopoDS::Edge(plain.Oriented(edge.Orientation())) : edge;
}

TopoDS_Shape WithPlainGeometry(const TopoDS_Shape& solid) {
    const TopoDS_Shape made = Try(TopoDS_Shape(), [&]() -> TopoDS_Shape {
        const BRep_Builder builder;
        TopoDS_Solid out;
        builder.MakeSolid(out);
        EdgeMap edges;
        bool changed = false;
        for (TopoDS_Iterator shells(solid.Oriented(TopAbs_FORWARD)); shells.More(); shells.Next()) {
            TopoDS_Shell shell;
            builder.MakeShell(shell);
            for (TopoDS_Iterator it(shells.Value()); it.More(); it.Next()) {
                builder.Add(shell, PlainFaceOf(TopoDS::Face(it.Value()), edges, changed));
            }
            shell.Closed(true);
            builder.Add(out, shell);
        }
        if (!changed) {
            return solid;
        }
        // Works out where the edges run on their new surfaces.
        ShapeFix_Shape fix(out);
        fix.SetPrecision(kDeviation);
        fix.SetMaxTolerance(10.0 * kDeviation);
        fix.Perform();
        const auto solids = SolidsIn(fix.Shape());
        if (solids.size() != 1) {
            return {};
        }
        TopoDS_Solid fixed = TopoDS::Solid(solids.front());
        BRepLib::OrientClosedSolid(fixed);
        return fixed;
    });
    const auto near = [](double a, double b) { return std::abs(a - b) <= 1.0e-5 * std::abs(b); };
    return !made.IsNull() && BRepCheck_Analyzer(made, true).IsValid() && near(VolumeOf(made), std::abs(VolumeOf(solid))) &&
                   near(AreaOf(made), AreaOf(solid))
               ? made
               : solid;
}

} // namespace spark3d::recognition
