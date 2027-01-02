#include "part_shapes.hpp"

#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <gp_Vec.hxx>

#include <cmath>

// For Spark Build: a house as a model of 1 : 100. Its long side faces -Y, and the gable with the large window +X.
namespace spark3d::startup_pictures {

namespace {

constexpr double kWest = -62; // Where the walls are
constexpr double kEast = 62;
constexpr double kSouth = -38;
constexpr double kNorth = 38;
constexpr double kEaves = 50;
constexpr double kRidge = 84;
constexpr double kWall = 3.2;
constexpr double kUpperFloor = 25;
constexpr double kSlope = (kRidge - kEaves) / kNorth;

TopoDS_Shape Box(double x1, double y1, double z1, double x2, double y2, double z2) {
    return BRepPrimAPI_MakeBox(gp_Pnt(x1, y1, z1), gp_Pnt(x2, y2, z2)).Shape();
}

/// An outline of points (y, z), made solid from one x to another.
TopoDS_Shape Along(const Section& outline, double from, double to) {
    BRepBuilderAPI_MakePolygon lines;
    for (const auto& [y, z] : outline) {
        lines.Add(gp_Pnt(from, y, z));
    }
    lines.Close();
    return BRepPrimAPI_MakePrism(BRepBuilderAPI_MakeFace(lines.Wire()).Face(), gp_Vec(to - from, 0, 0)).Shape();
}

/// A house without openings, this much smaller on every side.
TopoDS_Shape Block(double inside) {
    const double side = kNorth - inside;
    const double down = inside * std::sqrt(1 + kSlope * kSlope);
    const double eaves = kRidge - down - side * kSlope;
    return Along({{-side, inside}, {side, inside}, {side, eaves}, {0, kRidge - down}, {-side, eaves}}, kWest + inside, kEast - inside);
}

/// The walls, and what is in their openings.
class Front {
public:
    Front(TopoDS_Shape walls, Bodies& bodies) : walls_(std::move(walls)), bodies_(bodies) {}

    /// A window in the long side, with this many panes beside each other.
    void South(double x1, double x2, double z1, double z2, int panes) {
        Cut(Box(x1, kSouth - 1, z1, x2, kSouth + kWall + 1, z2));
        const double y = kSouth + 1.4;
        bodies_.push_back({Box(x1, y + 0.3, z1, x2, y + 0.7, z2), Look("glass")});
        Frame(Box(x1, y - 0.5, z1, x2, y + 1.5, z2));
        const double wide = (x2 - x1) / panes;
        for (int i = 0; i < panes; ++i) {
            OpenFrame(Box(x1 + i * wide + 0.9, y - 1, z1 + 0.9, x1 + (i + 1) * wide - 0.9, y + 2, z2 - 0.9));
        }
        CloseFrame();
    }

    /// A window in the gable.
    void East(double y1, double y2, double z1, double z2, int panes) {
        Cut(Box(kEast - kWall - 1, y1, z1, kEast + 1, y2, z2));
        const double x = kEast - 1.4;
        bodies_.push_back({Box(x - 0.7, y1, z1, x - 0.3, y2, z2), Look("glass")});
        Frame(Box(x - 1.5, y1, z1, x + 0.5, y2, z2));
        const double wide = (y2 - y1) / panes;
        for (int i = 0; i < panes; ++i) {
            OpenFrame(Box(x - 2, y1 + i * wide + 0.9, z1 + 0.9, x + 1, y1 + (i + 1) * wide - 0.9, z2 - 0.9));
        }
        CloseFrame();
    }

    void Door(double x1, double x2, double top) {
        Cut(Box(x1, kSouth - 1, 0, x2, kSouth + kWall + 1, top));
        bodies_.push_back({Box(x1 + 0.3, kSouth + 1, 0.4, x2 - 0.3, kSouth + 2.4, top - 0.3), Look("wood_walnut")});
        bodies_.push_back({Rod(gp_Pnt(x2 - 2, kSouth + 0.1, 6), gp_Pnt(x2 - 2, kSouth + 0.1, 16), 0.45), Look("steel_polished")});
    }

    /// Call it last.
    void Finish() { bodies_.push_back({walls_, Look("plastic_matte_white", 0.7F)}); }

private:
    void Cut(const TopoDS_Shape& opening) { walls_ = startup_pictures::Cut(walls_, opening); }
    void Frame(const TopoDS_Shape& block) { frame_ = block; }
    void OpenFrame(const TopoDS_Shape& pane) { frame_ = startup_pictures::Cut(frame_, pane); }
    void CloseFrame() { bodies_.push_back({frame_, Look("anodized_black")}); }

    TopoDS_Shape walls_;
    TopoDS_Shape frame_;
    Bodies& bodies_;
};

/// Both slopes with standing seams, and a ridge.
void AddRoof(Bodies& bodies) {
    const render::Material metal = Look("anodized_blue", 0.38F);
    constexpr double kOver = 6; // Beyond the walls
    constexpr double kThick = 2.6;
    const double from = kWest - kOver;
    const double to = kEast + kOver;
    for (const int side : {-1, 1}) {
        const double edge = side * (kNorth + kOver);
        const double low = kEaves - kOver * kSlope;
        bodies.push_back({Along({{0, kRidge}, {edge, low}, {edge, low + kThick}, {0, kRidge + kThick}}, from, to), metal});
        constexpr int kSeams = 17;
        for (int i = 0; i <= kSeams; ++i) {
            const double x = from + 0.5 + (to - from - 1) * i / kSeams;
            bodies.push_back({Along({{side * 0.5, kRidge + kThick - 0.2}, {edge, low + kThick - 0.2}, {edge, low + kThick + 1}, {side * 0.5, kRidge + kThick + 1}},
                                    x - 0.35, x + 0.35),
                              metal});
        }
        bodies.push_back({Rod(gp_Pnt(from, edge + side * 1.5, low + 0.6), gp_Pnt(to, edge + side * 1.5, low + 0.6), 1.5), Look("copper_brushed")});
    }
    bodies.push_back({Rod(gp_Pnt(from, 0, kRidge + kThick + 0.3), gp_Pnt(to, 0, kRidge + kThick + 0.3), 1.2), metal});
}

void AddChimney(Bodies& bodies) {
    bodies.push_back({Box(-34, 8, 70, -24, 18, 98), Look("plastic_matte_white", 0.7F)});
    bodies.push_back({Box(-35, 7, 98, -23, 19, 100), Look("steel_black_oxide")});
}

/// The low part at the end, clad with boards.
void AddGarage(Bodies& bodies) {
    constexpr double kFar = -108;
    constexpr double kFront = -24;
    constexpr double kTop = 28;
    bodies.push_back({Box(kFar, kFront, 0, kWest, kNorth, kTop), Look("plastic_gray")});
    constexpr int kBoards = 15;
    for (int i = 0; i < kBoards; ++i) {
        const double x = kFar + (kWest - kFar) * i / kBoards;
        bodies.push_back({Box(x + 0.3, kFront - 1.2, 0.5, x + (kWest - kFar) / kBoards - 0.3, kFront, kTop - 1), Look("wood_oak")});
    }
    bodies.push_back({Box(kFar - 2, kFront - 6, kTop, kWest, kNorth + 2, kTop + 2.6), Look("steel_black_oxide")});
}

/// The floor in front of the living room, the balcony above it with its glass, and the steps of the door.
void AddOutside(Bodies& bodies) {
    bodies.push_back({Box(-116, -72, -4, 84, 52, 0), Look("plastic_gray", 0.8F)});
    constexpr int kPlanks = 9;
    for (int i = 0; i < kPlanks; ++i) {
        const double y = -66 + i * 3.1;
        bodies.push_back({Box(-56, y, 0, 6, y + 2.8, 1.4), Look("wood_oak")});
    }
    bodies.push_back({Box(kEast, -24, kUpperFloor - 2, kEast + 16, 24, kUpperFloor), Look("plastic_matte_white", 0.7F)});
    bodies.push_back({Box(kEast + 14.6, -23.4, kUpperFloor, kEast + 15.2, 23.4, kUpperFloor + 10), Look("glass")});
    bodies.push_back({Rod(gp_Pnt(kEast + 15, -24, kUpperFloor + 10.4), gp_Pnt(kEast + 15, 24, kUpperFloor + 10.4), 0.6), Look("steel_polished")});
    for (const double y : {-23.4, 23.4}) {
        bodies.push_back({Box(kEast, y - 0.3, kUpperFloor, kEast + 14.6, y + 0.3, kUpperFloor + 10), Look("glass")});
        bodies.push_back({Rod(gp_Pnt(kEast, y, kUpperFloor + 10.4), gp_Pnt(kEast + 15, y, kUpperFloor + 10.4), 0.6), Look("steel_polished")});
        bodies.push_back({Cylinder(1.1, kUpperFloor - 2, 0, kEast + 13.5, y * 0.94), Look("steel_black_oxide")});
    }
    bodies.push_back({Box(16, kSouth - 8, 0, 32, kSouth, 1.2), Look("plastic_gray")});
}

/// The upper floor, a wall between the rooms, and warm lamps, which one sees through the windows.
void AddRooms(Bodies& bodies) {
    const double south = kSouth + kWall;
    const double north = kNorth - kWall;
    bodies.push_back({Box(kWest + kWall, south, kUpperFloor - 2, kEast - kWall, north, kUpperFloor), Look("plastic_matte_white", 0.7F)});
    bodies.push_back({Box(kWest + kWall, south, 0, kEast - kWall, north, 0.6), Look("wood_oak")});
    bodies.push_back({Box(10, south, 0.6, 12, north, kUpperFloor - 2), Look("plastic_matte_white", 0.7F)});
    for (const double x : {-36.0, -10.0, 24.0, 46.0}) {
        bodies.push_back({Cylinder(4, 0.6, kUpperFloor - 3, x, -8), Look("led_warm")});
        bodies.push_back({Cylinder(4, 0.6, kUpperFloor + 28, x, -6), Look("led_warm")});
    }
}

} // namespace

Bodies House() {
    Bodies bodies;
    Front front(Cut(Block(0), Block(kWall)), bodies);
    front.South(-54, 4, 1.5, 21, 4);
    front.Door(18, 30, 21);
    front.South(38, 54, 7, 21, 2);
    front.South(-54, -34, 32, 45, 2);
    front.South(-24, -4, 32, 45, 2);
    front.South(10, 54, 32, 45, 4);
    front.East(-20, 20, kUpperFloor, 62, 4);
    front.East(-24, 24, 1.5, 20, 4);
    front.Finish();
    AddRoof(bodies);
    AddChimney(bodies);
    AddGarage(bodies);
    AddOutside(bodies);
    AddRooms(bodies);
    return bodies;
}

} // namespace spark3d::startup_pictures
