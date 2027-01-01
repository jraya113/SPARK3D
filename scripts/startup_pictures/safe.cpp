#include "part_shapes.hpp"

#include <BRepPrimAPI_MakeSphere.hxx>

#include <cmath>

namespace spark3d::startup_pictures {

namespace {

constexpr double kSize = 150;

/// The wheel in the door, with its handles.
void AddWheel(Bodies& bodies) {
    const render::Material gold = Look("gold", 0.16F);
    const gp_Pnt middle(0, 0, 27);
    for (int i = 0; i < 8; ++i) {
        const double x = std::cos(i * kPi / 4);
        const double y = std::sin(i * kPi / 4);
        bodies.push_back({Rod(middle, gp_Pnt(41 * x, 41 * y, 27), 2.2), gold});
        bodies.push_back({BRepPrimAPI_MakeSphere(gp_Pnt(42 * x, 42 * y, 27), 4.6).Shape(), gold});
    }
    bodies.push_back({Torus(27, 3.4, 27), gold});
}

void AddHinges(Bodies& bodies) {
    const double x = -kSize / 2 + 10.5;
    for (const double y : {-42.0, 42.0}) {
        bodies.push_back({Rod(gp_Pnt(x, y - 13, 5), gp_Pnt(x, y + 13, 5), 5.5), Look("gold", 0.16F)});
        bodies.push_back({Rod(gp_Pnt(x, y - 15.5, 5), gp_Pnt(x, y + 15.5, 5), 3.2), Look("steel_polished")});
    }
}

} // namespace

Bodies Safe() {
    // Made lying on its back
    Bodies lying;
    lying.push_back({Cut(RoundBox(kSize, kSize, -120, 0, 16, 4), RoundBox(kSize - 22, kSize - 22, -9, 30, 11, 2)),
                     Look("paint_metallic_blue")});
    lying.push_back({RoundBox(kSize - 24, kSize - 24, -9, 5, 10, 2.5), Look("aluminum_brushed", 0.42F)});
    lying.push_back({Ring(44, 48, 4, 7, 0.8), Look("gold", 0.16F)});
    lying.push_back({Ring(0.01, 30, 4, 9, 1.5), Look("steel_polished", 0.14F)});
    lying.push_back({Ring(0.01, 9, 8, 34, 1.5), Look("gold", 0.16F)});
    lying.push_back({Ring(0.01, 5, 33, 37, 1.5), Look("steel_polished")});
    AddWheel(lying);
    for (const int x : {-1, 1}) {
        for (const int y : {-1, 1}) {
            lying.push_back({Moved(Screw("M8", 16), x * 51, y * 51, 5, 11 * x + 7 * y), Look("steel_black_oxide")});
        }
    }
    AddHinges(lying);

    Bodies bodies;
    for (const Body& body : lying) {
        bodies.push_back({Turned(body.shape, 90, gp_Dir(1, 0, 0)), body.material});
    }
    for (const int x : {-1, 1}) {
        for (const double y : {20.0, 100.0}) {
            bodies.push_back({Moved(Ring(0.01, 9, -83, -74, 1), x * 55, y, 0), Look("rubber_black")});
        }
    }
    return bodies;
}

} // namespace spark3d::startup_pictures
