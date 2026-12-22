#include "spark3d/generators/profiles.hpp"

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
    {"HEA 280", 270, 280, 8, 13, 24},   {"HEA 300", 290, 300, 8.5, 14, 27}};
const Sizes kHeb{
    {"HEB 100", 100, 100, 6, 10, 12},   {"HEB 120", 120, 120, 6.5, 11, 12},   {"HEB 140", 140, 140, 7, 12, 12},
    {"HEB 160", 160, 160, 8, 13, 15},   {"HEB 180", 180, 180, 8.5, 14, 15},   {"HEB 200", 200, 200, 9, 15, 18},
    {"HEB 220", 220, 220, 9.5, 16, 18}, {"HEB 240", 240, 240, 10, 17, 21},    {"HEB 260", 260, 260, 10, 17.5, 24},
    {"HEB 280", 280, 280, 10.5, 18, 24}, {"HEB 300", 300, 300, 11, 19, 27}};
const Sizes kUpe{
    {"UPE 80", 80, 50, 4, 7, 10},       {"UPE 100", 100, 55, 4.5, 7.5, 10},   {"UPE 120", 120, 60, 5, 8, 12},
    {"UPE 140", 140, 65, 5, 9, 12},     {"UPE 160", 160, 70, 5.5, 9.5, 12},   {"UPE 180", 180, 75, 5.5, 10.5, 12},
    {"UPE 200", 200, 80, 6, 11, 13},    {"UPE 220", 220, 85, 6.5, 12, 13},    {"UPE 240", 240, 90, 7, 12.5, 15},
    {"UPE 270", 270, 95, 7.5, 13.5, 15}, {"UPE 300", 300, 100, 9.5, 15, 15}};
// Legs, thickness, root radius (EN 10056-1).
const Sizes kAngle{
    {"L 20x20x3", 20, 20, 3, 3, 3.5},   {"L 25x25x3", 25, 25, 3, 3, 3.5},     {"L 30x30x3", 30, 30, 3, 3, 5},
    {"L 30x30x4", 30, 30, 4, 4, 5},     {"L 40x40x4", 40, 40, 4, 4, 6},       {"L 40x40x5", 40, 40, 5, 5, 6},
    {"L 50x50x5", 50, 50, 5, 5, 7},     {"L 50x50x6", 50, 50, 6, 6, 7},       {"L 60x60x5", 60, 60, 5, 5, 8},
    {"L 60x60x6", 60, 60, 6, 6, 8},     {"L 60x60x8", 60, 60, 8, 8, 8},       {"L 70x70x7", 70, 70, 7, 7, 9},
    {"L 80x80x8", 80, 80, 8, 8, 10},    {"L 90x90x9", 90, 90, 9, 9, 11},      {"L 100x100x10", 100, 100, 10, 10, 12},
    {"L 120x120x12", 120, 120, 12, 12, 13}, {"L 150x150x15", 150, 150, 15, 15, 16}};
const Sizes kAngleUs{{"L 2 x 2 x 1/4", 2 * kInch, 2 * kInch, kInch / 4, kInch / 4, kInch / 4},
                     {"L 2-1/2 x 2-1/2 x 1/4", 2.5 * kInch, 2.5 * kInch, kInch / 4, kInch / 4, kInch / 4},
                     {"L 3 x 3 x 1/4", 3 * kInch, 3 * kInch, kInch / 4, kInch / 4, 0.3125 * kInch},
                     {"L 4 x 4 x 3/8", 4 * kInch, 4 * kInch, 0.375 * kInch, 0.375 * kInch, 0.375 * kInch}};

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
     {{200, 200}, 8}}, "SHS ");
const Sizes kRectangularTube = Tubes(
    {{{20, 40}, 2}, {{30, 50}, 2}, {{30, 50}, 3}, {{40, 60}, 3}, {{40, 60}, 4}, {{40, 80}, 3}, {{40, 80}, 4},
     {{50, 100}, 3}, {{50, 100}, 4}, {{50, 100}, 5}, {{60, 100}, 4}, {{60, 120}, 4}, {{80, 120}, 5}, {{100, 150}, 5},
     {{100, 200}, 5}, {{100, 200}, 6}}, "RHS ");
const Sizes kSquareTubeUs{{"HSS 2 x 2 x 1/8", 2 * kInch, 2 * kInch, kInch / 8, kInch / 8, kInch / 4},
                          {"HSS 2 x 2 x 1/4", 2 * kInch, 2 * kInch, kInch / 4, kInch / 4, kInch / 2},
                          {"HSS 3 x 3 x 1/4", 3 * kInch, 3 * kInch, kInch / 4, kInch / 4, kInch / 2},
                          {"HSS 4 x 4 x 1/4", 4 * kInch, 4 * kInch, kInch / 4, kInch / 4, kInch / 2}};
// Depth, flange width, web, flange, root radius.
const Sizes kWideFlangeUs{{"W4x13", 4.16 * kInch, 4.06 * kInch, 0.280 * kInch, 0.345 * kInch, 0.250 * kInch},
                          {"W6x15", 5.99 * kInch, 5.99 * kInch, 0.230 * kInch, 0.260 * kInch, 0.250 * kInch},
                          {"W8x31", 8.00 * kInch, 8.00 * kInch, 0.285 * kInch, 0.435 * kInch, 0.394 * kInch},
                          {"W10x33", 9.73 * kInch, 7.96 * kInch, 0.290 * kInch, 0.435 * kInch, 0.500 * kInch},
                          {"W12x26", 12.2 * kInch, 6.49 * kInch, 0.230 * kInch, 0.380 * kInch, 0.300 * kInch}};

Sizes Round(const std::vector<Vec2>& sizes) {
    Sizes out;
    for (const auto& s : sizes) {
        out.push_back({"CHS " + Short(s.u) + "x" + Short(s.v), s.u, s.u, s.v, s.v, 0.0});
    }
    return out;
}
const Sizes kRoundTube =
    Round({{21.3, 2.6}, {26.9, 2.6}, {33.7, 2.6}, {33.7, 3.2}, {42.4, 2.6}, {42.4, 3.2}, {48.3, 3.2}, {60.3, 3.2},
           {60.3, 3.6}, {76.1, 3.2}, {76.1, 3.6}, {88.9, 4.0}, {114.3, 4.0}, {114.3, 5.0}, {139.7, 5.0}, {168.3, 5.0}});

Sizes Flats(const std::vector<Vec2>& sizes) {
    Sizes out;
    for (const auto& s : sizes) {
        out.push_back({"Flat " + Short(s.u) + "x" + Short(s.v), s.v, s.u, 0.0, 0.0, 0.0});
    }
    return out;
}
const Sizes kFlatBar = Flats({{20, 5}, {30, 5}, {40, 5}, {40, 8}, {50, 6}, {50, 8}, {50, 10}, {60, 10}, {80, 10},
                              {100, 10}, {100, 12}});

Sizes Bars(const std::string& label) {
    Sizes out;
    for (const double s : {10.0, 12.0, 16.0, 20.0, 25.0, 30.0, 40.0, 50.0}) {
        out.push_back({label + Short(s), s, s, 0.0, 0.0, 0.0});
    }
    return out;
}
const Sizes kRoundBar = Bars("Round ");
const Sizes kSquareBar = Bars("Square ");

/// Draws an outline from corners, each with its own radius.
struct Corner {
    Vec2 at{};
    double radius = 0.0;
};
std::vector<ProfileCurve> Rounded(const std::vector<Corner>& corners) {
    const auto toward = [](const Vec2& from, const Vec2& to, double distance) {
        const double length = std::hypot(to.u - from.u, to.v - from.v);
        return Vec2{from.u + (to.u - from.u) * distance / length, from.v + (to.v - from.v) * distance / length};
    };
    // Every corner of these sections has a right angle, so the arc starts one radius before it.
    std::vector<ProfileCurve> out;
    const std::size_t count = corners.size();
    for (std::size_t i = 0; i < count; ++i) {
        const Corner& before = corners[(i + count - 1) % count];
        const Corner& corner = corners[i];
        const Corner& after = corners[(i + 1) % count];
        const Vec2 in = toward(corner.at, before.at, corner.radius);
        const Vec2 leave = toward(corner.at, after.at, corner.radius);
        if (corner.radius > 0.0) {
            const Vec2 center{in.u + leave.u - corner.at.u, in.v + leave.v - corner.at.v};
            out.push_back({SketchCurveKind::Arc, {center, in, leave}, 0.0});
            const double turn = (corner.at.u - before.at.u) * (after.at.v - corner.at.v) -
                                (corner.at.v - before.at.v) * (after.at.u - corner.at.u);
            if (turn < 0.0) { // An inner corner, and arcs always run counter-clockwise
                std::swap(out.back().points[1], out.back().points[2]);
            }
        }
        const Vec2 end = toward(after.at, corner.at, after.radius);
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

bool IsRound(ProfileFamily family) {
    return family == ProfileFamily::RoundTube || family == ProfileFamily::RoundBar;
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
    }
    static const Sizes none;
    return none;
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
    case ProfileFamily::EqualAngle:
    case ProfileFamily::AngleUs: // The toes have half the radius of the root.
        return {Rounded({{{-w, -h}, 0}, {{w, -h}, 0}, {{w, t - h}, 0.5 * r}, {{t - w, t - h}, r}, {{t - w, h}, 0.5 * r},
                         {{-w, h}, 0}}),
                {}};
    case ProfileFamily::SquareTube:
    case ProfileFamily::RectangularTube:
    case ProfileFamily::SquareTubeUs:
        return {Box(s.width, s.height, r), Box(s.width - 2.0 * t, s.height - 2.0 * t, r - t)};
    case ProfileFamily::RoundTube:
        return {{{SketchCurveKind::Circle, {{0, 0}}, w}}, {{SketchCurveKind::Circle, {{0, 0}}, w - t}}};
    case ProfileFamily::RoundBar: return {{{SketchCurveKind::Circle, {{0, 0}}, w}}, {}};
    case ProfileFamily::FlatBar:
    case ProfileFamily::SquareBar: break;
    }
    return {Box(s.width, s.height, 0.0), {}};
}

double SectionArea(ProfileFamily family, const ProfileSize& s) {
    constexpr double kPi = std::numbers::pi;
    const double corner = 1.0 - 0.25 * kPi; // What a radius of 1 takes from a corner
    const auto box = [&](double w, double h, double r) { return w * h - 4.0 * corner * r * r; };
    if (IsRound(family)) {
        const double inner = family == ProfileFamily::RoundTube ? s.width - 2.0 * s.web : 0.0;
        return 0.25 * kPi * (s.width * s.width - inner * inner);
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
    case ProfileFamily::SquareTubeUs:
        return box(s.width, s.height, s.root) -
               box(s.width - 2.0 * s.web, s.height - 2.0 * s.web, std::max(0.0, s.root - s.web));
    default: return s.width * s.height;
    }
}

} // namespace spark3d::generators
