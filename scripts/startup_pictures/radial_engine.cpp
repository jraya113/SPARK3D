#include "part_shapes.hpp"

#include <cmath>

namespace spark3d::startup_pictures {

namespace {

// The engine is made with its shaft along Z, and each cylinder first stands on Z too.

TopoDS_Shape Barrel() {
    Section section{{0, 38}, {18, 38}};
    for (int i = 0; i < 11; ++i) { // Fins
        const double z = 44 + i * 3.4;
        section.insert(section.end(), {{18, z}, {24.5, z + 0.3}, {24.5, z + 1.3}, {18, z + 1.6}});
    }
    section.insert(section.end(), {{18, 82}, {0, 82}});
    return Revolve(section);
}

TopoDS_Shape Head() {
    Section section{{0, 82}, {21, 82}};
    for (int i = 0; i < 8; ++i) { // Larger fins, that get shorter toward the end
        const double z = 84 + i * 3.9;
        const double outer = 27.5 - 0.055 * i * i * 3;
        const double inner = 21 - i * 0.5;
        section.insert(section.end(), {{inner, z}, {outer, z + 0.3}, {outer, z + 1.5}, {inner, z + 1.8}});
    }
    section.insert(section.end(), {{17, 115}, {0, 117}});
    return Revolve(section);
}

Bodies CylinderParts() {
    Bodies parts;
    parts.push_back({Barrel(), Look("steel_black_oxide")});
    parts.push_back({Head(), Look("aluminum_cast")});
    parts.push_back({Revolve({{0, 36}, {25, 36}, {25, 39.5}, {0, 39.5}}), Look("steel_machined")});
    const TopoDS_Shape bolt = Screw("M4", 8);
    for (int k = 0; k < 8; ++k) {
        const double angle = k * kPi / 4 + 0.39;
        parts.push_back({Moved(bolt, 22.2 * std::cos(angle), 22.2 * std::sin(angle), 39.5, k * 20), Look("brass", 0.15F)});
    }
    // -X is the front of the engine. There are the rocker covers, and the rods that push the valves.
    for (const int k : {-1, 1}) {
        parts.push_back({Rod(gp_Pnt(-2, k * 13, 112), gp_Pnt(-21, k * 15, 112), 7.2), Look("gold", 0.18F)});
        parts.push_back({Rod(gp_Pnt(-21, k * 15, 112), gp_Pnt(-23.5, k * 15.3, 112), 5.2), Look("steel_polished")});
        parts.push_back({Rod(gp_Pnt(-26, k * 9, 34), gp_Pnt(-17, k * 15, 108), 2.5), Look("steel_polished", 0.12F)});
        parts.push_back({Rod(gp_Pnt(-26.3, k * 8.8, 31), gp_Pnt(-25, k * 9.7, 42), 4), Look("gold", 0.18F)});
    }
    parts.push_back({Tube({{8, 20, 98}, {16, 33, 98}, {24, 38, 90}, {30, 37, 70}}, 5.6), Look("copper")});
    // The spark plug
    parts.push_back({Rod(gp_Pnt(-10, -23, 100), gp_Pnt(-14, -33, 103), 2.6), Look("ceramic_white")});
    parts.push_back({Rod(gp_Pnt(-6, -16, 98.6), gp_Pnt(-10, -23, 100), 3.6), Look("brass", 0.15F)});
    return parts;
}

void AddMiddle(Bodies& bodies) {
    bodies.push_back({Revolve({{0, -26}, {34, -26}, {38, -22}, {38, 20}, {36, 24}, {0, 24}}), Look("aluminum_cast")});
    bodies.push_back({Revolve({{0, 24}, {40, 24}, {40, 28}, {33, 30}, {30, 40}, {20, 52}, {15, 54}, {0, 54}}),
                      Look("anodized_blue")});
    for (int i = 0; i < 14; ++i) {
        const double angle = i * 2 * kPi / 14;
        bodies.push_back({Moved(Screw("M4", 8), 36.3 * std::cos(angle), 36.3 * std::sin(angle), 28.2, i * 25),
                          Look("brass", 0.15F)});
    }
    bodies.push_back({Revolve({{0, 50}, {9, 50}, {9, 78}, {7, 80}, {7, 92}, {6, 93}, {0, 93}}),
                      Look("steel_polished", 0.12F)});
    bodies.push_back({Ring(8.8, 24, 64, 69, 1), Look("steel_machined")});
    for (int i = 0; i < 6; ++i) {
        const double angle = i * kPi / 3;
        bodies.push_back({Moved(Screw("M5", 10), 17 * std::cos(angle), 17 * std::sin(angle), 69, i * 13),
                          Look("steel_black_oxide")});
    }
    bodies.push_back({Torus(76, 7, -32), Look("copper")});
    bodies.push_back({Revolve({{0, -60}, {28, -60}, {32, -56}, {32, -26}, {0, -26}}), Look("anodized_black")});
}

} // namespace

Bodies RadialEngine() {
    Bodies flat;
    const Bodies cylinder = CylinderParts();
    const int cylinders = 7;
    for (int i = 0; i < cylinders; ++i) {
        for (const Body& part : cylinder) {
            flat.push_back({Turned(Turned(part.shape, 90, gp_Dir(0, 1, 0)), 90 + i * 360.0 / cylinders), part.material});
        }
    }
    AddMiddle(flat);
    Bodies bodies;
    for (const Body& body : flat) {
        bodies.push_back({Turned(body.shape, 90, gp_Dir(1, 0, 0)), body.material});
    }
    return bodies;
}

} // namespace spark3d::startup_pictures
