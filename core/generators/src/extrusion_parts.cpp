#include "extrusion_parts.hpp"

#include "shape_tools.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <numbers>

namespace spark3d::generators::extrusions {

using kernel::Vec2;
using parts::AcrossY;
using parts::Block;
using parts::Drilled;
using parts::Fused;
using parts::Raised;
using parts::Rod;
using parts::RodAlong;
using parts::Together;
using parts::Without;

namespace {

/// A plate in X and Y around the middle, with round corners.
Made RoundedBlock(double width, double depth, double from, double to, double radius) {
    const double x = 0.5 * width - radius;
    const double y = 0.5 * depth - radius;
    auto out = Fused(Block({-x, -0.5 * depth, from}, {x, 0.5 * depth, to}), Block({-0.5 * width, -y, from}, {0.5 * width, y, to}));
    for (const Vec2 at : {Vec2{x, y}, Vec2{-x, y}, Vec2{-x, -y}, Vec2{x, -y}}) {
        out = Fused(out, Rod(2.0 * radius, from, to, at));
    }
    return out;
}

/// As long as the slot is wide inside and as wide as its opening. Two of the corners are round, so that it turns only one way.
Made TurnBody(const SlotNut& n) {
    const double half = 0.5 * n.length;
    const double narrow = 0.5 * n.neck;
    const double round = std::min(n.neck, half); // Side of the two corners that are turned off
    std::vector<Vec2> outline{{-half, -narrow}};
    const auto turned = [&](double sign) {
        for (int i = 0; i <= 6; ++i) {
            const double angle = 0.5 * std::numbers::pi * i / 6.0;
            outline.push_back({sign * (half - round + round * std::sin(angle)), sign * (-narrow + round - round * std::cos(angle))});
        }
    };
    turned(1.0);
    outline.push_back({half, narrow});
    turned(-1.0);
    outline.erase(outline.begin()); // That corner is round too
    outline.insert(outline.end(), Vec2{-half, -narrow});
    // Two neighbors at the same place would be an edge without a length.
    std::vector<Vec2> clean;
    for (const auto& p : outline) {
        if (clean.empty() || std::hypot(p.u - clean.back().u, p.v - clean.back().v) > 1.0e-6) {
            clean.push_back(p);
        }
    }
    if (std::hypot(clean.front().u - clean.back().u, clean.front().v - clean.back().v) < 1.0e-6) {
        clean.pop_back();
    }
    return Raised(clean, 0.0, n.body);
}

std::vector<Vec2> NutProfile(const SlotNut& n, double low) {
    const double neck = 0.5 * n.neck;
    const double half = 0.5 * n.width;
    std::vector<Vec2> outline{{-low, 0.0}, {low, 0.0}, {half, 0.6 * n.body}, {half, n.body}};
    if (n.height > n.body + 1.0e-6) {
        outline.insert(outline.end(), {{neck, n.body}, {neck, n.height}, {-neck, n.height}, {-neck, n.body}});
    }
    outline.insert(outline.end(), {{-half, n.body}, {-half, 0.6 * n.body}});
    return outline;
}

} // namespace

Made TurnNut(const SlotNut& n) {
    const auto body = Fused(TurnBody(n), Rod(0.96 * n.neck, 0.0, n.height));
    return Drilled(body, {{}}, n.thread);
}

Made SlideNut(const SlotNut& n) {
    return Drilled(AcrossY(NutProfile(n, 0.33 * n.width), 0.5 * n.length), {{}}, n.thread);
}

Made RollNut(const SlotNut& n) {
    const double r = 0.4 * n.body;
    const double at = 0.5 * n.length - 1.4 * r;
    const auto body = Without(AcrossY(NutProfile(n, 0.2 * n.width), 0.5 * n.length), Rod(2.0 * r, -1.0, 1.4 * r, {0.0, at}));
    const double hole = std::min(0.0, at - 1.3 * r - 0.5 * n.thread); // Beside the ball
    return Fused(Drilled(body, {{0.0, hole}}, n.thread), kernel::KernelAdapter::MakeSphere(1.02 * r, {0.0, at, 1.02 * r}));
}

Made SlotBolt(const SlotNut& n, double length) {
    return Fused(TurnBody(n), Fused(Rod(0.96 * n.neck, 0.0, n.height), Rod(n.thread, 0.0, n.body + length)));
}

Made CornerBracket(const Corner& c) {
    const double half = 0.5 * c.width;
    auto body = AcrossY({{0.0, 0.0}, {c.size, 0.0}, {c.size, c.wall}, {c.wall, c.wall}, {c.wall, c.size}, {0.0, c.size}}, half);
    if (c.rib > 0.0) {
        const auto rib = AcrossY({{0.5 * c.wall, 0.5 * c.wall}, {c.size - 0.2 * c.wall, 0.5 * c.wall}, {c.size - 0.2 * c.wall, c.wall},
                                  {c.wall, c.size - 0.2 * c.wall}, {0.5 * c.wall, c.size - 0.2 * c.wall}}, 0.5 * c.rib);
        for (const double side : {-1.0, 1.0}) {
            body = Fused(body, rib ? kernel::TranslateShape(rib.value, {0.0, side * (half - 0.5 * c.rib), 0.0}) : rib);
        }
    }
    std::vector<Made> tools;
    for (int i = 0; i < c.holes && c.hole > 0.0; ++i) {
        const double at = c.wall + (c.size - c.wall) * (i + 0.5) / c.holes;
        tools.push_back(Rod(c.hole, -1.0, c.wall + 1.0, {at, 0.0}));
        tools.push_back(RodAlong(c.hole, {-1.0, 0.0, at}, {1, 0, 0}, c.wall + 2.0));
    }
    return tools.empty() ? body : Without(body, Together(tools));
}

Made CubeCorner(double size, double bore, double counterbore) {
    const double wall = 0.2 * size;
    // Three closed sides carry the extrusions, and the opposite corner is open for the screws.
    auto body = Without(Block({0, 0, 0}, {size, size, size}), Block({wall, wall, wall}, {size + 1.0, size + 1.0, size + 1.0}));
    const double m = 0.5 * size;
    const std::vector<std::pair<kernel::Vec3, kernel::Vec3>> axes{{{-1.0, m, m}, {1, 0, 0}}, {{m, -1.0, m}, {0, 1, 0}}, {{m, m, -1.0}, {0, 0, 1}}};
    for (const auto& [from, along] : axes) {
        const kernel::Vec3 deep{from.x + along.x * (1.0 + 0.6 * wall), from.y + along.y * (1.0 + 0.6 * wall), from.z + along.z * (1.0 + 0.6 * wall)};
        body = Without(body, Fused(RodAlong(bore, from, along, wall + 2.0), RodAlong(counterbore, deep, along, wall)));
    }
    return body;
}

Made InsideCorner(double width, double thickness, double leg, double thread) {
    const auto body = AcrossY({{0.0, 0.0}, {leg, 0.0}, {leg, thickness}, {thickness, thickness}, {thickness, leg}, {0.0, leg}}, 0.5 * width);
    const double at = 0.72 * leg;
    return Without(body, Together({Rod(thread, -1.0, thickness + 1.0, {at, 0.0}), RodAlong(thread, {-1.0, 0.0, at}, {1, 0, 0}, thickness + 2.0)}));
}

Made JoiningPlate(const std::vector<Cell>& cells, double cell, double thickness, double hole) {
    if (cells.empty()) {
        return Made::Failure("This plate has no cells");
    }
    // Cells are a little smaller than the extrusion. Neighbors are joined by the gap between them.
    const double edge = 0.02 * cell;
    const auto has = [&](int x, int y) { return std::any_of(cells.begin(), cells.end(), [&](const Cell& c) { return c.x == x && c.y == y; }); };
    Made plate;
    std::vector<Vec2> holes;
    for (std::size_t i = 0; i < cells.size(); ++i) {
        const auto [x, y] = cells[i];
        const double x0 = x * cell + (has(x - 1, y) ? 0.0 : edge);
        const double x1 = (x + 1) * cell - (has(x + 1, y) ? 0.0 : edge);
        const double y0 = y * cell + (has(x, y - 1) ? 0.0 : edge);
        const double y1 = (y + 1) * cell - (has(x, y + 1) ? 0.0 : edge);
        const auto block = Block({x0, y0, 0.0}, {x1, y1, thickness});
        plate = i == 0 ? block : Fused(plate, block);
        holes.push_back({(x + 0.5) * cell, (y + 0.5) * cell});
    }
    return Drilled(plate, holes, hole);
}

Made EndCap(int columns, int rows, double cell, double thickness, double pin) {
    auto cap = RoundedBlock(columns * cell, rows * cell, 0.0, thickness, 0.07 * cell);
    for (int x = 0; x < columns; ++x) {
        for (int y = 0; y < rows; ++y) {
            const Vec2 at{(x + 0.5 - 0.5 * columns) * cell, (y + 0.5 - 0.5 * rows) * cell};
            cap = Fused(cap, Rod(pin, -2.0 * pin, 0.5 * thickness, at));
        }
    }
    return cap ? kernel::TranslateShape(cap.value, {0.0, 0.0, 2.0 * pin}) : cap;
}

Made SlotCover(double slot, double depth, double length) {
    // A flat strip with two legs that spring behind the lips of the slot
    const double half = 0.5 * slot - 0.1;
    const double wall = 0.13 * slot;
    const double hook = half + 0.35;
    return Raised({{-half, 0.0}, {-half, -depth}, {-hook, -depth - 0.4}, {-half + wall, -depth - 1.2}, {-half + wall, -wall}, {half - wall, -wall},
                   {half - wall, -depth - 1.2}, {hook, -depth - 0.4}, {half, -depth}, {half, 0.0}},
                  0.0, length);
}

Made LevelingFoot(double base, double thread, double length) {
    const double height = 0.22 * base + 2.0;
    const double neck = 0.9 * thread;
    const auto foot = kernel::TurnPolygon({{0.0, 0.0}, {0.5 * base, 0.0}, {0.5 * base, 0.3 * height}, {neck, height}, {0.0, height}});
    const double nut = 0.55 * thread;
    return Fused(foot, Fused(Rod(thread, 0.5 * height, height + length), parts::Hexagon(1.6 * thread, height, nut)));
}

Made Caster(double wheel, double width, double height, double plate, double bolts, double hole) {
    const double r = 0.5 * wheel;
    const double sheet = 0.04 * wheel + 1.0;
    const double inside = 0.5 * width + 1.5; // The fork is a little wider than the wheel
    const double trail = 0.3 * wheel;
    const auto top = Drilled(RoundedBlock(plate, plate, height - sheet, height, 0.08 * plate),
                             {{0.5 * bolts, 0.5 * bolts}, {-0.5 * bolts, 0.5 * bolts}, {-0.5 * bolts, -0.5 * bolts}, {0.5 * bolts, -0.5 * bolts}}, hole);
    const double head = height - sheet - 0.08 * wheel;
    auto body = Fused(top, Rod(0.6 * plate, head - sheet, height));
    for (const double side : {-1.0, 1.0}) {
        const double y0 = side > 0 ? inside : -inside - sheet;
        const auto leg = AcrossY({{-0.25 * plate, head}, {-trail - 0.2 * r, r}, {-trail, r - 0.25 * r}, {-trail + 0.3 * r, r}, {0.25 * plate, head}}, 0.5 * sheet);
        body = Fused(body, leg ? kernel::TranslateShape(leg.value, {0.0, y0 + 0.5 * sheet, 0.0}) : leg);
    }
    body = Fused(body, Block({-0.25 * plate, -inside - sheet, head - sheet}, {0.25 * plate, inside + sheet, head}));
    const double axle = 0.12 * wheel;
    body = Fused(body, RodAlong(axle, {-trail, -inside - sheet - 1.0, r}, {0, 1, 0}, 2.0 * (inside + sheet + 1.0)));
    const auto roll = Without(RodAlong(wheel, {-trail, -0.5 * width, r}, {0, 1, 0}, width), RodAlong(axle + 0.5, {-trail, -width, r}, {0, 1, 0}, 2.0 * width));
    return Together({body, roll});
}

Made Hinge(double size, double thickness, double hole) {
    // Two leaves that lie flat, with a pin between them. The middle knuckle belongs to one, the outer ones to the other.
    const double knuckle = 0.5 * std::max(2.0 * thickness, 0.22 * size);
    const double third = size / 3.0;
    const double gap = 0.15;
    const auto leaf = [&](double side) {
        const double reach = side * size;
        const double x0 = std::min(0.0, reach);
        const double x1 = std::max(0.0, reach);
        auto body = Block({x0, -0.5 * size, 0.0}, {x1, 0.5 * size, thickness});
        const double middle = 0.5 * third;
        const auto all = RodAlong(2.0 * knuckle, {0.0, -0.5 * size, knuckle}, {0, 1, 0}, size);
        body = Fused(body, all);
        const double r = knuckle + gap;
        // Room for the knuckles of the other leaf
        const auto room = [&](double from, double to) { return Block({-r, from, -1.0}, {r, to, 2.0 * knuckle + 1.0}); };
        body = side > 0 ? Without(body, room(-middle - gap, middle + gap))
                        : Without(Without(body, room(-0.5 * size - 1.0, -middle)), room(middle, 0.5 * size + 1.0));
        body = Without(body, RodAlong(0.9 * knuckle, {0.0, -size, knuckle}, {0, 1, 0}, 2.0 * size));
        const double at = side * (0.5 * (size + knuckle));
        return Drilled(body, {{at, -0.25 * size}, {at, 0.25 * size}}, hole);
    };
    return Together({leaf(1.0), leaf(-1.0), RodAlong(0.88 * knuckle, {0.0, -0.5 * size, knuckle}, {0, 1, 0}, size)});
}

Made Handle(double holes, double height, double thread) {
    const double half = 0.5 * holes;
    const double foot = 1.1 * thread + 3.0;
    const double grip = 0.8 * foot;
    const auto arch = AcrossY({{-half - foot, 0.0}, {-half + foot, 0.0}, {-half + foot + 0.3 * height, height - grip}, {half - foot - 0.3 * height, height - grip},
                               {half - foot, 0.0}, {half + foot, 0.0}, {half + 0.5 * foot, height}, {-half - 0.5 * foot, height}},
                              0.8 * foot);
    return Without(arch, Together({Rod(thread, -1.0, 0.45 * height, {-half, 0.0}), Rod(thread, -1.0, 0.45 * height, {half, 0.0})}));
}

Made VWheel(double outer, double width, double bore, double flat) {
    // The flat rim is `flat` wide, and both sides fall off from it at 45 degrees.
    const double r = 0.5 * outer;
    const double side = 0.5 * (width - flat);
    const double seat = 0.5 * bore;
    const double lip = seat - 0.12 * bore; // Between the seats of the two bearings
    const double middle = 0.5 * width;
    return kernel::TurnPolygon({{seat, 0.0}, {r - side, 0.0}, {r, side}, {r, width - side}, {r - side, width}, {seat, width}, {seat, middle + 0.5},
                                {lip, middle + 0.5}, {lip, middle - 0.5}, {seat, middle - 0.5}});
}

Made EccentricSpacer(double height) {
    constexpr double kOffset = 0.79;
    const auto body = Fused(parts::Hexagon(10.0, 0.0, height), Rod(7.11, 0.0, height + 2.5));
    return Without(body, Rod(5.0, -1.0, height + 4.0, {0.0, kOffset}));
}

} // namespace spark3d::generators::extrusions
