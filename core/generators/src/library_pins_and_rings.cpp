// More pins, and the retaining rings in inches. The rest is with the fasteners.
#include "library_rows.hpp"
#include "shape_tools.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::generators::tables {

namespace {

using kernel::Vec3;
using parts::Made;
using Rows = std::vector<RowValues>;

LibraryFamily Pin(std::string id, std::string name, std::string standard, bool inch, std::vector<LibrarySize> sizes, RowMaker make) {
    return NewFamily(std::move(id), std::move(name), std::move(standard), LibraryGroup::Pins, inch, std::move(sizes), std::move(make));
}

/// Named by their first value, with lengths from `least` to `most` times the diameter.
std::vector<LibrarySize> ByDiameter(const Rows& rows, bool inch, double least = 0.0, double most = 0.0) {
    std::vector<LibrarySize> out;
    for (const auto& row : rows) {
        const double d = row.front();
        const double cap = inch ? 8.0 : 200.0;
        out.push_back({inch ? InchName(d) : Short(d), inch ? InMm(row) : row,
                       most > 0.0 ? UsualLengths(least * d, std::min(most * d, cap), inch) : std::vector<double>(), {}});
    }
    return out;
}

/// Three notches along `part` of the pin. Diameter, chamfer.
RowMaker Grooved(double part) {
    return [part](const RowValues& v, double length) {
        const double r = 0.5 * v[0];
        std::vector<Made> notches;
        for (const double degrees : {90.0, 210.0, 330.0}) {
            const auto one = parts::Raised({{0.88 * r, 0.0}, {1.2 * r, -0.25 * r}, {1.2 * r, 0.25 * r}}, -part * length, 1.0);
            const auto turned = one ? kernel::RotateShape(one.value, {}, degrees) : one;
            notches.push_back(turned);
        }
        return parts::Without(parts::DowelPin(v[0], length, v[1]), parts::Together(notches));
    };
}

/// Diameter, chamfer, thread
Made ThreadedDowel(const RowValues& v, double length) {
    const double deep = std::min(2.0 * v[2], 0.6 * length);
    return parts::Without(parts::DowelPin(v[0], length, v[1]), parts::Rod(v[2], -deep, 1.0));
}

/// Diameter, head, its height, groove, its width, from the end to the groove, chamfer
Made GroovedClevis(const RowValues& v, double length) {
    const auto pin = parts::ClevisPin(v[0], length, v[1], v[2], 0.0, 0.0, v[6]);
    const double z = -length + v[5];
    return parts::Without(pin, parts::Without(parts::Rod(1.5 * v[0], z, z + v[4]), parts::Rod(v[3], z - 1.0, z + v[4] + 1.0)));
}

/// A round wire through points, with a ball in each bend.
Made Wire(double diameter, const std::vector<Vec3>& points) {
    Made out;
    for (std::size_t i = 0; i + 1 < points.size(); ++i) {
        const Vec3 way{points[i + 1].x - points[i].x, points[i + 1].y - points[i].y, points[i + 1].z - points[i].z};
        const double length = std::hypot(way.x, way.y, way.z);
        const auto piece = parts::RodAlong(diameter, points[i], {way.x / length, way.y / length, way.z / length}, length);
        const auto joint = kernel::KernelAdapter::MakeSphere(0.5 * diameter, points[i]);
        out = i == 0 ? piece : parts::Fused(out, parts::Fused(joint, piece));
    }
    return out;
}

/// The shape of an R: one leg goes through the pin, the other one around it. The wire's diameter, the whole length
Made SpringCotter(const RowValues& v, double) {
    const double d = v[0];
    const double length = v[1];
    const double eye = 1.6 * d; // Radius of the loop at the end
    std::vector<Vec3> points{{0.0, 0.0, -length + eye}, {0.0, 0.0, 0.0}};
    // Around the loop, to the leg that springs
    for (int i = 1; i <= 8; ++i) {
        const double angle = std::numbers::pi * (1.0 - i / 6.4);
        points.push_back({eye + eye * std::cos(angle), 0.0, eye * std::sin(angle)});
    }
    const double bow = 3.2 * d;
    points.push_back({1.3 * d, 0.0, -0.3 * length});
    points.push_back({1.15 * d + 0.4 * bow, 0.0, -0.4 * length});
    points.push_back({1.15 * d + 0.4 * bow, 0.0, -0.55 * length});
    points.push_back({1.3 * d, 0.0, -0.66 * length});
    points.push_back({2.0 * d, 0.0, -0.76 * length});
    return Wire(d, points);
}

/// A short pin with a ring that snaps over the shaft. Diameter, length, ring
Made LinchPin(const RowValues& v, double) {
    const double d = v[0];
    const double wire = 0.35 * d + 1.0;
    const auto head = parts::Fused(parts::Rod(1.9 * d, 0.0, 1.1 * d), parts::DowelPin(d, v[1], 0.2 * d));
    const double r = 0.5 * v[2];
    return parts::Fused(head, kernel::KernelAdapter::MakeTorus(r, 0.5 * wire, {{0.0, 0.0, 0.55 * d - r}, {0, 1, 0}}));
}

/// Two balls hold the pin, and a ring pulls it out. The length is the grip. Only the diameter
Made BallLockPin(const RowValues& v, double length) {
    const double d = v[0];
    const double ball = 0.36 * d;
    const double tip = 1.1 * d;
    const double collar = 1.8 * d;
    auto pin = parts::Fused(parts::Rod(collar, 0.0, 0.9 * d), parts::Fused(parts::DowelPin(d, length + tip, 0.12 * d), parts::Rod(0.9 * d, 0.0, 1.8 * d)));
    for (const double side : {-1.0, 1.0}) {
        pin = parts::Fused(pin, kernel::KernelAdapter::MakeSphere(0.5 * ball, {side * 0.42 * d, 0.0, -length - 0.5 * ball}));
    }
    const double r = 1.3 * d + 4.0;
    return parts::Fused(pin, kernel::KernelAdapter::MakeTorus(r, 0.12 * d + 0.4, {{0.0, 0.0, 1.35 * d + r}, {0, 1, 0}}));
}

void AddPins(Families& all) {
    all.push_back(Pin("iso-8735", "Dowel pin with internal thread", "ISO 8735", false,
                      ByDiameter({{6, 1.2, 4}, {8, 1.6, 5}, {10, 2, 6}, {12, 2.5, 6}, {16, 3, 8}, {20, 3.5, 10}, {25, 4, 16}, {30, 5, 20}, {40, 6.3, 20}, {50, 8, 24}},
                                 false, 2.5, 10),
                      ThreadedDowel));
    const Rows grooved{{1.5, 0.3}, {2, 0.35}, {2.5, 0.4}, {3, 0.5}, {4, 0.63}, {5, 0.8}, {6, 1.2}, {8, 1.6}, {10, 2}, {12, 2.5}, {16, 3}, {20, 3.5}, {25, 4}};
    all.push_back(Pin("iso-8740", "Grooved pin, full length", "ISO 8740", false, ByDiameter(grooved, false, 3, 12), Grooved(1.1)));
    all.push_back(Pin("iso-8745", "Grooved pin, half length", "ISO 8745", false, ByDiameter(grooved, false, 3, 12), Grooved(0.5)));
    all.push_back(Pin("asme-b18.8.2-coiled", "Coiled spring pin", "ASME B18.8.2", true,
                      ByDiameter({{0.0625, 0.007}, {0.078125, 0.008}, {0.09375, 0.01}, {0.109375, 0.012}, {0.125, 0.014}, {0.15625, 0.017}, {0.1875, 0.021},
                                  {0.21875, 0.025}, {0.25, 0.028}, {0.3125, 0.035}, {0.375, 0.042}, {0.4375, 0.049}, {0.5, 0.056}, {0.625, 0.07}, {0.75, 0.084}},
                                 true, 2, 12),
                      [](const RowValues& v, double length) { return parts::CoiledPin(v[0], v[1], length); }));
    all.push_back(Pin("asme-b18.8.2-grooved", "Grooved pin, full length", "ASME B18.8.2", true,
                      ByDiameter({{0.0625, 0.01}, {0.09375, 0.015}, {0.125, 0.02}, {0.15625, 0.025}, {0.1875, 0.03}, {0.21875, 0.035}, {0.25, 0.04},
                                  {0.3125, 0.045}, {0.375, 0.05}, {0.4375, 0.055}, {0.5, 0.06}},
                                 true, 2, 10),
                      Grooved(1.1)));

    // The groove takes an E-clip after DIN 6799.
    all.push_back(Pin("clevis-pin-groove", "Clevis pin with head and groove", "ISO 2341 sizes", false,
                      ByDiameter({{4, 6, 1, 3.2, 0.64, 1.6, 0.5}, {5, 8, 1.6, 4, 0.74, 1.9, 1}, {6, 10, 2, 5, 0.74, 2, 1}, {8, 14, 3, 6, 0.74, 2.2, 1},
                                  {10, 18, 4, 8, 1.05, 2.9, 1}, {12, 20, 4, 9, 1.15, 3.2, 1.6}, {14, 22, 4, 10, 1.25, 3.4, 1.6}, {16, 25, 4.5, 12, 1.35, 4, 1.6},
                                  {20, 30, 5, 15, 1.55, 4.6, 2}, {24, 36, 6, 19, 1.8, 5.5, 3}},
                                 false, 2, 10),
                      GroovedClevis));
    // Diameter, hole for the cotter pin, from the end to its middle, chamfer
    all.push_back(Pin("clevis-pin-headless-inch", "Clevis pin with two holes", "Inch", true,
                      ByDiameter({{0.1875, 0.08, 0.1, 0.02}, {0.25, 0.08, 0.1, 0.02}, {0.3125, 0.11, 0.13, 0.03}, {0.375, 0.11, 0.13, 0.03}, {0.5, 0.14, 0.16, 0.03},
                                  {0.625, 0.14, 0.18, 0.04}, {0.75, 0.17, 0.2, 0.04}, {0.875, 0.17, 0.22, 0.04}, {1, 0.17, 0.22, 0.04}, {1.25, 0.2, 0.26, 0.05}},
                                 true, 3, 12),
                      [](const RowValues& v, double length) { return parts::ClevisPin(v[0], length, 0.0, 0.0, v[1], v[2], v[3]); }));
    all.push_back(Pin("detent-pin", "Ball lock pin", "Metric", false, ByDiameter({{5}, {6}, {8}, {10}, {12}, {16}, {20}}, false, 2, 10), BallLockPin));
    all.push_back(Pin("detent-pin-inch", "Ball lock pin", "Inch", true,
                      ByDiameter({{0.1875}, {0.25}, {0.3125}, {0.375}, {0.5}, {0.625}, {0.75}, {1}}, true, 2, 10), BallLockPin));
    all.push_back(Pin("din-11024", "Spring cotter, R-shape", "DIN 11024", false,
                      ByDiameter({{2, 42}, {2.5, 48}, {3, 60}, {3.5, 68}, {4, 78}, {5, 97}, {6, 120}, {7, 140}, {8, 158}}, false), SpringCotter));
    all.push_back(Pin("hitch-pin-clip-inch", "Hitch pin clip", "Inch", true,
                      ByDiameter({{0.0625, 1.3125}, {0.09375, 1.9375}, {0.125, 2.5625}, {0.15625, 3}, {0.1875, 3.75}, {0.25, 4.5}}, true), SpringCotter));
    all.push_back(Pin("din-11023", "Linch pin", "DIN 11023", false,
                      ByDiameter({{4.5, 32, 34}, {6, 42, 38}, {8, 45, 42}, {10, 45, 42}, {12, 50, 46}}, false), LinchPin));
    all.push_back(Pin("hitch-pin-linch-inch", "Linch pin", "Inch", true,
                      ByDiameter({{0.1875, 1.25, 1.3}, {0.25, 1.75, 1.5}, {0.3125, 1.75, 1.6}, {0.375, 1.75, 1.6}, {0.4375, 1.75, 1.7}, {0.5, 2, 1.8}}, true), LinchPin));
}

/// Sizes of DIN 471 that the first table leaves out: shaft, thickness, inside diameter, lug, width, holes
const Rows kShaftRings{
    {11, 1, 10.2, 3.3, 1.8, 1.5}, {13, 1, 11.9, 3.4, 2, 1.7}, {19, 1.2, 17.5, 3.9, 2.5, 2},
    {21, 1.2, 19.5, 4.1, 2.7, 2}, {26, 1.2, 24.2, 4.5, 3.1, 2}, {29, 1.5, 26.9, 4.8, 3.4, 2},
    {34, 1.5, 31.5, 5.4, 3.8, 2.5}, {36, 1.75, 33.2, 5.6, 4, 2.5}, {38, 1.75, 35.2, 5.8, 4.2, 2.5},
    {42, 1.75, 38.5, 6.2, 4.5, 2.5}, {48, 1.75, 44.5, 6.9, 5, 2.5}, {52, 2, 47.8, 7, 5.2, 2.5},
    {56, 2, 51.8, 7.3, 5.5, 2.5}, {58, 2, 53.8, 7.3, 5.6, 2.5}, {62, 2, 57.8, 7.5, 6, 2.5},
    {63, 2, 58.8, 7.6, 6.2, 2.5}, {68, 2.5, 63.5, 8, 6.5, 3}, {72, 2.5, 67.5, 8.2, 6.8, 3},
    {78, 2.5, 73.5, 8.6, 7.3, 3}, {82, 2.5, 76.5, 8.7, 7.6, 3}, {88, 3, 82.5, 8.8, 8, 3.5},
    {92, 3, 86.5, 9, 8.4, 3.5}, {105, 4, 98, 9.9, 9.3, 3.5}, {110, 4, 103, 10.1, 9.6, 3.5},
    {115, 4, 108, 10.6, 9.8, 3.5}, {120, 4, 113, 11, 10.2, 3.5}, {125, 4, 118, 11.4, 10.4, 4},
    {130, 4, 123, 11.6, 10.7, 4}, {135, 4, 128, 11.8, 11, 4}, {140, 4, 133, 12, 11.2, 4},
    {145, 4, 138, 12.2, 11.5, 4}, {150, 4, 142, 13, 11.8, 4}, {155, 4, 146, 13, 12, 4}, {160, 4, 151, 13.3, 12.2, 4},
    {165, 4, 155.5, 13.5, 12.5, 4}, {170, 4, 160.5, 13.5, 12.9, 4}, {175, 4, 165.5, 13.5, 12.9, 4},
    {180, 4, 170.5, 14.2, 14, 4}, {185, 4, 175.5, 14.2, 14, 4}, {190, 4, 180.5, 14.2, 14, 4},
    {195, 4, 185.5, 14.2, 14, 4}, {200, 4, 190.5, 14.2, 14, 4}, {210, 5, 198, 14.2, 14, 4},
    {220, 5, 208, 14.2, 14, 4}, {230, 5, 218, 14.2, 14, 4}, {240, 5, 228, 14.2, 14, 4}, {250, 5, 238, 14.2, 14, 4},
    {260, 5, 245, 16.2, 16, 5}, {270, 5, 255, 16.2, 16, 5}, {280, 5, 265, 16.2, 16, 5}, {290, 5, 275, 16.2, 16, 5},
    {300, 5, 285, 16.2, 16, 5}};
/// Of DIN 472: bore, thickness, outside diameter
const Rows kBoreRings{
    {9, 0.8, 9.8}, {11, 1, 11.8}, {13, 1, 14.1}, {17, 1, 18.3}, {21, 1, 22.5}, {31, 1.2, 33.2}, {34, 1.5, 36.5},
    {36, 1.5, 38.8}, {37, 1.5, 39.8}, {38, 1.5, 40.8}, {45, 1.75, 48.5}, {48, 1.75, 51.5}, {56, 2, 60.2},
    {58, 2, 62.2}, {63, 2, 67.2}, {78, 2.5, 82.5}, {82, 3, 87.5}, {88, 3, 93.5}, {92, 3, 97.5}, {95, 3, 100.5},
    {98, 3, 103.5}, {102, 4, 108}, {105, 4, 112}, {108, 4, 115}, {110, 4, 117}, {112, 4, 119}, {115, 4, 122},
    {120, 4, 127}, {125, 4, 132}, {130, 4, 137}, {135, 4, 142}, {140, 4, 147}, {145, 4, 152}, {150, 4, 158},
    {155, 4, 164}, {160, 4, 169}, {165, 4, 174.5}, {170, 4, 179.5}, {175, 4, 184.5}, {180, 4, 189.5}, {185, 4, 194.5},
    {190, 4, 199.5}, {195, 4, 204.5}, {200, 4, 209.5}};
/// In inches: shaft, inside diameter, thickness
const Rows kShaftRingsInch{
    {0.25, 0.225, 0.025}, {0.281, 0.256, 0.025}, {0.312, 0.281, 0.025}, {0.344, 0.309, 0.025}, {0.375, 0.338, 0.025},
    {0.406, 0.366, 0.025}, {0.438, 0.395, 0.025}, {0.5, 0.461, 0.035}, {0.562, 0.521, 0.035}, {0.594, 0.55, 0.035},
    {0.625, 0.579, 0.035}, {0.688, 0.635, 0.042}, {0.75, 0.693, 0.042}, {0.812, 0.751, 0.042}, {0.875, 0.81, 0.042},
    {0.938, 0.867, 0.042}, {1, 0.925, 0.042}, {1.062, 0.982, 0.05}, {1.125, 1.041, 0.05}, {1.188, 1.098, 0.05},
    {1.25, 1.156, 0.05}, {1.312, 1.214, 0.05}, {1.375, 1.272, 0.05}, {1.438, 1.333, 0.05}, {1.5, 1.387, 0.05},
    {1.562, 1.446, 0.062}, {1.625, 1.503, 0.062}, {1.688, 1.56, 0.062}, {1.75, 1.618, 0.062}, {1.812, 1.675, 0.062},
    {1.875, 1.735, 0.062}, {2, 1.85, 0.062}, {2.062, 1.906, 0.078}, {2.125, 1.964, 0.078}, {2.25, 2.081, 0.078},
    {2.312, 2.139, 0.078}, {2.375, 2.197, 0.078}, {2.438, 2.255, 0.078}, {2.5, 2.313, 0.078}, {2.625, 2.428, 0.078},
    {2.688, 2.485, 0.078}, {2.75, 2.543, 0.093}, {2.875, 2.659, 0.093}, {3, 2.775, 0.093}};
/// Bore, outside diameter, thickness
const Rows kBoreRingsInch{
    {0.25, 0.28, 0.015}, {0.312, 0.346, 0.015}, {0.375, 0.415, 0.025}, {0.438, 0.482, 0.025}, {0.5, 0.548, 0.035}, {0.562, 0.62, 0.035},
    {0.625, 0.694, 0.035}, {0.688, 0.763, 0.035}, {0.75, 0.831, 0.035}, {0.812, 0.901, 0.042}, {0.875, 0.971, 0.042},
    {0.938, 1.041, 0.042}, {1, 1.111, 0.042}, {1.062, 1.18, 0.05}, {1.125, 1.249, 0.05}, {1.188, 1.319, 0.05},
    {1.25, 1.388, 0.05}, {1.312, 1.456, 0.05}, {1.375, 1.526, 0.05}, {1.438, 1.596, 0.05}, {1.5, 1.66, 0.05},
    {1.562, 1.734, 0.062}, {1.625, 1.804, 0.062}, {1.688, 1.874, 0.062}, {1.75, 1.942, 0.062}, {1.812, 2.012, 0.062},
    {1.875, 2.072, 0.062}, {1.938, 2.141, 0.062}, {2, 2.21, 0.062}, {2.062, 2.28, 0.078}, {2.125, 2.35, 0.078},
    {2.188, 2.415, 0.078}, {2.25, 2.49, 0.078}, {2.312, 2.56, 0.078}, {2.375, 2.63, 0.078}, {2.44, 2.702, 0.078},
    {2.5, 2.775, 0.078}, {2.625, 2.91, 0.078}, {2.75, 3.05, 0.093}, {2.875, 3.2, 0.093}, {3, 3.325, 0.093}};
/// Shaft, groove, inside diameter, thickness, outside diameter
const Rows kEClipsInch{
    {0.062, 0.052, 0.051, 0.01, 0.156}, {0.094, 0.074, 0.073, 0.015, 0.187}, {0.125, 0.095, 0.094, 0.015, 0.23},
    {0.14, 0.105, 0.102, 0.025, 0.27}, {0.156, 0.116, 0.114, 0.025, 0.282}, {0.172, 0.127, 0.125, 0.025, 0.312},
    {0.188, 0.147, 0.145, 0.025, 0.335}, {0.219, 0.188, 0.185, 0.025, 0.437}, {0.25, 0.21, 0.207, 0.025, 0.527},
    {0.312, 0.25, 0.243, 0.025, 0.5}, {0.375, 0.303, 0.3, 0.035, 0.66}, {0.438, 0.343, 0.337, 0.035, 0.687},
    {0.5, 0.396, 0.392, 0.042, 0.8}, {0.625, 0.485, 0.48, 0.042, 0.94}, {0.75, 0.58, 0.574, 0.05, 1.12},
    {0.875, 0.675, 0.668, 0.05, 1.3}, {0.984, 0.835, 0.822, 0.05, 1.5}, {1.188, 1.079, 1.066, 0.062, 1.626}};

/// The lugs of rings whose table does not give them follow the DIN rings of about the same size: lug, width, holes
std::array<double, 3> LugsFor(double diameter, bool shaft) {
    const double of = diameter / 10.0;
    const double hole = std::min(3.5, 1.0 + 0.035 * diameter);
    return shaft ? std::array{3.3 * std::pow(of, 0.46), 1.8 * std::pow(of, 0.7), hole}
                 : std::array{3.2 * std::pow(of, 0.47), 1.4 * std::pow(of, 0.79), hole};
}

LibraryFamily Ring(std::string id, std::string name, std::string standard, std::vector<LibrarySize> sizes, RowMaker make) {
    return NewFamily(std::move(id), std::move(name), std::move(standard), LibraryGroup::Rings, true, std::move(sizes), std::move(make));
}

void AddRings(Families& all) {
    const auto lugged = [](bool shaft) {
        return [shaft](const RowValues& v, double) {
            const auto [lug, width, hole] = LugsFor(v[0], shaft);
            return shaft ? parts::ShaftRing(v[1], v[2], lug, width, hole) : parts::BoreRing(v[1], v[2], lug, width, hole);
        };
    };
    all.push_back(Ring("asme-b18.27-shaft", "Retaining ring for shafts", "ASME B18.27", ByDiameter(kShaftRingsInch, true), lugged(true)));
    all.push_back(Ring("asme-b18.27-bore", "Retaining ring for bores", "ASME B18.27", ByDiameter(kBoreRingsInch, true), lugged(false)));
    all.push_back(Ring("asme-b18.27-e", "E-clip for shafts", "ASME B18.27", ByDiameter(kEClipsInch, true),
                       [](const RowValues& v, double) { return parts::EClip(v[1], v[4], v[3], 0.86 * v[1]); }));
}

} // namespace

Families PinsAndRings() {
    Families all;
    AddPins(all);
    AddRings(all);
    return all;
}

void AddRingSizes(Families& all) {
    for (auto& family : all) {
        const bool shaft = family.id == "din-471";
        if (!shaft && family.id != "din-472") {
            continue;
        }
        for (auto row : shaft ? kShaftRings : kBoreRings) {
            if (!shaft) {
                const auto lugs = LugsFor(row[0], false);
                row.insert(row.end(), lugs.begin(), lugs.end());
            }
            family.sizes.push_back({Short(row[0]), row, {}, {}});
        }
        std::sort(family.sizes.begin(), family.sizes.end(), [](const auto& a, const auto& b) { return a.values.front() < b.values.front(); });
    }
}

} // namespace spark3d::generators::tables
