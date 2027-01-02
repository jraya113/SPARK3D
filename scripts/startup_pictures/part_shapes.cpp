#include "part_shapes.hpp"

#include "spark3d/generators/library.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepOffsetAPI_MakePipe.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <BRepPrimAPI_MakeTorus.hxx>
#include <GeomAPI_PointsToBSpline.hxx>
#include <Geom_BSplineCurve.hxx>
#include <NCollection_Array1.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax2.hxx>
#include <gp_Circ.hxx>

#include <cmath>
#include <stdexcept>
#include <string>

namespace spark3d::startup_pictures {

namespace {

gp_Ax2 Upright(double x, double y, double z) {
    return {gp_Pnt(x, y, z), gp_Dir(0, 0, 1)};
}

/// The shape of a finished builder. Throws when it has none.
template <class Builder>
TopoDS_Shape Made(Builder& builder, const char* what) {
    if (!builder.IsDone()) {
        throw std::runtime_error(std::string("Could not make ") + what);
    }
    return builder.Shape();
}

} // namespace

render::Material Look(const char* id, float roughness) {
    const render::Material* found = render::FindMaterial(id);
    if (!found) {
        throw std::runtime_error(std::string("There is no material ") + id);
    }
    render::Material material = *found;
    if (roughness >= 0.0F) {
        material.roughness = roughness;
    }
    return material;
}

TopoDS_Shape Revolve(const Section& section) {
    BRepBuilderAPI_MakePolygon outline;
    for (const auto& [radius, height] : section) {
        outline.Add(gp_Pnt(radius, 0, height));
    }
    outline.Close();
    BRepPrimAPI_MakeRevol body(BRepBuilderAPI_MakeFace(outline.Wire()).Face(), gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1)));
    return Made(body, "a round body");
}

TopoDS_Shape Ring(double inner, double outer, double bottom, double top, double chamfer) {
    return Revolve({{inner + chamfer, bottom},
                    {outer - chamfer, bottom},
                    {outer, bottom + chamfer},
                    {outer, top - chamfer},
                    {outer - chamfer, top},
                    {inner + chamfer, top},
                    {inner, top - chamfer},
                    {inner, bottom + chamfer}});
}

TopoDS_Shape Torus(double radius, double thickness, double height) {
    return BRepPrimAPI_MakeTorus(Upright(0, 0, height), radius, thickness).Shape();
}

TopoDS_Shape Cylinder(double radius, double length, double bottom, double x, double y) {
    return BRepPrimAPI_MakeCylinder(Upright(x, y, bottom), radius, length).Shape();
}

TopoDS_Shape Rod(const gp_Pnt& from, const gp_Pnt& to, double radius) {
    return BRepPrimAPI_MakeCylinder(gp_Ax2(from, gp_Dir(gp_Vec(from, to))), radius, from.Distance(to)).Shape();
}

TopoDS_Shape RoundBox(double width, double depth, double bottom, double top, double corner, double edge) {
    const TopoDS_Shape box =
        BRepPrimAPI_MakeBox(gp_Pnt(-width / 2, -depth / 2, bottom), gp_Pnt(width / 2, depth / 2, top)).Shape();
    BRepFilletAPI_MakeFillet corners(box);
    for (TopExp_Explorer e(box, TopAbs_EDGE); e.More(); e.Next()) {
        const TopoDS_Edge line = TopoDS::Edge(e.Current());
        if (std::abs(BRepAdaptor_Curve(line).Line().Direction().Z()) > 0.9) {
            corners.Add(corner, line);
        }
    }
    corners.Build();
    const TopoDS_Shape body = Made(corners, "round corners");
    BRepFilletAPI_MakeFillet rim(body);
    for (TopExp_Explorer e(body, TopAbs_EDGE); e.More(); e.Next()) {
        const TopoDS_Edge line = TopoDS::Edge(e.Current());
        const BRepAdaptor_Curve curve(line);
        const double start = curve.Value(curve.FirstParameter()).Z();
        const double end = curve.Value(curve.LastParameter()).Z();
        if (std::abs(start - top) < 1e-6 && std::abs(end - top) < 1e-6) {
            rim.Add(edge, line); // Goes on along the smooth rim by itself
            break;
        }
    }
    rim.Build();
    return Made(rim, "round edges");
}

TopoDS_Shape Hexagon(double radius, double bottom, double height) {
    BRepBuilderAPI_MakePolygon outline;
    for (int i = 0; i < 6; ++i) {
        outline.Add(gp_Pnt(radius * std::cos(i * kPi / 3), radius * std::sin(i * kPi / 3), bottom));
    }
    outline.Close();
    return BRepPrimAPI_MakePrism(BRepBuilderAPI_MakeFace(outline.Wire()).Face(), gp_Vec(0, 0, height)).Shape();
}

TopoDS_Shape Tube(const std::vector<gp_Pnt>& points, double radius) {
    NCollection_Array1<gp_Pnt> through(1, static_cast<int>(points.size()));
    for (std::size_t i = 0; i < points.size(); ++i) {
        through.SetValue(static_cast<int>(i) + 1, points[i]);
    }
    const Handle(Geom_BSplineCurve) path = GeomAPI_PointsToBSpline(through).Curve();
    gp_Pnt start;
    gp_Vec along;
    path->D1(path->FirstParameter(), start, along);
    const TopoDS_Edge circle = BRepBuilderAPI_MakeEdge(gp_Circ(gp_Ax2(start, gp_Dir(along)), radius)).Edge();
    BRepOffsetAPI_MakePipe pipe(BRepBuilderAPI_MakeWire(BRepBuilderAPI_MakeEdge(path).Edge()).Wire(),
                                BRepBuilderAPI_MakeFace(BRepBuilderAPI_MakeWire(circle).Wire()).Face());
    return Made(pipe, "a tube");
}

TopoDS_Shape Screw(const char* size, double length) {
    const auto screw = generators::MakeLibraryPart({.family = "iso-4762", .size = size, .length = length});
    if (!screw.ok) {
        throw std::runtime_error(screw.error);
    }
    return kernel::OcctShape(screw.value);
}

TopoDS_Shape Cut(const TopoDS_Shape& body, const TopoDS_Shape& tool) {
    BRepAlgoAPI_Cut cut(body, tool);
    return Made(cut, "a cut");
}

TopoDS_Shape Fuse(const TopoDS_Shape& a, const TopoDS_Shape& b) {
    BRepAlgoAPI_Fuse fuse(a, b);
    return Made(fuse, "one body from two");
}

TopoDS_Shape Moved(const TopoDS_Shape& shape, double x, double y, double z, double turn) {
    gp_Trsf move;
    move.SetTranslation(gp_Vec(x, y, z));
    return BRepBuilderAPI_Transform(Turned(shape, turn), move, true).Shape();
}

TopoDS_Shape Turned(const TopoDS_Shape& shape, double degrees, const gp_Dir& axis) {
    gp_Trsf turn;
    turn.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), axis), degrees * kPi / 180);
    return BRepBuilderAPI_Transform(shape, turn, true).Shape();
}

} // namespace spark3d::startup_pictures
