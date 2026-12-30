// Keys for keyways, and O-rings.
#include "library_rows.hpp"
#include "shape_tools.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::generators::tables {

namespace {

using parts::Made;

LibraryFamily Key(std::string id, std::string name, std::string standard, bool inch, std::vector<LibrarySize> sizes, RowMaker make, bool anyLength) {
    return NewFamily(std::move(id), std::move(name), std::move(standard), LibraryGroup::Keys, inch, std::move(sizes), std::move(make), anyLength);
}

/// Keys lie along X and stand on Z = 0. `ends` says how many of them are round.
RowMaker ParallelKey(int ends) {
    return [ends](const RowValues& v, double length) {
        const double half = 0.5 * v[0];
        if (length <= ends * half + 1.0e-6) {
            return Made::Failure("This key is too short for its width");
        }
        auto key = parts::Block({-0.5 * length + (ends > 1 ? half : 0.0), -half, 0.0}, {0.5 * length - (ends > 0 ? half : 0.0), half, v[1]});
        if (ends > 0) {
            key = parts::Fused(key, parts::Rod(v[0], 0.0, v[1], {0.5 * length - half, 0.0}));
        }
        if (ends > 1) {
            key = parts::Fused(key, parts::Rod(v[0], 0.0, v[1], {-0.5 * length + half, 0.0}));
        }
        return key;
    };
}

/// Its top falls by 1:100 from the head, or from the thick end without one. Width, height, height of the head
Made TaperKey(const RowValues& v, double length) {
    const double thin = v[1] - length / 100.0;
    if (thin <= 0.0) {
        return Made::Failure("This key is too long for its height");
    }
    std::vector<kernel::Vec2> side{{0.0, 0.0}, {length, 0.0}, {length, thin}, {0.0, v[1]}};
    if (v[2] > 0.0) { // The length is measured without the head
        side = {{-v[1], 0.0}, {length, 0.0}, {length, thin}, {0.0, v[1]}, {-0.35 * v[1], v[2]}, {-v[1], v[2]}};
    }
    return parts::AcrossY(side, 0.5 * v[0]);
}

/// A slice of a disk with its round side down. Width, height, diameter
Made Woodruff(const RowValues& v, double) {
    const double r = 0.5 * v[2];
    return parts::Combine(parts::RodAlong(v[2], {0.0, -0.5 * v[0], r}, {0, 1, 0}, v[0]), parts::Block({-r - 1.0, -v[0], -1.0}, {r + 1.0, v[0], v[1]}),
                          kernel::BooleanOp::Common);
}

struct MetricKey {
    double width, height, fromShaft, toShaft, least, most, head;
};
constexpr std::array kMetricKeys{
    MetricKey{2, 2, 6, 8, 6, 20, 0},           MetricKey{3, 3, 8, 10, 6, 36, 0},          MetricKey{4, 4, 10, 12, 8, 45, 7},
    MetricKey{5, 5, 12, 17, 10, 56, 8},        MetricKey{6, 6, 17, 22, 14, 70, 10},       MetricKey{8, 7, 22, 30, 18, 90, 11},
    MetricKey{10, 8, 30, 38, 22, 110, 12},     MetricKey{12, 8, 38, 44, 28, 140, 12},     MetricKey{14, 9, 44, 50, 36, 160, 14},
    MetricKey{16, 10, 50, 58, 45, 180, 16},    MetricKey{18, 11, 58, 65, 50, 200, 18},    MetricKey{20, 12, 65, 75, 56, 220, 20},
    MetricKey{22, 14, 75, 85, 63, 250, 22},    MetricKey{25, 14, 85, 95, 70, 280, 22},    MetricKey{28, 16, 95, 110, 80, 320, 25},
    MetricKey{32, 18, 110, 130, 90, 360, 28},  MetricKey{36, 20, 130, 150, 100, 400, 0},  MetricKey{40, 22, 150, 170, 100, 400, 0},
    MetricKey{45, 25, 170, 200, 110, 450, 0},  MetricKey{50, 28, 200, 230, 125, 500, 0}};
constexpr std::array kKeyLengths{6.0,  8.0,  10.0, 12.0, 14.0,  16.0,  18.0,  20.0,  22.0,  25.0,  28.0,  32.0,  36.0,  40.0,  45.0,  50.0,  56.0,  63.0,
                                 70.0, 80.0, 90.0, 100.0, 110.0, 125.0, 140.0, 160.0, 180.0, 200.0, 220.0, 250.0, 280.0, 320.0, 360.0, 400.0, 450.0, 500.0};

struct InchKey {
    double width, height, fromShaft, toShaft;
};
/// ASME B17.1. Each width as a square key, and lower for the same shafts.
constexpr std::array kInchKeys{
    InchKey{0.09375, 0.09375, 0.3125, 0.4375}, InchKey{0.125, 0.125, 0.4375, 0.5625},  InchKey{0.125, 0.09375, 0.4375, 0.5625},
    InchKey{0.1875, 0.1875, 0.5625, 0.875},    InchKey{0.1875, 0.125, 0.5625, 0.875},  InchKey{0.25, 0.25, 0.875, 1.25},
    InchKey{0.25, 0.1875, 0.875, 1.25},        InchKey{0.3125, 0.3125, 1.25, 1.375},   InchKey{0.3125, 0.25, 1.25, 1.375},
    InchKey{0.375, 0.375, 1.375, 1.75},        InchKey{0.375, 0.25, 1.375, 1.75},      InchKey{0.5, 0.5, 1.75, 2.25},
    InchKey{0.5, 0.375, 1.75, 2.25},           InchKey{0.625, 0.625, 2.25, 2.75},      InchKey{0.625, 0.4375, 2.25, 2.75},
    InchKey{0.75, 0.75, 2.75, 3.25},           InchKey{0.75, 0.5, 2.75, 3.25},         InchKey{0.875, 0.875, 3.25, 3.75},
    InchKey{0.875, 0.625, 3.25, 3.75},         InchKey{1, 1, 3.75, 4.5},               InchKey{1, 0.75, 3.75, 4.5},
    InchKey{1.25, 1.25, 4.5, 5.5},             InchKey{1.25, 0.875, 4.5, 5.5},         InchKey{1.5, 1.5, 5.5, 6.5},
    InchKey{1.5, 1, 5.5, 6.5}};

void AddParallelKeys(Families& all) {
    std::vector<LibrarySize> metric;
    std::vector<LibrarySize> taper;
    std::vector<LibrarySize> gib;
    for (const auto& k : kMetricKeys) {
        std::vector<double> lengths;
        std::copy_if(kKeyLengths.begin(), kKeyLengths.end(), std::back_inserter(lengths), [&](double l) { return l >= k.least && l <= k.most; });
        const std::string name = Short(k.width) + " x " + Short(k.height);
        const std::string note = "shaft " + Short(k.fromShaft) + " to " + Short(k.toShaft) + " mm";
        metric.push_back({name, {k.width, k.height}, lengths, note});
        taper.push_back({name, {k.width, k.height, 0.0}, lengths, note});
        if (k.head > 0.0) {
            gib.push_back({name, {k.width, k.height, k.head}, lengths, note});
        }
    }
    all.push_back(Key("key-din-6885-a", "Parallel key, round ends", "DIN 6885 A", false, metric, ParallelKey(2), false));
    all.push_back(Key("key-din-6885-b", "Parallel key, square ends", "DIN 6885 B", false, metric, ParallelKey(0), true));
    all.push_back(Key("key-din-6885-ab", "Parallel key, one round end", "DIN 6885 AB", false, metric, ParallelKey(1), false));
    all.push_back(Key("key-din-6886", "Taper key", "DIN 6886", false, taper, TaperKey, false));
    all.push_back(Key("key-din-6887", "Taper key with gib head", "DIN 6887", false, gib, TaperKey, false));
    std::vector<LibrarySize> inch;
    for (const auto& k : kInchKeys) {
        inch.push_back({InchName(k.width) + " x " + InchName(k.height), InMm({k.width, k.height}), UsualLengths(std::max(2.0 * k.width, 0.25), 16.0 * k.width, true),
                        "shaft " + InchName(k.fromShaft) + " to " + InchName(k.toShaft) + " in"});
    }
    all.push_back(Key("key-asme-b17.1-square", "Parallel key, square ends", "ASME B17.1", true, inch, ParallelKey(0), true));
    all.push_back(Key("key-asme-b17.1-round", "Parallel key, round ends", "ASME B17.1", true, inch, ParallelKey(2), false));
}

void AddWoodruffKeys(Families& all) {
    constexpr std::array<std::array<double, 3>, 24> kMetric{
        {{1, 1.4, 4}, {1.5, 2.6, 7}, {2, 2.6, 7}, {2, 3.7, 10}, {2.5, 3.7, 10}, {3, 3.7, 10}, {3, 5, 13}, {3, 6.5, 16}, {4, 5, 13}, {4, 6.5, 16}, {4, 7.5, 19}, {5, 6.5, 16},
         {5, 7.5, 19}, {5, 9, 22}, {6, 7.5, 19}, {6, 9, 22}, {6, 10, 25}, {6, 11, 28}, {8, 9, 22}, {8, 11, 28}, {8, 13, 32}, {10, 11, 28}, {10, 13, 32}, {10, 16, 45}}};
    std::vector<LibrarySize> metric;
    for (const auto& [width, height, diameter] : kMetric) {
        metric.push_back({Short(width) + " x " + Short(height), {width, height, diameter}, {}, "disk " + Short(diameter) + " mm"});
    }
    all.push_back(Key("key-din-6888", "Woodruff key", "DIN 6888", false, metric, Woodruff, false));
    // The last two digits of a number are the diameter in eighths of an inch, those before them the width in 32nds.
    constexpr std::array<double, 13> kHeights{0, 0, 0.109, 0.172, 0.203, 0.25, 0.313, 0.375, 0.438, 0.484, 0.547, 0.594, 0.641};
    std::vector<LibrarySize> inch;
    for (const int number : {202,  303,  403, 204, 304, 404, 305,  405,  505,  605, 406, 506, 606,  806,  507,  607,  707,  807,  608, 708,
                             808, 1008, 1208, 609, 709, 809, 1009, 610, 710, 810, 1010, 1210, 811, 1011, 1211, 812, 1012, 1212}) {
        const int eighths = number % 100;
        const double width = number / 100 / 32.0;
        const double diameter = eighths / 8.0;
        inch.push_back({"No. " + std::to_string(number), InMm({width, kHeights[static_cast<std::size_t>(eighths)], diameter}), {}, InchNote({width, diameter})});
    }
    all.push_back(Key("key-asme-b17.2", "Woodruff key", "ASME B17.2", true, inch, Woodruff, false));
}

/// Inside diameter, section
Made ORing(const RowValues& v, double) {
    return kernel::KernelAdapter::MakeTorus(0.5 * (v[0] + v[1]), 0.5 * v[1], {{0.0, 0.0, 0.5 * v[1]}, {0, 0, 1}});
}

LibraryFamily Seal(std::string id, std::string name, std::string standard, bool inch, std::vector<LibrarySize> sizes) {
    return NewFamily(std::move(id), std::move(name), std::move(standard), LibraryGroup::Seals, inch, std::move(sizes), ORing);
}

/// Dash numbers from `first` to `last`, whose inside diameters grow by equal steps. The standard cuts them to thousandths.
struct Run {
    int first, last;
    double section, inside, step;
};
constexpr std::array kRuns{
    Run{12, 28, 0.07, 0.364, 0.0625},    Run{29, 41, 0.07, 1.489, 0.125},   Run{42, 50, 0.07, 3.239, 0.25},      Run{110, 134, 0.103, 0.362, 0.0625},
    Run{135, 150, 0.103, 1.925, 0.0625}, Run{151, 178, 0.103, 2.987, 0.25}, Run{201, 222, 0.139, 0.1715, 0.0625}, Run{223, 258, 0.139, 1.609, 0.125},
    Run{259, 274, 0.139, 6.234, 0.25},   Run{275, 278, 0.139, 10.484, 0.5}, Run{279, 281, 0.139, 12.984, 1},     Run{282, 284, 0.139, 15.955, 1},
    Run{309, 324, 0.21, 0.4125, 0.0625}, Run{325, 361, 0.21, 1.475, 0.125}, Run{362, 377, 0.21, 6.225, 0.25},    Run{378, 381, 0.21, 10.475, 0.5},
    Run{382, 384, 0.21, 12.975, 1},      Run{385, 391, 0.21, 15.955, 1},    Run{392, 395, 0.21, 22.94, 1},       Run{425, 437, 0.275, 4.475, 0.125},
    Run{438, 445, 0.275, 6.225, 0.25},   Run{446, 460, 0.275, 8.475, 0.5},  Run{461, 469, 0.275, 15.955, 0.5},   Run{470, 471, 0.275, 20.955, 1},
    Run{472, 475, 0.275, 22.94, 1}};
struct Dash {
    int number;
    double section, inside;
};
constexpr std::array kDashes{Dash{1, 0.04, 0.029},   Dash{2, 0.05, 0.042},   Dash{3, 0.06, 0.056},    Dash{4, 0.07, 0.07},    Dash{5, 0.07, 0.101},
                             Dash{6, 0.07, 0.114},   Dash{7, 0.07, 0.145},   Dash{8, 0.07, 0.176},    Dash{9, 0.07, 0.208},   Dash{10, 0.07, 0.239},
                             Dash{11, 0.07, 0.301},  Dash{102, 0.103, 0.049}, Dash{103, 0.103, 0.081}, Dash{104, 0.103, 0.112}, Dash{105, 0.103, 0.143},
                             Dash{106, 0.103, 0.174}, Dash{107, 0.103, 0.206}, Dash{108, 0.103, 0.237}, Dash{109, 0.103, 0.299}};
constexpr std::array kFittings{Dash{901, 0.056, 0.185}, Dash{902, 0.064, 0.239}, Dash{903, 0.064, 0.301}, Dash{904, 0.072, 0.351}, Dash{905, 0.072, 0.414},
                               Dash{906, 0.078, 0.468}, Dash{907, 0.082, 0.53},  Dash{908, 0.087, 0.644}, Dash{909, 0.097, 0.706}, Dash{910, 0.097, 0.755},
                               Dash{911, 0.116, 0.863}, Dash{912, 0.116, 0.924}, Dash{913, 0.116, 0.986}, Dash{914, 0.116, 1.047}};

std::vector<LibrarySize> InchRings() {
    std::vector<Dash> rings(kDashes.begin(), kDashes.end());
    for (const auto& run : kRuns) {
        for (int number = run.first; number <= run.last; ++number) {
            const double inside = run.inside + (number - run.first) * run.step;
            rings.push_back({number, run.section, std::floor(inside * 1000.0 + 0.499) / 1000.0});
        }
    }
    rings.insert(rings.end(), kFittings.begin(), kFittings.end());
    std::sort(rings.begin(), rings.end(), [](const Dash& a, const Dash& b) { return a.number < b.number; });
    std::vector<LibrarySize> out;
    for (const auto& ring : rings) {
        const std::string digits = std::to_string(ring.number);
        out.push_back({"-" + std::string(3 - digits.size(), '0') + digits, InMm({ring.inside, ring.section}), {}, Short(ring.inside) + " x " + Short(ring.section) + " in"});
    }
    return out;
}

using Diameters = std::vector<double>;

Diameters Within(const Diameters& all, double least, double most) {
    Diameters out;
    std::copy_if(all.begin(), all.end(), std::back_inserter(out), [&](double d) { return d >= least && d <= most; });
    return out;
}

void AddRings(std::vector<LibrarySize>& sizes, const Diameters& insides, double section) {
    for (const double inside : insides) {
        sizes.push_back({Short(inside) + " x " + Short(section), {inside, section}, {}, {}});
    }
}

/// ISO 3601-1, inside diameter x section
std::vector<LibrarySize> IsoRings() {
    const Diameters thin{1.8,  2,    2.24, 2.5,  2.8,  3.15, 3.55, 3.75, 4,    4.5,  4.87, 5,    5.15, 5.3,  5.6,  6,    6.3,  6.7,  6.9,  7.1,  7.5,
                         8,    8.5,  8.75, 9,    9.5,  10,   10.6, 11.2, 11.8, 12.5, 13.2, 14,   15,   16,   17,   18,   19,   20,   21.2, 22.4, 23.6,
                         25,   25.8, 26.5, 28,   30,   31.5, 32.5, 33.5, 34.5, 35.5, 36.5, 37.5, 38.7, 40,   41.2, 42.5, 43.7, 45,   47.5, 50,   53,
                         56,   60,   63,   67,   71,   75,   80,   85,   90,   95,   100,  106,  112,  118,  125};
    const Diameters medium{4.5,  5.3,  6,    6.9,  8,    9,    9.5,  10,   10.6, 11.2, 11.8, 12.5, 13.2, 14,   15,   16,   17,   18,   19,   20,   21.2,
                           22.4, 23.6, 25,   25.8, 26.5, 28,   30,   31.5, 32.5, 33.5, 34.5, 35.5, 36.5, 37.5, 38.7, 40,   41.2, 42.5, 43.7, 45,   46.2,
                           47.5, 48.7, 50,   51.5, 53,   54.5, 56,   58,   60,   61.5, 63,   65,   67,   69,   71,   73,   75,   80,   85,   90,   95,
                           100,  106,  112,  118,  125,  132,  140,  150,  160,  170,  180,  190,  200,  212,  224,  230,  236,  243,  250};
    const Diameters large{77.5, 80,  82.5, 85,  87.5, 90,  92.5, 95,  97.5, 100, 103, 106, 109, 112, 115, 118, 122, 125, 128, 132, 136, 140, 145, 150, 155, 160,
                          165,  170, 175,  180, 185,  190, 195,  200, 206,  212, 218, 224, 230, 236, 243, 250, 258, 265, 272, 280, 290, 300, 307, 315, 325, 335,
                          345,  355, 365,  375, 387,  400};
    std::vector<LibrarySize> out;
    AddRings(out, thin, 1.8);
    AddRings(out, medium, 2.65);
    AddRings(out, Within(medium, 14, 75), 3.55);
    AddRings(out, Within(large, 77.5, 355), 3.55);
    AddRings(out, Within(medium, 37.5, 75), 5.3);
    AddRings(out, Within(large, 77.5, 400), 5.3);
    AddRings(out, Within(large, 109, 400), 7);
    return out;
}

/// The whole and half millimeters that shops carry beside the standard
std::vector<LibrarySize> PlainRings() {
    const Diameters all{1,  1.5, 2,  2.5, 3,  3.5, 4,  4.5, 5,  5.5, 6,  6.5, 7,  7.5, 8,  8.5, 9,  9.5, 10, 11, 12, 13,  14,  15,  16,  17,  18,  19,  20,  21,  22,  23,
                        24, 25,  26, 27,  28, 29,  30, 32,  34, 35,  36, 38,  40, 42,  44, 45,  46, 48,  50, 52, 54, 55,  56,  58,  60,  62,  64,  65,  68,  70,  72,  75,
                        78, 80,  82, 85,  88, 90,  92, 95,  98, 100, 105, 110, 115, 120, 125, 130, 135, 140, 145, 150, 160, 170, 180, 190, 200, 210, 220, 230, 240, 250, 260, 280, 300};
    struct Section {
        double section, least, most;
    };
    std::vector<LibrarySize> out;
    for (const auto& [section, least, most] : std::array{Section{1, 1, 30}, Section{1.5, 2, 50}, Section{2, 3, 100}, Section{2.5, 5, 120}, Section{3, 8, 200},
                                                         Section{3.5, 10, 200}, Section{4, 12, 250}, Section{5, 20, 300}, Section{6, 30, 300}, Section{8, 50, 300}}) {
        AddRings(out, Within(all, least, most), section);
    }
    return out;
}

} // namespace

Families KeysAndSeals() {
    Families all;
    AddParallelKeys(all);
    AddWoodruffKeys(all);
    all.push_back(Seal("o-ring-as568", "O-ring", "AS568", true, InchRings()));
    all.push_back(Seal("o-ring-iso-3601", "O-ring", "ISO 3601", false, IsoRings()));
    all.push_back(Seal("o-ring-metric", "O-ring, plain metric sizes", "Metric", false, PlainRings()));
    return all;
}

} // namespace spark3d::generators::tables
