#include "sheet_geometry.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/sheetmetal/sheetmetal_engine.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <TopoDS.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax2.hxx>
#include <gp_Circ.hxx>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::sheetmetal {

namespace {

/// The flat outline of a punch. `frame` has its center, and X runs along its length.
TopoDS_Shape Outline(const PunchSpec& spec, const gp_Ax2& frame) {
    const gp_Vec x(frame.XDirection());
    const gp_Vec y(frame.YDirection());
    const auto at = [&](double u, double v) { return frame.Location().Translated(x * u + y * v); };
    const double u = 0.5 * spec.lengthMm;
    const double v = 0.5 * spec.widthMm;
    if (spec.kind == PunchKind::Outline) {
        const gp_Pnt& o = frame.Location();
        const gp_Dir& n = frame.Direction();
        const gp_Dir& along = frame.XDirection();
        const auto faces = kernel::MakeProfileFaces(
            spec.outline, {{o.X(), o.Y(), o.Z()}, {n.X(), n.Y(), n.Z()}, {along.X(), along.Y(), along.Z()}});
        return faces ? kernel::OcctShape(faces.value) : TopoDS_Shape();
    }
    if (spec.kind == PunchKind::Rectangle) {
        BRepBuilderAPI_MakePolygon ring(at(-u, -v), at(u, -v), at(u, v), at(-u, v), true);
        return BRepBuilderAPI_MakeFace(ring.Wire(), true).Face();
    }
    if (spec.kind == PunchKind::Slot && u > v + kLengthTolerance) {
        const double s = u - v;
        BRepBuilderAPI_MakeWire ring;
        ring.Add(BRepBuilderAPI_MakeEdge(at(-s, -v), at(s, -v)).Edge());
        ring.Add(BRepBuilderAPI_MakeEdge(GC_MakeArcOfCircle(at(s, -v), at(u, 0.0), at(s, v)).Value()).Edge());
        ring.Add(BRepBuilderAPI_MakeEdge(at(s, v), at(-s, v)).Edge());
        ring.Add(BRepBuilderAPI_MakeEdge(GC_MakeArcOfCircle(at(-s, v), at(-u, 0.0), at(-s, -v)).Value()).Edge());
        return BRepBuilderAPI_MakeFace(ring.Wire(), true).Face();
    }
    const double radius = spec.kind == PunchKind::Slot ? v : u;
    return BRepBuilderAPI_MakeFace(BRepBuilderAPI_MakeWire(BRepBuilderAPI_MakeEdge(gp_Circ(frame, radius)).Edge()).Wire(),
                                   true)
        .Face();
}

/// A cup with walls at 45 degrees that rises from the face of a sheet, whose normal is Z of `frame`.
TopoDS_Shape Cup(const PunchSpec& spec, const gp_Ax2& frame, double t) {
    const double r = 0.5 * spec.lengthMm;
    const double h = spec.heightMm;
    const double inner = r - (std::sqrt(2.0) - 1.0) * t; // The wall is as thick as the sheet.
    const gp_Vec x(frame.XDirection());
    const gp_Vec z(frame.Direction());
    const auto at = [&](double radius, double height) { return frame.Location().Translated(x * radius + z * height); };
    BRepBuilderAPI_MakePolygon ring;
    for (const gp_Pnt& p :
         {at(r, 0.0), at(r - h, h), at(0.0, h), at(0.0, h - t), at(inner - h, h - t), at(inner, -t), at(r, -t)}) {
        ring.Add(p);
    }
    ring.Close();
    return BRepPrimAPI_MakeRevol(BRepBuilderAPI_MakeFace(ring.Wire(), true).Face(),
                                 gp_Ax1(frame.Location(), frame.Direction()))
        .Shape();
}

} // namespace

kernel::Result<EdgeFold> SheetMetalEngine::Punch(const kernel::Shape& sheet, const PunchSpec& spec) {
    using Out = kernel::Result<EdgeFold>;
    const TopoDS_Solid solid = OnlySolid(kernel::OcctShape(sheet));
    const ShapeMap faces = SubShapes(solid, TopAbs_FACE);
    if (spec.face < 0 || spec.face >= faces.Extent()) {
        return Out::Failure("Face not found");
    }
    if (spec.places.empty()) {
        return Out::Failure("The sketch has no points for the punch");
    }
    const bool isDimple = spec.kind == PunchKind::Dimple;
    if (spec.lengthMm <= 0.0 || spec.widthMm <= 0.0) {
        return Out::Failure("The size of the punch must be positive");
    }
    if (spec.kind == PunchKind::Slot && spec.lengthMm < spec.widthMm - kLengthTolerance) {
        return Out::Failure("A slot must be at least as long as it is wide");
    }
    return Guarded("The punch could not be made", [&] {
        const TopoDS_Face face = TopoDS::Face(faces(spec.face + 1));
        const auto inside = PointInside(face);
        if (!inside || BRepAdaptor_Surface(face, false).GetType() != GeomAbs_Plane) {
            return Out::Failure("Select a flat face of the sheet");
        }
        const gp_Vec n(inside->normal);
        gp_Vec x(spec.xDir.x, spec.xDir.y, spec.xDir.z);
        x -= n * x.Dot(n);
        if (x.Magnitude() < kLengthTolerance) {
            return Out::Failure("The sketch of the punch must lie along the face");
        }
        x.Rotate(gp_Ax1(inside->point, inside->normal), spec.angleDeg * std::numbers::pi / 180.0);
        std::vector<TopoDS_Shape> removed;
        std::vector<TopoDS_Shape> added;
        int pieces = 0;
        for (const auto& place : spec.places) {
            const gp_Pnt p(place.x, place.y, place.z);
            const gp_Pnt at = p.Translated(n * gp_Vec(p, inside->point).Dot(n));
            const double t = MaterialDepth(solid, at, inside->normal.Reversed());
            const auto on = NormalAt(face, at);
            if (t < kLengthTolerance || !on) {
                return Out::Failure("A point of the sketch does not lie on the sheet");
            }
            const gp_Ax2 frame(at, inside->normal, gp_Dir(x));
            const TopoDS_Shape shape = Outline(spec, frame);
            const ShapeMap areas = shape.IsNull() ? ShapeMap() : SubShapes(shape, TopAbs_FACE);
            std::vector<TopoDS_Shape> parts;
            for (int i = 1; i <= areas.Extent(); ++i) {
                parts.push_back(BRepPrimAPI_MakePrism(areas(i), n * -t).Shape());
            }
            const TopoDS_Shape hole = parts.empty() ? TopoDS_Shape() : JoinAll(parts); // Outlines can cross.
            if (hole.IsNull()) {
                return Out::Failure("The shape of the punch must be a closed outline");
            }
            pieces += SubShapes(hole, TopAbs_SOLID).Extent();
            const double lost = VolumeOf(hole) - VolumeOf(Overlap(solid, hole));
            if (lost > 1.0e-4 * VolumeOf(hole)) {
                return Out::Failure("The punch goes over the border of the sheet or another hole");
            }
            removed.push_back(hole);
            if (isDimple) {
                if (spec.heightMm < kLengthTolerance ||
                    0.5 * spec.lengthMm - spec.heightMm - (std::sqrt(2.0) - 1.0) * t < kLengthTolerance) {
                    return Out::Failure("A dimple must be more than twice as wide as it is high");
                }
                const gp_Ax2 under(at.Translated(n * -t), inside->normal.Reversed(), gp_Dir(x));
                added.push_back(Cup(spec, spec.down ? under : frame, t));
            }
        }
        const TopoDS_Shape cut = JoinAll(removed);
        const TopoDS_Shape cups = JoinAll(added);
        if (cut.IsNull() || (isDimple && cups.IsNull())) {
            return Out::Failure("The punches could not be joined");
        }
        if (SubShapes(cut, TopAbs_SOLID).Extent() != pieces) {
            return Out::Failure("The punches overlap. Move the points of the sketch apart");
        }
        return Out::Success({kernel::FromOcctShape(cut), isDimple ? kernel::FromOcctShape(cups) : kernel::Shape()});
    });
}

} // namespace spark3d::sheetmetal
