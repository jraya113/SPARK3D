// Linear bearings, shafts, and rails with their carriages.
#include "library_rows.hpp"
#include "shape_tools.hpp"

#include <array>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::generators::tables {

namespace {

using kernel::Vec2;
using parts::Made;

LibraryFamily Linear(std::string id, std::string name, std::string standard, std::vector<LibrarySize> sizes, RowMaker make, bool inch = false) {
    return NewFamily(std::move(id), std::move(name), std::move(standard), LibraryGroup::LinearMotion, inch, std::move(sizes), std::move(make));
}

/// With the grooves for two retaining rings, which small ones do not have. Bore, outside diameter, length.
Made LinearBearing(const RowValues& v, double) {
    const double outer = 0.5 * v[1];
    const double deep = v[0] < 4.9 ? 0.0 : 0.025 * v[1];
    const double wide = 0.05 * v[1] + 0.3;
    const double at = 0.13 * v[2]; // Where a groove begins
    std::vector<Vec2> outline{{0.5 * v[0], 0.0}, {outer, 0.0}};
    if (deep > 0.0) {
        for (const double z : {at, v[2] - at - wide}) {
            outline.insert(outline.end(), {{outer, z}, {outer - deep, z}, {outer - deep, z + wide}, {outer, z + wide}});
        }
    }
    outline.insert(outline.end(), {{outer, v[2]}, {0.5 * v[0], v[2]}});
    return kernel::TurnPolygon(outline);
}

/// Bore, outside diameter, length, flange, its thickness, circle of its holes, holes
Made FlangedBearing(const RowValues& v, bool square) {
    const double side = 0.5 * v[7]; // Of the square
    const double d = 0.5 * v[3];
    auto flange = parts::Rod(v[3], 0.0, v[4]);
    if (square) {
        flange = parts::Combine(flange, parts::Block({-side, -side, 0.0}, {side, side, v[4]}), kernel::BooleanOp::Common);
    }
    const double e = 0.5 * v[5] * std::sqrt(0.5); // The holes lie in the corners
    const auto body = parts::Drilled(parts::Fused(flange, parts::Rod(v[1], 0.0, v[2])), {{e, e}, {-e, e}, {-e, -e}, {e, -e}}, v[6]);
    return d > side || !square ? parts::Without(body, parts::Rod(v[0], -1.0, v[2] + 1.0)) : Made::Failure("The square is larger than the flange");
}

void AddBearings(Families& all) {
    // Bore, outside diameter, length, and the length of the long kind or 0
    constexpr std::array<std::array<double, 4>, 19> kSizes{
        {{3, 7, 10, 19}, {4, 8, 12, 23}, {5, 10, 15, 28}, {6, 12, 19, 35}, {8, 15, 24, 45}, {10, 19, 29, 55}, {12, 21, 30, 57},
         {13, 23, 32, 61}, {16, 28, 37, 70}, {20, 32, 42, 80}, {25, 40, 59, 112}, {30, 45, 64, 123}, {35, 52, 70, 135}, {40, 60, 80, 151},
         {50, 80, 100, 192}, {60, 90, 110, 209}, {80, 120, 140, 0}, {100, 150, 175, 0}, {120, 180, 200, 0}}};
    std::vector<LibrarySize> usual;
    std::vector<LibrarySize> longer;
    for (const auto& [bore, outer, length, twice] : kSizes) {
        usual.push_back({"LM" + Short(bore) + "UU", {bore, outer, length}, {}, SizeNote({bore, outer, length})});
        if (twice > 0.0) {
            longer.push_back({"LM" + Short(bore) + "LUU", {bore, outer, twice}, {}, SizeNote({bore, outer, twice})});
        }
    }
    all.push_back(Linear("linear-bearing-lm", "Linear ball bearing", "ISO 10285", usual, LinearBearing));
    all.push_back(Linear("linear-bearing-lm-long", "Linear ball bearing, long", "ISO 10285", longer, LinearBearing));

    // Bore, outside diameter, length, flange, its thickness, circle of its holes, holes, and across the square flange
    constexpr std::array<std::array<double, 8>, 13> kFlanged{
        {{6, 12, 19, 28, 5, 20, 3.5, 22},    {8, 15, 24, 32, 5, 24, 3.5, 25},    {10, 19, 29, 40, 6, 29, 4.5, 30},
         {12, 21, 30, 42, 6, 32, 4.5, 32},   {13, 23, 32, 43, 6, 33, 4.5, 34},   {16, 28, 37, 48, 6, 38, 4.5, 37},
         {20, 32, 42, 54, 8, 43, 5.5, 42},   {25, 40, 59, 62, 8, 51, 5.5, 50},   {30, 45, 64, 74, 10, 60, 6.6, 58},
         {35, 52, 70, 82, 10, 67, 6.6, 64},  {40, 60, 80, 96, 13, 78, 9, 75},    {50, 80, 100, 116, 13, 98, 9, 92},
         {60, 90, 110, 134, 18, 112, 11, 106}}};
    std::vector<LibrarySize> round;
    std::vector<LibrarySize> square;
    for (const auto& row : kFlanged) {
        const RowValues values(row.begin(), row.end());
        round.push_back({"LMF" + Short(row[0]) + "UU", values, {}, SizeNote({row[0], row[1], row[2]})});
        square.push_back({"LMK" + Short(row[0]) + "UU", values, {}, SizeNote({row[0], row[1], row[2]})});
    }
    all.push_back(Linear("linear-bearing-lmf", "Linear ball bearing, round flange", "Metric", round,
                         [](const RowValues& v, double) { return FlangedBearing(v, false); }));
    all.push_back(Linear("linear-bearing-lmk", "Linear ball bearing, square flange", "Metric", square,
                         [](const RowValues& v, double) { return FlangedBearing(v, true); }));

    constexpr std::array<std::array<double, 3>, 9> kInches{{{0.25, 0.5, 0.75}, {0.375, 0.625, 0.875}, {0.5, 0.875, 1.25}, {0.625, 1.125, 1.5},
                                                            {0.75, 1.25, 1.625}, {1, 1.5625, 2.25}, {1.25, 2, 2.625}, {1.5, 2.375, 3}, {2, 3, 4}}};
    std::vector<LibrarySize> inch;
    for (const auto& [bore, outer, length] : kInches) {
        inch.push_back({"LMB" + Short(16.0 * bore) + "UU", InMm({bore, outer, length}), {}, InchNote({bore, outer, length})});
    }
    all.push_back(Linear("linear-bearing-lmb", "Linear ball bearing", "Inch", inch, LinearBearing, true));
}

void AddShafts(Families& all) {
    const auto shaft = [](const RowValues& v, double length) { return parts::DowelPin(v[0], length, std::min(0.06 * v[0], 1.5)); };
    std::vector<LibrarySize> metric;
    for (const double d : {3, 4, 5, 6, 8, 10, 12, 13, 15, 16, 20, 25, 30, 35, 40, 50, 60, 80}) {
        metric.push_back({Short(d) + " mm", {d}, {100, 200, 300, 400, 500, 600, 800, 1000, 1500, 2000, 3000}, {}});
    }
    std::vector<LibrarySize> inch;
    for (const double d : {0.125, 0.1875, 0.25, 0.3125, 0.375, 0.5, 0.625, 0.75, 0.875, 1.0, 1.25, 1.5, 2.0, 2.5, 3.0}) {
        inch.push_back({InchName(d) + " in", InMm({d}), {6, 12, 18, 24, 36, 48, 60, 72, 96}, {}});
    }
    auto family = Linear("linear-shaft", "Precision shaft", "ISO 286 h6", metric, shaft);
    family.anyLength = true;
    all.push_back(std::move(family));
    family = Linear("linear-shaft-inch", "Precision shaft", "Inch", inch, shaft, true);
    family.anyLength = true;
    all.push_back(std::move(family));

    // Shaft, its height, width, depth, foot, height, between the holes, width of the upper part, holes
    constexpr std::array<std::array<double, 9>, 8> kSupports{
        {{8, 20, 42, 14, 6, 32.8, 32, 18, 5.5}, {10, 20, 42, 14, 6, 32.8, 32, 18, 5.5}, {12, 23, 42, 14, 6, 37.5, 32, 20, 5.5},
         {16, 27, 48, 16, 8, 44, 38, 25, 5.5}, {20, 31, 60, 20, 10, 51, 45, 30, 6.6}, {25, 35, 70, 24, 12, 60, 56, 38, 6.6},
         {30, 42, 84, 28, 12, 70, 64, 44, 9}, {40, 60, 114, 36, 15, 96, 90, 60, 11}}};
    std::vector<LibrarySize> supports;
    for (const auto& row : kSupports) {
        supports.push_back({"SK" + Short(row[0]), {row.begin(), row.end()}, {}, "shaft " + Short(row[0]) + " mm"});
    }
    all.push_back(Linear("linear-support-sk", "Shaft support", "Metric", supports, [](const RowValues& v, double) {
        const double half = 0.5 * v[3];
        const auto body = parts::Fused(parts::Block({-0.5 * v[2], -half, 0.0}, {0.5 * v[2], half, v[4]}),
                                       parts::Block({-0.5 * v[7], -half, 0.0}, {0.5 * v[7], half, v[5]}));
        const auto open = parts::Without(parts::Drilled(body, {{-0.5 * v[6], 0.0}, {0.5 * v[6], 0.0}}, v[8]),
                                         parts::RodAlong(v[0], {0.0, -half - 1.0, v[1]}, {0, 1, 0}, v[3] + 2.0));
        return parts::Without(open, parts::Block({-0.05 * v[0], -half - 1.0, v[1]}, {0.05 * v[0], half + 1.0, v[5] + 1.0})); // The clamping slit
    }));
}

/// A rail lies on Y = 0 and runs along Z, and so does its carriage: at the same place, they fit together.
struct Rail {
    const char* name;
    /// Width, height, from the end to the first hole, between the holes, head of the screw, its hole, depth of the head
    std::array<double, 7> sizes;
};
constexpr std::array kRails{
    Rail{"MGN5", {5, 3.6, 5, 15, 3.6, 2.4, 0.8}},   Rail{"MGN7", {7, 5, 5, 15, 4.3, 2.4, 2.6}},    Rail{"MGN9", {9, 6, 7.5, 20, 6, 3.5, 3.5}},
    Rail{"MGN12", {12, 8, 10, 25, 6, 3.5, 4.5}},    Rail{"MGN15", {15, 10, 15, 40, 6, 3.5, 4.5}},  Rail{"HGR15", {15, 15, 20, 60, 7.5, 4.5, 5.3}},
    Rail{"HGR20", {20, 17.5, 20, 60, 9.5, 6, 8.5}}, Rail{"HGR25", {23, 22, 20, 60, 11, 7, 9}},     Rail{"HGR30", {28, 26, 20, 80, 14, 9, 12}},
    Rail{"HGR35", {34, 29, 20, 80, 14, 9, 12}}};

/// Two shallow hollows at the sides, in which the balls run
std::vector<Vec2> RailSection(double width, double height, double room) {
    const double half = 0.5 * width + room;
    const double waist = 0.42 * width + room;
    const double top = height + room;
    return {{-half, -room}, {half, -room}, {half, 0.45 * height}, {waist, 0.6 * height}, {waist, 0.72 * height}, {half, 0.85 * height},
            {half, top}, {-half, top}, {-half, 0.85 * height}, {-waist, 0.72 * height}, {-waist, 0.6 * height}, {-half, 0.45 * height}};
}

Made MakeRail(const RowValues& v, double length) {
    const auto bar = parts::Raised(RailSection(v[0], v[1], 0.0), 0.0, length);
    // As many holes as fit, with the same distance to both ends
    const double pitch = v[3];
    const int count = 1 + static_cast<int>(std::max(0.0, length - 2.0 * v[2]) / pitch + 1.0e-6);
    const double first = 0.5 * (length - (count - 1) * pitch);
    if (first < 0.5 * v[4]) {
        return Made::Failure("This rail is too short for a screw");
    }
    std::vector<Made> holes;
    for (int i = 0; i < count; ++i) {
        const double z = first + i * pitch;
        holes.push_back(parts::Fused(parts::RodAlong(v[5], {0.0, -1.0, z}, {0, 1, 0}, v[1] + 2.0),
                                     parts::RodAlong(v[4], {0.0, v[1] - v[6], z}, {0, 1, 0}, v[6] + 1.0)));
    }
    return parts::Without(bar, parts::Together(holes));
}

struct Carriage {
    const char* name;
    std::size_t rail; // Place in the list of rails
    /// Length, that of the steel part, width, height above the rail's foot, room under it, between the holes along and across, threads
    std::array<double, 8> sizes;
};
constexpr std::array kCarriages{Carriage{"MGN5C", 0, {16, 9.6, 12, 6, 1.5, 0, 8, 2}},         Carriage{"MGN7C", 1, {23, 14.3, 17, 8, 1.5, 8, 12, 2}},
                                Carriage{"MGN7H", 1, {30.8, 21.8, 17, 8, 1.5, 13, 12, 2}},    Carriage{"MGN9C", 2, {29.7, 20.8, 20, 10, 2, 10, 15, 3}},
                                Carriage{"MGN9H", 2, {39.9, 29.9, 20, 10, 2, 16, 15, 3}},     Carriage{"MGN12C", 3, {34.7, 21.7, 27, 13, 3, 15, 20, 3}},
                                Carriage{"MGN12H", 3, {45.4, 32.4, 27, 13, 3, 20, 20, 3}},    Carriage{"MGN15C", 4, {43.3, 27.7, 32, 16, 4, 20, 25, 3}},
                                Carriage{"MGN15H", 4, {58.8, 43.4, 32, 16, 4, 25, 25, 3}},    Carriage{"HGH15CA", 5, {61.4, 39.4, 34, 28, 4, 26, 26, 4}},
                                Carriage{"HGH20CA", 6, {77.5, 50.5, 44, 30, 4.6, 36, 32, 5}}, Carriage{"HGH25CA", 7, {84, 58, 48, 40, 5.5, 35, 35, 6}},
                                Carriage{"HGH30CA", 8, {97.4, 70, 60, 45, 6, 40, 40, 8}},     Carriage{"HGH35CA", 9, {112.4, 80, 70, 55, 7.5, 50, 50, 8}}};

/// The rail's width and height, then the sizes of the carriage.
Made MakeCarriage(const RowValues& v, double) {
    const double half = 0.5 * v[4];
    const double cap = 0.5 * (v[2] - v[3]); // The plastic ends are a little smaller
    const double in = 0.03 * v[4];
    const auto body = parts::Fused(parts::Block({-half, v[6], cap}, {half, v[5], v[2] - cap}),
                                   parts::Block({-half + in, v[6] + in, 0.0}, {half - in, v[5] - in, v[2]}));
    std::vector<Made> cuts{parts::Raised(RailSection(v[0], v[1], 0.02 * v[0]), -1.0, v[2] + 1.0)};
    const double deep = 0.6 * (v[5] - v[1]);
    for (const double across : {-0.5 * v[8], 0.5 * v[8]}) {
        for (const double along : v[7] > 0.0 ? std::vector<double>{-0.5 * v[7], 0.5 * v[7]} : std::vector<double>{0.0}) {
            cuts.push_back(parts::RodAlong(v[9], {across, v[5] - deep, 0.5 * v[2] + along}, {0, 1, 0}, deep + 1.0));
        }
    }
    return parts::Without(body, parts::Together(cuts));
}

void AddRails(Families& all) {
    std::vector<LibrarySize> rails;
    for (const auto& rail : kRails) {
        rails.push_back({rail.name, {rail.sizes.begin(), rail.sizes.end()}, {100, 150, 200, 250, 300, 400, 500, 600, 800, 1000, 1500, 2000},
                         SizeNote({rail.sizes[0], rail.sizes[1]})});
    }
    auto family = Linear("linear-rail", "Linear guide rail", "Metric", rails, MakeRail);
    family.anyLength = true;
    all.push_back(std::move(family));
    std::vector<LibrarySize> carriages;
    for (const auto& carriage : kCarriages) {
        const auto& rail = kRails[carriage.rail];
        RowValues values{rail.sizes[0], rail.sizes[1]};
        values.insert(values.end(), carriage.sizes.begin(), carriage.sizes.end());
        carriages.push_back({carriage.name, std::move(values), {}, std::string("for ") + rail.name});
    }
    all.push_back(Linear("linear-carriage", "Linear guide carriage", "Metric", carriages, MakeCarriage));
}

} // namespace

Families LinearMotion() {
    Families all;
    AddBearings(all);
    AddShafts(all);
    AddRails(all);
    return all;
}

} // namespace spark3d::generators::tables
