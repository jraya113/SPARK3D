#include "spark3d/generators/profiles.hpp"

#include "profile_tables.hpp"
#include "slot_profiles.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <utility>

namespace spark3d::generators {

namespace {

using kernel::ProfileCurve;
using kernel::SketchCurveKind;
using kernel::Vec2;
using Sizes = std::vector<ProfileSize>;

constexpr double kInch = 25.4;

/// The first sizes keep their place, because saved documents hold it.
Sizes Joined(Sizes first, const Sizes& more) {
    first.insert(first.end(), more.begin(), more.end());
    return first;
}

// I sections and channels: height, width, web, flange, root radius (EN 10365).
const Sizes kIpe{
    {"IPE 80", 80, 46, 3.8, 5.2, 5},      {"IPE 100", 100, 55, 4.1, 5.7, 7},    {"IPE 120", 120, 64, 4.4, 6.3, 7},
    {"IPE 140", 140, 73, 4.7, 6.9, 7},    {"IPE 160", 160, 82, 5.0, 7.4, 9},    {"IPE 180", 180, 91, 5.3, 8.0, 9},
    {"IPE 200", 200, 100, 5.6, 8.5, 12},  {"IPE 220", 220, 110, 5.9, 9.2, 12},  {"IPE 240", 240, 120, 6.2, 9.8, 15},
    {"IPE 270", 270, 135, 6.6, 10.2, 15}, {"IPE 300", 300, 150, 7.1, 10.7, 15}, {"IPE 330", 330, 160, 7.5, 11.5, 18},
    {"IPE 360", 360, 170, 8.0, 12.7, 18}, {"IPE 400", 400, 180, 8.6, 13.5, 21}, {"IPE 450", 450, 190, 9.4, 14.6, 21},
    {"IPE 500", 500, 200, 10.2, 16, 21},  {"IPE 550", 550, 210, 11.1, 17.2, 24}, {"IPE 600", 600, 220, 12, 19, 24}};
const Sizes kHea{
    {"HEA 100", 96, 100, 5, 8, 12},     {"HEA 120", 114, 120, 5, 8, 12},      {"HEA 140", 133, 140, 5.5, 8.5, 12},
    {"HEA 160", 152, 160, 6, 9, 15},    {"HEA 180", 171, 180, 6, 9.5, 15},    {"HEA 200", 190, 200, 6.5, 10, 18},
    {"HEA 220", 210, 220, 7, 11, 18},   {"HEA 240", 230, 240, 7.5, 12, 21},   {"HEA 260", 250, 260, 7.5, 12.5, 24},
    {"HEA 280", 270, 280, 8, 13, 24},   {"HEA 300", 290, 300, 8.5, 14, 27},
    {"HEA 320", 310, 300, 9, 15.5, 27}, {"HEA 340", 330, 300, 9.5, 16.5, 27}, {"HEA 360", 350, 300, 10, 17.5, 27},
    {"HEA 400", 390, 300, 11, 19, 27}, {"HEA 450", 440, 300, 11.5, 21, 27}, {"HEA 500", 490, 300, 12, 23, 27},
    {"HEA 550", 540, 300, 12.5, 24, 27}, {"HEA 600", 590, 300, 13, 25, 27}, {"HEA 650", 640, 300, 13.5, 26, 27},
    {"HEA 700", 690, 300, 14.5, 27, 27}, {"HEA 800", 790, 300, 15, 28, 30}, {"HEA 900", 890, 300, 16, 30, 30},
    {"HEA 1000", 990, 300, 16.5, 31, 30}};
const Sizes kHeb{
    {"HEB 100", 100, 100, 6, 10, 12},   {"HEB 120", 120, 120, 6.5, 11, 12},   {"HEB 140", 140, 140, 7, 12, 12},
    {"HEB 160", 160, 160, 8, 13, 15},   {"HEB 180", 180, 180, 8.5, 14, 15},   {"HEB 200", 200, 200, 9, 15, 18},
    {"HEB 220", 220, 220, 9.5, 16, 18}, {"HEB 240", 240, 240, 10, 17, 21},    {"HEB 260", 260, 260, 10, 17.5, 24},
    {"HEB 280", 280, 280, 10.5, 18, 24}, {"HEB 300", 300, 300, 11, 19, 27},
    {"HEB 320", 320, 300, 11.5, 20.5, 27}, {"HEB 340", 340, 300, 12, 21.5, 27}, {"HEB 360", 360, 300, 12.5, 22.5, 27},
    {"HEB 400", 400, 300, 13.5, 24, 27}, {"HEB 450", 450, 300, 14, 26, 27}, {"HEB 500", 500, 300, 14.5, 28, 27},
    {"HEB 550", 550, 300, 15, 29, 27}, {"HEB 600", 600, 300, 15.5, 30, 27}, {"HEB 650", 650, 300, 16, 31, 27},
    {"HEB 700", 700, 300, 17, 32, 27}, {"HEB 800", 800, 300, 17.5, 33, 30}, {"HEB 900", 900, 300, 18.5, 35, 30},
    {"HEB 1000", 1000, 300, 19, 36, 30}};
const Sizes kUpe{
    {"UPE 80", 80, 50, 4, 7, 10},       {"UPE 100", 100, 55, 4.5, 7.5, 10},   {"UPE 120", 120, 60, 5, 8, 12},
    {"UPE 140", 140, 65, 5, 9, 12},     {"UPE 160", 160, 70, 5.5, 9.5, 12},   {"UPE 180", 180, 75, 5.5, 10.5, 12},
    {"UPE 200", 200, 80, 6, 11, 13},    {"UPE 220", 220, 85, 6.5, 12, 13},    {"UPE 240", 240, 90, 7, 12.5, 15},
    {"UPE 270", 270, 95, 7.5, 13.5, 15}, {"UPE 300", 300, 100, 9.5, 15, 15},
    {"UPE 330", 330, 105, 11, 16, 18}, {"UPE 360", 360, 110, 12, 17, 18}, {"UPE 400", 400, 115, 13.5, 18, 18}};
// Legs, thickness, root radius (EN 10056-1).
const Sizes kAngle{
    {"L 20x20x3", 20, 20, 3, 3, 3.5},   {"L 25x25x3", 25, 25, 3, 3, 3.5},     {"L 30x30x3", 30, 30, 3, 3, 5},
    {"L 30x30x4", 30, 30, 4, 4, 5},     {"L 40x40x4", 40, 40, 4, 4, 6},       {"L 40x40x5", 40, 40, 5, 5, 6},
    {"L 50x50x5", 50, 50, 5, 5, 7},     {"L 50x50x6", 50, 50, 6, 6, 7},       {"L 60x60x5", 60, 60, 5, 5, 8},
    {"L 60x60x6", 60, 60, 6, 6, 8},     {"L 60x60x8", 60, 60, 8, 8, 8},       {"L 70x70x7", 70, 70, 7, 7, 9},
    {"L 80x80x8", 80, 80, 8, 8, 10},    {"L 90x90x9", 90, 90, 9, 9, 11},      {"L 100x100x10", 100, 100, 10, 10, 12},
    {"L 120x120x12", 120, 120, 12, 12, 13}, {"L 150x150x15", 150, 150, 15, 15, 16},
    {"L 25x25x4", 25, 25, 4, 4, 3.5}, {"L 35x35x4", 35, 35, 4, 4, 5}, {"L 45x45x5", 45, 45, 5, 5, 7},
    {"L 45x45x4.5", 45, 45, 4.5, 4.5, 7}, {"L 50x50x4", 50, 50, 4, 4, 7}, {"L 65x65x7", 65, 65, 7, 7, 9},
    {"L 70x70x6", 70, 70, 6, 6, 9}, {"L 75x75x6", 75, 75, 6, 6, 9}, {"L 75x75x8", 75, 75, 8, 8, 9},
    {"L 80x80x6", 80, 80, 6, 6, 10}, {"L 80x80x10", 80, 80, 10, 10, 10}, {"L 90x90x7", 90, 90, 7, 7, 11},
    {"L 90x90x8", 90, 90, 8, 8, 11}, {"L 90x90x10", 90, 90, 10, 10, 11}, {"L 100x100x8", 100, 100, 8, 8, 12},
    {"L 100x100x12", 100, 100, 12, 12, 12}, {"L 120x120x10", 120, 120, 10, 10, 13}, {"L 130x130x12", 130, 130, 12, 12, 14},
    {"L 150x150x10", 150, 150, 10, 10, 16}, {"L 150x150x12", 150, 150, 12, 12, 16}, {"L 180x180x16", 180, 180, 16, 16, 18},
    {"L 180x180x18", 180, 180, 18, 18, 18}, {"L 200x200x16", 200, 200, 16, 16, 18}, {"L 200x200x18", 200, 200, 18, 18, 18},
    {"L 200x200x20", 200, 200, 20, 20, 18}, {"L 200x200x24", 200, 200, 24, 24, 18}};
const Sizes kAngleUs = Joined(
    {{"L 2 x 2 x 1/4", 2 * kInch, 2 * kInch, kInch / 4, kInch / 4, kInch / 4},
                     {"L 2-1/2 x 2-1/2 x 1/4", 2.5 * kInch, 2.5 * kInch, kInch / 4, kInch / 4, kInch / 4},
                     {"L 3 x 3 x 1/4", 3 * kInch, 3 * kInch, kInch / 4, kInch / 4, 0.3125 * kInch},
                     {"L 4 x 4 x 3/8", 4 * kInch, 4 * kInch, 0.375 * kInch, 0.375 * kInch, 0.375 * kInch}},
    tables::MoreAngleUs());

/// The numbers in the name of a size: 2.5, 2.5 and 0.25 for "L 2-1/2 x 2-1/2 x 1/4".
std::vector<double> NumbersIn(const std::string& name) {
    std::vector<double> out;
    const auto isDigit = [&](std::size_t at) { return at < name.size() && name[at] >= '0' && name[at] <= '9'; };
    std::size_t at = 0;
    const auto number = [&]() {
        double value = 0.0;
        double place = 0.0; // Of the next decimal
        for (; isDigit(at) || (name[at] == '.' && place == 0.0 && isDigit(at + 1)); ++at) {
            if (name[at] == '.') {
                place = 0.1;
            } else if (place > 0.0) {
                value += place * (name[at] - '0');
                place *= 0.1;
            } else {
                value = 10.0 * value + (name[at] - '0');
            }
        }
        return value;
    };
    while (at < name.size()) {
        if (!isDigit(at)) {
            ++at;
            continue;
        }
        double value = number();
        double whole = 0.0;
        if (at < name.size() && name[at] == '-' && isDigit(at + 1)) {
            whole = value;
            ++at;
            value = number();
        }
        if (at < name.size() && name[at] == '/' && isDigit(at + 1)) {
            ++at;
            value /= number();
        }
        out.push_back(whole + value);
    }
    return out;
}

std::string Short(double value) {
    std::string text = std::to_string(value);
    text.erase(text.find_last_not_of('0') + 1);
    if (text.back() == '.') {
        text.pop_back();
    }
    return text;
}

Sizes Tubes(const std::vector<std::pair<Vec2, double>>& sizes, const std::string& label) {
    Sizes out;
    for (const auto& [box, wall] : sizes) {
        // Cold formed tubes have an outer corner of 2 or 2.5 times the wall (EN 10219-2).
        out.push_back({label + Short(box.v) + "x" + Short(box.u) + "x" + Short(wall), box.v, box.u, wall, wall,
                       wall > 6.0 ? 2.5 * wall : 2.0 * wall});
    }
    return out;
}

const Sizes kSquareTube = Tubes(
    {{{20, 20}, 2}, {{25, 25}, 2}, {{30, 30}, 2}, {{30, 30}, 3}, {{40, 40}, 2}, {{40, 40}, 3}, {{40, 40}, 4},
     {{50, 50}, 2}, {{50, 50}, 3}, {{50, 50}, 4}, {{50, 50}, 5}, {{60, 60}, 3}, {{60, 60}, 4}, {{60, 60}, 5},
     {{80, 80}, 3}, {{80, 80}, 4}, {{80, 80}, 5}, {{100, 100}, 4}, {{100, 100}, 5}, {{100, 100}, 6}, {{100, 100}, 8},
     {{120, 120}, 5}, {{120, 120}, 6}, {{150, 150}, 5}, {{150, 150}, 6}, {{150, 150}, 8}, {{200, 200}, 6},
     {{200, 200}, 8}, {{15, 15}, 1.5}, {{35, 35}, 2}, {{45, 45}, 3}, {{70, 70}, 3}, {{70, 70}, 5}, {{90, 90}, 4},
     {{90, 90}, 5}, {{120, 120}, 4}, {{120, 120}, 8}, {{140, 140}, 5}, {{140, 140}, 8}, {{160, 160}, 6},
     {{160, 160}, 8}, {{180, 180}, 6}, {{180, 180}, 8}, {{200, 200}, 10}, {{250, 250}, 8}, {{250, 250}, 10},
     {{300, 300}, 8}, {{300, 300}, 10}}, "SHS ");
const Sizes kRectangularTube = Tubes(
    {{{20, 40}, 2}, {{30, 50}, 2}, {{30, 50}, 3}, {{40, 60}, 3}, {{40, 60}, 4}, {{40, 80}, 3}, {{40, 80}, 4},
     {{50, 100}, 3}, {{50, 100}, 4}, {{50, 100}, 5}, {{60, 100}, 4}, {{60, 120}, 4}, {{80, 120}, 5}, {{100, 150}, 5},
     {{100, 200}, 5}, {{100, 200}, 6}, {{20, 30}, 2}, {{25, 50}, 2}, {{30, 60}, 3}, {{40, 100}, 4},
     {{40, 120}, 4}, {{50, 150}, 5}, {{80, 140}, 5}, {{80, 160}, 6}, {{100, 150}, 6}, {{100, 200}, 8}, {{120, 200}, 6},
     {{120, 200}, 8}, {{150, 250}, 6}, {{150, 250}, 8}, {{200, 300}, 8}, {{200, 300}, 10}}, "RHS ");
const Sizes kSquareTubeUs = Joined(
    {{"HSS 2 x 2 x 1/8", 2 * kInch, 2 * kInch, kInch / 8, kInch / 8, kInch / 4},
                          {"HSS 2 x 2 x 1/4", 2 * kInch, 2 * kInch, kInch / 4, kInch / 4, kInch / 2},
                          {"HSS 3 x 3 x 1/4", 3 * kInch, 3 * kInch, kInch / 4, kInch / 4, kInch / 2},
                          {"HSS 4 x 4 x 1/4", 4 * kInch, 4 * kInch, kInch / 4, kInch / 4, kInch / 2}},
    tables::MoreSquareTubeUs());
// Depth, flange width, web, flange, root radius.
const Sizes kWideFlangeUs = Joined(
    {{"W4x13", 4.16 * kInch, 4.06 * kInch, 0.280 * kInch, 0.345 * kInch, 0.250 * kInch},
                          {"W6x15", 5.99 * kInch, 5.99 * kInch, 0.230 * kInch, 0.260 * kInch, 0.250 * kInch},
                          {"W8x31", 8.00 * kInch, 8.00 * kInch, 0.285 * kInch, 0.435 * kInch, 0.394 * kInch},
                          {"W10x33", 9.73 * kInch, 7.96 * kInch, 0.290 * kInch, 0.435 * kInch, 0.500 * kInch},
                          {"W12x26", 12.2 * kInch, 6.49 * kInch, 0.230 * kInch, 0.380 * kInch, 0.300 * kInch}},
    tables::MoreWideFlangeUs());

Sizes Round(const std::vector<Vec2>& sizes) {
    Sizes out;
    for (const auto& s : sizes) {
        out.push_back({"CHS " + Short(s.u) + "x" + Short(s.v), s.u, s.u, s.v, s.v, 0.0});
    }
    return out;
}
const Sizes kRoundTube =
    Round({{21.3, 2.6}, {26.9, 2.6}, {33.7, 2.6}, {33.7, 3.2}, {42.4, 2.6}, {42.4, 3.2}, {48.3, 3.2}, {60.3, 3.2},
           {60.3, 3.6}, {76.1, 3.2}, {76.1, 3.6}, {88.9, 4.0}, {114.3, 4.0}, {114.3, 5.0}, {139.7, 5.0}, {168.3, 5.0}, {48.3, 2.6}, {48.3, 4.0},
           {60.3, 4.0}, {76.1, 4.0}, {88.9, 3.2}, {88.9, 5.0}, {101.6, 4.0}, {139.7, 6.3}, {168.3, 6.3}, {193.7, 6.3},
           {219.1, 6.3}, {219.1, 8.0}, {273.0, 6.3}, {273.0, 8.0}, {323.9, 8.0}, {323.9, 10.0}});

Sizes Flats(const std::vector<Vec2>& sizes) {
    Sizes out;
    for (const auto& s : sizes) {
        out.push_back({"Flat " + Short(s.u) + "x" + Short(s.v), s.v, s.u, 0.0, 0.0, 0.0});
    }
    return out;
}
const Sizes kFlatBar = Flats({{20, 5}, {30, 5}, {40, 5}, {40, 8}, {50, 6}, {50, 8}, {50, 10}, {60, 10}, {80, 10},
                              {100, 10}, {100, 12}, {25, 5}, {30, 8}, {40, 10}, {50, 5}, {60, 6}, {60, 8}, {60, 12},
                              {80, 8}, {80, 12}, {100, 8}, {100, 15}, {100, 20}, {120, 10}, {120, 12}, {150, 10},
                              {150, 12}, {150, 15}, {150, 20}, {200, 10}, {200, 15}, {200, 20}});

Sizes Bars(const std::string& label) {
    Sizes out;
    for (const double s : {10.0, 12.0, 16.0, 20.0, 25.0, 30.0, 40.0, 50.0, 8.0, 14.0, 18.0, 22.0, 35.0, 45.0, 60.0, 70.0, 80.0, 100.0}) {
        out.push_back({label + Short(s), s, s, 0.0, 0.0, 0.0});
    }
    return out;
}
const Sizes kRoundBar = Bars("Round ");
const Sizes kSquareBar = Bars("Square ");

const Sizes kHem = tables::Hem();
const Sizes kIpn = tables::Ipn();
const Sizes kUpn = tables::Upn();
const Sizes kUnequalAngle = tables::UnequalAngle();
const Sizes kTee = tables::Tee();
const Sizes kStandardBeamUs = tables::StandardBeamUs();
const Sizes kChannelUs = tables::ChannelUs();
const Sizes kMiscChannelUs = tables::MiscChannelUs();
const Sizes kBearingPileUs = tables::BearingPileUs();
const Sizes kTeeUs = tables::TeeUs(kWideFlangeUs);
const Sizes kUnequalAngleUs = tables::UnequalAngleUs();
const Sizes kRectangularTubeUs = tables::RectangularTubeUs();
const Sizes kPipeUs = tables::PipeUs();
const Sizes kFlatBarUs = tables::FlatBarUs();
const Sizes kRoundBarUs = tables::RoundBarUs();
const Sizes kSquareBarUs = tables::SquareBarUs();

using slots::Corner;

/// Draws an outline from corners, each with its own radius.
std::vector<ProfileCurve> Rounded(const std::vector<Corner>& corners) {
    const auto toward = [](const Vec2& from, const Vec2& to, double distance) {
        const double length = std::hypot(to.u - from.u, to.v - from.v);
        return Vec2{from.u + (to.u - from.u) * distance / length, from.v + (to.v - from.v) * distance / length};
    };
    // How far before a corner its arc starts: one radius at a right angle, less at a blunt one.
    const auto cut = [&](std::size_t i) {
        const Vec2& at = corners[i].at;
        const Vec2& a = corners[(i + corners.size() - 1) % corners.size()].at;
        const Vec2& b = corners[(i + 1) % corners.size()].at;
        const double along = (a.u - at.u) * (b.u - at.u) + (a.v - at.v) * (b.v - at.v);
        const double across = std::abs((a.u - at.u) * (b.v - at.v) - (a.v - at.v) * (b.u - at.u));
        return corners[i].radius * (std::hypot(along, across) + along) / across; // Over the tangent of half the angle
    };
    std::vector<ProfileCurve> out;
    const std::size_t count = corners.size();
    for (std::size_t i = 0; i < count; ++i) {
        const Corner& before = corners[(i + count - 1) % count];
        const Corner& corner = corners[i];
        const Corner& after = corners[(i + 1) % count];
        const Vec2 in = toward(corner.at, before.at, cut(i));
        const Vec2 leave = toward(corner.at, after.at, cut(i));
        if (corner.radius > 0.0) {
            // From the corner through the middle of both points, as far as a right angle asks for.
            const Vec2 middle{0.5 * (in.u + leave.u), 0.5 * (in.v + leave.v)};
            const double near = std::hypot(middle.u - corner.at.u, middle.v - corner.at.v);
            const Vec2 center = toward(corner.at, middle, std::hypot(cut(i), corner.radius) * (near > 0.0 ? 1.0 : 0.0));
            out.push_back({SketchCurveKind::Arc, {center, in, leave}, 0.0});
            const double turn = (corner.at.u - before.at.u) * (after.at.v - corner.at.v) -
                                (corner.at.v - before.at.v) * (after.at.u - corner.at.u);
            if (turn < 0.0) { // An inner corner, and arcs always run counter-clockwise
                std::swap(out.back().points[1], out.back().points[2]);
            }
        }
        const Vec2 end = toward(after.at, corner.at, cut((i + 1) % count));
        if (std::hypot(end.u - leave.u, end.v - leave.v) > 1.0e-9) {
            out.push_back({SketchCurveKind::Line, {leave, end}, 0.0});
        }
    }
    return out;
}

std::vector<ProfileCurve> Box(double width, double height, double radius) {
    const double w = 0.5 * width;
    const double h = 0.5 * height;
    return Rounded({{{-w, -h}, radius}, {{w, -h}, radius}, {{w, h}, radius}, {{-w, h}, radius}});
}

/// An I beam, or with `channel` a channel with its web at the left. `flange` is the thickness at
/// `from` from the tip, and it grows by `slope` for each mm towards the web.
std::vector<ProfileCurve> Sloped(const ProfileSize& s, double slope, double from, bool channel) {
    const double w = 0.5 * s.width;
    const double h = 0.5 * s.height;
    const double tip = s.flange - slope * from;
    const auto half = [&](double side, double web) { // The gap between the flanges on one side
        const double thick = tip + slope * std::abs(side * w - web);
        return std::vector<Corner>{{{side * w, tip - h}, s.toe}, {{web, thick - h}, s.root}, {{web, h - thick}, s.root},
                                   {{side * w, h - tip}, s.toe}};
    };
    std::vector<Corner> corners{{{-w, -h}, 0.0}, {{w, -h}, 0.0}};
    const auto right = half(1.0, channel ? s.web - w : 0.5 * s.web);
    corners.insert(corners.end(), right.begin(), right.end());
    corners.insert(corners.end(), {{{w, h}, 0.0}, {{-w, h}, 0.0}});
    if (!channel) {
        const auto left = half(-1.0, -0.5 * s.web);
        corners.insert(corners.end(), left.rbegin(), left.rend());
    }
    return Rounded(corners);
}

/// The area inside an outline that runs counter-clockwise.
double AreaInside(const std::vector<ProfileCurve>& outline) {
    if (outline.size() == 1) { // A circle
        return std::numbers::pi * outline.front().radius * outline.front().radius;
    }
    double twice = 0.0;
    const auto cross = [](const Vec2& a, const Vec2& b) { return a.u * b.v - a.v * b.u; };
    for (std::size_t i = 0; i < outline.size(); ++i) {
        const auto& c = outline[i];
        if (c.kind == SketchCurveKind::Line) {
            twice += cross(c.points[0], c.points[1]);
            continue;
        }
        // Arcs always run counter-clockwise, but at an inner corner the outline runs against them.
        const Vec2& center = c.points[0];
        const Vec2& next = outline[(i + 1) % outline.size()].points[outline[(i + 1) % outline.size()].kind ==
                                                                           SketchCurveKind::Line ? 0 : 1];
        const bool forward = std::hypot(next.u - c.points[2].u, next.v - c.points[2].v) < 1.0e-6;
        const Vec2 a{c.points[1].u - center.u, c.points[1].v - center.v};
        const Vec2 b{c.points[2].u - center.u, c.points[2].v - center.v};
        const double sweep = std::atan2(cross(a, b), a.u * b.u + a.v * b.v);
        const double arc = std::hypot(a.u, a.v) * std::hypot(a.u, a.v) * sweep + cross(center, {b.u - a.u, b.v - a.v});
        twice += forward ? arc : -arc;
    }
    return 0.5 * twice;
}

bool IsTube(ProfileFamily family) {
    return family == ProfileFamily::RoundTube || family == ProfileFamily::PipeUs;
}
bool IsRound(ProfileFamily family) {
    return IsTube(family) || family == ProfileFamily::RoundBar || family == ProfileFamily::RoundBarUs;
}

ProfileOutline Slotted(const ProfileSize& s) {
    const auto section = slots::SectionOf(s);
    ProfileOutline out{Rounded(section.outer), {}};
    for (const auto& hollow : section.hollows) {
        out.inner.push_back(Rounded(hollow));
    }
    for (const auto& bore : section.bores) {
        out.inner.push_back({{SketchCurveKind::Circle, {bore}, section.boreRadius}});
    }
    return out;
}

} // namespace

std::string ProfileFamilyName(ProfileFamily family) {
    switch (family) {
    case ProfileFamily::Ipe: return "IPE beam";
    case ProfileFamily::Hea: return "HEA beam";
    case ProfileFamily::Heb: return "HEB beam";
    case ProfileFamily::Upe: return "UPE channel";
    case ProfileFamily::EqualAngle: return "Angle";
    case ProfileFamily::SquareTube: return "Square tube";
    case ProfileFamily::RectangularTube: return "Rectangular tube";
    case ProfileFamily::RoundTube: return "Round tube";
    case ProfileFamily::FlatBar: return "Flat bar";
    case ProfileFamily::RoundBar: return "Round bar";
    case ProfileFamily::SquareBar: return "Square bar";
    case ProfileFamily::WideFlangeUs: return "W beam (US)";
    case ProfileFamily::SquareTubeUs: return "Square tube (US)";
    case ProfileFamily::AngleUs: return "Angle (US)";
    case ProfileFamily::Hem: return "HEM beam";
    case ProfileFamily::Ipn: return "IPN beam";
    case ProfileFamily::Upn: return "UPN channel";
    case ProfileFamily::UnequalAngle: return "Unequal angle";
    case ProfileFamily::Tee: return "Tee";
    case ProfileFamily::StandardBeamUs: return "S beam (US)";
    case ProfileFamily::ChannelUs: return "C channel (US)";
    case ProfileFamily::MiscChannelUs: return "MC channel (US)";
    case ProfileFamily::BearingPileUs: return "HP pile (US)";
    case ProfileFamily::TeeUs: return "WT tee (US)";
    case ProfileFamily::UnequalAngleUs: return "Unequal angle (US)";
    case ProfileFamily::RectangularTubeUs: return "Rectangular tube (US)";
    case ProfileFamily::PipeUs: return "Pipe (US)";
    case ProfileFamily::FlatBarUs: return "Flat bar (US)";
    case ProfileFamily::RoundBarUs: return "Round bar (US)";
    case ProfileFamily::SquareBarUs: return "Square bar (US)";
    case ProfileFamily::TSlot: return "T-slot extrusion";
    case ProfileFamily::VSlot: return "V-slot extrusion";
    case ProfileFamily::TSlotUs: return "T-slot extrusion (US)";
    }
    return {};
}

const std::vector<ProfileSize>& ProfileSizes(ProfileFamily family) {
    switch (family) {
    case ProfileFamily::Ipe: return kIpe;
    case ProfileFamily::Hea: return kHea;
    case ProfileFamily::Heb: return kHeb;
    case ProfileFamily::Upe: return kUpe;
    case ProfileFamily::EqualAngle: return kAngle;
    case ProfileFamily::SquareTube: return kSquareTube;
    case ProfileFamily::RectangularTube: return kRectangularTube;
    case ProfileFamily::RoundTube: return kRoundTube;
    case ProfileFamily::FlatBar: return kFlatBar;
    case ProfileFamily::RoundBar: return kRoundBar;
    case ProfileFamily::SquareBar: return kSquareBar;
    case ProfileFamily::WideFlangeUs: return kWideFlangeUs;
    case ProfileFamily::SquareTubeUs: return kSquareTubeUs;
    case ProfileFamily::AngleUs: return kAngleUs;
    case ProfileFamily::Hem: return kHem;
    case ProfileFamily::Ipn: return kIpn;
    case ProfileFamily::Upn: return kUpn;
    case ProfileFamily::UnequalAngle: return kUnequalAngle;
    case ProfileFamily::Tee: return kTee;
    case ProfileFamily::StandardBeamUs: return kStandardBeamUs;
    case ProfileFamily::ChannelUs: return kChannelUs;
    case ProfileFamily::MiscChannelUs: return kMiscChannelUs;
    case ProfileFamily::BearingPileUs: return kBearingPileUs;
    case ProfileFamily::TeeUs: return kTeeUs;
    case ProfileFamily::UnequalAngleUs: return kUnequalAngleUs;
    case ProfileFamily::RectangularTubeUs: return kRectangularTubeUs;
    case ProfileFamily::PipeUs: return kPipeUs;
    case ProfileFamily::FlatBarUs: return kFlatBarUs;
    case ProfileFamily::RoundBarUs: return kRoundBarUs;
    case ProfileFamily::SquareBarUs: return kSquareBarUs;
    case ProfileFamily::TSlot: return slots::TSlotSizes();
    case ProfileFamily::VSlot: return slots::VSlotSizes();
    case ProfileFamily::TSlotUs: return slots::TSlotUsSizes();
    }
    static const Sizes none;
    return none;
}

std::vector<std::size_t> SizesInOrder(ProfileFamily family) {
    const auto& sizes = ProfileSizes(family);
    std::vector<std::pair<std::vector<double>, std::size_t>> byNumber;
    for (std::size_t i = 0; i < sizes.size(); ++i) {
        byNumber.emplace_back(NumbersIn(sizes[i].name), i);
    }
    std::sort(byNumber.begin(), byNumber.end());
    std::vector<std::size_t> out;
    for (const auto& [numbers, place] : byNumber) {
        out.push_back(place);
    }
    return out;
}

ProfileOutline OutlineOf(ProfileFamily family, const ProfileSize& s) {
    const double w = 0.5 * s.width;
    const double h = 0.5 * s.height;
    const double t = s.web;
    const double f = s.flange;
    const double r = s.root;
    switch (family) {
    case ProfileFamily::Ipe:
    case ProfileFamily::Hea:
    case ProfileFamily::Heb:
    case ProfileFamily::Hem:
    case ProfileFamily::BearingPileUs:
    case ProfileFamily::WideFlangeUs: {
        const double b = 0.5 * t;
        return {Rounded({{{-w, -h}, 0}, {{w, -h}, 0}, {{w, f - h}, 0}, {{b, f - h}, r}, {{b, h - f}, r}, {{w, h - f}, 0},
                         {{w, h}, 0}, {{-w, h}, 0}, {{-w, h - f}, 0}, {{-b, h - f}, r}, {{-b, f - h}, r},
                         {{-w, f - h}, 0}}),
                {}};
    }
    case ProfileFamily::Upe:
        return {Rounded({{{-w, -h}, 0}, {{w, -h}, 0}, {{w, f - h}, 0}, {{t - w, f - h}, r}, {{t - w, h - f}, r},
                         {{w, h - f}, 0}, {{w, h}, 0}, {{-w, h}, 0}}),
                {}};
    case ProfileFamily::Ipn: return {Sloped(s, 0.14, 0.25 * s.width, false), {}};
    case ProfileFamily::Upn: // The standard gives the slope as 8 %, and 5 % above 300 mm.
        return {Sloped(s, s.height > 300.0 ? 0.05 : 0.08, s.height > 300.0 ? 0.5 * (s.width - s.web) : 0.5 * s.width, true),
                {}};
    case ProfileFamily::StandardBeamUs: return {Sloped(s, 1.0 / 6.0, 0.25 * (s.width - s.web), false), {}};
    case ProfileFamily::ChannelUs: return {Sloped(s, 1.0 / 6.0, 0.5 * (s.width - s.web), true), {}};
    case ProfileFamily::MiscChannelUs: // Rolled with less slope than the standard channels.
        return {Sloped(s, 2.0 * s.toe > s.flange ? 0.0 : 1.0 / 28.6, 0.5 * (s.width - s.web), true), {}};
    case ProfileFamily::Tee:
    case ProfileFamily::TeeUs: {
        const double b = 0.5 * t;
        return {Rounded({{{-w, h}, 0}, {{-w, h - f}, s.toe}, {{-b, h - f}, r}, {{-b, -h}, 0.5 * s.toe},
                         {{b, -h}, 0.5 * s.toe}, {{b, h - f}, r}, {{w, h - f}, s.toe}, {{w, h}, 0}}),
                {}};
    }
    case ProfileFamily::EqualAngle:
    case ProfileFamily::UnequalAngle:
    case ProfileFamily::UnequalAngleUs:
    case ProfileFamily::AngleUs: // The toes have half the radius of the root.
        return {Rounded({{{-w, -h}, 0}, {{w, -h}, 0}, {{w, t - h}, 0.5 * r}, {{t - w, t - h}, r}, {{t - w, h}, 0.5 * r},
                         {{-w, h}, 0}}),
                {}};
    case ProfileFamily::SquareTube:
    case ProfileFamily::RectangularTube:
    case ProfileFamily::RectangularTubeUs:
    case ProfileFamily::SquareTubeUs:
        return {Box(s.width, s.height, r), {Box(s.width - 2.0 * t, s.height - 2.0 * t, r - t)}};
    case ProfileFamily::RoundTube:
    case ProfileFamily::PipeUs:
        return {{{SketchCurveKind::Circle, {{0, 0}}, w}}, {{{SketchCurveKind::Circle, {{0, 0}}, w - t}}}};
    case ProfileFamily::RoundBarUs:
    case ProfileFamily::RoundBar: return {{{SketchCurveKind::Circle, {{0, 0}}, w}}, {}};
    case ProfileFamily::TSlot:
    case ProfileFamily::VSlot:
    case ProfileFamily::TSlotUs: return Slotted(s);
    case ProfileFamily::FlatBar:
    case ProfileFamily::FlatBarUs:
    case ProfileFamily::SquareBarUs:
    case ProfileFamily::SquareBar: break;
    }
    return {Box(s.width, s.height, 0.0), {}};
}

double SectionArea(ProfileFamily family, const ProfileSize& s) {
    constexpr double kPi = std::numbers::pi;
    const double corner = 1.0 - 0.25 * kPi; // What a radius of 1 takes from a corner
    const auto box = [&](double w, double h, double r) { return w * h - 4.0 * corner * r * r; };
    if (IsRound(family)) {
        const double inner = IsTube(family) ? s.width - 2.0 * s.web : 0.0;
        return 0.25 * kPi * (s.width * s.width - inner * inner);
    }
    if (family > ProfileFamily::AngleUs) {
        const auto outline = OutlineOf(family, s);
        double area = AreaInside(outline.outer);
        for (const auto& hollow : outline.inner) {
            area -= AreaInside(hollow);
        }
        return area;
    }
    switch (family) {
    case ProfileFamily::Ipe:
    case ProfileFamily::Hea:
    case ProfileFamily::Heb:
    case ProfileFamily::WideFlangeUs:
        return 2.0 * s.width * s.flange + (s.height - 2.0 * s.flange) * s.web + 4.0 * corner * s.root * s.root;
    case ProfileFamily::Upe:
        return 2.0 * s.width * s.flange + (s.height - 2.0 * s.flange) * s.web + 2.0 * corner * s.root * s.root;
    case ProfileFamily::EqualAngle:
    case ProfileFamily::AngleUs:
        return s.web * (s.width + s.height - s.web) + corner * s.root * s.root * (1.0 - 2.0 * 0.25);
    case ProfileFamily::SquareTube:
    case ProfileFamily::RectangularTube:
    case ProfileFamily::RectangularTubeUs:
    case ProfileFamily::SquareTubeUs:
        return box(s.width, s.height, s.root) -
               box(s.width - 2.0 * s.web, s.height - 2.0 * s.web, std::max(0.0, s.root - s.web));
    default: return s.width * s.height;
    }
}

} // namespace spark3d::generators
