#include "bend_roll.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepFill.hxx>
#include <BRepLib.hxx>
#include <BRepTools.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Geom2dConvert.hxx>
#include <Geom2d_BSplineCurve.hxx>
#include <Geom2d_Line.hxx>
#include <Geom2d_TrimmedCurve.hxx>
#include <GeomAPI.hxx>
#include <Geom_Circle.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <Geom_Line.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <ShapeFix_Face.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Pln.hxx>
#include <gp_Pnt2d.hxx>

#include <algorithm>
#include <cmath>
#include <utility>

namespace spark3d::sheetmetal {

namespace {

/// An edge of the flat face on both sides of the bent sheet.
struct RolledEdge {
    TopoDS_Edge skin;
    TopoDS_Edge back;
    bool isStraight = false; // Across or along the bend, so that the side between them is flat
};

TopoDS_Edge EdgeOn(const Handle(Geom2d_Curve)& curve, const Handle(Geom_CylindricalSurface)& surface, double first,
                   double last) {
    TopoDS_Edge edge = BRepBuilderAPI_MakeEdge(curve, surface, first, last).Edge();
    // Exact lines and circles where there are some, so that the bend can be recognized again
    Handle(Geom_Curve) exact;
    if (const auto line = Handle(Geom2d_Line)::DownCast(curve); !line.IsNull()) {
        const gp_Pnt2d a = line->Value(first);
        const gp_Dir2d way = line->Direction();
        const gp_Pnt start = surface->Value(a.X(), a.Y());
        const gp_Dir axis = surface->Axis().Direction();
        if (std::abs(way.X()) < 1.0e-9) {
            exact = new Geom_Line(start, way.Y() > 0.0 ? axis : axis.Reversed());
        } else if (std::abs(way.Y()) < 1.0e-9) {
            const gp_Pnt center = surface->Axis().Location().Translated(gp_Vec(axis) * a.Y());
            exact = new Geom_Circle(
                gp_Ax2(center, way.X() > 0.0 ? axis : axis.Reversed(), gp_Dir(gp_Vec(center, start))), surface->Radius());
        }
    }
    if (exact.IsNull()) {
        BRepLib::BuildCurves3d(edge);
    } else {
        BRep_Builder().UpdateEdge(edge, exact, 1.0e-7);
    }
    return edge;
}

TopoDS_Face SideBetween(const RolledEdge& edge) {
    if (!edge.isStraight) {
        return BRepFill::Face(edge.skin, edge.back);
    }
    const auto ends = [](const TopoDS_Edge& e) {
        return std::pair(BRep_Tool::Pnt(TopExp::FirstVertex(e)), BRep_Tool::Pnt(TopExp::LastVertex(e)));
    };
    const auto [a1, a2] = ends(edge.skin);
    const auto [b1, b2] = ends(edge.back);
    BRepBuilderAPI_MakeWire wire;
    wire.Add(edge.skin);
    wire.Add(BRepBuilderAPI_MakeEdge(a2, b2).Edge());
    wire.Add(edge.back);
    wire.Add(BRepBuilderAPI_MakeEdge(b1, a1).Edge());
    return BRepBuilderAPI_MakeFace(wire.Wire(), true).Face();
}

} // namespace

gp_Ax1 AxisOf(const RollSpec& roll) {
    const gp_Vec z(roll.frame.Direction());
    const gp_Vec y(roll.frame.YDirection());
    const double height = roll.up ? roll.innerRadius : -roll.thickness - roll.innerRadius;
    // Turning X towards Z goes around -Y.
    return {roll.frame.Location().Translated(z * height), gp_Dir(roll.up ? -y : y)};
}

gp_Trsf MoveBehind(const RollSpec& roll) {
    gp_Trsf shorten;
    shorten.SetTranslation(gp_Vec(roll.frame.XDirection()) * (-roll.angle * roll.neutralRadius));
    gp_Trsf turn;
    turn.SetRotation(AxisOf(roll), roll.angle);
    return turn * shorten;
}

TopoDS_Shape RollFace(const TopoDS_Face& flat, const RollSpec& roll) {
    const double radius = std::max(roll.innerRadius, 0.01);
    const gp_Ax1 axis = AxisOf(roll);
    // The angle of the cylinder counts from the beginning of the bend, in its direction.
    const gp_Dir toSkin = roll.up ? roll.frame.Direction().Reversed() : roll.frame.Direction();
    const gp_Ax3 position(axis.Location(), axis.Direction(), toSkin);
    const Handle(Geom_CylindricalSurface) skin = new Geom_CylindricalSurface(position, roll.up ? radius : radius + roll.thickness);
    const Handle(Geom_CylindricalSurface) back = new Geom_CylindricalSurface(position, roll.up ? radius + roll.thickness : radius);
    const double along = roll.up ? -1.0 : 1.0;
    const auto rolled = [&](const gp_Pnt2d& p) { return gp_Pnt2d(p.X() / roll.neutralRadius, along * p.Y()); };

    BRepBuilderAPI_Sewing sewing(1.0e-4);
    const TopoDS_Wire outer = BRepTools::OuterWire(flat);
    std::vector<TopoDS_Wire> skinWires;
    std::vector<TopoDS_Wire> backWires;
    std::vector<TopoDS_Wire> flatWires{outer};
    for (TopExp_Explorer wires(flat, TopAbs_WIRE); wires.More(); wires.Next()) {
        if (!wires.Current().IsSame(outer)) {
            flatWires.push_back(TopoDS::Wire(wires.Current()));
        }
    }
    for (const auto& flatWire : flatWires) {
        BRepBuilderAPI_MakeWire skinWire;
        BRepBuilderAPI_MakeWire backWire;
        for (BRepTools_WireExplorer edges(flatWire, flat); edges.More(); edges.Next()) {
            const BRepAdaptor_Curve adaptor(edges.Current());
            double first = 0.0;
            double last = 0.0;
            const Handle(Geom_Curve) space = BRep_Tool::Curve(edges.Current(), first, last);
            const Handle(Geom2d_Curve) plain = GeomAPI::To2d(space, gp_Pln(roll.frame));
            if (plain.IsNull()) {
                return {};
            }
            RolledEdge edge;
            Handle(Geom2d_Curve) bent;
            if (adaptor.GetType() == GeomAbs_Line) {
                const gp_Pnt2d a = rolled(plain->Value(first));
                const gp_Pnt2d b = rolled(plain->Value(last));
                edge.isStraight = std::abs(a.X() - b.X()) * roll.neutralRadius < 1.0e-6 || std::abs(a.Y() - b.Y()) < 1.0e-6;
                gp_Vec2d way(a, b);
                if (edge.isStraight) { // Without the rounding errors
                    way = std::abs(way.X()) * roll.neutralRadius < 1.0e-6 ? gp_Vec2d(0.0, way.Y())
                                                                         : gp_Vec2d(way.X(), 0.0);
                }
                bent = new Geom2d_Line(a, gp_Dir2d(way));
                first = 0.0;
                last = way.Magnitude();
            } else {
                // Moving the poles of a spline stretches it exactly.
                const Handle(Geom2d_BSplineCurve) spline =
                    Geom2dConvert::CurveToBSplineCurve(new Geom2d_TrimmedCurve(plain, first, last));
                for (int i = 1; i <= spline->NbPoles(); ++i) {
                    spline->SetPole(i, rolled(spline->Pole(i)));
                }
                bent = spline;
                first = spline->FirstParameter();
                last = spline->LastParameter();
            }
            edge.skin = EdgeOn(bent, skin, first, last);
            edge.back = EdgeOn(bent, back, first, last);
            skinWire.Add(edge.skin);
            backWire.Add(edge.back);
            sewing.Add(SideBetween(edge));
        }
        skinWires.push_back(skinWire.Wire());
        backWires.push_back(backWire.Wire());
    }
    for (const auto& [surface, wires] : {std::pair(skin, skinWires), std::pair(back, backWires)}) {
        BRepBuilderAPI_MakeFace face(surface, wires.front(), true);
        for (std::size_t i = 1; i < wires.size(); ++i) {
            face.Add(wires[i]);
        }
        ShapeFix_Face fix(face.Face());
        fix.FixOrientation();
        fix.Perform();
        sewing.Add(fix.Face());
    }
    sewing.Perform();
    const ShapeMap shells = SubShapes(sewing.SewedShape(), TopAbs_SHELL);
    if (shells.Extent() != 1 || !BRep_Tool::IsClosed(shells(1))) {
        return {};
    }
    TopoDS_Solid solid = BRepBuilderAPI_MakeSolid(TopoDS::Shell(shells(1))).Solid();
    BRepLib::OrientClosedSolid(solid);
    return solid;
}

} // namespace spark3d::sheetmetal
