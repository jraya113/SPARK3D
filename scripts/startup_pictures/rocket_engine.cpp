#include "part_shapes.hpp"

#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <GeomAPI_PointsToBSpline.hxx>
#include <Geom_BSplineCurve.hxx>
#include <NCollection_Array1.hxx>
#include <gp_Ax1.hxx>

#include <cmath>

namespace spark3d::startup_pictures {

namespace {

/// The inner radius of the nozzle and the chamber above it.
double Inside(double height) {
    if (height <= 100) {
        return 17 + 46 * (1 - std::pow(height / 100, 1.75));
    }
    if (height < 122) {
        const double k = (height - 100) / 22;
        return 17 + 15 * k * k * (3 - 2 * k);
    }
    return 32.0;
}

Handle(Geom_BSplineCurve) WallCurve(double thickness) {
    const int count = 27;
    NCollection_Array1<gp_Pnt> points(1, count);
    for (int i = 0; i < count; ++i) {
        points.SetValue(i + 1, gp_Pnt(Inside(i * 5.0) + thickness, 0, i * 5.0));
    }
    return GeomAPI_PointsToBSpline(points).Curve();
}

void AddNozzle(Bodies& bodies) {
    const Handle(Geom_BSplineCurve) inner = WallCurve(0);
    const Handle(Geom_BSplineCurve) outer = WallCurve(2.4);
    BRepBuilderAPI_MakeWire wall(BRepBuilderAPI_MakeEdge(outer).Edge());
    wall.Add(BRepBuilderAPI_MakeEdge(outer->EndPoint(), inner->EndPoint()).Edge());
    wall.Add(BRepBuilderAPI_MakeEdge(inner).Edge());
    wall.Add(BRepBuilderAPI_MakeEdge(inner->StartPoint(), outer->StartPoint()).Edge());
    bodies.push_back({BRepPrimAPI_MakeRevol(BRepBuilderAPI_MakeFace(wall.Wire()).Face(),
                                            gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1)))
                          .Shape(),
                      Look("copper_brushed", 0.2F)});
    // Cooling pipes along the wall
    std::vector<gp_Pnt> line;
    for (int i = 0; i <= 8; ++i) {
        const double z = 5 + i * 13.8;
        line.emplace_back(Inside(z) + 2.7, 0, z);
    }
    const TopoDS_Shape pipe = Tube(line, 0.95);
    const int pipes = 40;
    for (int i = 0; i < pipes; ++i) {
        bodies.push_back({Turned(pipe, i * 360.0 / pipes), Look("copper", 0.14F)});
    }
    bodies.push_back({Torus(Inside(3) + 5, 4.6, 4), Look("steel_polished", 0.14F)});
    for (const double z : {30.0, 50.0, 68.0}) {
        bodies.push_back({Ring(Inside(z) + 1.5, Inside(z) + 6, z, z + 2.6, 0.5), Look("steel_machined")});
    }
}

void AddCircleOfScrews(Bodies& bodies, const TopoDS_Shape& screw, int count, double radius, double height, double turn) {
    for (int i = 0; i < count; ++i) {
        const double angle = i * 2 * kPi / count;
        bodies.push_back(
            {Moved(screw, radius * std::cos(angle), radius * std::sin(angle), height, i * turn), Look("brass", 0.15F)});
    }
}

void AddChamber(Bodies& bodies) {
    bodies.push_back({Torus(37.5, 4.6, 122), Look("anodized_blue")});
    bodies.push_back({Ring(31, 43, 128, 133, 0.8), Look("steel_machined")});
    bodies.push_back({Ring(0.01, 43, 133.4, 138.4, 0.8), Look("steel_machined")});
    AddCircleOfScrews(bodies, Screw("M4", 12), 16, 39.3, 138.4, 21);
    bodies.push_back(
        {Revolve({{0, 138}, {33, 138}, {32, 148}, {26, 157}, {16, 162}, {10, 163}, {10, 176}, {0, 176}}),
         Look("anodized_blue")});
    bodies.push_back({Ring(0.01, 16, 176, 180, 0.7), Look("steel_polished")});
    AddCircleOfScrews(bodies, Screw("M4", 10), 6, 12.5, 180, 9);
}

/// The pump beside the engine, and its lines.
void AddPump(Bodies& bodies) {
    const double turn = -20;
    const auto beside = [&](const TopoDS_Shape& shape) { return Turned(Moved(shape, 72, 0, 0), turn); };
    bodies.push_back({beside(Revolve({{0, 84},
                                      {13, 84},
                                      {15, 86},
                                      {15, 104},
                                      {21, 108},
                                      {21, 120},
                                      {15, 124},
                                      {15, 142},
                                      {19, 145},
                                      {19, 156},
                                      {13, 160},
                                      {8, 162},
                                      {8, 172},
                                      {0, 172}})),
                      Look("aluminum_cast")});
    for (const double z : {104.0, 122.5, 141.0}) {
        bodies.push_back({beside(Ring(14, 22.5, z, z + 3, 0.5)), Look("steel_machined")});
    }
    bodies.push_back({beside(Ring(0.01, 11, 172, 176, 0.5)), Look("steel_polished")});
    bodies.push_back({beside(Torus(17, 5.5, 114)), Look("gold", 0.18F)});
    const auto line = [&](const std::vector<gp_Pnt>& points, double radius, const render::Material& look) {
        bodies.push_back({Turned(Tube(points, radius), turn), look});
    };
    line({{72, 0, 176}, {68, 0, 192}, {48, 0, 202}, {20, 0, 200}, {3, 0, 190}, {0, 0, 180}}, 6.5,
         Look("steel_polished", 0.12F));
    line({{74, -15, 114}, {82, -34, 96}, {84, -36, 50}, {74, -22, 16}, {62, -10, 5}}, 5, Look("steel_polished", 0.12F));
    line({{72, 0, 86}, {66, 0, 74}, {50, 0, 78}, {42, 0, 100}, {39, 0, 122}}, 5, Look("copper", 0.14F));
}

} // namespace

Bodies RocketEngine() {
    Bodies bodies;
    AddNozzle(bodies);
    AddChamber(bodies);
    AddPump(bodies);
    return bodies;
}

} // namespace spark3d::startup_pictures
