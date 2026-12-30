// Needle bearings, bearings with a housing, and bushings.
#include "bearing_shapes.hpp"
#include "library_rows.hpp"
#include "shape_tools.hpp"

#include <array>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::generators::tables {

namespace {

using bearings::Insert;
using parts::Made;

/// Bore, outside diameter, and the widths that are made
struct Needles {
    double bore = 0.0;
    double outer = 0.0;
    std::vector<double> widths;
};
const std::vector<Needles> kDrawnCup{
    {3, 6.5, {6}}, {4, 8, {8}}, {5, 9, {9}}, {6, 10, {8, 9}}, {7, 11, {9}}, {8, 12, {8, 10}}, {9, 13, {10, 12}},
    {10, 14, {10, 12, 15}}, {12, 16, {10}}, {12, 18, {12}}, {13, 19, {12}}, {14, 20, {12}}, {15, 21, {12, 16}},
    {16, 22, {12, 16}}, {17, 23, {12}}, {18, 24, {12, 16}}, {20, 26, {10, 12, 16, 20}}, {22, 28, {12, 16, 20}},
    {25, 32, {12, 16, 20, 26}}, {28, 35, {16, 20}}, {30, 37, {12, 16, 20, 26}}, {35, 42, {12, 16, 20}},
    {40, 47, {12, 16, 20}}, {45, 52, {12, 16, 20}}, {50, 58, {20, 25}}, {55, 63, {20}}, {60, 68, {12, 20}}};
const std::vector<Needles> kSolidRing{
    {5, 10, {10}}, {6, 12, {10}}, {7, 14, {10}}, {8, 15, {12, 16}}, {9, 16, {12, 16}}, {10, 17, {12, 16}}, {12, 19, {12, 16}},
    {14, 22, {16, 20}}, {15, 23, {16, 20}}, {16, 24, {16, 20}}, {17, 25, {16, 20}}, {18, 26, {16, 20}}, {19, 27, {16, 20}},
    {20, 28, {16, 20}}, {22, 30, {16, 20}}, {24, 32, {16, 20}}, {25, 33, {16, 20}}, {28, 37, {20, 30}}, {30, 40, {20, 30}},
    {32, 42, {20, 30}}, {35, 45, {20, 30}}, {38, 48, {20, 30}}, {40, 50, {20, 30}}, {42, 52, {20, 30}}, {45, 55, {20, 30}},
    {50, 62, {25, 35}}};
/// In inches. The designation counts the bore and the width in sixteenths.
const std::vector<Needles> kDrawnCupInch{
    {0.25, 0.4375, {0.25, 0.4375}}, {0.3125, 0.5, {0.3125, 0.4375, 0.5625}}, {0.375, 0.5625, {0.3125, 0.375, 0.5, 0.625}},
    {0.4375, 0.625, {0.4375, 0.5}}, {0.5, 0.6875, {0.375, 0.5, 0.625, 0.75}}, {0.5625, 0.75, {0.5, 0.625}},
    {0.625, 0.8125, {0.5, 0.625, 0.75}}, {0.75, 1, {0.5, 0.625, 0.75, 1}}, {0.875, 1.125, {0.5, 0.75, 1}},
    {1, 1.25, {0.5, 0.75, 1}}, {1.125, 1.375, {0.5, 0.75, 1}}, {1.25, 1.5, {0.75, 1}}, {1.5, 1.875, {1}},
    {1.75, 2.125, {1}}, {2, 2.375, {1}}};

std::string TwoDigits(double value) {
    const std::string text = Short(value);
    return text.size() < 2 ? "0" + text : text;
}

LibraryFamily Bearing(std::string id, std::string name, std::string standard, std::vector<LibrarySize> sizes, RowMaker make, bool inch = false) {
    return NewFamily(std::move(id), std::move(name), std::move(standard), LibraryGroup::Bearings, inch, std::move(sizes), std::move(make));
}

void AddNeedles(Families& all) {
    const auto coded = [](const std::vector<Needles>& rows, const std::string& prefix, const std::string& between) {
        std::vector<LibrarySize> out;
        for (const auto& row : rows) {
            for (const double width : row.widths) {
                const std::string code = between.empty() ? TwoDigits(row.bore) + TwoDigits(width) : Short(row.bore) + between + Short(width);
                out.push_back({prefix + code, {row.bore, row.outer, width}, {}, SizeNote({row.bore, row.outer, width})});
            }
        }
        return out;
    };
    const auto drawn = [](bool closed) {
        return [closed](const RowValues& v, double) { return bearings::DrawnNeedles({v[0], v[1], v[2]}, closed); };
    };
    all.push_back(Bearing("bearing-needle-hk", "Needle bearing, drawn cup, open", "ISO 3245", coded(kDrawnCup, "HK", ""), drawn(false)));
    all.push_back(Bearing("bearing-needle-bk", "Needle bearing, drawn cup, closed", "ISO 3245", coded(kDrawnCup, "BK", ""), drawn(true)));
    all.push_back(Bearing("bearing-needle-nk", "Needle bearing with solid ring", "ISO 1206", coded(kSolidRing, "NK ", "/"),
                          [](const RowValues& v, double) { return bearings::RingNeedles({v[0], v[1], v[2]}); }));
    std::vector<LibrarySize> inch;
    for (const auto& row : kDrawnCupInch) {
        for (const double width : row.widths) {
            inch.push_back({"SCE" + Short(16.0 * row.bore) + Short(16.0 * width), InMm({row.bore, row.outer, width}), {},
                            InchNote({row.bore, row.outer, width})});
        }
    }
    all.push_back(Bearing("bearing-needle-sce", "Needle bearing, drawn cup, open", "ABMA 18.2", inch, drawn(false), true));

    constexpr std::array<std::array<double, 3>, 17> kFlat{{{6, 19, 2}, {8, 21, 2}, {10, 24, 2}, {12, 26, 2}, {15, 28, 2}, {17, 30, 2},
                                                          {20, 35, 2}, {25, 42, 2}, {30, 47, 2}, {35, 52, 2}, {40, 60, 3}, {45, 65, 3},
                                                          {50, 70, 3}, {55, 78, 3}, {60, 85, 3}, {65, 90, 3}, {70, 95, 4}}};
    std::vector<LibrarySize> cages;
    std::vector<LibrarySize> washers;
    for (const auto& [bore, outer, width] : kFlat) {
        const std::string code = TwoDigits(bore) + Short(outer);
        cages.push_back({"AXK" + code, {bore, outer, width}, {}, SizeNote({bore, outer, width})});
        washers.push_back({"AS" + code, {bore, outer, 1.0}, {}, SizeNote({bore, outer, 1.0})});
    }
    all.push_back(Bearing("bearing-thrust-needle", "Thrust needle bearing", "ISO 3031", cages,
                          [](const RowValues& v, double) { return bearings::ThrustNeedles({v[0], v[1], v[2]}); }));
    all.push_back(Bearing("bearing-thrust-washer", "Washer for thrust needle bearing", "ISO 3031", washers,
                          [](const RowValues& v, double) { return bearings::Ring(0.5 * v[0], 0.5 * v[1], 0.0, v[2], 0.1); }));
}

/// A size of insert, in inches: outside diameter, width of the inner and of the outer ring, and from the
/// end of the inner ring to its middle. Then come the bores: metric in mm, and the inch sizes with the number after the dash.
struct InsertRow {
    int code = 0;
    std::array<double, 4> sizes{};
    double metric = 0.0;
    std::vector<int> inch; // In sixteenths
};
const std::vector<InsertRow> kInserts{
    {201, {1.8504, 1.2205, 0.6299, 0.5}, 12, {8}},          {202, {1.8504, 1.2205, 0.6299, 0.5}, 15, {10}},
    {203, {1.8504, 1.2205, 0.6299, 0.5}, 17, {11}},         {204, {1.8504, 1.2205, 0.6299, 0.5}, 20, {12}},
    {205, {2.0472, 1.3386, 0.6693, 0.563}, 25, {14, 15, 16}}, {206, {2.4409, 1.5, 0.748, 0.626}, 30, {18, 19, 20}},
    {207, {2.8346, 1.689, 0.7874, 0.689}, 35, {20, 21, 22, 23}}, {208, {3.1496, 1.937, 0.8268, 0.748}, 40, {24, 25}},
    {209, {3.3465, 1.937, 0.8661, 0.748}, 45, {26, 27, 28}}, {210, {3.5433, 2.0315, 0.9055, 0.748}, 50, {30, 31, 32}},
    {211, {3.937, 2.189, 0.9843, 0.874}, 55, {32, 34, 35}}, {212, {4.3307, 2.563, 1.063, 1.0}, 60, {36, 38, 39}},
    {213, {4.7244, 2.563, 1.1024, 1.0}, 65, {40}},          {214, {4.9213, 2.937, 1.1811, 1.189}, 70, {44}},
    {215, {5.1181, 3.063, 1.1811, 1.311}, 75, {47, 48}},    {218, {6.299, 3.78, 1.457, 1.563}, 90, {55}}};

/// In inches: height of the shaft, length, between the bolts, width, hole, foot, whole height
struct HousingRow {
    int code = 0;
    std::vector<double> sizes;
};
const std::vector<HousingRow> kPillows{
    {204, {1.3125, 5, 3.779, 1.456, 0.5, 0.551, 2.511}},       {205, {1.4375, 5.5, 4.125, 1.5, 0.5, 0.59, 2.736}},
    {206, {1.6875, 6.3, 4.75, 1.732, 0.551, 0.63, 3.228}},     {207, {1.875, 6.575, 5, 1.875, 0.59, 0.669, 3.622}},
    {208, {1.9375, 7.09, 5.354, 2.047, 0.59, 0.709, 3.858}},   {209, {2.125, 7.44, 5.75, 2.125, 0.59, 0.787, 4.153}},
    {210, {2.25, 8.031, 6.25, 2.244, 0.75, 0.827, 4.417}},     {211, {2.5, 8.543, 6.771, 2.375, 0.75, 0.866, 4.901}},
    {212, {2.75, 9.37, 7.323, 2.598, 0.75, 0.945, 5.394}},     {213, {3, 10.315, 8, 2.75, 0.905, 1.023, 5.866}},
    {214, {3.125, 10.472, 8.268, 2.834, 0.905, 1.063, 6.102}}, {215, {3.25, 10.787, 8.543, 2.913, 0.984, 1.102, 6.363}},
    {218, {4, 12.835, 10.315, 3.465, 1.05, 1.3, 7.795}}};
/// Length, width or 0, between the bolts, hole, plate, hub, from the foot to the middle of the bearing
const std::vector<HousingRow> kSquareFlanges{
    {204, {3.386, 0, 2.52, 0.453, 0.433, 1, 0.591}},     {205, {3.75, 0, 2.75, 0.453, 0.512, 1.063, 0.63}},
    {206, {4.25, 0, 3.267, 0.453, 0.512, 1.22, 0.709}},  {207, {4.606, 0, 3.622, 0.551, 0.591, 1.339, 0.748}},
    {208, {5.118, 0, 4.016, 0.551, 0.591, 1.417, 0.827}}, {209, {5.394, 0, 4.134, 0.63, 0.63, 1.496, 0.866}},
    {210, {5.63, 0, 4.37, 0.709, 0.63, 1.574, 0.866}},   {211, {6.378, 0, 5.118, 0.709, 0.709, 1.693, 0.984}},
    {212, {6.89, 0, 5.63, 0.709, 0.709, 1.89, 1.142}},   {213, {7.362, 0, 5.866, 0.709, 0.866, 1.968, 1.181}},
    {214, {7.598, 0, 5.984, 0.709, 0.866, 2.125, 1.22}}, {215, {7.875, 0, 6.259, 0.709, 0.866, 2.205, 1.339}},
    {218, {9.25, 0, 7.362, 0.906, 0.984, 2.677, 1.575}}};
const std::vector<HousingRow> kTwoBoltFlanges{
    {204, {4.489, 2.362, 3.543, 0.452, 0.433, 1, 0.591}},      {205, {5.118, 2.677, 3.898, 0.452, 0.512, 1.062, 0.63}},
    {206, {5.827, 3.125, 4.606, 0.452, 0.512, 1.22, 0.709}},   {207, {6.338, 3.5625, 5.118, 0.551, 0.551, 1.338, 0.748}},
    {208, {6.89, 3.9375, 5.669, 0.551, 0.551, 1.417, 0.827}},  {209, {7.401, 4.25, 5.827, 0.709, 0.63, 1.496, 0.866}},
    {210, {7.756, 4.5, 6.181, 0.709, 0.63, 1.575, 0.866}},     {211, {8.819, 5.125, 7.244, 0.709, 0.709, 1.693, 0.984}},
    {212, {9.842, 5.5, 7.953, 0.709, 0.709, 1.89, 1.142}},     {213, {10.157, 6.125, 8.268, 0.905, 0.787, 1.968, 1.181}},
    {214, {10.433, 6.3125, 8.504, 0.905, 0.787, 2.126, 1.22}}, {215, {10.827, 6.5, 8.858, 0.905, 0.866, 2.165, 1.339}}};

/// The bore, the insert, and then the housing, all in mm.
std::vector<LibrarySize> Units(const std::string& prefix, const std::vector<HousingRow>& housings, bool inch) {
    std::vector<LibrarySize> out;
    for (const auto& insert : kInserts) {
        // The three smallest ones sit in the housing of the next.
        const int code = std::max(insert.code, 204);
        const auto housing = std::find_if(housings.begin(), housings.end(), [&](const HousingRow& row) { return row.code == code; });
        if (!housings.empty() && housing == housings.end()) {
            continue;
        }
        const auto add = [&](const std::string& name, double bore, std::string note) {
            RowValues values{bore};
            const auto rest = InMm({insert.sizes.begin(), insert.sizes.end()});
            values.insert(values.end(), rest.begin(), rest.end());
            if (!housings.empty()) {
                const auto of = InMm(housing->sizes);
                values.insert(values.end(), of.begin(), of.end());
            }
            out.push_back({name, std::move(values), {}, std::move(note)});
        };
        const std::string name = prefix + std::to_string(insert.code);
        if (!inch) {
            add(name, insert.metric, "bore " + Short(insert.metric) + " mm");
            continue;
        }
        for (const int bore : insert.inch) {
            add(name + "-" + std::to_string(bore), bore * kMmPerInch / 16.0, "bore " + InchName(bore / 16.0) + " in");
        }
    }
    return out;
}

Insert InsertOf(const RowValues& v) {
    return {{v[0], v[1], v[2]}, v[3], v[4]};
}

void AddUnits(Families& all) {
    const auto pillow = [](const RowValues& v, double) {
        return bearings::PillowBlockUnit(InsertOf(v), {v[5], v[6], v[7], v[8], v[9], v[10], v[11]});
    };
    const auto flange = [](const RowValues& v, double) {
        return bearings::FlangeUnit(InsertOf(v), {v[5], v[6], v[7], v[8], v[9], v[10], v[11]});
    };
    for (const bool inch : {false, true}) {
        const std::string end = inch ? "-inch" : "";
        const std::string standard = inch ? "ABMA 14" : "ISO 3228";
        all.push_back(Bearing("bearing-insert-uc" + end, "Insert bearing with set screws", inch ? "ABMA 14" : "ISO 9628", Units("UC", {}, inch),
                              [](const RowValues& v, double) { return bearings::InsertBearing(InsertOf(v), v[4]); }, inch));
        all.push_back(Bearing("bearing-unit-ucp" + end, "Pillow block bearing", standard, Units("UCP", kPillows, inch), pillow, inch));
        all.push_back(Bearing("bearing-unit-ucf" + end, "Flange bearing, four bolts", standard, Units("UCF", kSquareFlanges, inch), flange, inch));
        all.push_back(Bearing("bearing-unit-ucfl" + end, "Flange bearing, two bolts", standard, Units("UCFL", kTwoBoltFlanges, inch), flange, inch));
    }
}

/// Bore, outside diameter, and the flange with its thickness or zeros
using Bushings = std::vector<std::array<double, 4>>;
const Bushings kSintered{{3, 6, 9, 1.5},    {4, 8, 12, 2},    {5, 9, 13, 2},    {6, 10, 14, 2},   {8, 12, 16, 2},   {10, 16, 22, 3},
                         {12, 18, 24, 3},   {14, 20, 26, 3},  {15, 21, 27, 3},  {16, 22, 28, 3},  {18, 24, 30, 3},  {20, 26, 32, 3},
                         {22, 28, 34, 3},   {25, 32, 39, 3.5}, {28, 36, 44, 4}, {30, 38, 46, 4},  {32, 40, 48, 4},  {35, 45, 55, 5},
                         {40, 50, 60, 5},   {45, 55, 0, 0},   {50, 60, 0, 0},   {60, 72, 0, 0}};
const Bushings kThinWall{{3, 4.5, 7.5, 0.75}, {4, 5.5, 9.5, 0.75}, {5, 7, 11, 1},    {6, 8, 12, 1},    {8, 10, 15, 1},   {10, 12, 18, 1},
                         {12, 14, 20, 1},     {14, 16, 22, 1},     {15, 17, 23, 1},  {16, 18, 24, 1},  {18, 20, 26, 1},  {20, 23, 30, 1.5},
                         {22, 25, 32, 1.5},   {25, 28, 35, 1.5},   {28, 32, 39, 2},  {30, 34, 42, 2},  {32, 36, 44, 2},  {35, 39, 47, 2},
                         {40, 44, 52, 2},     {45, 50, 0, 0},      {50, 55, 0, 0},   {55, 60, 0, 0},   {60, 65, 0, 0},   {65, 70, 0, 0},
                         {70, 75, 0, 0},      {75, 80, 0, 0},      {80, 85, 0, 0},   {90, 95, 0, 0},   {100, 105, 0, 0}};
/// In inches
const Bushings kSleeveInch{{0.125, 0.1875, 0.3125, 0.03125}, {0.125, 0.25, 0.375, 0.0625},  {0.1875, 0.3125, 0.4375, 0.0625},
                           {0.25, 0.375, 0.5625, 0.0625},    {0.25, 0.5, 0.6875, 0.125},    {0.3125, 0.4375, 0.625, 0.0625},
                           {0.375, 0.5, 0.6875, 0.0625},     {0.375, 0.625, 0.875, 0.125},  {0.4375, 0.5625, 0.75, 0.0625},
                           {0.5, 0.625, 0.875, 0.125},       {0.5, 0.75, 1, 0.125},         {0.5625, 0.6875, 0.9375, 0.125},
                           {0.625, 0.75, 1, 0.125},          {0.625, 0.875, 1.125, 0.125},  {0.75, 0.875, 1.125, 0.125},
                           {0.75, 1, 1.25, 0.125},           {0.875, 1.125, 1.375, 0.125},  {1, 1.25, 1.5, 0.1875},
                           {1.125, 1.375, 0, 0},             {1.25, 1.5, 1.75, 0.1875},     {1.375, 1.625, 0, 0},
                           {1.5, 1.75, 2, 0.1875},           {1.75, 2, 0, 0},               {2, 2.25, 0, 0}};

Made Bushing(const RowValues& v, double length) {
    const double chamfer = std::min(0.15 * (v[1] - v[0]) * 0.5, 0.5);
    const auto sleeve = bearings::Ring(0.5 * v[0], 0.5 * v[1], 0.0, length, chamfer);
    if (v[2] <= 0.0 || !sleeve) {
        return sleeve;
    }
    if (length <= v[3]) {
        return Made::Failure("The bushing is shorter than its flange is thick");
    }
    return parts::Without(parts::Fused(sleeve, parts::Rod(v[2], 0.0, v[3])), parts::Rod(v[0], -1.0, length + 1.0));
}

void AddBushings(Families& all) {
    const auto sizes = [](const Bushings& rows, bool flanged, bool inch) {
        std::vector<LibrarySize> out;
        for (const auto& [bore, outer, flange, thickness] : rows) {
            if (flanged && flange <= 0.0) {
                continue;
            }
            RowValues values{bore, outer, flanged ? flange : 0.0, flanged ? thickness : 0.0};
            std::string name = inch ? InchName(bore) + " x " + InchName(outer) : Short(bore) + " x " + Short(outer);
            const double least = std::max(0.5 * bore, flanged ? 2.0 * thickness : inch ? 0.125 : 3.0);
            out.push_back({std::move(name), inch ? InMm(values) : values, UsualLengths(least, std::max(2.0 * bore, inch ? 0.5 : 10.0), inch), {}});
        }
        return out;
    };
    const auto add = [&](const std::string& id, const std::string& name, const char* standard, const Bushings& rows, bool inch) {
        const std::string end = inch ? "-inch" : "";
        all.push_back(Bearing(id + end, name, standard, sizes(rows, false, inch), Bushing, inch));
        all.push_back(Bearing(id + "-flanged" + end, name + " with flange", standard, sizes(rows, true, inch), Bushing, inch));
    };
    add("bushing-sintered", "Bushing, sintered bronze", "ISO 2795", kSintered, false);
    add("bushing-plastic", "Bushing, plastic", "ISO 3547 sizes", kThinWall, false);
    add("bushing-wrapped", "Bushing, thin wall", "ISO 3547", kThinWall, false);
    add("bushing-sintered", "Bushing, sintered bronze", "US commercial", kSleeveInch, true);
    add("bushing-plastic", "Bushing, plastic", "US commercial", kSleeveInch, true);
}

} // namespace

Families OtherBearings() {
    Families all;
    AddNeedles(all);
    AddUnits(all);
    AddBushings(all);
    return all;
}

} // namespace spark3d::generators::tables
