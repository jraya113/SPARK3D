#include "surface_jet.hpp"

#include <BRep_Tool.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>

#include <algorithm>

namespace spark3d::kernel {

gp_XY SurfaceSpot::Steps(const gp_Vec& way) const {
    const double uu1 = u.Dot(u);
    const double uv1 = u.Dot(v);
    const double vv1 = v.Dot(v);
    const double a = way.Dot(u);
    const double b = way.Dot(v);
    const double whole = uu1 * vv1 - uv1 * uv1;
    return {(a * vv1 - b * uv1) / whole, (b * uu1 - a * uv1) / whole};
}

std::array<gp_Vec, 3> SurfaceSpot::Follow(const gp_Vec& first, const gp_Vec& second, const gp_Vec& third) const {
    const gp_Vec up(normal);
    const auto whole = [&](const gp_Vec& wanted, const gp_Vec& forced) {
        return wanted - up * wanted.Dot(up) + up * forced.Dot(up);
    };
    const gp_XY a = Steps(first);
    const gp_Vec bend = uu * (a.X() * a.X()) + uv * (2.0 * a.X() * a.Y()) + vv * (a.Y() * a.Y());
    const gp_Vec two = whole(second, bend);
    const gp_XY b = Steps(two - bend);
    const gp_Vec twist = (uu * (a.X() * b.X()) + uv * (a.X() * b.Y() + a.Y() * b.X()) + vv * (a.Y() * b.Y())) * 3.0 +
                         uuu * (a.X() * a.X() * a.X()) + uuv * (3.0 * a.X() * a.X() * a.Y()) +
                         uvv * (3.0 * a.X() * a.Y() * a.Y()) + vvv * (a.Y() * a.Y() * a.Y());
    return {first, two, whole(third, twist)};
}

std::optional<SurfaceSpot> SpotOn(const Geom_Surface& surface, const gp_Pnt2d& uv) {
    SurfaceSpot spot;
    surface.D3(uv.X(), uv.Y(), spot.at, spot.u, spot.v, spot.uu, spot.vv, spot.uv, spot.uuu, spot.vvv, spot.uuv, spot.uvv);
    const gp_Vec normal = spot.u.Crossed(spot.v);
    const double size = spot.u.Magnitude() * spot.v.Magnitude();
    if (size < 1.0e-12 || normal.Magnitude() < 1.0e-6 * size) {
        return std::nullopt;
    }
    spot.normal = gp_Dir(normal);
    return spot;
}

std::optional<FaceBorder::Point> FaceBorder::At(double parameter) const {
    gp_Pnt2d uv;
    gp_Vec2d run;
    trace->D1(parameter, uv, run);
    auto spot = SpotOn(*surface, uv);
    if (!spot) {
        return std::nullopt;
    }
    gp_Vec along = spot->u * run.X() + spot->v * run.Y();
    if (along.Magnitude() < 1.0e-9) {
        return std::nullopt;
    }
    if (edge.Orientation() == TopAbs_REVERSED) {
        along.Reverse();
    }
    gp_Vec up(spot->normal);
    if (face.Orientation() == TopAbs_REVERSED) {
        up.Reverse();
    }
    return Point{*spot, gp_Dir(along), gp_Dir(along.Crossed(up))};
}

std::vector<FaceBorder> BordersOf(const TopoDS_Shape& body, const TopoDS_Edge& edge) {
    std::vector<FaceBorder> borders;
    if (BRep_Tool::Degenerated(edge)) {
        return borders;
    }
    const ShapeMap faces = SubShapes(body, TopAbs_FACE);
    for (int i = 1; i <= faces.Extent(); ++i) {
        for (TopExp_Explorer it(faces(i), TopAbs_EDGE); it.More(); it.Next()) {
            if (!it.Current().IsSame(edge)) {
                continue;
            }
            FaceBorder border;
            border.edge = TopoDS::Edge(it.Current());
            border.face = TopoDS::Face(faces(i));
            border.surface = BRep_Tool::Surface(border.face);
            border.trace = BRep_Tool::CurveOnSurface(border.edge, border.face, border.first, border.last);
            if (!border.surface.IsNull() && !border.trace.IsNull()) {
                borders.push_back(border);
            }
            break;
        }
    }
    return borders;
}

} // namespace spark3d::kernel
