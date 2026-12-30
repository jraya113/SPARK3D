#include "spark3d/generators/bearings.hpp"

#include "bearing_shapes.hpp"
#include "shape_tools.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"

#include <algorithm>
#include <cmath>

namespace spark3d::generators {

namespace {

using kernel::KernelAdapter;
using kernel::Result;
using kernel::Shape;
using Made = Result<Shape>;
using Sizes = std::vector<BearingSize>;

const Sizes k60{{10, 26, 8},   {12, 28, 8},   {15, 32, 9},   {17, 35, 10},  {20, 42, 12},  {25, 47, 12},
                {30, 55, 13},  {35, 62, 14},  {40, 68, 15},  {45, 75, 16},  {50, 80, 16},  {55, 90, 18},
                {60, 95, 18},  {65, 100, 18}, {70, 110, 20}, {75, 115, 20}, {80, 125, 22}, {85, 130, 22},
                {90, 140, 24}, {95, 145, 24}, {100, 150, 24}, {105, 160, 26}, {110, 170, 28}, {120, 180, 28},
                {130, 200, 33}, {140, 210, 33}, {150, 225, 35}, {160, 240, 38}, {170, 260, 42}, {180, 280, 46},
                {190, 290, 46}, {200, 310, 51}};
const Sizes k62{{10, 30, 9},   {12, 32, 10},  {15, 35, 11},  {17, 40, 12},  {20, 47, 14},  {25, 52, 15},
                {30, 62, 16},  {35, 72, 17},  {40, 80, 18},  {45, 85, 19},  {50, 90, 20},  {55, 100, 21},
                {60, 110, 22}, {65, 120, 23}, {70, 125, 24}, {75, 130, 25}, {80, 140, 26}, {85, 150, 28},
                {90, 160, 30}, {95, 170, 32}, {100, 180, 34}, {105, 190, 36}, {110, 200, 38}, {120, 215, 40}, {130, 230, 40},
                {140, 250, 42}, {150, 270, 45}};
const Sizes k63{{10, 35, 11},  {12, 37, 12},  {15, 42, 13},  {17, 47, 14},  {20, 52, 15},  {25, 62, 17},
                {30, 72, 19},  {35, 80, 21},  {40, 90, 23},  {45, 100, 25}, {50, 110, 27}, {55, 120, 29},
                {60, 130, 31}, {65, 140, 33}, {70, 150, 35}, {75, 160, 37}, {80, 170, 39}, {85, 180, 41},
                {90, 190, 43}, {95, 200, 45}, {100, 215, 47}, {105, 225, 49}, {110, 240, 50}, {120, 260, 55}};
const Sizes k511{{10, 24, 9},  {12, 26, 9},  {15, 28, 9},  {17, 30, 9},  {20, 35, 10}, {25, 42, 11}, {30, 47, 11},
                 {35, 52, 12}, {40, 60, 13}, {45, 65, 14}, {50, 70, 14}, {55, 78, 16}, {60, 85, 17},
                 {65, 90, 18}, {70, 95, 18}, {75, 100, 19}, {80, 105, 19}, {85, 110, 19}, {90, 120, 22}, {100, 135, 25}};

const BearingSize* Find(BearingSeries series, double bore) {
    for (const auto& size : BearingSizes(series)) {
        if (std::abs(size.bore - bore) < 1.0e-6) {
            return &size;
        }
    }
    return nullptr;
}

} // namespace

const std::vector<BearingSize>& BearingSizes(BearingSeries series) {
    switch (series) {
    case BearingSeries::Ball62:
    case BearingSeries::Roller2: return k62;
    case BearingSeries::Ball63:
    case BearingSeries::Roller3: return k63;
    case BearingSeries::Thrust511: return k511;
    case BearingSeries::Ball60: break;
    }
    return k60;
}

std::string BearingName(BearingSeries series, double bore) {
    if (!Find(series, bore)) {
        return {};
    }
    std::string prefix = "60";
    switch (series) {
    case BearingSeries::Ball60: break;
    case BearingSeries::Ball62: prefix = "62"; break;
    case BearingSeries::Ball63: prefix = "63"; break;
    case BearingSeries::Roller2: prefix = "NJ 2"; break;
    case BearingSeries::Roller3: prefix = "NJ 3"; break;
    case BearingSeries::Thrust511: prefix = "511"; break;
    }
    const int mm = static_cast<int>(std::lround(bore));
    const int code = mm == 10 ? 0 : mm == 12 ? 1 : mm == 15 ? 2 : mm == 17 ? 3 : mm / 5;
    return prefix + (code < 10 ? "0" : "") + std::to_string(code);
}

Result<Shape> MakeBearing(BearingSeries series, double bore) {
    const BearingSize* size = Find(series, bore);
    if (!size) {
        return Made::Failure("This series has no bearing with that bore");
    }
    const double wall = 0.5 * (size->outer - size->bore);
    const double circle = 0.5 * (size->outer + size->bore);
    const double inner = 0.5 * size->bore;
    const double outer = 0.5 * size->outer;
    const double width = size->width;
    const double chamfer = 0.05 * wall;
    if (series == BearingSeries::Thrust511) {
        return bearings::ThrustBalls({size->bore, size->outer, size->width});
    }
    const double inside = 0.5 * circle - 0.18 * wall; // The land of the inner ring
    const double outside = 0.5 * circle + 0.18 * wall;
    if (series == BearingSeries::Roller2 || series == BearingSeries::Roller3) {
        const double roller = 0.56 * wall;
        const double length = 0.6 * width;
        const double from = 0.5 * (width - length);
        // Grooves are a little larger than what runs in them, so that the solids stay apart.
        const auto groove = bearings::Ring(0.5 * (circle - 1.02 * roller), 0.5 * (circle + 1.02 * roller),
                                           from - 0.02 * width, from + 1.02 * length + 0.02 * width, 0.0);
        const auto element =
            KernelAdapter::MakeCylinder(0.5 * roller, length, {{0.5 * circle, 0.0, from}, {0, 0, 1}});
        return bearings::Assemble({parts::Without(bearings::Ring(inner, inside, 0.0, width, chamfer), groove),
                                   parts::Without(bearings::Ring(outside, outer, 0.0, width, chamfer), groove)},
                                  element, roller, circle);
    }
    return bearings::DeepGroove({size->bore, size->outer, size->width});
}

} // namespace spark3d::generators
