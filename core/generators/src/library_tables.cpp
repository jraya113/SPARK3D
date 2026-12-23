// Dimensions of standard fasteners. The first number of a row is the diameter that names the size.
// In the metric tables, everything is in mm; in the inch tables, everything is in inches.
#include "library_tables.hpp"

#include "part_shapes.hpp"

#include "spark3d/generators/threads.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <functional>
#include <iterator>
#include <string>
#include <utility>

namespace spark3d::generators::tables {

namespace {

using parts::Drive;
using parts::HeadForm;
using parts::Made;
using parts::SetPoint;
using Values = std::vector<double>;
using Rows = std::vector<Values>;
using Maker = std::function<Made(const Values&, double)>;

constexpr double kInch = 25.4;

/// Which lengths a family comes in: from `least` times the diameter, or `floor` if that is more, to
/// `most` times the diameter and no more than `cap`. Without a length when `most` is 0.
struct Lengths {
    double least = 0.0;
    double most = 0.0;
    double cap = 300.0;
    double floor = 0.0;
};

std::string Plain(double value) {
    std::string text = std::to_string(value);
    text.erase(text.find_last_not_of('0') + 1);
    return text.back() == '.' ? text.substr(0, text.size() - 1) : text;
}

std::vector<double> LengthsOf(const Lengths& rule, double diameter, bool inch) {
    return rule.most <= 0.0 ? std::vector<double>()
                            : UsualLengths(std::max(rule.least * diameter, rule.floor),
                                           std::min(rule.most * diameter, rule.cap), inch);
}

double CoarsePitch(double diameter) {
    static constexpr std::array<std::pair<double, double>, 28> kPitches{
        {{1.6, 0.35}, {2, 0.4},   {2.5, 0.45}, {3, 0.5},  {4, 0.7},  {5, 0.8},  {6, 1},   {8, 1.25}, {10, 1.5}, {12, 1.75},
         {14, 2},     {16, 2},    {18, 2.5},   {20, 2.5}, {22, 2.5}, {24, 3},   {27, 3},  {30, 3.5}, {33, 3.5}, {36, 4},
         {39, 4},     {42, 4.5},  {45, 4.5},   {48, 5},   {52, 5},   {56, 5.5}, {60, 5.5}, {64, 6}}};
    for (const auto& [size, pitch] : kPitches) {
        if (std::abs(size - diameter) < 1.0e-6) {
            return pitch;
        }
    }
    return 0.0;
}

double FinePitch(double diameter) {
    return diameter < 9.0 ? 1.0 : diameter < 11.0 ? 1.25 : diameter < 23.0 ? 1.5 : diameter < 34.0 ? 2.0 : 3.0;
}

enum class Naming {
    Thread,     // "M8". The pitch is put in after the diameter.
    FineThread, // "M8x1"
    Diameter,   // "8"
};

LibraryFamily Metric(std::string id, std::string name, std::string standard, LibraryGroup group, Naming naming,
                     const Lengths& lengths, const Rows& rows, Maker make) {
    LibraryFamily out{std::move(id), std::move(name), std::move(standard), group, false, false, {}, std::move(make)};
    for (Values row : rows) {
        const double d = row.front();
        std::string label = Plain(d);
        if (naming != Naming::Diameter) {
            const double pitch = naming == Naming::Thread ? CoarsePitch(d) : FinePitch(d);
            row.insert(row.begin() + 1, pitch);
            label = "M" + label + (naming == Naming::Thread ? "" : "x" + Plain(pitch));
        }
        out.sizes.push_back({std::move(label), std::move(row), LengthsOf(lengths, d, false)});
    }
    return out;
}

/// The name of an inch size and its threads per inch. 0 where there is none.
struct InchThread {
    const char* name;
    double diameter;
    double coarse;
    double fine;
};
constexpr std::array kInchThreads{
    InchThread{"#0", 0.06, 0, 80},      InchThread{"#1", 0.073, 64, 72},   InchThread{"#2", 0.086, 56, 64},
    InchThread{"#3", 0.099, 48, 56},    InchThread{"#4", 0.112, 40, 48},   InchThread{"#5", 0.125, 40, 44},
    InchThread{"#6", 0.138, 32, 40},    InchThread{"#8", 0.164, 32, 36},   InchThread{"#10", 0.19, 24, 32},
    InchThread{"#12", 0.216, 24, 28},   InchThread{"1/4", 0.25, 20, 28},   InchThread{"5/16", 0.3125, 18, 24},
    InchThread{"3/8", 0.375, 16, 24},   InchThread{"7/16", 0.4375, 14, 20}, InchThread{"1/2", 0.5, 13, 20},
    InchThread{"9/16", 0.5625, 12, 18}, InchThread{"5/8", 0.625, 11, 18},  InchThread{"3/4", 0.75, 10, 16},
    InchThread{"7/8", 0.875, 9, 14},    InchThread{"1", 1.0, 8, 12},       InchThread{"1-1/8", 1.125, 7, 12},
    InchThread{"1-1/4", 1.25, 7, 12},   InchThread{"1-3/8", 1.375, 6, 12}, InchThread{"1-1/2", 1.5, 6, 12},
    InchThread{"1-3/4", 1.75, 5, 0},    InchThread{"2", 2.0, 4.5, 0},
};

const InchThread* FindInchThread(double diameter) {
    for (const auto& thread : kInchThreads) {
        if (std::abs(thread.diameter - diameter) < 1.0e-6) {
            return &thread;
        }
    }
    return nullptr;
}

std::string Fraction(double inches) {
    for (long under = 1; under <= 64; under *= 2) {
        const double over = inches * static_cast<double>(under);
        if (std::abs(over - std::round(over)) < 1.0e-6) {
            const long all = std::lround(over);
            const std::string rest = std::to_string(all % under) + "/" + std::to_string(under);
            return all < under ? rest : std::to_string(all / under) + (under == 1 ? "" : "-" + rest);
        }
    }
    return Plain(inches);
}

enum class InchNaming {
    Thread, // "1/4-20 UNC" and "1/4-28 UNF". The pitch is put in after the diameter.
    Coarse, // Only UNC
    Screw,  // "#8" or "1/4", for parts that go on a thread
    Diameter,
};

LibraryFamily Inch(std::string id, std::string name, std::string standard, LibraryGroup group, InchNaming naming,
                   const Lengths& lengths, const Rows& rows, Maker make) {
    LibraryFamily out{std::move(id), std::move(name), std::move(standard), group, true, false, {}, std::move(make)};
    const auto add = [&](std::string label, Values row) {
        const double d = row.front();
        std::transform(row.begin(), row.end(), row.begin(), [](double value) { return value * kInch; });
        out.sizes.push_back({std::move(label), std::move(row), LengthsOf(lengths, d, true)});
    };
    for (const auto& row : rows) {
        const auto* thread = FindInchThread(row.front());
        if (naming == InchNaming::Diameter || naming == InchNaming::Screw) {
            add(naming == InchNaming::Screw && thread ? thread->name : Fraction(row.front()), row);
            continue;
        }
        const auto threaded = [&](double perInch, const char* series) {
            Values full = row;
            full.insert(full.begin() + 1, 1.0 / perInch);
            add(std::string(thread->name) + "-" + Plain(perInch) + " " + series, std::move(full));
        };
        if (thread && thread->coarse > 0.0) {
            threaded(thread->coarse, "UNC");
        }
        if (thread && thread->fine > 0.0 && naming == InchNaming::Thread) {
            threaded(thread->fine, "UNF");
        }
    }
    return out;
}

LibraryFamily AnyLength(LibraryFamily family) {
    family.anyLength = true;
    return family;
}

/// Renames sizes that do not go by their diameter.
LibraryFamily Named(LibraryFamily family, const std::vector<std::string>& names) {
    for (std::size_t i = 0; i < names.size() && i < family.sizes.size(); ++i) {
        family.sizes[i].name = names[i];
    }
    return family;
}

// What each kind of part does with its row. A threaded row holds the diameter, the pitch and then
// the numbers of the table.
Made MakeHexScrew(const Values& v, double length) { // Across flats, height
    return parts::HexScrew(v[0], v[1], length, v[2], v[3]);
}
Made MakeFlangeScrew(const Values& v, double length) { // Across flats, height, flange, rim
    return parts::HexScrew(v[0], v[1], length, v[2], v[3], v[4], v[5]);
}
Made MakeSocketScrew(const Values& v, double length) { // Head, height, key
    return parts::RoundScrew(v[0], v[1], length, v[2], v[3], HeadForm::Cylinder, {Drive::Kind::Hex, v[4], 0.5 * v[3]});
}
Made MakeButtonScrew(const Values& v, double length) { // Head, height, key
    return parts::RoundScrew(v[0], v[1], length, v[2], v[3], HeadForm::Dome, {Drive::Kind::Hex, v[4], 0.6 * v[3]});
}
Maker SunkHex(double angle) { // Head, key
    return [angle](const Values& v, double length) {
        return parts::SunkScrew(v[0], v[1], length, v[2], angle, {Drive::Kind::Hex, v[3], 0.35 * v[0]});
    };
}
Maker SunkSlot(double angle) { // Head, slot, depth
    return [angle](const Values& v, double length) {
        return parts::SunkScrew(v[0], v[1], length, v[2], angle, {Drive::Kind::Slot, v[3], v[4]});
    };
}
Maker SunkCross(double angle) { // Head, cross
    return [angle](const Values& v, double length) {
        return parts::SunkScrew(v[0], v[1], length, v[2], angle, {Drive::Kind::Cross, v[3], 0.5 * v[3]});
    };
}
Maker Slotted(HeadForm form) { // Head, height, slot, depth
    return [form](const Values& v, double length) {
        return parts::RoundScrew(v[0], v[1], length, v[2], v[3], form, {Drive::Kind::Slot, v[4], v[5]});
    };
}
Made MakeCrossPan(const Values& v, double length) { // Head, height, cross
    return parts::RoundScrew(v[0], v[1], length, v[2], v[3], HeadForm::Pan, {Drive::Kind::Cross, v[4], 0.5 * v[4]});
}
Maker Set(SetPoint form) { // Key, point, length of a dog
    return [form](const Values& v, double length) {
        return parts::SetScrew(v[0], v[1], length, form, v[3], v.size() > 4 ? v[4] : 0.0,
                               {Drive::Kind::Hex, v[2], std::min(0.4 * length, 1.2 * v[2])});
    };
}
Made MakeShoulder(const Values& v, double length) { // Head, height, key, thread, pitch, its length
    return parts::ShoulderScrew(v[0], length, v[1], v[2], v[3], v[4], v[5], v[6]);
}
Made MakeCarriage(const Values& v, double length) { // Head, height, square, its height
    return parts::CarriageBolt(v[0], v[1], length, v[2], v[3], v[4], v[5]);
}
Made MakeRod(const Values& v, double length) {
    return parts::ThreadedRod(v[0], v[1], length);
}
Made MakeHexNut(const Values& v, double) { // Across flats, height
    return parts::PlainNut(6, v[0], v[2], v[3]);
}
Made MakeSquareNut(const Values& v, double) {
    return parts::PlainNut(4, v[0], v[2], v[3]);
}
Made MakeLockNut(const Values& v, double) {
    return parts::LockNut(v[0], v[2], v[3]);
}
Made MakeCastleNut(const Values& v, double) { // Across flats, height, floor of the slots, slot
    return parts::CastleNut(v[0], v[2], v[3], v[4], v[5]);
}
Made MakeDomeNut(const Values& v, double) { // Across flats, height, that of the hexagon, dome, depth
    return parts::DomeNut(v[0], v[2], v[3], v[4], v[5], v[6]);
}
Made MakeWasher(const Values& v, double) { // Hole, outer diameter, thickness
    return parts::FlatWasher(v[1], v[2], v[3]);
}
Made MakeSpringWasher(const Values& v, double) { // Hole, width, thickness
    return parts::SpringWasher(v[1], v[2], v[3]);
}
Maker Taper(double slope) { // Hole, width, depth, height
    return [slope](const Values& v, double) { return parts::TaperWasher(v[1], v[2], v[3], v[4], slope); };
}
Made MakeDowel(const Values& v, double length) { // Chamfer
    return parts::DowelPin(v[0], length, v[1]);
}
Made MakeSlottedPin(const Values& v, double length) { // Wall
    return parts::SlottedPin(v[0], v[1], length);
}
Made MakeCoiledPin(const Values& v, double length) { // Sheet
    return parts::CoiledPin(v[0], v[1], length);
}
/// Head, height, hole, from the end to the middle of the hole, chamfer
Maker Clevis(bool head, bool hole) {
    return [head, hole](const Values& v, double length) {
        return parts::ClevisPin(v[0], length, head ? v[1] : 0.0, v[2], hole ? v[3] : 0.0, v[4], v[5]);
    };
}
Made MakeCotter(const Values& v, double length) { // Both legs, eye across, eye along, extra leg
    return parts::CotterPin(v[1], length, v[2], v[3], v[4]);
}
Made MakeRoundRivet(const Values& v, double length) { // Head, height
    return parts::RoundRivet(v[0], length, v[1], v[2]);
}
Made MakeSunkRivet(const Values& v, double length) { // Head
    return parts::SunkRivet(v[0], length, v[1]);
}
Made MakeBlindRivet(const Values& v, double length) { // Head, height, mandrel
    return parts::BlindRivet(v[0], length, v[1], v[2], v[3]);
}
/// Thickness, free diameter on the side of the groove, lug, width, hole
Made MakeShaftRing(const Values& v, double) {
    return parts::ShaftRing(v[2], v[1], v[3], v[4], v[5]);
}
Made MakeBoreRing(const Values& v, double) {
    return parts::BoreRing(v[2], v[1], v[3], v[4], v[5]);
}
Made MakeEClip(const Values& v, double) { // Outer diameter, thickness, opening
    return parts::EClip(v[0], v[1], v[2], v[3]);
}

constexpr auto kBolts = LibraryGroup::Bolts;
constexpr auto kSet = LibraryGroup::SetScrews;
constexpr auto kNuts = LibraryGroup::Nuts;
constexpr auto kWashers = LibraryGroup::Washers;
constexpr auto kPins = LibraryGroup::Pins;
constexpr auto kRivets = LibraryGroup::Rivets;
constexpr auto kRings = LibraryGroup::Rings;

} // namespace

std::vector<double> UsualLengths(double least, double most, bool inch) {
    std::vector<double> out;
    const auto add = [&](double from, double to, double step) {
        for (double length = from; length < to + 1.0e-6; length += step) {
            if (length > least - 1.0e-6 && length < most + 1.0e-6) {
                out.push_back(length);
            }
        }
    };
    if (inch) {
        add(0.0625, 0.4375, 0.0625);
        add(0.5, 1.375, 0.125);
        add(1.5, 3.75, 0.25);
        add(4.0, 7.5, 0.5);
        add(8.0, 36.0, 1.0);
        return out;
    }
    add(1, 6, 1);
    add(8, 12, 2);
    add(14, 20, 2);
    add(25, 70, 5);
    add(80, 160, 10);
    add(180, 500, 20);
    return out;
}

Families MetricFasteners() {
    const Rows hex{{1.6, 3.2, 1.1}, {2, 4, 1.4},    {2.5, 5, 1.7},  {3, 5.5, 2},    {4, 7, 2.8},   {5, 8, 3.5},
                   {6, 10, 4},      {8, 13, 5.3},   {10, 16, 6.4},  {12, 18, 7.5},  {14, 21, 8.8}, {16, 24, 10},
                   {18, 27, 11.5},  {20, 30, 12.5}, {22, 34, 14},   {24, 36, 15},   {27, 41, 17},  {30, 46, 18.7},
                   {33, 50, 21},    {36, 55, 22.5}, {39, 60, 25},   {42, 65, 26},   {45, 70, 28},  {48, 75, 30},
                   {52, 80, 33},    {56, 85, 35},   {60, 90, 38},   {64, 95, 40}};
    const Rows hexFine{{8, 13, 5.3},   {10, 16, 6.4},  {12, 18, 7.5}, {14, 21, 8.8}, {16, 24, 10},  {18, 27, 11.5},
                       {20, 30, 12.5}, {22, 34, 14},   {24, 36, 15},  {27, 41, 17},  {30, 46, 18.7}, {33, 50, 21},
                       {36, 55, 22.5}};
    const Rows slotSunk{{1.6, 3, 0.4, 0.5},  {2, 3.8, 0.5, 0.6},  {2.5, 4.7, 0.6, 0.75}, {3, 5.5, 0.8, 0.85},
                        {4, 8.4, 1.2, 1.3},  {5, 9.3, 1.2, 1.4},  {6, 11.3, 1.6, 1.6},   {8, 15.8, 2, 2.3},
                        {10, 18.3, 2.5, 2.6}};
    const Rows clevis{{3, 5, 1, 0.8, 1.6, 0.5},   {4, 6, 1, 1, 2.2, 0.5},    {5, 8, 1.6, 1.2, 2.9, 1},
                      {6, 10, 2, 1.6, 3.2, 1},    {8, 14, 3, 2, 3.5, 1},     {10, 18, 4, 3.2, 4.5, 1},
                      {12, 20, 4, 3.2, 5.5, 1.6}, {14, 22, 4, 4, 6, 1.6},    {16, 25, 4.5, 4, 6, 1.6},
                      {18, 28, 5, 5, 7, 1.6},     {20, 30, 5, 5, 8, 2},      {22, 33, 5.5, 5, 8, 2},
                      {24, 36, 6, 6.3, 9, 2},     {27, 40, 6, 6.3, 9, 2},    {30, 44, 8, 8, 10, 2},
                      {33, 47, 8, 8, 10, 2},      {36, 50, 8, 8, 10, 2},     {40, 55, 8, 8, 10, 2},
                      {45, 60, 9, 10, 12, 2},     {50, 66, 9, 10, 12, 2}};
    const auto thread = Naming::Thread;
    const auto plain = Naming::Diameter;

    Families all;
    const auto add = [&all](LibraryFamily family) { all.push_back(std::move(family)); };
    add(Metric("iso-4014", "Hex head bolt", "ISO 4014", kBolts, thread, {2.5, 12, 500}, hex, MakeHexScrew));
    add(Metric("iso-4017", "Hex head screw", "ISO 4017", kBolts, thread, {1.2, 10, 200}, hex, MakeHexScrew));
    add(Metric("iso-8765", "Hex head bolt, fine thread", "ISO 8765", kBolts, Naming::FineThread, {2.5, 12, 500}, hexFine,
               MakeHexScrew));
    add(Metric("iso-8676", "Hex head screw, fine thread", "ISO 8676", kBolts, Naming::FineThread, {1.2, 10, 200}, hexFine,
               MakeHexScrew));
    add(Metric("iso-4162", "Hex flange bolt", "ISO 4162", kBolts, thread, {2, 10, 200},
               {{5, 7, 5.6, 11.4, 1}, {6, 8, 6.8, 13.6, 1.1}, {8, 10, 8.5, 17, 1.2}, {10, 13, 9.7, 20.8, 1.5},
                {12, 15, 11.9, 24.7, 1.8}, {14, 18, 12.9, 28.6, 2.1}, {16, 21, 15.1, 32.8, 2.4}},
               MakeFlangeScrew));
    add(Metric("en-14399-4", "Structural bolt, preloaded", "EN 14399-4", kBolts, thread, {2.5, 10, 260},
               {{12, 22, 8}, {16, 27, 10}, {20, 32, 13}, {22, 36, 14}, {24, 41, 15}, {27, 46, 17}, {30, 50, 19}, {36, 60, 23}},
               MakeHexScrew));
    add(Metric("iso-4762", "Socket head cap screw", "ISO 4762", kBolts, thread, {1.2, 10, 300},
               {{1.6, 3, 1.6, 1.5}, {2, 3.8, 2, 1.5}, {2.5, 4.5, 2.5, 2}, {3, 5.5, 3, 2.5}, {4, 7, 4, 3},
                {5, 8.5, 5, 4}, {6, 10, 6, 5}, {8, 13, 8, 6}, {10, 16, 10, 8}, {12, 18, 12, 10}, {14, 21, 14, 12},
                {16, 24, 16, 14}, {20, 30, 20, 17}, {24, 36, 24, 19}, {30, 45, 30, 22}, {36, 54, 36, 27},
                {42, 63, 42, 32}, {48, 72, 48, 36}, {56, 84, 56, 41}, {64, 96, 64, 46}},
               MakeSocketScrew));
    add(Metric("din-7984", "Socket head cap screw, low head", "DIN 7984", kBolts, thread, {1.2, 6, 100},
               {{3, 5.5, 2, 2}, {4, 7, 2.8, 2.5}, {5, 8.5, 3.5, 3}, {6, 10, 4, 4}, {8, 13, 5, 5}, {10, 16, 6, 7},
                {12, 18, 7, 8}, {14, 21, 8, 10}, {16, 24, 9, 12}, {20, 30, 11, 14}, {24, 36, 13, 17}},
               MakeSocketScrew));
    add(Metric("iso-7380-1", "Button head screw", "ISO 7380-1", kBolts, thread, {1.2, 8, 90},
               {{3, 5.7, 1.65, 2}, {4, 7.6, 2.2, 2.5}, {5, 9.5, 2.75, 3}, {6, 10.5, 3.3, 4}, {8, 14, 4.4, 5},
                {10, 17.5, 5.5, 6}, {12, 21, 6.6, 8}, {16, 28, 8.8, 10}},
               MakeButtonScrew));
    add(Metric("iso-10642", "Countersunk socket screw", "ISO 10642", kBolts, thread, {1.6, 10, 100},
               {{3, 6.72, 2}, {4, 8.96, 2.5}, {5, 11.2, 3}, {6, 13.44, 4}, {8, 17.92, 5}, {10, 22.4, 6}, {12, 26.88, 8},
                {14, 30.8, 10}, {16, 33.6, 10}, {20, 40.32, 12}},
               SunkHex(90.0)));
    add(Metric("iso-7379", "Shoulder screw", "ISO 7379", kBolts, plain, {1.2, 10, 120},
               {{6.5, 10, 4.5, 3, 5, 0.8, 9.75}, {8, 13, 5.5, 4, 6, 1, 11.25}, {10, 16, 7, 5, 8, 1.25, 13.25},
                {13, 18, 9, 6, 10, 1.5, 16.4}, {16, 24, 11, 8, 12, 1.75, 18.4}, {20, 30, 14, 10, 16, 2, 22.4},
                {25, 36, 16, 12, 20, 2.5, 27.4}},
               MakeShoulder));
    add(Metric("iso-1207", "Slotted cheese head screw", "ISO 1207", kBolts, thread, {1.5, 10, 80},
               {{1.6, 3, 1.1, 0.4, 0.45}, {2, 3.8, 1.4, 0.5, 0.6}, {2.5, 4.5, 1.8, 0.6, 0.7}, {3, 5.5, 2, 0.8, 0.85},
                {4, 7, 2.6, 1.2, 1.1}, {5, 8.5, 3.3, 1.2, 1.3}, {6, 10, 3.9, 1.6, 1.6}, {8, 13, 5, 2, 2},
                {10, 16, 6, 2.5, 2.4}},
               Slotted(HeadForm::Cylinder)));
    add(Metric("iso-2009", "Slotted countersunk screw", "ISO 2009", kBolts, thread, {1.6, 10, 80}, slotSunk, SunkSlot(90.0)));
    add(Metric("iso-7045", "Cross recessed pan head screw", "ISO 7045", kBolts, thread, {1.5, 10, 60},
               {{1.6, 3.2, 1.3, 1.7}, {2, 4, 1.6, 1.9}, {2.5, 5, 2.1, 2.7}, {3, 5.6, 2.4, 3}, {4, 8, 3.1, 4.4},
                {5, 9.5, 3.7, 4.9}, {6, 12, 4.6, 6.9}, {8, 16, 6, 9}, {10, 20, 7.5, 10.1}},
               MakeCrossPan));
    add(Metric("iso-7046-1", "Cross recessed countersunk screw", "ISO 7046-1", kBolts, thread, {1.6, 10, 60},
               {{1.6, 3, 1.6}, {2, 3.8, 1.9}, {2.5, 4.7, 2.9}, {3, 5.5, 3.2}, {4, 8.4, 4.6}, {5, 9.3, 5.2},
                {6, 11.3, 6.8}, {8, 15.8, 8.9}, {10, 18.3, 10}},
               SunkCross(90.0)));
    add(Metric("din-603", "Carriage bolt", "DIN 603", kBolts, thread, {2.5, 15, 200},
               {{5, 13.55, 3.3, 5.48, 4.1}, {6, 16.55, 3.88, 6.48, 4.6}, {8, 20.65, 4.88, 8.58, 5.6},
                {10, 24.65, 5.38, 10.58, 6.6}, {12, 30.65, 6.95, 12.7, 8.75}, {16, 38.8, 8.95, 16.7, 12.9},
                {20, 46.8, 11.05, 20.84, 15.9}},
               MakeCarriage));
    add(Metric("din-571", "Hex lag screw", "DIN 571", kBolts, plain, {3, 20, 300},
               {{5, 8, 3.5}, {6, 10, 4}, {8, 13, 5.5}, {10, 17, 7}, {12, 19, 8}, {16, 24, 10}, {20, 30, 13}},
               [](const Values& v, double length) { return parts::LagScrew(v[0], length, v[1], v[2]); }));
    // Collar, ring outside and inside, height of the collar, height of all, length of the thread
    add(Metric("din-580", "Lifting eye bolt", "DIN 580", kBolts, thread, {},
               {{8, 20, 36, 20, 6, 36, 13}, {10, 25, 45, 25, 8, 45, 17}, {12, 30, 54, 30, 10, 53, 20.5},
                {16, 35, 63, 35, 12, 62, 27}, {20, 40, 72, 40, 14, 71, 30}, {24, 50, 90, 50, 18, 90, 36},
                {30, 65, 108, 60, 22, 109, 45}, {36, 75, 126, 70, 26, 128, 54}},
               [](const Values& v, double) { return parts::EyeBolt(v[0], v[1], v[7], v[2], v[3], v[4], v[5], v[6]); }));

    add(Metric("iso-4026", "Set screw, flat point", "ISO 4026", kSet, thread, {1, 6, 60},
               {{1.6, 0.7, 0.8}, {2, 0.9, 1}, {2.5, 1.3, 1.5}, {3, 1.5, 2}, {4, 2, 2.5}, {5, 2.5, 3.5}, {6, 3, 4},
                {8, 4, 5.5}, {10, 5, 7}, {12, 6, 8.5}, {16, 8, 12}, {20, 10, 15}, {24, 12, 18}},
               Set(SetPoint::Flat)));
    add(Metric("iso-4027", "Set screw, cone point", "ISO 4027", kSet, thread, {1.25, 6, 60},
               {{1.6, 0.7, 0}, {2, 0.9, 0}, {2.5, 1.3, 0}, {3, 1.5, 0}, {4, 2, 0}, {5, 2.5, 0}, {6, 3, 1.5}, {8, 4, 2},
                {10, 5, 2.5}, {12, 6, 3}, {16, 8, 4}, {20, 10, 5}, {24, 12, 6}},
               Set(SetPoint::Cone)));
    add(Metric("iso-4028", "Set screw, dog point", "ISO 4028", kSet, thread, {1.25, 6, 60},
               {{1.6, 0.7, 0.8, 0.8}, {2, 0.9, 1, 1}, {2.5, 1.3, 1.5, 1.25}, {3, 1.5, 2, 1.5}, {4, 2, 2.5, 2},
                {5, 2.5, 3.5, 2.5}, {6, 3, 4, 3}, {8, 4, 5.5, 4}, {10, 5, 7, 5}, {12, 6, 8.5, 6}, {16, 8, 12, 8},
                {20, 10, 15, 10}, {24, 12, 18, 12}},
               Set(SetPoint::Dog)));
    add(Metric("iso-4029", "Set screw, cup point", "ISO 4029", kSet, thread, {1, 6, 60},
               {{1.6, 0.7, 0.8}, {2, 0.9, 1}, {2.5, 1.3, 1.2}, {3, 1.5, 1.4}, {4, 2, 2}, {5, 2.5, 2.5}, {6, 3, 3},
                {8, 4, 5}, {10, 5, 6}, {12, 6, 8}, {16, 8, 10}, {20, 10, 14}, {24, 12, 16}},
               Set(SetPoint::Cup)));
    add(AnyLength(Metric("din-976", "Threaded rod", "DIN 976-1", kSet, thread, {2, 1000, 1000, 10},
                         {{3}, {4}, {5}, {6}, {8}, {10}, {12}, {14}, {16}, {18}, {20}, {22}, {24}, {27}, {30}, {33}, {36},
                          {39}, {42}, {48}},
                         MakeRod)));

    const Rows nuts{{1.6, 3.2, 1.3}, {2, 4, 1.6},    {2.5, 5, 2},    {3, 5.5, 2.4},  {4, 7, 3.2},    {5, 8, 4.7},
                    {6, 10, 5.2},    {8, 13, 6.8},   {10, 16, 8.4},  {12, 18, 10.8}, {14, 21, 12.8}, {16, 24, 14.8},
                    {18, 27, 15.8},  {20, 30, 18},   {22, 34, 19.4}, {24, 36, 21.5}, {27, 41, 23.8}, {30, 46, 25.6},
                    {33, 50, 28.7},  {36, 55, 31},   {39, 60, 33.4}, {42, 65, 34},   {45, 70, 36},   {48, 75, 38},
                    {52, 80, 42},    {56, 85, 45},   {60, 90, 48},   {64, 95, 51}};
    Rows nutsFine;
    std::copy_if(nuts.begin(), nuts.end(), std::back_inserter(nutsFine),
                 [](const Values& row) { return row[0] >= 8.0 && row[0] <= 36.0; });
    add(Metric("iso-4032", "Hex nut", "ISO 4032", kNuts, thread, {}, nuts, MakeHexNut));
    add(Metric("iso-8673", "Hex nut, fine thread", "ISO 8673", kNuts, Naming::FineThread, {}, nutsFine, MakeHexNut));
    add(Metric("iso-4035", "Thin hex nut", "ISO 4035", kNuts, thread, {},
               {{1.6, 3.2, 1}, {2, 4, 1.2}, {2.5, 5, 1.6}, {3, 5.5, 1.8}, {4, 7, 2.2}, {5, 8, 2.7}, {6, 10, 3.2},
                {8, 13, 4}, {10, 16, 5}, {12, 18, 6}, {14, 21, 7}, {16, 24, 8}, {18, 27, 9}, {20, 30, 10}, {22, 34, 11},
                {24, 36, 12}, {27, 41, 13.5}, {30, 46, 15}, {33, 50, 16.5}, {36, 55, 18}, {39, 60, 19.5}, {42, 65, 21},
                {45, 70, 22.5}, {48, 75, 24}, {52, 80, 26}, {56, 85, 28}, {60, 90, 30}, {64, 95, 32}},
               MakeHexNut));
    add(Metric("iso-7040", "Lock nut with insert", "ISO 7040", kNuts, thread, {},
               {{3, 5.5, 4.5}, {4, 7, 6}, {5, 8, 6.8}, {6, 10, 8}, {8, 13, 9.5}, {10, 16, 11.9}, {12, 18, 14.9},
                {14, 21, 17}, {16, 24, 19.1}, {20, 30, 22.8}, {24, 36, 27.1}, {30, 46, 32.6}, {36, 55, 38.9}},
               MakeLockNut));
    add(Metric("en-14399-4-nut", "Structural nut, preloaded", "EN 14399-4", kNuts, thread, {},
               {{12, 22, 10}, {16, 27, 13}, {20, 32, 16}, {22, 36, 18}, {24, 41, 20}, {27, 46, 22}, {30, 50, 24}, {36, 60, 29}},
               MakeHexNut));
    add(Metric("iso-4161", "Hex flange nut", "ISO 4161", kNuts, thread, {},
               {{5, 8, 5, 11.8, 1}, {6, 10, 6, 14.2, 1.1}, {8, 13, 8, 17.9, 1.2}, {10, 15, 10, 21.8, 1.5},
                {12, 18, 12, 26, 1.8}, {14, 21, 14, 29.9, 2.1}, {16, 24, 16, 34.5, 2.4}, {20, 30, 20, 42.8, 3}},
               [](const Values& v, double) { return parts::FlangeNut(v[0], v[2], v[3], v[4], v[5]); }));
    add(Metric("din-935", "Castle nut", "DIN 935-1", kNuts, thread, {},
               {{4, 7, 5, 3.2, 1.2}, {5, 8, 6, 4, 1.4}, {6, 10, 7.5, 5, 2}, {8, 13, 9.5, 6.5, 2.5}, {10, 16, 12, 8, 2.8},
                {12, 18, 15, 10, 3.5}, {14, 21, 16, 11, 3.5}, {16, 24, 19, 13, 4.5}, {20, 30, 22, 16, 4.5},
                {24, 36, 27, 19, 5.5}, {30, 46, 33, 24, 7}, {36, 55, 38, 29, 7}},
               MakeCastleNut));
    add(Metric("din-1587", "Domed cap nut", "DIN 1587", kNuts, thread, {},
               {{4, 7, 8, 3.2, 6.5, 5.5}, {5, 8, 10, 4, 7.5, 7.5}, {6, 10, 12, 5, 9.5, 8}, {8, 13, 15, 6.5, 12.5, 11},
                {10, 17, 18, 8, 16, 13}, {12, 19, 22, 10, 18, 16}, {14, 22, 25, 11, 21, 18}, {16, 24, 28, 13, 23, 21},
                {18, 27, 32, 15, 26, 25}, {20, 30, 34, 16, 28, 26}, {24, 36, 42, 19, 34, 31}},
               MakeDomeNut));
    // Foot, top of the boss, span, height, height of the boss, thickness of the wings
    add(Metric("din-315", "Wing nut", "DIN 315", kNuts, thread, {},
               {{4, 8, 7, 20, 10.5, 4.6, 1.9}, {5, 11, 9, 26, 13, 6.5, 2.3}, {6, 13, 11, 33, 17, 8, 2.5},
                {8, 16, 12.5, 39, 20, 10, 3.2}, {10, 20, 16.5, 51, 25, 12, 4.4}, {12, 23, 19.5, 65, 33.5, 14, 4.9},
                {16, 29, 23, 73, 37.5, 17, 6.4}, {20, 35, 29, 90, 46.5, 21, 6.9}, {24, 44, 37.5, 110, 56.5, 25, 9.4}},
               [](const Values& v, double) { return parts::WingNut(v[0], v[2], v[3], v[4], v[5], v[6], v[7]); }));
    add(Metric("din-557", "Square nut", "DIN 557", kNuts, thread, {},
               {{5, 8, 4}, {6, 10, 5}, {8, 13, 6.5}, {10, 17, 8}, {12, 19, 10}, {16, 24, 13}}, MakeSquareNut));
    add(Metric("din-6334", "Coupling nut", "DIN 6334", kNuts, thread, {},
               {{6, 10, 18}, {8, 13, 24}, {10, 17, 30}, {12, 19, 36}, {16, 24, 48}, {20, 30, 60}, {24, 36, 72},
                {30, 46, 90}, {36, 55, 108}},
               MakeHexNut));

    const auto washer = [&](const char* id, const char* name, const char* standard, const Rows& rows, Maker make) {
        auto family = Metric(id, name, standard, kWashers, plain, {}, rows, std::move(make));
        for (auto& size : family.sizes) {
            size.name.insert(size.name.begin(), 'M');
        }
        add(std::move(family));
    };
    washer("iso-7089", "Plain washer", "ISO 7089",
           {{1.6, 1.7, 4, 0.3}, {2, 2.2, 5, 0.3}, {2.5, 2.7, 6, 0.5}, {3, 3.2, 7, 0.5}, {4, 4.3, 9, 0.8}, {5, 5.3, 10, 1},
            {6, 6.4, 12, 1.6}, {8, 8.4, 16, 1.6}, {10, 10.5, 20, 2}, {12, 13, 24, 2.5}, {14, 15, 28, 2.5}, {16, 17, 30, 3},
            {18, 19, 34, 3}, {20, 21, 37, 3}, {22, 23, 39, 3}, {24, 25, 44, 4}, {27, 28, 50, 4}, {30, 31, 56, 4},
            {33, 34, 60, 5}, {36, 37, 66, 5}, {39, 42, 72, 6}, {42, 45, 78, 8}, {45, 48, 85, 8}, {48, 52, 92, 8},
            {52, 56, 98, 8}, {56, 62, 105, 10}, {60, 66, 110, 10}, {64, 70, 115, 10}},
           MakeWasher);
    washer("iso-7092", "Plain washer, small", "ISO 7092",
           {{1.6, 1.7, 3.5, 0.3}, {2, 2.2, 4.5, 0.3}, {2.5, 2.7, 5, 0.5}, {3, 3.2, 6, 0.5}, {4, 4.3, 8, 0.5}, {5, 5.3, 9, 1},
            {6, 6.4, 11, 1.6}, {8, 8.4, 15, 1.6}, {10, 10.5, 18, 1.6}, {12, 13, 20, 2}, {14, 15, 24, 2.5},
            {16, 17, 28, 2.5}, {20, 21, 34, 3}, {24, 25, 39, 4}, {30, 31, 50, 4}, {36, 37, 60, 5}},
           MakeWasher);
    washer("iso-7093", "Plain washer, large", "ISO 7093",
           {{3, 3.2, 9, 0.8}, {4, 4.3, 12, 1}, {5, 5.3, 15, 1}, {6, 6.4, 18, 1.6}, {8, 8.4, 24, 2}, {10, 10.5, 30, 2.5},
            {12, 13, 37, 3}, {14, 15, 44, 3}, {16, 17, 50, 3}, {20, 21, 60, 4}, {24, 25, 72, 5}, {30, 33, 92, 6},
            {36, 39, 110, 8}},
           MakeWasher);
    washer("din-127", "Spring lock washer", "DIN 127 B",
           {{2, 2.1, 0.9, 0.5}, {2.5, 2.6, 1, 0.6}, {3, 3.1, 1.3, 0.8}, {4, 4.1, 1.5, 0.9}, {5, 5.1, 1.8, 1.2},
            {6, 6.1, 2.5, 1.6}, {8, 8.1, 3, 2}, {10, 10.2, 3.5, 2.2}, {12, 12.2, 4, 2.5}, {14, 14.2, 4.5, 3},
            {16, 16.2, 5, 3.5}, {18, 18.2, 5, 3.5}, {20, 20.2, 6, 4}, {22, 22.5, 6, 4}, {24, 24.5, 7, 5}, {27, 27.5, 7, 5},
            {30, 30.5, 8, 6}, {36, 36.5, 10, 6}},
           MakeSpringWasher);
    washer("din-434", "Taper washer for channels", "DIN 434",
           {{8, 9, 22, 22, 3.8}, {10, 11, 22, 22, 3.8}, {12, 13.5, 26, 30, 4.9}, {16, 17.5, 32, 36, 5.9},
            {20, 22, 40, 44, 7}, {22, 24, 44, 50, 8}, {24, 26, 56, 56, 8.5}},
           Taper(0.08));
    washer("din-435", "Taper washer for I beams", "DIN 435",
           {{8, 9, 22, 22, 4.6}, {10, 11, 22, 22, 4.6}, {12, 13.5, 26, 30, 6.2}, {16, 17.5, 32, 36, 7.5},
            {20, 22, 40, 44, 9.2}, {22, 24, 44, 50, 10}, {24, 26, 56, 56, 10.8}},
           Taper(0.14));

    add(Metric("iso-2338", "Parallel pin", "ISO 2338", kPins, plain, {2, 12, 200},
               {{1, 0.2}, {1.2, 0.25}, {1.5, 0.3}, {2, 0.35}, {2.5, 0.4}, {3, 0.5}, {4, 0.63}, {5, 0.8}, {6, 1.2}, {8, 1.6},
                {10, 2}, {12, 2.5}, {16, 3}, {20, 3.5}, {25, 4}, {30, 5}, {40, 6.3}, {50, 8}},
               MakeDowel));
    add(Metric("iso-8734", "Dowel pin, hardened", "ISO 8734", kPins, plain, {2, 10, 100},
               {{1, 0.2}, {1.5, 0.3}, {2, 0.35}, {2.5, 0.4}, {3, 0.5}, {4, 0.63}, {5, 0.8}, {6, 1.2}, {8, 1.6}, {10, 2},
                {12, 2.5}, {16, 3}, {20, 3.5}},
               MakeDowel));
    add(Metric("iso-2339", "Taper pin 1:50", "ISO 2339", kPins, plain, {3, 15, 200},
               {{1}, {1.2}, {1.5}, {2}, {2.5}, {3}, {4}, {5}, {6}, {8}, {10}, {12}, {16}, {20}, {25}, {30}, {40}, {50}},
               [](const Values& v, double length) { return parts::TaperPin(v[0] + length / 50.0, v[0], length); }));
    add(Metric("iso-8752", "Slotted spring pin", "ISO 8752", kPins, plain, {2, 12, 200},
               {{1, 0.2}, {1.5, 0.3}, {2, 0.4}, {2.5, 0.5}, {3, 0.6}, {3.5, 0.75}, {4, 0.8}, {4.5, 1}, {5, 1}, {6, 1.2},
                {8, 1.5}, {10, 2}, {12, 2.5}, {13, 2.5}, {14, 3}, {16, 3}, {18, 3.5}, {20, 4}},
               MakeSlottedPin));
    add(Metric("iso-8750", "Coiled spring pin", "ISO 8750", kPins, plain, {2, 12, 200},
               {{1.5, 0.13}, {2, 0.17}, {2.5, 0.21}, {3, 0.25}, {3.5, 0.29}, {4, 0.33}, {5, 0.42}, {6, 0.5}, {8, 0.67},
                {10, 0.84}, {12, 1}, {14, 1.2}, {16, 1.3}, {20, 1.7}},
               MakeCoiledPin));
    add(Metric("iso-2341-b", "Clevis pin with head and hole", "ISO 2341 B", kPins, plain, {2, 10, 200}, clevis,
               Clevis(true, true)));
    add(Metric("iso-2341-a", "Clevis pin with head", "ISO 2341 A", kPins, plain, {2, 10, 200}, clevis, Clevis(true, false)));
    add(Metric("iso-2340-b", "Clevis pin with two holes", "ISO 2340 B", kPins, plain, {3, 10, 200, 8}, clevis,
               Clevis(false, true)));
    add(Metric("iso-2340-a", "Clevis pin without head", "ISO 2340 A", kPins, plain, {2, 10, 200}, clevis,
               Clevis(false, false)));
    add(Metric("iso-1234", "Cotter pin", "ISO 1234", kPins, plain, {4, 30, 200, 4},
               {{0.8, 0.7, 1.4, 2.4, 1.6}, {1, 0.9, 1.8, 3, 1.6}, {1.2, 1, 2, 3, 2.5}, {1.6, 1.4, 2.8, 3.2, 2.5},
                {2, 1.8, 3.6, 4, 2.5}, {2.5, 2.3, 4.6, 5, 2.5}, {3.2, 2.9, 5.8, 6.4, 3.2}, {4, 3.7, 7.4, 8, 4},
                {5, 4.6, 9.2, 10, 4}, {6.3, 5.9, 11.8, 12.6, 4}, {8, 7.5, 15, 16, 4}, {10, 9.5, 19, 20, 6.3},
                {13, 12.4, 24.8, 26, 6.3}},
               MakeCotter));

    add(Metric("din-660", "Round head rivet", "DIN 660", kRivets, plain, {1.5, 6, 60},
               {{2, 3.5, 1.2}, {2.5, 4.4, 1.5}, {3, 5.2, 1.8}, {4, 7, 2.4}, {5, 8.8, 3}, {6, 10.5, 3.6}, {8, 14, 4.8}},
               MakeRoundRivet));
    add(Metric("din-661", "Countersunk rivet", "DIN 661", kRivets, plain, {1.5, 6, 60},
               {{2, 3.5}, {2.5, 4.4}, {3, 5.2}, {4, 7}, {5, 8.8}, {6, 10.5}, {8, 14}}, MakeSunkRivet));
    add(Metric("iso-15977", "Blind rivet", "ISO 15977", kRivets, plain, {1.5, 7, 30, 4},
               {{2.4, 5, 1, 1.55}, {3, 6.3, 1.3, 2}, {3.2, 6.7, 1.3, 2}, {4, 8.4, 1.7, 2.45}, {4.8, 10.1, 2, 2.95},
                {5, 10.5, 2.1, 2.95}, {6, 12.6, 2.5, 3.4}, {6.4, 13.4, 2.7, 3.9}},
               MakeBlindRivet));

    add(Metric("din-471", "Retaining ring for shafts", "DIN 471", kRings, plain, {},
               {{3, 0.4, 2.7, 1.9, 0.8, 1},     {4, 0.4, 3.7, 2.2, 0.9, 1},     {5, 0.6, 4.7, 2.5, 1.1, 1},
                {6, 0.7, 5.6, 2.7, 1.3, 1.2},   {7, 0.8, 6.5, 3.1, 1.4, 1.2},   {8, 0.8, 7.4, 3.2, 1.5, 1.2},
                {9, 1, 8.4, 3.3, 1.7, 1.2},     {10, 1, 9.3, 3.3, 1.8, 1.5},    {12, 1, 11, 3.3, 1.8, 1.7},
                {14, 1, 12.9, 3.5, 2.1, 1.7},   {15, 1, 13.8, 3.6, 2.2, 1.7},   {16, 1, 14.7, 3.7, 2.2, 1.7},
                {17, 1, 15.7, 3.8, 2.3, 1.7},   {18, 1.2, 16.5, 3.9, 2.4, 2},   {20, 1.2, 18.5, 4, 2.6, 2},
                {22, 1.2, 20.5, 4.2, 2.8, 2},   {24, 1.2, 22.2, 4.4, 3, 2},     {25, 1.2, 23.2, 4.4, 3, 2},
                {28, 1.5, 25.9, 4.7, 3.2, 2},   {30, 1.5, 27.9, 5, 3.5, 2},     {32, 1.5, 29.6, 5.2, 3.6, 2.5},
                {35, 1.5, 32.2, 5.6, 3.9, 2.5}, {40, 1.75, 36.5, 6, 4.4, 2.5},  {45, 1.75, 41.5, 6.7, 4.7, 2.5},
                {50, 2, 45.8, 6.9, 5.1, 2.5},   {55, 2, 50.8, 7.2, 5.4, 2.5},   {60, 2, 55.8, 7.4, 5.8, 2.5},
                {65, 2.5, 60.8, 7.8, 6.3, 3},   {70, 2.5, 65.5, 8.1, 6.6, 3},   {75, 2.5, 70.5, 8.4, 7, 3},
                {80, 2.5, 74.5, 8.6, 7.4, 3},   {85, 3, 79.5, 8.7, 7.8, 3.5},   {90, 3, 84.5, 8.8, 8.2, 3.5},
                {95, 3, 89.5, 9.4, 8.6, 3.5},   {100, 3, 94.5, 9.6, 9, 3.5}},
               MakeShaftRing));
    add(Metric("din-472", "Retaining ring for bores", "DIN 472", kRings, plain, {},
               {{8, 0.8, 8.7, 2.4, 1.1, 1},     {10, 1, 10.8, 3.2, 1.4, 1.2},   {12, 1, 13, 3.4, 1.7, 1.5},
                {14, 1, 15.1, 3.7, 1.9, 1.7},   {15, 1, 16.2, 3.7, 2, 1.7},     {16, 1, 17.3, 3.8, 2, 1.7},
                {18, 1, 19.5, 4.1, 2.2, 2},     {19, 1, 20.5, 4.1, 2.2, 2},     {20, 1, 21.5, 4.2, 2.3, 2},
                {22, 1, 23.5, 4.2, 2.5, 2},     {24, 1.2, 25.9, 4.4, 2.6, 2},   {25, 1.2, 26.9, 4.5, 2.7, 2},
                {26, 1.2, 27.9, 4.7, 2.8, 2},   {28, 1.2, 30.1, 4.8, 2.9, 2},   {30, 1.2, 32.1, 4.8, 3, 2},
                {32, 1.2, 34.4, 5.4, 3.2, 2.5}, {35, 1.5, 37.8, 5.4, 3.4, 2.5}, {40, 1.75, 43.5, 5.8, 3.9, 2.5},
                {42, 1.75, 45.5, 5.9, 4.1, 2.5}, {47, 1.75, 50.5, 6.4, 4.4, 2.5}, {50, 2, 54.2, 6.5, 4.6, 2.5},
                {52, 2, 56.2, 6.7, 4.7, 2.5},   {55, 2, 59.2, 6.8, 5, 2.5},     {60, 2, 64.2, 7.3, 5.4, 2.5},
                {62, 2, 66.2, 7.3, 5.5, 2.5},   {65, 2.5, 69.2, 7.6, 5.8, 3},   {68, 2.5, 72.5, 7.8, 6.1, 3},
                {70, 2.5, 74.5, 7.8, 6.2, 3},   {72, 2.5, 76.5, 7.8, 6.4, 3},   {75, 2.5, 79.5, 7.8, 6.6, 3},
                {80, 2.5, 85.5, 8.5, 7, 3},     {85, 3, 90.5, 8.6, 7.2, 3.5},   {90, 3, 95.5, 8.6, 7.6, 3.5},
                {100, 3, 105.5, 9.2, 8.4, 3.5}},
               MakeBoreRing));
    add(Metric("din-6799", "E-clip for shafts", "DIN 6799", kRings, plain, {},
               {{1.5, 4, 0.4, 1.28}, {1.9, 4.5, 0.5, 1.61}, {2.3, 6, 0.6, 1.94}, {3.2, 7, 0.6, 2.7}, {4, 9, 0.7, 3.34},
                {5, 11, 0.7, 4.11}, {6, 12, 0.7, 5.26}, {7, 14, 0.9, 5.84}, {8, 16, 1, 6.52}, {9, 18.5, 1.1, 7.63},
                {10, 20, 1.2, 8.32}, {12, 23, 1.3, 10.45}, {15, 29, 1.5, 12.61}, {19, 37, 1.75, 15.92}, {24, 44, 2, 21.88}},
               MakeEClip));
    return all;
}

Families InchFasteners() {
    const auto thread = InchNaming::Thread;
    const auto coarse = InchNaming::Coarse;
    const auto screw = InchNaming::Screw;
    const auto plain = InchNaming::Diameter;
    Families all;
    const auto add = [&all](LibraryFamily family) { all.push_back(std::move(family)); };

    add(Inch("asme-b18.2.1-hex", "Hex cap screw", "ASME B18.2.1", kBolts, thread, {1.5, 14, 12},
             {{0.25, 0.4375, 0.15625}, {0.3125, 0.5, 0.203125}, {0.375, 0.5625, 0.234375}, {0.4375, 0.625, 0.28125},
              {0.5, 0.75, 0.3125}, {0.5625, 0.8125, 0.359375}, {0.625, 0.9375, 0.390625}, {0.75, 1.125, 0.46875},
              {0.875, 1.3125, 0.546875}, {1, 1.5, 0.609375}, {1.125, 1.6875, 0.6875}, {1.25, 1.875, 0.78125},
              {1.375, 2.0625, 0.84375}, {1.5, 2.25, 0.9375}, {1.75, 2.625, 1.09375}, {2, 3, 1.21875}},
             MakeHexScrew));
    add(Inch("astm-f3125", "Structural bolt, heavy hex", "ASTM F3125 (A325)", kBolts, coarse, {2.5, 14, 10},
             {{0.5, 0.875, 0.3125}, {0.625, 1.0625, 0.390625}, {0.75, 1.25, 0.46875}, {0.875, 1.4375, 0.546875},
              {1, 1.625, 0.609375}, {1.125, 1.8125, 0.6875}, {1.25, 2, 0.78125}, {1.375, 2.1875, 0.84375},
              {1.5, 2.375, 0.9375}},
             MakeHexScrew));
    add(Inch("asme-b18.3-socket", "Socket head cap screw", "ASME B18.3", kBolts, thread, {1.5, 14, 10},
             {{0.06, 0.096, 0.06, 0.05}, {0.073, 0.118, 0.073, 0.0625}, {0.086, 0.14, 0.086, 0.078125},
              {0.099, 0.161, 0.099, 0.078125}, {0.112, 0.183, 0.112, 0.09375}, {0.125, 0.205, 0.125, 0.09375},
              {0.138, 0.226, 0.138, 0.109375}, {0.164, 0.27, 0.164, 0.140625}, {0.19, 0.312, 0.19, 0.15625},
              {0.25, 0.375, 0.25, 0.1875}, {0.3125, 0.469, 0.3125, 0.25}, {0.375, 0.562, 0.375, 0.3125},
              {0.4375, 0.656, 0.4375, 0.375}, {0.5, 0.75, 0.5, 0.375}, {0.625, 0.938, 0.625, 0.5},
              {0.75, 1.125, 0.75, 0.625}, {0.875, 1.312, 0.875, 0.75}, {1, 1.5, 1, 0.75}, {1.25, 1.875, 1.25, 0.875},
              {1.5, 2.25, 1.5, 1}},
             MakeSocketScrew));
    add(Inch("asme-b18.3-low", "Socket head cap screw, low head", "ASME B18.3", kBolts, thread, {1.5, 8, 4},
             {{0.112, 0.183, 0.059, 0.05}, {0.138, 0.226, 0.072, 0.0625}, {0.164, 0.27, 0.085, 0.078125},
              {0.19, 0.312, 0.098, 0.09375}, {0.25, 0.375, 0.127, 0.125}, {0.3125, 0.438, 0.158, 0.15625},
              {0.375, 0.562, 0.192, 0.1875}, {0.5, 0.75, 0.254, 0.25}, {0.625, 0.875, 0.316, 0.3125}},
             MakeSocketScrew));
    add(Inch("asme-b18.3-button", "Button head screw", "ASME B18.3", kBolts, thread, {1.5, 10, 4},
             {{0.112, 0.213, 0.059, 0.0625}, {0.138, 0.262, 0.073, 0.078125}, {0.164, 0.312, 0.087, 0.09375},
              {0.19, 0.361, 0.101, 0.125}, {0.25, 0.437, 0.132, 0.15625}, {0.3125, 0.547, 0.166, 0.1875},
              {0.375, 0.656, 0.199, 0.21875}, {0.5, 0.875, 0.265, 0.3125}, {0.625, 1, 0.331, 0.375}},
             MakeButtonScrew));
    add(Inch("asme-b18.3-flat", "Flat head socket screw", "ASME B18.3", kBolts, thread, {2, 12, 6},
             {{0.112, 0.255, 0.0625}, {0.138, 0.307, 0.078125}, {0.164, 0.359, 0.09375}, {0.19, 0.411, 0.125},
              {0.25, 0.531, 0.15625}, {0.3125, 0.656, 0.1875}, {0.375, 0.781, 0.21875}, {0.4375, 0.844, 0.25},
              {0.5, 0.938, 0.3125}, {0.625, 1.188, 0.375}, {0.75, 1.438, 0.5}, {0.875, 1.688, 0.5625}, {1, 1.938, 0.625}},
             SunkHex(82.0)));
    add(Inch("asme-b18.3-shoulder", "Shoulder screw", "ASME B18.3", kBolts, plain, {1, 12, 8},
             {{0.25, 0.375, 0.188, 0.125, 0.19, 1.0 / 24, 0.375}, {0.3125, 0.438, 0.219, 0.15625, 0.25, 1.0 / 20, 0.438},
              {0.375, 0.562, 0.25, 0.1875, 0.3125, 1.0 / 18, 0.5}, {0.5, 0.75, 0.312, 0.25, 0.375, 1.0 / 16, 0.625},
              {0.625, 0.875, 0.375, 0.3125, 0.5, 1.0 / 13, 0.75}, {0.75, 1, 0.5, 0.375, 0.625, 1.0 / 11, 0.875},
              {1, 1.312, 0.625, 0.5, 0.75, 1.0 / 10, 1}, {1.25, 1.75, 0.75, 0.625, 0.875, 1.0 / 9, 1.125}},
             MakeShoulder));
    add(Inch("asme-b18.6.3-pan-slot", "Slotted pan head screw", "ASME B18.6.3", kBolts, thread, {1.5, 12, 4},
             {{0.086, 0.167, 0.053, 0.031, 0.031}, {0.112, 0.219, 0.068, 0.039, 0.04}, {0.138, 0.27, 0.082, 0.048, 0.05},
              {0.164, 0.322, 0.096, 0.054, 0.058}, {0.19, 0.373, 0.11, 0.06, 0.068}, {0.216, 0.425, 0.125, 0.067, 0.077},
              {0.25, 0.492, 0.144, 0.075, 0.087}, {0.3125, 0.615, 0.178, 0.084, 0.106}, {0.375, 0.74, 0.212, 0.094, 0.124}},
             Slotted(HeadForm::Pan)));
    add(Inch("asme-b18.6.3-pan-cross", "Phillips pan head screw", "ASME B18.6.3", kBolts, thread, {1.5, 12, 4},
             {{0.086, 0.167, 0.062, 0.104}, {0.112, 0.219, 0.08, 0.122}, {0.138, 0.27, 0.097, 0.166},
              {0.164, 0.322, 0.115, 0.182}, {0.19, 0.373, 0.133, 0.199}, {0.216, 0.425, 0.151, 0.259},
              {0.25, 0.492, 0.175, 0.281}, {0.3125, 0.615, 0.218, 0.35}, {0.375, 0.74, 0.261, 0.389}},
             MakeCrossPan));
    add(Inch("asme-b18.6.3-flat-slot", "Slotted flat head screw", "ASME B18.6.3", kBolts, thread, {2, 12, 4},
             {{0.086, 0.162, 0.031, 0.023}, {0.112, 0.212, 0.039, 0.03}, {0.138, 0.262, 0.048, 0.038},
              {0.164, 0.312, 0.054, 0.045}, {0.19, 0.362, 0.06, 0.053}, {0.216, 0.412, 0.067, 0.06},
              {0.25, 0.477, 0.075, 0.07}, {0.3125, 0.597, 0.084, 0.088}, {0.375, 0.717, 0.094, 0.106}},
             SunkSlot(82.0)));
    add(Inch("asme-b18.6.3-flat-cross", "Phillips flat head screw", "ASME B18.6.3", kBolts, thread, {2, 12, 4},
             {{0.086, 0.162, 0.102}, {0.112, 0.212, 0.128}, {0.138, 0.262, 0.174}, {0.164, 0.312, 0.189},
              {0.19, 0.362, 0.204}, {0.216, 0.412, 0.268}, {0.25, 0.477, 0.283}, {0.3125, 0.597, 0.365}, {0.375, 0.717, 0.393}},
             SunkCross(82.0)));
    add(Inch("asme-b18.6.3-round", "Slotted round head screw", "ASME B18.6.3", kBolts, thread, {1.5, 12, 4},
             {{0.086, 0.162, 0.069, 0.031, 0.048}, {0.112, 0.211, 0.086, 0.039, 0.058}, {0.138, 0.26, 0.103, 0.048, 0.068},
              {0.164, 0.309, 0.12, 0.054, 0.077}, {0.19, 0.359, 0.137, 0.06, 0.087}, {0.216, 0.408, 0.153, 0.067, 0.096},
              {0.25, 0.472, 0.175, 0.075, 0.109}, {0.3125, 0.59, 0.216, 0.084, 0.132}, {0.375, 0.708, 0.256, 0.094, 0.155}},
             Slotted(HeadForm::Dome)));
    add(Inch("asme-b18.5", "Carriage bolt", "ASME B18.5", kBolts, coarse, {2.5, 24, 12},
             {{0.19, 0.469, 0.114, 0.199, 0.125}, {0.25, 0.594, 0.145, 0.26, 0.156}, {0.3125, 0.719, 0.176, 0.324, 0.187},
              {0.375, 0.844, 0.208, 0.388, 0.219}, {0.4375, 0.969, 0.239, 0.452, 0.25}, {0.5, 1.094, 0.27, 0.515, 0.281},
              {0.625, 1.344, 0.344, 0.642, 0.344}, {0.75, 1.594, 0.406, 0.768, 0.406}, {0.875, 1.844, 0.459, 0.895, 0.469},
              {1, 2.094, 0.531, 1.022, 0.531}},
             MakeCarriage));
    add(Inch("asme-b18.2.1-lag", "Hex lag screw", "ASME B18.2.1", kBolts, plain, {3, 24, 12},
             {{0.25, 0.4375, 0.171875}, {0.3125, 0.5, 0.21875}, {0.375, 0.5625, 0.25}, {0.4375, 0.625, 0.296875},
              {0.5, 0.75, 0.34375}, {0.625, 0.9375, 0.421875}, {0.75, 1.125, 0.5}, {0.875, 1.3125, 0.578125},
              {1, 1.5, 0.671875}},
             [](const Values& v, double length) { return parts::LagScrew(v[0], length, v[1], v[2]); }));

    const auto set = [&](const char* id, const char* name, SetPoint form, double least) {
        // Diameter, key, flat or dog, half dog, cup
        static constexpr std::array<std::array<double, 5>, 13> kSizes{{{0.112, 0.05, 0.075, 0.03, 0.061},
                                                                       {0.138, 0.0625, 0.092, 0.038, 0.074},
                                                                       {0.164, 0.078125, 0.109, 0.043, 0.087},
                                                                       {0.19, 0.09375, 0.127, 0.049, 0.102},
                                                                       {0.25, 0.125, 0.156, 0.067, 0.132},
                                                                       {0.3125, 0.15625, 0.203, 0.082, 0.172},
                                                                       {0.375, 0.1875, 0.25, 0.099, 0.212},
                                                                       {0.4375, 0.21875, 0.297, 0.114, 0.252},
                                                                       {0.5, 0.25, 0.344, 0.13, 0.291},
                                                                       {0.625, 0.3125, 0.469, 0.164, 0.371},
                                                                       {0.75, 0.375, 0.562, 0.196, 0.45},
                                                                       {0.875, 0.5, 0.656, 0.227, 0.53},
                                                                       {1, 0.5625, 0.75, 0.26, 0.609}}};
        Rows rows;
        for (const auto& [d, key, flat, dog, cup] : kSizes) {
            rows.push_back(form == SetPoint::Dog    ? Values{d, key, flat, dog}
                           : form == SetPoint::Cup  ? Values{d, key, cup}
                           : form == SetPoint::Cone ? Values{d, key, 0.1 * d}
                                                    : Values{d, key, flat});
        }
        add(Inch(id, name, "ASME B18.3", kSet, thread, {least, 8, 4}, rows, Set(form)));
    };
    set("asme-b18.3-set-cup", "Set screw, cup point", SetPoint::Cup, 1.0);
    set("asme-b18.3-set-flat", "Set screw, flat point", SetPoint::Flat, 1.0);
    set("asme-b18.3-set-cone", "Set screw, cone point", SetPoint::Cone, 1.25);
    set("asme-b18.3-set-dog", "Set screw, half dog point", SetPoint::Dog, 1.25);
    add(AnyLength(Inch("asme-b18.31.3", "Threaded rod", "ASME B18.31.3", kSet, thread, {2, 1000, 36, 0.5},
                       {{0.112}, {0.138}, {0.164}, {0.19}, {0.25}, {0.3125}, {0.375}, {0.4375}, {0.5}, {0.5625}, {0.625},
                        {0.75}, {0.875}, {1}, {1.125}, {1.25}, {1.375}, {1.5}},
                       MakeRod)));

    add(Inch("asme-b18.2.2-hex", "Hex nut", "ASME B18.2.2", kNuts, thread, {},
             {{0.25, 0.4375, 0.21875}, {0.3125, 0.5, 0.265625}, {0.375, 0.5625, 0.328125}, {0.4375, 0.6875, 0.375},
              {0.5, 0.75, 0.4375}, {0.5625, 0.875, 0.484375}, {0.625, 0.9375, 0.546875}, {0.75, 1.125, 0.640625},
              {0.875, 1.3125, 0.75}, {1, 1.5, 0.859375}, {1.125, 1.6875, 0.96875}, {1.25, 1.875, 1.0625},
              {1.375, 2.0625, 1.171875}, {1.5, 2.25, 1.28125}},
             MakeHexNut));
    add(Inch("asme-b18.2.2-machine", "Machine screw nut", "ASME B18.2.2", kNuts, thread, {},
             {{0.086, 0.1875, 0.0625}, {0.112, 0.25, 0.09375}, {0.138, 0.3125, 0.109375}, {0.164, 0.34375, 0.125},
              {0.19, 0.375, 0.125}},
             MakeHexNut));
    add(Inch("asme-b18.2.2-jam", "Hex jam nut", "ASME B18.2.2", kNuts, thread, {},
             {{0.25, 0.4375, 0.15625}, {0.3125, 0.5, 0.1875}, {0.375, 0.5625, 0.21875}, {0.4375, 0.6875, 0.25},
              {0.5, 0.75, 0.3125}, {0.5625, 0.875, 0.3125}, {0.625, 0.9375, 0.375}, {0.75, 1.125, 0.421875},
              {0.875, 1.3125, 0.484375}, {1, 1.5, 0.546875}, {1.125, 1.6875, 0.609375}, {1.25, 1.875, 0.71875},
              {1.375, 2.0625, 0.78125}, {1.5, 2.25, 0.84375}},
             MakeHexNut));
    add(Inch("asme-b18.2.2-heavy", "Heavy hex nut", "ASME B18.2.2", kNuts, coarse, {},
             {{0.25, 0.5, 0.234375}, {0.375, 0.6875, 0.359375}, {0.5, 0.875, 0.484375}, {0.625, 1.0625, 0.609375},
              {0.75, 1.25, 0.734375}, {0.875, 1.4375, 0.859375}, {1, 1.625, 0.984375}, {1.125, 1.8125, 1.109375},
              {1.25, 2, 1.21875}, {1.375, 2.1875, 1.34375}, {1.5, 2.375, 1.46875}},
             MakeHexNut));
    add(Inch("asme-b18.16.6", "Lock nut with insert", "ASME B18.16.6", kNuts, thread, {},
             {{0.138, 0.3125, 0.171875}, {0.164, 0.34375, 0.234375}, {0.19, 0.375, 0.234375}, {0.25, 0.4375, 0.3125},
              {0.3125, 0.5, 0.34375}, {0.375, 0.5625, 0.453125}, {0.4375, 0.625, 0.453125}, {0.5, 0.75, 0.59375},
              {0.5625, 0.875, 0.640625}, {0.625, 0.9375, 0.75}, {0.75, 1.125, 0.875}, {0.875, 1.3125, 0.984375},
              {1, 1.5, 1.0625}},
             MakeLockNut));
    add(Inch("asme-b18.2.2-castle", "Slotted hex nut", "ASME B18.2.2", kNuts, thread, {},
             {{0.25, 0.4375, 0.21875, 0.125, 0.078}, {0.3125, 0.5, 0.265625, 0.171875, 0.094},
              {0.375, 0.5625, 0.328125, 0.203125, 0.125}, {0.4375, 0.6875, 0.375, 0.21875, 0.125},
              {0.5, 0.75, 0.4375, 0.28125, 0.156}, {0.625, 0.9375, 0.546875, 0.328125, 0.188},
              {0.75, 1.125, 0.640625, 0.390625, 0.188}, {0.875, 1.3125, 0.75, 0.5, 0.188}, {1, 1.5, 0.859375, 0.578125, 0.25},
              {1.25, 1.875, 1.0625, 0.6875, 0.312}, {1.5, 2.25, 1.28125, 0.84375, 0.375}},
             MakeCastleNut));
    add(Inch("sae-j483", "Acorn nut", "SAE J483", kNuts, thread, {},
             {{0.25, 0.4375, 0.47, 0.22, 0.41, 0.36}, {0.3125, 0.5, 0.53, 0.25, 0.47, 0.42},
              {0.375, 0.5625, 0.62, 0.28, 0.53, 0.48}, {0.4375, 0.625, 0.69, 0.31, 0.59, 0.55},
              {0.5, 0.75, 0.81, 0.38, 0.72, 0.65}, {0.5625, 0.875, 0.94, 0.44, 0.84, 0.75},
              {0.625, 0.9375, 1, 0.47, 0.91, 0.8}, {0.75, 1.0625, 1.16, 0.53, 1.03, 0.93}, {1, 1.4375, 1.55, 0.72, 1.41, 1.25}},
             MakeDomeNut));
    add(Inch("asme-b18.2.2-coupling", "Coupling nut", "ASME B18.2.2", kNuts, coarse, {},
             {{0.25, 0.4375, 1.75}, {0.3125, 0.5, 1.75}, {0.375, 0.5625, 1.75}, {0.4375, 0.625, 1.75}, {0.5, 0.6875, 1.75},
              {0.5625, 0.8125, 2.125}, {0.625, 0.8125, 2.125}, {0.75, 1, 2.25}, {0.875, 1.25, 2.5}, {1, 1.375, 2.75}},
             MakeHexNut));
    add(Inch("asme-b18.2.2-square", "Square nut", "ASME B18.2.2", kNuts, coarse, {},
             {{0.25, 0.4375, 0.21875}, {0.3125, 0.5625, 0.265625}, {0.375, 0.625, 0.328125}, {0.4375, 0.75, 0.375},
              {0.5, 0.8125, 0.4375}, {0.625, 1, 0.546875}, {0.75, 1.125, 0.65625}, {0.875, 1.3125, 0.765625},
              {1, 1.5, 0.875}},
             MakeSquareNut));

    add(Inch("asme-b18.21.1-sae", "Plain washer, narrow (SAE)", "ASME B18.21.1", kWashers, screw, {},
             {{0.138, 0.156, 0.375, 0.049}, {0.164, 0.188, 0.438, 0.049}, {0.19, 0.219, 0.5, 0.049},
              {0.25, 0.281, 0.625, 0.065}, {0.3125, 0.344, 0.688, 0.065}, {0.375, 0.406, 0.812, 0.065},
              {0.4375, 0.469, 0.922, 0.065}, {0.5, 0.531, 1.062, 0.095}, {0.5625, 0.594, 1.156, 0.095},
              {0.625, 0.656, 1.312, 0.095}, {0.75, 0.812, 1.469, 0.134}, {0.875, 0.938, 1.75, 0.134},
              {1, 1.062, 2, 0.134}, {1.125, 1.25, 2.25, 0.134}, {1.25, 1.375, 2.5, 0.165}, {1.375, 1.5, 2.75, 0.165},
              {1.5, 1.625, 3, 0.165}},
             MakeWasher));
    add(Inch("asme-b18.21.1-uss", "Plain washer, wide (USS)", "ASME B18.21.1", kWashers, screw, {},
             {{0.25, 0.312, 0.734, 0.065}, {0.3125, 0.375, 0.875, 0.083}, {0.375, 0.438, 1, 0.083},
              {0.4375, 0.5, 1.25, 0.083}, {0.5, 0.562, 1.375, 0.109}, {0.5625, 0.625, 1.469, 0.109},
              {0.625, 0.688, 1.75, 0.134}, {0.75, 0.812, 2, 0.148}, {0.875, 0.938, 2.25, 0.165}, {1, 1.062, 2.5, 0.165},
              {1.125, 1.25, 2.75, 0.165}, {1.25, 1.375, 3, 0.165}, {1.375, 1.5, 3.25, 0.18}, {1.5, 1.625, 3.5, 0.18}},
             MakeWasher));
    add(Inch("us-fender", "Fender washer", "US commercial", kWashers, screw, {},
             {{0.19, 0.219, 1, 0.062}, {0.25, 0.281, 1.25, 0.062}, {0.3125, 0.344, 1.5, 0.062}, {0.375, 0.406, 1.5, 0.062},
              {0.5, 0.531, 2, 0.062}},
             MakeWasher));
    add(Inch("astm-f436", "Structural washer, hardened", "ASTM F436", kWashers, screw, {},
             {{0.5, 0.531, 1.0625, 0.137}, {0.625, 0.688, 1.3125, 0.15}, {0.75, 0.812, 1.469, 0.15}, {0.875, 0.938, 1.75, 0.157},
              {1, 1.062, 2, 0.157}, {1.125, 1.188, 2.25, 0.157}, {1.25, 1.375, 2.5, 0.157}, {1.375, 1.5, 2.75, 0.157},
              {1.5, 1.625, 3, 0.157}},
             MakeWasher));
    add(Inch("asme-b18.21.1-lock", "Split lock washer", "ASME B18.21.1", kWashers, screw, {},
             {{0.086, 0.088, 0.035, 0.02}, {0.112, 0.114, 0.04, 0.025}, {0.138, 0.141, 0.047, 0.031},
              {0.164, 0.167, 0.055, 0.04}, {0.19, 0.193, 0.062, 0.047}, {0.25, 0.252, 0.109, 0.062},
              {0.3125, 0.314, 0.125, 0.078}, {0.375, 0.377, 0.141, 0.094}, {0.4375, 0.44, 0.156, 0.109},
              {0.5, 0.502, 0.171, 0.125}, {0.5625, 0.564, 0.188, 0.141}, {0.625, 0.628, 0.203, 0.156},
              {0.75, 0.753, 0.234, 0.188}, {0.875, 0.878, 0.266, 0.219}, {1, 1.003, 0.297, 0.25}, {1.125, 1.129, 0.328, 0.281},
              {1.25, 1.254, 0.359, 0.312}, {1.375, 1.379, 0.391, 0.344}, {1.5, 1.504, 0.422, 0.375}},
             MakeSpringWasher));

    add(Inch("asme-b18.8.2-dowel", "Dowel pin, hardened", "ASME B18.8.2", kPins, plain, {2, 10, 6},
             {{0.0625, 0.012}, {0.09375, 0.018}, {0.125, 0.02}, {0.1875, 0.025}, {0.25, 0.03}, {0.3125, 0.035},
              {0.375, 0.04}, {0.4375, 0.045}, {0.5, 0.05}, {0.625, 0.06}, {0.75, 0.07}, {0.875, 0.08}, {1, 0.09}},
             MakeDowel));
    add(Named(Inch("asme-b18.8.2-taper", "Taper pin 1/4 in per ft", "ASME B18.8.2", kPins, plain, {3, 14, 8},
                   {{0.0625}, {0.078}, {0.094}, {0.109}, {0.125}, {0.141}, {0.156}, {0.172}, {0.193}, {0.219}, {0.25},
                    {0.289}, {0.341}, {0.409}, {0.492}, {0.591}, {0.706}},
                   [](const Values& v, double length) { return parts::TaperPin(v[0], v[0] - length / 48.0, length); }),
              {"#7/0", "#6/0", "#5/0", "#4/0", "#3/0", "#2/0", "#0", "#1", "#2", "#3", "#4", "#5", "#6", "#7", "#8", "#9",
               "#10"}));
    add(Inch("asme-b18.8.2-spring", "Slotted spring pin", "ASME B18.8.2", kPins, plain, {2, 12, 6},
             {{0.0625, 0.012}, {0.078125, 0.018}, {0.09375, 0.022}, {0.125, 0.028}, {0.15625, 0.032}, {0.1875, 0.04},
              {0.21875, 0.048}, {0.25, 0.048}, {0.3125, 0.062}, {0.375, 0.077}, {0.4375, 0.077}, {0.5, 0.094}},
             MakeSlottedPin));
    auto clevis = Inch("asme-b18.8.1-clevis", "Clevis pin with head and hole", "ASME B18.8.1", kPins, plain, {2, 12, 8},
                       {{0.1875, 0.32, 0.07, 0.088, 0.09, 0.02}, {0.25, 0.38, 0.1, 0.088, 0.09, 0.02},
                        {0.3125, 0.44, 0.1, 0.119, 0.12, 0.03}, {0.375, 0.51, 0.13, 0.119, 0.12, 0.03},
                        {0.4375, 0.57, 0.16, 0.119, 0.12, 0.03}, {0.5, 0.63, 0.16, 0.151, 0.15, 0.03},
                        {0.625, 0.82, 0.21, 0.151, 0.15, 0.04}, {0.75, 0.94, 0.26, 0.182, 0.18, 0.04},
                        {0.875, 1.04, 0.32, 0.182, 0.18, 0.04}, {1, 1.19, 0.35, 0.182, 0.18, 0.04}},
                       Clevis(true, true));
    const std::array basic{0.58, 0.77, 0.94, 1.06, 1.19, 1.36, 1.61, 1.91, 2.16, 2.41}; // The length of the standard
    for (std::size_t i = 0; i < basic.size(); ++i) {
        auto& lengths = clevis.sizes[i].lengths;
        lengths.insert(std::upper_bound(lengths.begin(), lengths.end(), basic[i]), basic[i]);
    }
    add(std::move(clevis));
    add(Inch("asme-b18.8.1-cotter", "Cotter pin", "ASME B18.8.1", kPins, plain, {4, 30, 6, 0.25},
             {{0.03125, 0.032, 0.06, 0.06, 0.01}, {0.046875, 0.048, 0.09, 0.09, 0.02}, {0.0625, 0.06, 0.12, 0.12, 0.03},
              {0.078125, 0.076, 0.16, 0.16, 0.04}, {0.09375, 0.09, 0.19, 0.19, 0.04}, {0.109375, 0.104, 0.22, 0.22, 0.05},
              {0.125, 0.12, 0.25, 0.25, 0.06}, {0.140625, 0.134, 0.28, 0.28, 0.06}, {0.15625, 0.15, 0.31, 0.31, 0.07},
              {0.1875, 0.176, 0.38, 0.38, 0.09}, {0.21875, 0.207, 0.44, 0.44, 0.1}, {0.25, 0.225, 0.5, 0.5, 0.11},
              {0.3125, 0.28, 0.62, 0.62, 0.14}, {0.375, 0.335, 0.75, 0.75, 0.16}, {0.4375, 0.406, 0.88, 0.88, 0.2},
              {0.5, 0.473, 1, 1, 0.23}},
             MakeCotter));

    Rows rivets;
    for (const double d : {0.125, 0.1875, 0.25, 0.3125, 0.375, 0.4375, 0.5, 0.625, 0.75, 0.875, 1.0}) {
        rivets.push_back({d, 1.75 * d, 0.75 * d});
    }
    add(Inch("asme-b18.1-round", "Round head rivet", "ASME B18.1", kRivets, plain, {1.5, 8, 6}, rivets, MakeRoundRivet));
    add(Inch("ifi-114", "Blind rivet", "IFI 114", kRivets, plain, {1.5, 6, 1},
             {{0.09375, 0.188, 0.032, 0.057}, {0.125, 0.25, 0.04, 0.076}, {0.15625, 0.312, 0.05, 0.095},
              {0.1875, 0.375, 0.06, 0.114}, {0.25, 0.5, 0.08, 0.151}},
             MakeBlindRivet));
    return all;
}

} // namespace spark3d::generators::tables

namespace spark3d::generators {

using namespace tables;

const std::vector<ThreadSize>& ThreadSizes(ThreadSeries series) {
    static const auto kMetric = [](const std::vector<double>& diameters, bool fine) {
        std::vector<ThreadSize> out;
        for (const double d : diameters) {
            const double pitch = fine ? FinePitch(d) : CoarsePitch(d);
            out.push_back({"M" + Plain(d) + " x " + Plain(pitch), d, pitch});
        }
        return out;
    };
    static const auto kInches = [](bool fine) {
        std::vector<ThreadSize> out;
        for (const auto& thread : kInchThreads) {
            if (const double turns = fine ? thread.fine : thread.coarse; turns > 0.0) {
                out.push_back({std::string(thread.name) + "-" + Plain(turns) + (fine ? " UNF" : " UNC"),
                               thread.diameter * kInch, kInch / turns});
            }
        }
        return out;
    };
    static const std::vector<ThreadSize> kCoarse =
        kMetric({1.6, 2, 2.5, 3, 4, 5, 6, 8, 10, 12, 14, 16, 18, 20, 22, 24, 27, 30, 33, 36, 39, 42, 45, 48, 52, 56, 60, 64}, false);
    static const std::vector<ThreadSize> kFine =
        kMetric({8, 10, 12, 14, 16, 18, 20, 22, 24, 27, 30, 33, 36, 39}, true);
    static const std::vector<ThreadSize> kUnc = kInches(false);
    static const std::vector<ThreadSize> kUnf = kInches(true);
    switch (series) {
    case ThreadSeries::MetricCoarse: break;
    case ThreadSeries::MetricFine: return kFine;
    case ThreadSeries::Unc: return kUnc;
    case ThreadSeries::Unf: return kUnf;
    }
    return kCoarse;
}

const ThreadSize* FindThread(double diameter, double pitch, ThreadSeries* series) {
    for (const auto each : {ThreadSeries::MetricCoarse, ThreadSeries::MetricFine, ThreadSeries::Unc, ThreadSeries::Unf}) {
        for (const auto& size : ThreadSizes(each)) {
            if (std::abs(size.diameter - diameter) < 1.0e-6 && std::abs(size.pitch - pitch) < 1.0e-6) {
                if (series != nullptr) {
                    *series = each;
                }
                return &size;
            }
        }
    }
    return nullptr;
}

} // namespace spark3d::generators
