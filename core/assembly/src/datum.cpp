#include "spark3d/assembly/datum.hpp"

#include "spark3d/kernel/occt_shape.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <GeomAbs_CurveType.hxx>
#include <GeomAbs_SurfaceType.hxx>
#include <NCollection_IndexedMap.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <gp_Ax3.hxx>
#include <gp_Circ.hxx>
#include <gp_Cone.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Elips.hxx>
#include <gp_Lin.hxx>
#include <gp_Pln.hxx>
#include <gp_Sphere.hxx>
#include <gp_Torus.hxx>

#include <cmath>
#include <string>

namespace spark3d::assembly {

namespace {

using Out = kernel::Result<Datum>;
using ShapeMap = NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher>;

kernel::Vec3 From(const gp_Pnt& p) { return {p.X(), p.Y(), p.Z()}; }
kernel::Vec3 From(const gp_Dir& d) { return {d.X(), d.Y(), d.Z()}; }

Datum OnAxis(const gp_Ax3& frame, const gp_Pnt& point, double radius) {
    return {Datum::Form::Axis, From(point), From(frame.Direction()), From(frame.XDirection()), radius};
}

/// The point halfway along the face, on its axis.
gp_Pnt Middle(const BRepAdaptor_Surface& surface, const gp_Ax3& frame, double perParameter) {
    const double v = 0.5 * (surface.FirstVParameter() + surface.LastVParameter());
    return frame.Location().Translated(gp_Vec(frame.Direction()) * (v * perParameter));
}

gp_Dir Outward(const TopoDS_Face& face, const gp_Pln& plane) {
    // A plane with a left-handed frame has its normal against the axis.
    gp_Dir normal = plane.Axis().Direction();
    if (!plane.Direct()) {
        normal.Reverse();
    }
    if (face.Orientation() == TopAbs_REVERSED) {
        normal.Reverse();
    }
    return normal;
}

template <typename Action>
Out Guarded(const Action& action) {
    try {
        return action();
    } catch (const Standard_Failure& ex) {
        return Out::Failure(std::string("This cannot be used for a constraint: ") +
                            (ex.what() ? ex.what() : "geometry kernel error"));
    }
}

TopoDS_Shape Find(const kernel::Shape& shape, TopAbs_ShapeEnum kind, int index) {
    ShapeMap map;
    if (!shape.IsNull()) {
        TopExp::MapShapes(kernel::OcctShape(shape), kind, map);
    }
    return index >= 0 && index < map.Extent() ? map.FindKey(index + 1) : TopoDS_Shape();
}

} // namespace

Out DatumOfFace(const kernel::Shape& shape, int faceIndex) {
    return Guarded([&]() -> Out {
        const TopoDS_Shape found = Find(shape, TopAbs_FACE, faceIndex);
        if (found.IsNull()) {
            return Out::Failure("The face is not there any more");
        }
        const TopoDS_Face face = TopoDS::Face(found);
        const BRepAdaptor_Surface surface(face);
        switch (surface.GetType()) {
        case GeomAbs_Plane: {
            const gp_Pln plane = surface.Plane();
            GProp_GProps area;
            BRepGProp::SurfaceProperties(face, area);
            return Out::Success({Datum::Form::Plane, From(area.CentreOfMass()), From(Outward(face, plane)),
                                 From(plane.XAxis().Direction()), 0.0});
        }
        case GeomAbs_Cylinder: {
            const gp_Cylinder cylinder = surface.Cylinder();
            return Out::Success(OnAxis(cylinder.Position(), Middle(surface, cylinder.Position(), 1.0), cylinder.Radius()));
        }
        case GeomAbs_Cone: {
            const gp_Cone cone = surface.Cone();
            return Out::Success(
                OnAxis(cone.Position(), Middle(surface, cone.Position(), std::cos(cone.SemiAngle())), 0.0));
        }
        case GeomAbs_Torus: {
            const gp_Torus torus = surface.Torus();
            return Out::Success(OnAxis(torus.Position(), torus.Location(), 0.0));
        }
        case GeomAbs_Sphere: {
            const gp_Sphere sphere = surface.Sphere();
            const gp_Ax3 frame = sphere.Position();
            return Out::Success({Datum::Form::Point, From(sphere.Location()), From(frame.Direction()),
                                 From(frame.XDirection()), sphere.Radius()});
        }
        default: return Out::Failure("Constraints need a flat, cylindrical, conical or spherical face");
        }
    });
}

Out DatumOfEdge(const kernel::Shape& shape, int edgeIndex) {
    return Guarded([&]() -> Out {
        const TopoDS_Shape found = Find(shape, TopAbs_EDGE, edgeIndex);
        if (found.IsNull()) {
            return Out::Failure("The edge is not there any more");
        }
        const BRepAdaptor_Curve curve(TopoDS::Edge(found));
        if (curve.GetType() == GeomAbs_Line) {
            const gp_Pnt middle = curve.Value(0.5 * (curve.FirstParameter() + curve.LastParameter()));
            const gp_Dir direction = curve.Line().Direction();
            const gp_Ax3 frame(middle, direction);
            return Out::Success(OnAxis(frame, middle, 0.0));
        }
        gp_Ax2 frame;
        if (curve.GetType() == GeomAbs_Circle) {
            frame = curve.Circle().Position();
        } else if (curve.GetType() == GeomAbs_Ellipse) {
            frame = curve.Ellipse().Position();
        } else {
            return Out::Failure("Constraints need a straight or a round edge");
        }
        Datum rim{Datum::Form::Axis, From(frame.Location()), From(frame.Direction()), From(frame.XDirection()), 0.0};
        // Around a flat face the rim takes the side of that face.
        ShapeMap faces;
        TopExp::MapShapes(kernel::OcctShape(shape), TopAbs_FACE, faces);
        for (int i = 1; i <= faces.Extent(); ++i) {
            ShapeMap edges;
            TopExp::MapShapes(faces.FindKey(i), TopAbs_EDGE, edges);
            if (!edges.Contains(found)) {
                continue;
            }
            const TopoDS_Face face = TopoDS::Face(faces.FindKey(i));
            const BRepAdaptor_Surface surface(face);
            if (surface.GetType() == GeomAbs_Plane) {
                const gp_Dir outward = Outward(face, surface.Plane());
                if (outward.IsParallel(frame.Direction(), 1.0e-6)) {
                    rim.form = Datum::Form::Circle;
                    rim.direction = From(outward);
                    break;
                }
            }
        }
        return Out::Success(rim);
    });
}

} // namespace spark3d::assembly
