#include "print_shapes.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakePrism.hxx>

#include <algorithm>
#include <cmath>

namespace spark3d::kernel::print {

Place PlaceOf(const Axis3& along, const Vec3& side) {
    const gp_Ax2 axes(ToPoint(along.origin), ToDirection(along.direction), ToDirection(side));
    return {axes.Location(), axes.XDirection(), axes.Direction()};
}

TopoDS_Shape Prism(const std::vector<gp_Pnt>& corners, const gp_Vec& path) {
    BRepBuilderAPI_MakePolygon outline;
    for (const auto& corner : corners) {
        outline.Add(corner);
    }
    outline.Close();
    // Both throw a Standard_Failure when they are asked for a shape that they could not make.
    TopoDS_Shape solid = BRepPrimAPI_MakePrism(BRepBuilderAPI_MakeFace(outline.Wire(), true).Face(), path).Shape();
    OrientSolid(solid);
    return solid;
}

TopoDS_Shape Block(const Place& place, Span x, Span y, Span z) {
    return Prism({place.Point(x.from, y.from, z.from), place.Point(x.to, y.from, z.from), place.Point(x.to, y.to, z.from),
                  place.Point(x.from, y.to, z.from)},
                 gp_Vec(place.z) * (z.to - z.from));
}

TopoDS_Shape Rod(const Place& place, double radius, Span z) {
    return BRepPrimAPI_MakeCylinder(gp_Ax2(place.Point(0.0, 0.0, z.from), place.z, place.x), radius, z.to - z.from).Shape();
}

namespace {

std::vector<Shape> Wrapped(const std::vector<TopoDS_Shape>& solids) {
    std::vector<Shape> out;
    out.reserve(solids.size());
    for (const auto& solid : solids) {
        out.push_back(WrapShape(solid));
    }
    return out;
}

} // namespace

Out United(const std::vector<TopoDS_Shape>& solids) {
    return solids.empty() ? Out::Failure("There is nothing to make") : UniteSolids(Wrapped(solids));
}

Out Together(const std::vector<TopoDS_Shape>& solids) {
    return solids.empty() ? Out::Failure("There is nothing to make") : MakeCompound(Wrapped(solids));
}

double VolumeOf(const Shape& shape) {
    const auto volume = KernelAdapter::ComputeVolume(shape);
    return volume ? volume.value : 0.0;
}

FlatBorder::FlatBorder(const TopoDS_Shape& face, const Place& place) {
    constexpr int kSteps = 48;
    const ShapeMap edges = SubShapes(face, TopAbs_EDGE);
    for (int i = 1; i <= edges.Extent(); ++i) {
        const BRepAdaptor_Curve curve(TopoDS::Edge(edges.FindKey(i)));
        const int steps = curve.GetType() == GeomAbs_Line ? 1 : kSteps;
        std::vector<Vec2> line;
        for (int k = 0; k <= steps; ++k) {
            const double at = curve.FirstParameter() + (curve.LastParameter() - curve.FirstParameter()) * k / steps;
            const gp_Vec from(place.at, curve.Value(at));
            const Vec2 p{from.Dot(gp_Vec(place.x)), from.Dot(gp_Vec(place.Y()))};
            min_ = {std::min(min_.u, p.u), std::min(min_.v, p.v)};
            max_ = {std::max(max_.u, p.u), std::max(max_.v, p.v)};
            line.push_back(p);
        }
        lines_.push_back(std::move(line));
    }
}

bool FlatBorder::Contains(const Vec2& p) const {
    bool inside = false;
    for (const auto& line : lines_) {
        for (std::size_t i = 1; i < line.size(); ++i) {
            const Vec2 &a = line[i - 1], &b = line[i];
            if ((a.v > p.v) != (b.v > p.v) && p.u < a.u + (b.u - a.u) * (p.v - a.v) / (b.v - a.v)) {
                inside = !inside;
            }
        }
    }
    return inside;
}

double FlatBorder::DistanceTo(const Vec2& p) const {
    double least = 1.0e100;
    for (const auto& line : lines_) {
        for (std::size_t i = 1; i < line.size(); ++i) {
            const Vec2 &a = line[i - 1], &b = line[i];
            const double du = b.u - a.u, dv = b.v - a.v;
            const double length = du * du + dv * dv;
            const double t = length > 0.0 ? std::clamp(((p.u - a.u) * du + (p.v - a.v) * dv) / length, 0.0, 1.0) : 0.0;
            least = std::min(least, std::hypot(a.u + t * du - p.u, a.v + t * dv - p.v));
        }
    }
    return least;
}

} // namespace spark3d::kernel::print
