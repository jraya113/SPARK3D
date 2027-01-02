#include "part_shapes.hpp"

#include <BRepAlgoAPI_Common.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepOffsetAPI_ThruSections.hxx>
#include <BRepPrimAPI_MakeCone.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <GeomAPI_PointsToBSpline.hxx>
#include <Geom_BSplineCurve.hxx>
#include <NCollection_Array1.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax2.hxx>

#include <algorithm>
#include <cmath>

namespace spark3d::startup_pictures {

namespace {

struct Place {
    double radius;
    double height;
};

// `u` runs from 0, where the air comes in, to a quarter turn, where it leaves.
Place Hub(double u) {
    return {50 - 37.0 * std::cos(u), 44 - 38 * std::sin(u)};
}
Place Tip(double u) {
    return {50 - 16.0 * std::cos(u), 44 - 31 * std::sin(u)};
}

/// How far a blade is turned around the axis, in degrees. `side` is 0 at the hub and 1 at the tip.
double Wrap(double u, double side) {
    const double k = u / (kPi / 2);
    return 62 * std::pow(1 - k, 1.7) * (0.62 + 0.38 * side) + 30 * std::pow(k, 2.6);
}

TopoDS_Shape Blade(double start, double thickness) {
    BRepOffsetAPI_ThruSections blade(true, false, 1e-4);
    const int last = 10;
    for (int i = 0; i <= last; ++i) {
        const double u = start + (kPi / 2 - start) * i / last;
        const Place hub = Hub(u);
        const Place tip = Tip(u);
        // Thin at both ends
        const double thin =
            0.35 + 0.65 * std::min(1.0, 4.0 * i / last) * std::min(1.0, 0.45 + 3.0 * (last - i) / last);
        const double atHub = 1.15 * thickness * thin;
        const double atTip = 0.42 * thickness * thin;
        const Place inside{hub.radius - 1.2 * std::cos(u), hub.height - 1.2 * std::sin(u)}; // A little into the hub
        const auto at = [](const Place& p, double degrees, double offset) {
            const double angle = degrees * kPi / 180 + offset / p.radius;
            return gp_Pnt(p.radius * std::cos(angle), p.radius * std::sin(angle), p.height);
        };
        BRepBuilderAPI_MakePolygon section;
        section.Add(at(inside, Wrap(u, 0), -atHub));
        section.Add(at(inside, Wrap(u, 0), atHub));
        section.Add(at(tip, Wrap(u, 1), atTip));
        section.Add(at(tip, Wrap(u, 1), -atTip));
        section.Close();
        blade.AddWire(section.Wire());
    }
    blade.Build();
    return blade.Shape();
}

TopoDS_Shape Wheel() {
    const int steps = 20;
    NCollection_Array1<gp_Pnt> points(1, steps + 1);
    for (int i = 0; i <= steps; ++i) {
        const Place hub = Hub(kPi / 2 * i / steps);
        points.SetValue(i + 1, gp_Pnt(hub.radius, 0, hub.height));
    }
    const Handle(Geom_BSplineCurve) curve = GeomAPI_PointsToBSpline(points).Curve();
    BRepBuilderAPI_MakeWire outline;
    outline.Add(BRepBuilderAPI_MakeEdge(curve).Edge());
    gp_Pnt from = curve->EndPoint();
    for (const gp_Pnt& to : {gp_Pnt(50, 0, 2.2), gp_Pnt(30, 0, 0), gp_Pnt(16, 0, -7), gp_Pnt(5, 0, -7),
                             gp_Pnt(5, 0, curve->StartPoint().Z()), curve->StartPoint()}) {
        outline.Add(BRepBuilderAPI_MakeEdge(from, to).Edge());
        from = to;
    }
    TopoDS_Shape wheel = BRepPrimAPI_MakeRevol(BRepBuilderAPI_MakeFace(outline.Wire()).Face(),
                                               gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1)))
                             .Shape();
    const TopoDS_Shape full = Blade(0.0, 1.0);
    const TopoDS_Shape shorter = Blade(0.52, 0.95);
    const int blades = 7;
    for (int i = 0; i < blades; ++i) {
        wheel = Fuse(wheel, Turned(full, i * 360.0 / blades));
        wheel = Fuse(wheel, Turned(shorter, (i + 0.5) * 360.0 / blades));
    }
    return wheel;
}

void AddPlate(Bodies& bodies) {
    TopoDS_Shape plate = Fuse(Ring(12, 68, -14, -8.5, 1.0), Ring(52, 68, -9, -1, 1.0));
    const TopoDS_Shape screw = Screw("M5", 16);
    Bodies screws;
    for (int i = 0; i < 8; ++i) {
        const double angle = (i * 45 + 22.5) * kPi / 180;
        const double x = 60 * std::cos(angle);
        const double y = 60 * std::sin(angle);
        plate = Cut(plate, Cylinder(2.7, 60, -40, x, y));
        screws.push_back({Moved(screw, x, y, -1, i * 23), Look("brass", 0.15F)});
    }
    bodies.push_back({plate, Look("anodized_blue")});
    bodies.insert(bodies.end(), screws.begin(), screws.end());
}

} // namespace

Bodies TurboWheel() {
    Bodies bodies;
    bodies.push_back({Wheel(), Look("aluminum_polished", 0.19F)});
    // The nut, and the end of the shaft
    const gp_Ax2 cone(gp_Pnt(0, 0, 40), gp_Dir(0, 0, 1));
    const TopoDS_Shape nut =
        BRepAlgoAPI_Common(Hexagon(9.0, 44, 8), BRepPrimAPI_MakeCone(cone, 16, 7.2, 12).Shape()).Shape();
    bodies.push_back({Cut(nut, Cylinder(5, 40, 30)), Look("gold", 0.16F)});
    bodies.push_back({Revolve({{0, -46}, {5, -46}, {5, 53}, {4.2, 55.5}, {0, 55.5}}), Look("steel_polished")});
    bodies.push_back({Revolve({{5, -44}, {10, -44}, {11, -43}, {11, -10}, {13, -8.5}, {13, -7.2}, {5, -7.2}}),
                      Look("steel_polished", 0.14F)});
    AddPlate(bodies);
    return bodies;
}

} // namespace spark3d::startup_pictures
