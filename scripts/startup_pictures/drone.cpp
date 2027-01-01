#include "part_shapes.hpp"

#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepOffsetAPI_ThruSections.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeTorus.hxx>
#include <GeomAPI_PointsToBSpline.hxx>
#include <Geom_BSplineCurve.hxx>
#include <NCollection_Array1.hxx>
#include <gp_Ax2.hxx>

#include <array>
#include <cmath>

namespace spark3d::startup_pictures {

namespace {

/// The middle of motor `i`.
gp_Pnt MotorPlace(int i) {
    const double angle = (45 + 90 * i) * kPi / 180;
    const double reach = 78 * 1.414;
    return {reach * std::cos(angle), reach * std::sin(angle), 0};
}

TopoDS_Shape PropellerBlade(double radius) {
    constexpr std::array<double, 5> kAlong{0, 0.15, 0.4, 0.75, 1}; // Of the width of the blade
    constexpr std::array<double, 5> kHeight{0, 1, 1.25, 0.7, 0};   // Of its thickness
    BRepOffsetAPI_ThruSections blade(true, false, 1e-4);
    for (int i = 0; i < 8; ++i) {
        const double f = i / 7.0;
        const double r = 6 + (radius - 6) * f;
        const double width = (8 + 11 * std::sin(kPi * std::pow(f, 0.75))) * (f > 0.95 ? 0.45 : 1);
        const double pitch = (34 - 24 * f) * kPi / 180;
        const double thickness = 1.6 - 1.0 * f;
        const double sweep = -3.5 * std::sin(kPi * f) + 6 * f * f;
        const auto at = [&](double along, double y) {
            const double x = (along - 0.35) * width + sweep;
            return gp_Pnt(r, x * std::cos(pitch) - y * std::sin(pitch), x * std::sin(pitch) + y * std::cos(pitch));
        };
        NCollection_Array1<gp_Pnt> upper(1, 5);
        NCollection_Array1<gp_Pnt> lower(1, 5);
        for (int k = 0; k < 5; ++k) {
            const auto n = static_cast<std::size_t>(k);
            upper.SetValue(k + 1, at(kAlong[n], kHeight[n] * thickness));
            lower.SetValue(5 - k, at(kAlong[n], kHeight[n] * thickness * -0.25));
        }
        BRepBuilderAPI_MakeWire section(
            BRepBuilderAPI_MakeEdge(GeomAPI_PointsToBSpline(upper, 3, 3).Curve()).Edge(),
            BRepBuilderAPI_MakeEdge(GeomAPI_PointsToBSpline(lower, 3, 3).Curve()).Edge());
        blade.AddWire(section.Wire());
    }
    blade.Build();
    return blade.Shape();
}

void AddFrame(Bodies& bodies) {
    TopoDS_Shape frame = RoundBox(40, 92, 0, 4, 8, 0.8);
    for (int i = 0; i < 4; ++i) {
        const gp_Pnt motor = MotorPlace(i);
        const double reach = std::hypot(motor.X(), motor.Y());
        const TopoDS_Shape arm = BRepPrimAPI_MakeBox(gp_Pnt(0, -6.5, 0), gp_Pnt(reach, 6.5, 4)).Shape();
        frame = Fuse(frame, Turned(arm, 45 + 90 * i));
        frame = Fuse(frame, Cylinder(15.5, 4, 0, motor.X(), motor.Y()));
    }
    bodies.push_back({frame, Look("carbon_fiber")});
    TopoDS_Shape top = RoundBox(38, 112, 30, 32.2, 9, 0.6);
    for (const double y : {-36.0, -18.0, 0.0, 18.0, 36.0}) {
        top = Cut(top, Moved(RoundBox(20, 10, 20, 40, 4.9, 0.1), 0, y, 0));
    }
    bodies.push_back({top, Look("carbon_fiber")});
    for (const int x : {-1, 1}) {
        for (const double y : {-38.0, -12.0, 14.0, 40.0}) {
            bodies.push_back({Moved(Ring(0.01, 2.7, 4, 30, 0.5), x * 15.5, y, 0), Look("gold", 0.16F)});
            bodies.push_back({Moved(Screw("M3", 6), x * 15.5, y, 32.2, y + x), Look("steel_black_oxide")});
        }
    }
}

void AddElectronics(Bodies& bodies) {
    const render::Material chip = Look("plastic_matte_black");
    bodies.push_back({RoundBox(31, 31, 9, 10.6, 3, 0.2), Look("plastic_blue")});
    bodies.push_back({RoundBox(31, 31, 17, 18.6, 3, 0.2), Look("plastic_blue")});
    bodies.push_back({RoundBox(12, 12, 18.6, 20.4, 0.6, 0.2), chip});
    for (const int x : {-1, 1}) {
        bodies.push_back({Moved(RoundBox(7, 7, 18.6, 20, 0.5, 0.2), 9.5 * x, 8, 0), chip});
    }
    // The camera at the front
    bodies.push_back({Moved(RoundBox(20, 15, 8, 27, 2, 1), 0, -50, 0), chip});
    bodies.push_back({Rod(gp_Pnt(0, -57, 18), gp_Pnt(0, -66, 18), 7.2), Look("steel_black_oxide")});
    bodies.push_back({Rod(gp_Pnt(0, -65.5, 18), gp_Pnt(0, -66.6, 18), 5.4), Look("glass_smoked")});
    bodies.push_back({BRepPrimAPI_MakeTorus(gp_Ax2(gp_Pnt(0, -66, 18), gp_Dir(0, 1, 0)), 6.4, 0.8).Shape(),
                      Look("gold", 0.16F)});
    // The battery with its strap
    bodies.push_back({RoundBox(33, 72, 38.3, 64, 4, 2), chip});
    bodies.push_back({RoundBox(35.5, 16, 33, 65.2, 4.5, 1), Look("paint_blue")});
    for (const int y : {-1, 1}) {
        bodies.push_back({Moved(RoundBox(28, 18, 33, 38, 2, 0.5), 0, y * 24, 0), Look("rubber_black")});
    }
    // The antenna
    bodies.push_back({Tube({{0, 52, 31}, {0, 62, 34}, {0, 70, 48}, {0, 72, 66}}, 1.3), Look("rubber_black")});
    bodies.push_back({Moved(Ring(0.01, 6, 66, 76, 2), 0, 72.3, 0), Look("plastic_yellow")});
}

/// A motor with its propeller. `turn` is the angle of the first blade.
void AddMotor(Bodies& bodies, const gp_Pnt& place, double turn) {
    const auto put = [&](const TopoDS_Shape& shape, const render::Material& look, double angle = 0) {
        bodies.push_back({Moved(shape, place.X(), place.Y(), 0, angle), look});
    };
    put(Ring(0.01, 14, 4, 7, 0.8), Look("anodized_black"));
    put(Ring(8, 11.8, 7.2, 15, 0.5), Look("copper"));
    put(Ring(13, 14.6, 9, 19, 0.3), Look("steel_polished"));
    TopoDS_Shape bell = Revolve(
        {{0, 24.5}, {6, 24.5}, {14, 21}, {14.6, 19}, {14.6, 17.6}, {12.6, 17.6}, {5, 21.5}, {0, 21.5}});
    for (int k = 0; k < 6; ++k) {
        bell = Cut(bell, Cylinder(2.3, 40, 0, 9 * std::cos(k * kPi / 3), 9 * std::sin(k * kPi / 3)));
    }
    put(bell, Look("anodized_blue"));
    put(Ring(0.01, 6.5, 24.5, 31, 0.6), Look("plastic_yellow"));
    const TopoDS_Shape blade = Moved(PropellerBlade(63), 0, 0, 27.5);
    for (int k = 0; k < 3; ++k) {
        put(blade, Look("plastic_yellow"), turn + k * 120);
    }
    put(Ring(0.01, 2.4, 31, 37, 0.5), Look("steel_polished"));
    put(Hexagon(4.6, 31, 4), Look("anodized_blue"));
}

} // namespace

Bodies Drone() {
    Bodies bodies;
    AddFrame(bodies);
    AddElectronics(bodies);
    for (int i = 0; i < 4; ++i) {
        AddMotor(bodies, MotorPlace(i), 58 + i * 37); // No blade points to the name in the picture.
    }
    return bodies;
}

} // namespace spark3d::startup_pictures
