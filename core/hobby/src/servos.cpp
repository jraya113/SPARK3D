#include "spark3d/hobby/hobby_parts.hpp"

#include <array>
#include <span>

namespace spark3d::hobby {

namespace {

constexpr auto kNone = ServoEars::None;
constexpr auto kMicro = ServoEars::Micro;
constexpr auto kStandard = ServoEars::Standard;

// clang-format off
// Length, width and height, ears, torque, time for 60 degrees, the voltage of both, and the gears. Hitec gives
// torque and time from 4.8 to 6.0 V; these are the values at 6.0 V.
constexpr std::array kServos{
    Servo{{"TowerPro", "SG90", "SG90", 9.0, "https://bit.nkust.edu.tw/~csshieh/teach/111A/mc/datasheet/SG90.pdf"}, {23.1, 12.2, 29.0}, kMicro, 1.8, 0.10, 4.8, "plastic"},
    Servo{{"TowerPro", "SG92R", "SG92R", 9.1, "https://servodatabase.com/servo/towerpro/sg92r"}, {23.0, 12.2, 29.0}, kMicro, 2.5, 0.10, 4.8, "plastic"},
    Servo{{"Hitec", "HS-55", "HS-55", 8.0, "https://hitecrcd.com/hs-55-economy-feather-servo/"}, {22.8, 11.6, 24.0}, kMicro, 1.5, 0.14, 6.0, "nylon"},
    Servo{{"Hitec", "HS-65HB", "HS-65HB", 11.2, "https://hitecrcd.com/hs-65hb-mighty-karbonite-feather-servo/"}, {23.6, 11.6, 24.0}, kMicro, 1.9, 0.13, 6.0, "Karbonite"},
    Servo{{"Hitec", "HS-65MG", "HS-65MG", 11.9, "https://hitecrcd.com/hs-65mg-metal-gear-analog-micro-servo/"}, {23.6, 11.6, 24.0}, kMicro, 2.2, 0.11, 6.0, "metal"},
    Servo{{"Hitec", "HS-82MG", "HS-82MG", 19.0, "https://hitecrcd.com/hs-82mg-standard-metal-gear-micro-servo/"}, {29.8, 12.0, 29.6}, kNone, 3.4, 0.10, 6.0, "metal"},
    Servo{{"Hitec", "HS-311", "HS-311", 43.0, "https://hitecrcd.com/hs-311-standard-economy-servo/"}, {40.0, 20.0, 36.5}, kStandard, 3.7, 0.15, 6.0, "nylon"},
    Servo{{"Hitec", "HS-422", "HS-422", 45.5, "https://cdn.sparkfun.com/assets/1/1/f/a/3/HCS_HS-422_Specsheet_v2.2__102623.pdf"}, {40.6, 19.8, 36.5}, kStandard, 3.9, 0.16, 6.0, "resin"},
    Servo{{"Hitec", "HS-485HB", "HS-485HB", 45.0, "https://hitecrcd.com/hs-485hb-deluxe-hd-ball-bearing-standard-servo/"}, {39.8, 19.8, 38.0}, kStandard, 6.0, 0.18, 6.0, "Karbonite"},
    Servo{{"Hitec", "HS-645MG", "HS-645MG", 55.2, "https://hitecrcd.com/hs-645mg-high-torque-metal-gear-premium-sport-servo/"}, {40.6, 19.8, 37.8}, kStandard, 9.6, 0.20, 6.0, "metal"},
    Servo{{"KST", "X08 Plus", "KST-0012", 9.1, "https://servodatabase.com/servo/kst/x08-plus"}, {23.5, 8.0, 16.8}, kNone, 5.3, 0.09, 8.4, "steel"},
    Servo{{"KST", "X10 Pro", "X10 Pro", 24.9, "https://servodatabase.com/servo/kst/x10-pro"}, {30.0, 10.0, 33.5}, kNone, 11.5, 0.10, 8.4, "steel"},
};
// clang-format on

} // namespace

std::span<const Servo> Servos() {
    return kServos;
}

} // namespace spark3d::hobby
