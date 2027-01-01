// Speed controllers, batteries and their plugs.
#include "spark3d/hobby/hobby_parts.hpp"

#include <array>
#include <optional>
#include <span>

namespace spark3d::hobby {

namespace {

constexpr auto kLiPo = Chemistry::LiPo;
constexpr std::nullopt_t kNo = std::nullopt; // Not published

constexpr std::string_view kSkywalker = "https://www.hobbywing.com/en/products/skywalker-v2-series";
constexpr std::string_view kSkywalkerHigh = "https://www.hobbywing.com/en/products/hobbywing-skywalkerv2";
constexpr std::string_view kSkywalkerOld = "https://www.hobbywing.com/en/products/skywalker-series22";
constexpr std::string_view kXRotorPro = "https://www.hobbywing.com/en/products/xrotor-pro-40a120";

// clang-format off
// Size, motors, current for long and for a few seconds, cells, voltage and current for receivers and servos,
// and the square of the holes with their diameter.
constexpr std::array kControllers{
    SpeedController{{"HOBBYWING", "SkyWalker 6A", "80060150", 6, kSkywalkerOld}, {32, 12, 4.5}, 1, 6, 8, 2, 2, 5, 0.8},
    SpeedController{{"HOBBYWING", "SkyWalker 12A", "80060160", 9, kSkywalkerOld}, {38, 18, 6}, 1, 12, 15, 2, 3, 5, 1},
    SpeedController{{"HOBBYWING", "SkyWalker 15A V2", "30205150", 10, kSkywalker}, {38, 17, 5}, 1, 15, 30, 2, 3, 5, 2},
    SpeedController{{"HOBBYWING", "SkyWalker 20A V2 Mini", "30205201", 15, kSkywalker}, {34, 15, 10}, 1, 20, 40, 2, 4, 5, 2},
    SpeedController{{"HOBBYWING", "SkyWalker 20A V2", "30205200", 19, kSkywalker}, {45, 23, 8}, 1, 20, 40, 2, 3, 5, 3},
    SpeedController{{"HOBBYWING", "SkyWalker 30A V2 Mini", "30205202", 23, kSkywalker}, {44, 18, 10}, 1, 30, 50, 2, 4, 5, 3},
    // The maker's leaflet and page disagree about this one. These are the lower values, of the leaflet.
    SpeedController{{"HOBBYWING", "SkyWalker 30A V2", "30205351", 33, kSkywalker}, {60, 25, 8}, 1, 30, 50, 3, 4, 5, 5},
    SpeedController{{"HOBBYWING", "SkyWalker 40A V2", "80060022", 36, kSkywalker}, {60, 25, 8}, 1, 40, 60, 3, 4, 5, 5},
    SpeedController{{"HOBBYWING", "SkyWalker 50A V2", "80060442", 36, kSkywalker}, {60, 25, 8}, 1, 50, 70, 3, 4, 5, 5},
    SpeedController{{"HOBBYWING", "SkyWalker 50A-6S V2", "30216400", 68, kSkywalker}, {73, 30, 12}, 1, 50, 70, 3, 6, 5, 6},
    SpeedController{{"HOBBYWING", "SkyWalker 60A V2", "30216101", 68, kSkywalker}, {73, 30, 12}, 1, 60, 80, 3, 6, 5, 7},
    SpeedController{{"HOBBYWING", "SkyWalker 80A V2", "80060440", 79, kSkywalker}, {85, 36, 9}, 1, 80, 100, 3, 6, 5, 7},
    SpeedController{{"HOBBYWING", "SkyWalker 100A V2", "80060441", 92, kSkywalker}, {85, 36, 9}, 1, 100, 120, 3, 6, 5, 7},
    SpeedController{{"HOBBYWING", "SkyWalker 120A V2", "30205450", 134, kSkywalkerHigh}, {83, 35, 25}, 1, 120, 150, 3, 8, 7.4, 10},
    SpeedController{{"HOBBYWING", "SkyWalker HV 130A OPTO V2", "30222300", 253.2, kSkywalkerHigh}, {104, 48, 29}, 1, 130, 160, 6, 14},
    SpeedController{{"HOBBYWING", "SkyWalker HV 160A OPTO V2", "30222301", 262.8, kSkywalkerHigh}, {104, 48, 29}, 1, 160, 200, 6, 14},
    SpeedController{{"HOBBYWING", "XRotor Pro 40A 6S A", "30902042", 50, kXRotorPro}, {66, 21.8, 11}, 1, 40, 60, 3, 6},
    SpeedController{{"HOBBYWING", "XRotor Pro 40A 6S B", "30902041", 45, kXRotorPro}, {73.5, 21.8, 11}, 1, 40, 60, 3, 6},
    SpeedController{{"SpeedyBee", "BLS 55A 4-in-1", "", 23.5, "https://oscarliang.com/speedybee-f405-v4/"}, {45.6, 44, 8}, 4, 55, 70, 3, 6, kNo, kNo, 30.5, 4},
};

// Cells in series and side by side, capacity, current, size, whether it is round, plug, and resistance of a cell.
constexpr std::array kBatteries{
    Battery{{"Gens ace", "2200mAh 3S 25C EC3", "GA-B-25C-2200-3S1P-EC3-GT", 169, "https://genstattu.com/gens-ace-2200mah-3s-11-1v-25c-g-tech-lipo-battery-pack-with-ec3-plug-for-rc-plane/"}, kLiPo, 3, 1, 2200, 55, {107, 33, 23}, false, "EC3", kNo},
    Battery{{"Gens ace", "5000mAh 6S 45C EC5", "GEA506S45E5GT", 683, "https://gensace.de/products/gens-ace-g-tech-5000mah-22-2v-45c-6s1p-lipo-battery-pack-with-ec5-plug"}, kLiPo, 6, 1, 5000, 225, {155, 46, 44}, false, "EC5", kNo},
    Battery{{"Tattu", "R-Line V6 1300mAh 6S 160C", "TA-RL6-160C-1300-6S1P-ST-XT60", 203, "https://genstattu.com/tattu-1300mah-6s-160c-22-2v-r-line-version-6-0-st-lipo-battery-pack-with-xt60-plug/"}, kLiPo, 6, 1, 1300, 208, {78, 39.5, 33}, false, "XT60", kNo},
    Battery{{"Tattu", "R-Line V3 1300mAh 6S 120C", "TA-RL3-120C-1300-6S1P", 208, "https://genstattu.com/ta-rl3-120c-1300-6s1p.html"}, kLiPo, 6, 1, 1300, 156, {75, 38, 38}, false, "XT60", kNo},
    Battery{{"Tattu", "FunFly 1300mAh 6S 100C", "TA-FF-100C-1300-6S1P", 225, "https://genstattu.com/ta-ff-100c-1300-6s1p.html"}, kLiPo, 6, 1, 1300, 130, {74, 35, 45}, false, "XT60", kNo},
    Battery{{"Tattu", "R-Line V5 1550mAh 6S 150C", "TA-RL5-150C-1550-6S1P", 254, "https://www.genstattu.com/tattu-r-line-version-5-0-1550mah-6s-150c-22-2v-lipo-battery-pack-with-xt60-plug/"}, kLiPo, 6, 1, 1550, 232.5, {78, 37, 52}, false, "XT60", kNo},
    Battery{{"Molicel", "INR-21700-P50B", "INR-21700-P50B", 71, "https://www.18650batterystore.com/products/molicel-21700-p50b-5000mah-50a-battery"}, Chemistry::LiIon, 1, 1, 5000, 60, {70.15, 21.55, 21.55}, true, "", 12.8},
    Battery{{"Molicel", "INR-21700-P45B", "INR-21700-P45B", 70, "https://www.imrbatteries.com/content/molicel_p45b.pdf"}, Chemistry::LiIon, 1, 1, 4500, 45, {70.15, 21.55, 21.55}, true, "", 15},
    Battery{{"Molicel", "INR-18650-P30B", "INR-18650-P30B", 47, "https://fsaeonline.com/content/INR-18650-P30B-80111.pdf"}, Chemistry::LiIon, 1, 1, 3000, 30, {65.2, 18.6, 18.6}, true, "", 17},
};

// Deep, wide and high, and the current for long and for a few seconds.
constexpr std::array kPlugs{
    // This page says 30 A all the time, and other sellers 15 A, and 30 A for a few seconds. These are the lower values.
    PowerPlug{{"Amass", "XT30U-M", "XT30U-M", 0.7, "https://hobbyking.com/en_us/xt30u-m-f-male-female-5pairs-per-bag.html"}, {12, 11, 6}, 15, 30},
    PowerPlug{{"Amass", "XT30U-F", "XT30U-F", 0.9, "https://hobbyking.com/en_us/xt30u-m-f-male-female-5pairs-per-bag.html"}, {13, 11, 6}, 15, 30},
    PowerPlug{{"Amass", "XT60HE-M", "XT60HE-M", kNo, "https://skycraftsurplus.com/content/38449PL%20Data.pdf"}, {16.7, 27.1, 12.1}, 30, 60},
    PowerPlug{{"Amass", "XT60HE-F", "XT60HE-F", kNo, "https://skycraftsurplus.com/content/38449PL%20Data.pdf"}, {20.1, 35.0, 15.8}, 30, 60},
};
// clang-format on

} // namespace

std::span<const SpeedController> SpeedControllers() {
    return kControllers;
}

std::span<const Battery> Batteries() {
    return kBatteries;
}

std::span<const PowerPlug> PowerPlugs() {
    return kPlugs;
}

std::string_view ChemistryName(Chemistry chemistry) {
    switch (chemistry) {
    case Chemistry::LiPo: return "LiPo";
    case Chemistry::LiIon: return "Li-ion";
    case Chemistry::LiFe: return "LiFe";
    case Chemistry::NiMH: return "NiMH";
    }
    return {};
}

CellVoltages VoltagesOf(Chemistry chemistry) {
    switch (chemistry) {
    case Chemistry::LiPo: return {3.7, 4.2, 3.3};
    case Chemistry::LiIon: return {3.6, 4.2, 2.5};
    case Chemistry::LiFe: return {3.3, 3.6, 2.5};
    case Chemistry::NiMH: return {1.2, 1.45, 1.0};
    }
    return {};
}

} // namespace spark3d::hobby
