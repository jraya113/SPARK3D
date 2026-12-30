// Nuts, brackets, plates, wheels and the like for T-slot and V-slot aluminum. There is no standard for them: the sizes that
// have to fit (slots, screws, outer sizes) are those that makers publish, the rest is a likeness.
#include "extrusion_parts.hpp"
#include "library_rows.hpp"
#include "shape_tools.hpp"

#include <array>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::generators::tables {

namespace {

using extrusions::Cell;
using extrusions::SlotNut;
using parts::Made;

LibraryFamily Hardware(std::string id, std::string name, bool inch, std::vector<LibrarySize> sizes, RowMaker make) {
    return NewFamily(std::move(id), std::move(name), inch ? "Inch" : "Metric", LibraryGroup::ExtrusionHardware, inch, std::move(sizes),
                     std::move(make));
}

SlotNut NutOf(const RowValues& v) {
    return {v[0], v[1], v[2], v[3], v[4], v[5]};
}
/// The hole of a nut is as wide as the core of the thread, because some nuts are hardly wider than their screw.
SlotNut Tapped(const RowValues& v) {
    auto nut = NutOf(v);
    nut.thread *= 0.84;
    return nut;
}

struct Screw {
    const char* name;
    double diameter;
};
/// The same nut with several threads
struct NutRow {
    const char* extrusion;
    std::array<double, 5> sizes; // Neck, width, length, body, height
    std::vector<Screw> screws;
};

std::vector<LibrarySize> Nuts(const std::vector<NutRow>& rows, bool inch) {
    std::vector<LibrarySize> out;
    for (const auto& row : rows) {
        for (const auto& screw : row.screws) {
            RowValues values(row.sizes.begin(), row.sizes.end());
            values.push_back(screw.diameter);
            out.push_back({std::string(row.extrusion) + ", " + screw.name, inch ? InMm(values) : values, {}, {}});
        }
    }
    return out;
}

void AddNuts(Families& all) {
    const Screw m3{"M3", 3};
    const Screw m4{"M4", 4};
    const Screw m5{"M5", 5};
    const Screw m6{"M6", 6};
    const Screw m8{"M8", 8};
    const std::vector<NutRow> turning{{"20 series slot 6", {5.9, 5.9, 10, 2.8, 4.5}, {m3, m4, m5}},
                                      {"30 series slot 8", {7.8, 7.8, 16, 4, 6}, {m4, m5, m6}},
                                      {"40 series slot 8", {7.8, 7.8, 19.5, 5, 8}, {m4, m5, m6}},
                                      {"40 and 45 series slot 10", {9.8, 9.8, 19.5, 5.5, 9}, {m4, m5, m6, m8}}};
    const std::vector<NutRow> sliding{{"20 series slot 6", {5.9, 10, 10, 3, 4.5}, {m3, m4, m5}},
                                      {"30 series slot 8", {7.8, 15.5, 16, 4, 6}, {m4, m5, m6, m8}},
                                      {"40 series slot 8", {7.8, 19, 19, 5.5, 8.9}, {m5, m6, m8}},
                                      {"45 series slot 10", {9.8, 18, 18, 5, 8}, {m5, m6, m8}}};
    const std::vector<NutRow> rolling{{"20 series slot 6", {5.9, 9, 12, 3.2, 4.6}, {m3, m4, m5}},
                                      {"30 series slot 8", {7.8, 13, 22, 4.5, 6.5}, {m4, m5, m6, m8}},
                                      {"40 series slot 8", {7.8, 15, 22, 5.5, 9}, {m4, m5, m6, m8}},
                                      {"45 series slot 10", {9.8, 15.5, 22, 5.5, 9.5}, {m5, m6, m8}}};
    all.push_back(Hardware("extrusion-t-nut-turn", "T-nut, turns in the slot", false, Nuts(turning, false),
                           [](const RowValues& v, double) { return extrusions::TurnNut(Tapped(v)); }));
    const auto slide = [](const RowValues& v, double) { return extrusions::SlideNut(Tapped(v)); };
    all.push_back(Hardware("extrusion-t-nut-slide", "T-nut, slides in from the end", false, Nuts(sliding, false), slide));
    all.push_back(Hardware("extrusion-t-nut-roll", "T-nut with ball, rolls in", false, Nuts(rolling, false),
                           [](const RowValues& v, double) { return extrusions::RollNut(Tapped(v)); }));
    all.push_back(Hardware("extrusion-t-nut-v", "T-nut for V-slot", false, Nuts({{"V-slot 20", {5.9, 9.5, 10, 2.6, 4}, {m3, m4, m5}}}, false), slide));
    const std::vector<NutRow> inch{{"1 in series", {0.25, 0.52, 0.75, 0.13, 0.2}, {{"10-32", 0.19}, {"1/4-20", 0.25}}},
                                   {"1.5 in series", {0.31, 0.76, 1, 0.2, 0.32}, {{"1/4-20", 0.25}, {"5/16-18", 0.3125}}}};
    all.push_back(Hardware("extrusion-t-nut-slide-inch", "T-nut, slides in from the end", true, Nuts(inch, true), slide));

    std::vector<LibrarySize> bolts;
    const std::vector<double> lengths{12, 16, 20, 25, 30, 35, 40, 50, 60, 80};
    bolts.push_back({"20 series slot 6, M5", {5.9, 5.9, 10, 2.8, 4.5, 5}, lengths, {}});
    bolts.push_back({"30 and 40 series slot 8, M8", {7.9, 7.9, 16, 4, 6, 7.8}, lengths, {}});
    bolts.push_back({"40 and 45 series slot 10, M8", {9.8, 9.8, 19.5, 5.5, 9, 8}, lengths, {}});
    all.push_back(Hardware("extrusion-t-bolt", "T-bolt, turns in the slot", false, bolts,
                           [](const RowValues& v, double length) { return extrusions::SlotBolt(NutOf(v), length); }));
}

void AddCorners(Families& all) {
    const auto corner = [](const RowValues& v, double) {
        return extrusions::CornerBracket({v[0], v[1], v[2], v[3], v[4], static_cast<int>(v[5])});
    };
    // Size, width, wall, hole, rib, holes in each wall
    all.push_back(Hardware("extrusion-corner-bracket", "Corner bracket, cast", false,
                           {{"20 series, 20 x 20 x 17", {20, 17, 3, 5.5, 2, 1}, {}, {}},
                            {"20 series, 28 x 28 x 20", {28, 20, 3.5, 5.5, 2.2, 1}, {}, {}},
                            {"30 series, 35 x 35 x 28", {35, 28, 4.5, 8.5, 3, 1}, {}, {}},
                            {"30 series, 60 x 60 x 30", {60, 30, 5, 8.5, 3.5, 2}, {}, {}},
                            {"40 series, 40 x 40 x 35", {40, 35, 5, 8.5, 3.5, 1}, {}, {}},
                            {"40 series, 80 x 80 x 38", {80, 38, 6, 8.5, 4, 2}, {}, {}},
                            {"45 series, 43 x 43 x 42", {43, 42, 5.5, 8.5, 4, 1}, {}, {}},
                            {"45 series, 88 x 88 x 42", {88, 42, 6.5, 8.5, 4.5, 2}, {}, {}}},
                           corner));
    all.push_back(Hardware("extrusion-corner-bracket-inch", "Corner bracket with ribs", true,
                           {{"1 in series, 2 holes", InMm({1, 0.94, 0.125, 0.257, 0.1}), {}, {}},
                            {"1 in series, 4 holes", InMm({2, 0.94, 0.188, 0.257, 0.125}), {}, {}},
                            {"1.5 in series, 2 holes", InMm({1.5, 1.44, 0.2, 0.328, 0.16}), {}, {}},
                            {"1.5 in series, 4 holes", InMm({3, 1.44, 0.25, 0.328, 0.188}), {}, {}}},
                           corner));
    for (auto& size : all.back().sizes) { // The number of holes is no length
        size.values.push_back(size.name.find("4 holes") != std::string::npos ? 2.0 : 1.0);
    }
    all.push_back(Hardware("extrusion-angle", "Angle, 90 degrees", false,
                           {{"20 x 20 x 20, 2 holes", {20, 20, 3, 5.2, 0, 1}, {}, {}},
                            {"40 x 40 x 20, 4 holes", {40, 20, 3, 5.2, 0, 2}, {}, {}},
                            {"60 x 60 x 20, 6 holes", {60, 20, 4, 5.2, 0, 3}, {}, {}},
                            {"30 x 30 x 30, 2 holes", {30, 30, 4, 8.5, 0, 1}, {}, {}},
                            {"60 x 60 x 30, 4 holes", {60, 30, 5, 8.5, 0, 2}, {}, {}},
                            {"40 x 40 x 40, 2 holes", {40, 40, 5, 8.5, 0, 1}, {}, {}},
                            {"80 x 80 x 40, 4 holes", {80, 40, 6, 8.5, 0, 2}, {}, {}},
                            {"45 x 45 x 45, 2 holes", {45, 45, 6, 8.5, 0, 1}, {}, {}}},
                           corner));
    all.push_back(Hardware("extrusion-cube", "Cube corner for three extrusions", false,
                           {{"20 series", {20, 5.5, 9.5}, {}, {}}, {"30 series", {30, 8.5, 14}, {}, {}},
                            {"40 series", {40, 8.5, 14}, {}, {}}, {"45 series", {45, 10.5, 17}, {}, {}}},
                           [](const RowValues& v, double) { return extrusions::CubeCorner(v[0], v[1], v[2]); }));
    all.push_back(Hardware("extrusion-corner-inside", "Inside corner connector", false,
                           {{"20 series slot 6", {5.9, 4.5, 27, 4}, {}, {}}, {"30 series slot 8", {7.8, 6, 34, 6}, {}, {}},
                            {"40 series slot 8", {7.8, 7, 42, 6}, {}, {}}, {"45 series slot 10", {9.8, 8, 46, 8}, {}, {}}},
                           [](const RowValues& v, double) { return extrusions::InsideCorner(v[0], v[1], v[2], v[3]); }));
}

struct PlateForm {
    const char* id;
    const char* name;
    std::vector<Cell> cells;
};
const std::vector<PlateForm>& PlateForms() {
    static const std::vector<PlateForm> kForms{
        {"strip-2", "Joining strip, 2 holes", {{0, 0}, {1, 0}}},
        {"strip-3", "Joining strip, 3 holes", {{0, 0}, {1, 0}, {2, 0}}},
        {"strip-4", "Joining strip, 4 holes", {{0, 0}, {1, 0}, {2, 0}, {3, 0}}},
        {"corner-3", "Corner plate, 3 holes", {{0, 0}, {1, 0}, {0, 1}}},
        {"corner-5", "Corner plate, 5 holes", {{0, 0}, {1, 0}, {2, 0}, {0, 1}, {0, 2}}},
        {"tee-4", "Tee plate, 4 holes", {{0, 0}, {1, 0}, {2, 0}, {1, 1}}},
        {"tee-5", "Tee plate, 5 holes", {{0, 0}, {1, 0}, {2, 0}, {1, 1}, {1, 2}}},
        {"cross", "Cross plate, 5 holes", {{1, 0}, {1, 1}, {0, 1}, {2, 1}, {1, 2}}},
        {"square-4", "Square plate, 4 holes", {{0, 0}, {1, 0}, {0, 1}, {1, 1}}},
        {"rectangle-6", "Rectangular plate, 6 holes", {{0, 0}, {1, 0}, {2, 0}, {0, 1}, {1, 1}, {2, 1}}},
    };
    return kForms;
}

void AddPlates(Families& all) {
    for (const auto& form : PlateForms()) {
        const auto make = [cells = form.cells](const RowValues& v, double) { return extrusions::JoiningPlate(cells, v[0], v[1], v[2]); };
        const std::string id = std::string("extrusion-plate-") + form.id;
        all.push_back(Hardware(id, form.name, false,
                               {{"20 series", {20, 4, 5.5}, {}, {}}, {"30 series", {30, 5, 8.5}, {}, {}},
                                {"40 series", {40, 5, 8.5}, {}, {}}, {"45 series", {45, 6, 8.5}, {}, {}}},
                               make));
        all.push_back(Hardware(id + "-inch", form.name, true,
                               {{"1 in series", InMm({1, 0.188, 0.257}), {}, {}}, {"1.5 in series", InMm({1.5, 0.25, 0.328}), {}, {}}}, make));
    }
}

struct CapRow {
    const char* name;
    double columns, rows, cell, thickness, pin;
};

void AddCovers(Families& all) {
    const auto caps = [](const std::vector<CapRow>& rows) {
        std::vector<LibrarySize> out;
        for (const auto& row : rows) {
            out.push_back({row.name, {row.columns, row.rows, row.cell, row.thickness, row.pin}, {}, {}});
        }
        return out;
    };
    const auto cap = [](const RowValues& v, double) {
        return extrusions::EndCap(static_cast<int>(v[0]), static_cast<int>(v[1]), v[2], v[3], v[4]);
    };
    all.push_back(Hardware("extrusion-end-cap", "End cap", false,
                           caps({{"15 x 15", 1, 1, 15, 2.5, 2.8}, {"20 x 20", 1, 1, 20, 3, 4}, {"20 x 40", 1, 2, 20, 3, 4}, {"20 x 60", 1, 3, 20, 3, 4},
                                 {"20 x 80", 1, 4, 20, 3, 4}, {"40 x 40 V-slot", 2, 2, 20, 3, 4}, {"30 x 30", 1, 1, 30, 3, 6.6}, {"30 x 60", 1, 2, 30, 3, 6.6},
                                 {"40 x 40", 1, 1, 40, 4, 6.6}, {"40 x 80", 1, 2, 40, 4, 6.6}, {"80 x 80", 2, 2, 40, 4, 6.6}, {"45 x 45", 1, 1, 45, 4, 9.5},
                                 {"45 x 90", 1, 2, 45, 4, 9.5}, {"90 x 90", 2, 2, 45, 4, 9.5}}),
                           cap));
    all.push_back(Hardware("extrusion-end-cap-inch", "End cap", true,
                           caps({{"1 x 1", 1, 1, 25.4, 3.2, 5}, {"1 x 2", 1, 2, 25.4, 3.2, 5}, {"2 x 2", 2, 2, 25.4, 3.2, 5}, {"1-1/2 x 1-1/2", 1, 1, 38.1, 3.2, 6.4},
                                 {"1-1/2 x 3", 1, 2, 38.1, 3.2, 6.4}, {"3 x 3", 2, 2, 38.1, 3.2, 6.4}}),
                           cap));
    const auto cover = [](const RowValues& v, double length) { return extrusions::SlotCover(v[0], v[1], length); };
    auto family = Hardware("extrusion-slot-cover", "Slot cover", false,
                           {{"Slot 5", {5.2, 1.8}, {500, 1000, 2000}, {}}, {"Slot 6", {6.2, 1.8}, {500, 1000, 2000}, {}},
                            {"Slot 8", {8.2, 2.2}, {500, 1000, 2000}, {}}, {"Slot 10", {10.2, 4.5}, {500, 1000, 2000}, {}}},
                           cover);
    family.anyLength = true;
    all.push_back(std::move(family));
    family = Hardware("extrusion-slot-cover-inch", "Slot cover", true,
                      {{"1 in series", InMm({0.256, 0.087}), {24, 48, 72, 96}, {}}, {"1.5 in series", InMm({0.32, 0.126}), {24, 48, 72, 96}, {}}}, cover);
    family.anyLength = true;
    all.push_back(std::move(family));
}

void AddFeet(Families& all) {
    const std::vector<double> lengths{25, 40, 50, 60, 80, 100, 120, 150};
    all.push_back(Hardware("extrusion-foot", "Leveling foot", false,
                           {{"M6, base 30", {30, 6}, lengths, {}}, {"M8, base 40", {40, 8}, lengths, {}}, {"M8, base 50", {50, 8}, lengths, {}},
                            {"M10, base 50", {50, 10}, lengths, {}}, {"M10, base 60", {60, 10}, lengths, {}}, {"M12, base 60", {60, 12}, lengths, {}},
                            {"M12, base 80", {80, 12}, lengths, {}}, {"M16, base 80", {80, 16}, lengths, {}}, {"M16, base 100", {100, 16}, lengths, {}}},
                           [](const RowValues& v, double length) { return extrusions::LevelingFoot(v[0], v[1], length); }));
    all.push_back(Hardware("extrusion-caster", "Swivel caster", false,
                           {{"Wheel 50", {50, 20, 70, 60, 42, 6.5}, {}, {}}, {"Wheel 75", {75, 25, 100, 80, 60, 8.5}, {}, {}},
                            {"Wheel 100", {100, 32, 128, 95, 72, 8.5}, {}, {}}, {"Wheel 125", {125, 32, 155, 95, 72, 8.5}, {}, {}}},
                           [](const RowValues& v, double) { return extrusions::Caster(v[0], v[1], v[2], v[3], v[4], v[5]); }));
    all.push_back(Hardware("extrusion-hinge", "Hinge", false,
                           {{"20 series", {20, 3, 4.5}, {}, {}}, {"30 series", {30, 4, 6.5}, {}, {}}, {"40 series", {40, 5, 8.5}, {}, {}},
                            {"45 series", {45, 5, 8.5}, {}, {}}},
                           [](const RowValues& v, double) { return extrusions::Hinge(v[0], v[1], v[2]); }));
    all.push_back(Hardware("extrusion-handle", "Handle", false,
                           {{"90 mm, M5", {90, 32, 5}, {}, {}}, {"120 mm, M6", {120, 38, 6}, {}, {}}, {"150 mm, M8", {150, 42, 8}, {}, {}},
                            {"180 mm, M8", {180, 46, 8}, {}, {}}},
                           [](const RowValues& v, double) { return extrusions::Handle(v[0], v[1], v[2]); }));
}

/// A plate for the wheels of a carriage. Holes with a counterbore are 5.1 mm wide, those for eccentric spacers 7.2 mm.
Made GantryPlate(const RowValues& v, double) {
    const double side = v[0];
    const double half = 0.5 * side;
    const double wheels = 0.5 * v[1]; // From the middle to the wheels, along X
    const double rail = 0.5 * v[2];   // And along Y
    auto plate = parts::Block({-half, -half, 0.0}, {half, half, v[3]});
    std::vector<kernel::Vec2> threaded;
    for (const double x : {-10.0, 10.0}) {
        for (const double y : {-30.0, -10.0, 10.0, 30.0}) {
            threaded.push_back({x, y});
        }
    }
    std::vector<kernel::Vec2> fixed;
    std::vector<kernel::Vec2> turning;
    for (int i = 0; i < static_cast<int>(v[4]); ++i) {
        const double x = v[4] > 2.5 ? (i - 1) * wheels : (i == 0 ? -wheels : wheels);
        fixed.push_back({x, -rail});
        turning.push_back({x, rail});
    }
    return parts::Drilled(parts::Drilled(parts::Drilled(plate, threaded, 5.1), fixed, 5.1), turning, 7.2);
}

void AddVSlotParts(Families& all) {
    all.push_back(Hardware("extrusion-wheel", "V-slot wheel", false,
                           {{"Solid, 24", {23.9, 10.23, 16, 5.9}, {}, "for two bearings 625"}, {"Mini, 15", {15.23, 8.8, 10, 5.5}, {}, "for two bearings MR105"}},
                           [](const RowValues& v, double) { return extrusions::VWheel(v[0], v[1], v[2], v[3]); }));
    all.push_back(Hardware("extrusion-eccentric", "Eccentric spacer", false, {{"6 mm", {6}, {}, {}}, {"1/4 in", {6.35}, {}, {}}},
                           [](const RowValues& v, double) { return extrusions::EccentricSpacer(v[0]); }));
    std::vector<LibrarySize> spacers;
    for (const double length : {3.0, 3.175, 6.0, 6.35, 9.0, 10.0, 13.2, 20.0, 25.4, 35.0, 38.1, 40.0}) {
        spacers.push_back({length == 3.175   ? "1/8 in"
                           : length == 6.35  ? "1/4 in"
                           : length == 25.4  ? "1 in"
                           : length == 38.1 ? "1-1/2 in"
                                             : Short(length) + " mm",
                           {5.1, 10, length}, {}, {}});
    }
    const auto ring = [](const RowValues& v, double) { return parts::FlatWasher(v[0], v[1], v[2]); };
    all.push_back(Hardware("extrusion-spacer", "Aluminum spacer for M5", false, spacers, ring));
    all.push_back(Hardware("extrusion-shim", "Precision shim for M5", false, {{"10 x 5 x 1", {5, 10, 1}, {}, {}}}, ring));
    all.push_back(Hardware("extrusion-low-profile", "Low profile screw M5", false,
                           {{"M5", {5, 0.8, 9, 1.5}, {6, 8, 10, 12, 15, 20, 25, 30, 35, 40, 45, 50, 55, 60, 65, 70}, {}}},
                           [](const RowValues& v, double length) {
                               return parts::RoundScrew(v[0], v[1], length, v[2], v[3], parts::HeadForm::Cylinder, {parts::Drive::Kind::Hex, 3.0, 1.0});
                           }));
    all.push_back(Hardware("extrusion-gantry", "Gantry plate for V-slot wheels", false,
                           {{"77 x 77, 4 wheels", {77.15, 60, 28.5, 6, 2}, {}, {}}, {"125 x 125, 6 wheels", {125, 100.6, 100.6, 6, 3}, {}, {}}}, GantryPlate));
}

} // namespace

Families ExtrusionHardware() {
    Families all;
    AddNuts(all);
    AddCorners(all);
    AddPlates(all);
    AddCovers(all);
    AddFeet(all);
    AddVSlotParts(all);
    return all;
}

} // namespace spark3d::generators::tables
