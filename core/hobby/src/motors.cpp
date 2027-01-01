// Brushless motors and small motors with a gearbox.
#include "spark3d/hobby/hobby_parts.hpp"

#include <array>
#include <optional>
#include <span>

namespace spark3d::hobby {

namespace {

constexpr auto kDrone = MotorUse::Drone;
constexpr auto kPlane = MotorUse::Airplane;
constexpr std::nullopt_t kNo = std::nullopt; // Not published

constexpr std::string_view kXing2207 = "https://shop.iflight.com/xing2-2207-4s-6s-fpv-motor-unibell-pro1464";
constexpr std::string_view kXing2306 = "https://shop.iflight.com/index.php?product_id=1465&route=product%2Fproduct";
constexpr std::string_view kXing2806 = "https://shop.iflight.com/X2-2806.5-FPV-Cinelifiter-Motor-Pro2372";
constexpr std::string_view kXing1404 = "https://shop.iflight.com/motors-cat88/xing2-1404-toothpick-ultralight-build-unibell-pro1482";
constexpr std::string_view kXingE = "https://shop.iflight.com/xing-e-pro-2207-2-6s-fpv-nextgen-motor-pro874";
constexpr std::string_view kEco = "https://rcdrone.top/products/eamx-ecoiii-series-2207-3-6s-1700kv-1900kv-2400kv-brushless-motor-drone-motor-accessories";
constexpr std::string_view kXRotor = "https://www.hobbywing.com/en/products/xrotor-22075";
constexpr std::string_view kEflite = "https://astramodel.cz/manualy/E/EFLM_TabulkaMotoruEflite.pdf";
constexpr std::string_view kPower10 = "https://cdn.shopify.com/s/files/1/0424/5104/2453/files/EFLPower10OutrunnerInstructions.pdf";
constexpr std::string_view kX2212 = "https://www.buddyrc.com/products/sunnysky-x2212-brushless-motors";
constexpr std::string_view kX2216 = "https://www.buddyrc.com/products/sunnysky-x2216-brushless-motors";
constexpr std::string_view kX2814Low = "https://www.readymaderc.com/products/details/sunny-sky-x-series-v3-x2814-brushless-motor-900kv";
constexpr std::string_view kX2814High = "https://www.readymaderc.com/products/details/sunny-sky-x-series-v3-x2814-brushless-motor-1200kv";

constexpr std::string_view kMn3110 = "https://store.tmotor.com/product/mn3110-motor-navigator-type.html";
constexpr std::string_view kMn5008 = "https://store.tmotor.com/product/mn5008-kv400-motor-antigravity-type.html";

// clang-format off
// Turns per volt, diameter, length, shaft and how far it stands out, circle of the holes and their screws,
// resistance, current without load and its voltage, largest current and power, and cells. Makers of drone
// motors give the length with the shaft: what it stands out was taken off where they publish it.
constexpr std::array kMotors{
    Motor{{"iFlight", "XING2 1404 3000KV", "", 9.1, kXing1404}, kDrone, 3000, 19.9, 18.4, kNo, kNo, 9, 2, 0.309, kNo, kNo, 13.8, 220.8, 3, 4, true},
    Motor{{"iFlight", "XING2 1404 3800KV", "", 9.1, kXing1404}, kDrone, 3800, 19.9, 18.4, kNo, kNo, 9, 2, 0.220, kNo, kNo, 15.84, 253.4, 3, 4, true},
    Motor{{"iFlight", "XING2 1404 4600KV", "", 9.1, kXing1404}, kDrone, 4600, 19.9, 18.4, kNo, kNo, 9, 2, 0.159, kNo, kNo, 17.99, 287.8, 3, 4, true},
    Motor{{"iFlight", "XING2 2207 1855KV", "", 31.6, kXing2207}, kDrone, 1855, 29.08, 19.1, 5, 13.5, 16, 3, 0.050, kNo, kNo, 35.08, 841.9, 6, 6},
    Motor{{"iFlight", "XING2 2207 2755KV", "", 31.6, kXing2207}, kDrone, 2755, 29.08, 19.1, 5, 13.5, 16, 3, 0.0415, kNo, kNo, 40.35, 645.6, 4, 4},
    Motor{{"iFlight", "XING2 2306 1755KV", "", 32.5, kXing2306}, kDrone, 1755, 30, 18.7, 5, 13.5, 16, 3, 0.0764, kNo, kNo, 36.21, 869, 6, 6},
    Motor{{"iFlight", "XING2 2306 2555KV", "", 32.5, kXing2306}, kDrone, 2555, 30, 18.7, 5, 13.5, 16, 3, 0.050, kNo, kNo, 51.3, 820.8, 4, 4},
    Motor{{"iFlight", "XING2 2806.5 1400KV", "", 54, kXing2806}, kDrone, 1400, 35, 21.8, 5, 15.5, 19, 3, 0.0634, kNo, kNo, 55.54, 1367.54, 6, 6},
    Motor{{"iFlight", "XING-E Pro 2207 1800KV", "", 33.8, kXingE}, kDrone, 1800, 28.5, 19.6, 5, 13.5, 16, 3, 0.0815, kNo, kNo, 35.22, 845.3, 6, 6},
    Motor{{"iFlight", "XING-E Pro 2207 2450KV", "", 33.8, kXingE}, kDrone, 2450, 28.5, 19.6, 5, 13.5, 16, 3, 0.0468, kNo, kNo, 42.63, 682.1, 4, 4},
    Motor{{"iFlight", "XING-E Pro 2207 2750KV", "", 33.8, kXingE}, kDrone, 2750, 28.5, 19.6, 5, 13.5, 16, 3, 0.041, kNo, kNo, 50.03, 800.5, 4, 4},
    Motor{{"HOBBYWING", "XRotor 2207.5SL 1780KV", "", 38, kXRotor}, kDrone, 1780, 28, 19.9, 5, 12, 16, 3, 0.076, 2.7, 24, 41, 988, 6, 6},
    Motor{{"HOBBYWING", "XRotor 2207.5SL 1980KV", "", 38, kXRotor}, kDrone, 1980, 28, 19.9, 5, 12, 16, 3, 0.065, 3.2, 24, 49, 1166, 6, 6},
    Motor{{"EMAX", "ECO III 2207 1700KV", "", 31.9, kEco}, kDrone, 1700, 28.6, 32.8, 5, kNo, 16, 3, 0.074, 1.2, 10, 42, 1050, 3, 6, true},
    Motor{{"EMAX", "ECO III 2207 1900KV", "", 31.6, kEco}, kDrone, 1900, 28.6, 32.8, 5, kNo, 16, 3, 0.064, 1.5, 10, 50, 1260, 3, 6, true},
    Motor{{"EMAX", "ECO III 2207 2400KV", "", 31.5, kEco}, kDrone, 2400, 28.6, 32.8, 5, kNo, 16, 3, 0.048, 2.1, 10, 45, 750, 3, 4, true},

    // The smaller one weighs 18 to 20 g more with its wires of 600 mm.
    Motor{{"T-Motor", "MN3110 KV470", "", 80, kMn3110}, kDrone, 470, 37.7, 28.5, 4, kNo, kNo, kNo, 0.135, 0.3, 10, 15, 330, 3, 6},
    Motor{{"T-Motor", "MN3110 KV700", "", 80, kMn3110}, kDrone, 700, 37.7, 28.5, 4, kNo, kNo, kNo, 0.092, 0.3, 10, 21, 466, 3, 6},
    Motor{{"T-Motor", "MN3110 KV780", "", 80, kMn3110}, kDrone, 780, 37.7, 28.5, 4, kNo, kNo, kNo, 0.071, 0.4, 10, 26, 481, 3, 6},
    Motor{{"T-Motor", "MN5008 KV170", "", 128, kMn5008}, kDrone, 170, 55.6, 32, 6, kNo, kNo, kNo, 0.27, 0.4, 22, 15, 720, 6, 12},
    Motor{{"T-Motor", "MN5008 KV340", "", 135, kMn5008}, kDrone, 340, 55.6, 32, 6, kNo, kNo, kNo, 0.055, 0.9, 22, 35, 760, 6, 6},
    Motor{{"T-Motor", "MN5008 KV400", "", 132, kMn5008}, kDrone, 400, 55.6, 32, 6, kNo, kNo, kNo, 0.05, 1.1, 22, 35, 800, 6, 6},
    Motor{{"E-flite", "Park 300 1380Kv", "EFLM1150", 24, kEflite}, kPlane, 1380, 28, 22, 3.17, kNo, kNo, kNo, 0.33, 0.40, kNo, 9, 85, 2, 3},
    Motor{{"E-flite", "Park 370 1080Kv", "EFLM1200", 45, kEflite}, kPlane, 1080, 28, 25, 3.17, kNo, kNo, kNo, 0.19, 0.70, kNo, 10, 100, 2, 3},
    Motor{{"E-flite", "Park 370 1360Kv", "EFLM1205", 45, kEflite}, kPlane, 1360, 28, 25, 3.17, kNo, kNo, kNo, 0.10, 1.00, kNo, 13, 125, 2, 3},
    Motor{{"E-flite", "Park 400 740Kv", "EFLM1300", 56, kEflite}, kPlane, 740, 28, 29, 3.17, kNo, kNo, kNo, 0.26, 0.55, kNo, 10, 100, 2, 3},
    Motor{{"E-flite", "Park 400 920Kv", "EFLM1305", 56, kEflite}, kPlane, 920, 28, 29, 3.17, kNo, kNo, kNo, 0.10, 0.70, kNo, 13, 140, 2, 3},
    Motor{{"E-flite", "Park 450 890Kv", "EFLM1400", 72, kEflite}, kPlane, 890, 28, 33, 4, kNo, kNo, kNo, 0.20, 0.70, kNo, 18, 175, 2, 3},
    Motor{{"E-flite", "Park 480 910Kv", "EFLM1500", 87, kEflite}, kPlane, 910, 35, 33, 4, kNo, kNo, kNo, 0.08, 0.85, kNo, 25, 250, 2, 3},
    Motor{{"E-flite", "Park 480 1020Kv", "EFLM1505", 87, kEflite}, kPlane, 1020, 35, 33, 4, kNo, kNo, kNo, 0.06, 1.10, kNo, 28, 275, 2, 3},
    Motor{{"E-flite", "Power 10 1100Kv", "EFLM4010A", 122, kPower10}, kPlane, 1100, 35, 42, 5, kNo, kNo, kNo, 0.04, 2.10, 10, 42, 450, 2, 3},
    Motor{{"E-flite", "Power 15 950Kv", "EFLM4015A", 152, kEflite}, kPlane, 950, 35, 50, 5, kNo, kNo, kNo, 0.03, 2.00, 10, 42, 425, 3, 4},
    Motor{{"E-flite", "Power 25 870Kv", "EFLM4025A", 190, kEflite}, kPlane, 870, 35, 54, 5, kNo, kNo, kNo, 0.03, 2.40, 10, 44, 550, 3, 4},
    Motor{{"E-flite", "Power 32 770Kv", "EFLM4032A", 200, kEflite}, kPlane, 770, 42, 50, 5, kNo, kNo, kNo, 0.02, 2.40, kNo, 60, 700, 3, 4},
    Motor{{"E-flite", "Power 46 670Kv", "EFLM4046A", 290, kEflite}, kPlane, 670, 50, 55, 6, kNo, kNo, kNo, 0.04, 3.90, 10, 55, 800, 4, 5},
    Motor{{"E-flite", "Power 60 400Kv", "EFLM4060A", 380, kEflite}, kPlane, 400, 50, 62, 6, kNo, kNo, kNo, 0.06, 2.70, kNo, 60, 1200, 5, 7},
    Motor{{"E-flite", "Power 110 295Kv", "EFLM4110A", 490, kEflite}, kPlane, 295, 63, 54, 8, kNo, kNo, kNo, 0.03, 1.30, kNo, 65, 1900, 8, 9},
    Motor{{"E-flite", "Power 160 260Kv", "EFLM4160A", 650, kEflite}, kPlane, 260, 63, 64, 8, kNo, kNo, kNo, 0.02, 1.60, kNo, 75, 2500, 9, 10},
    // Its page says 300 W, which 15 A and four cells do not give, so the power is left out.
    Motor{{"SunnySky", "X2212 980KV", "", 58.5, kX2212}, kPlane, 980, 27.5, 30, 3.175, kNo, kNo, kNo, 0.133, 0.3, 10, 15, kNo, 2, 4},
    Motor{{"SunnySky", "X2212 1250KV", "", 58, kX2212}, kPlane, 1250, 27.5, 30, 3.175, kNo, kNo, kNo, 0.079, 0.6, 10, 25, 390, 2, 4},
    Motor{{"SunnySky", "X2212 1400KV", "", 59, kX2212}, kPlane, 1400, 27.5, 30, 3.175, kNo, kNo, kNo, 0.065, 0.9, 10, 28, 365, 2, 4},
    Motor{{"SunnySky", "X2212 2450KV", "", 57, kX2212}, kPlane, 2450, 27.5, 30, 3.175, kNo, kNo, kNo, 0.032, 1.6, 10, 40, 450, 2, 3},
    Motor{{"SunnySky", "X2216 880KV", "SS-X2216-S-880", 72, kX2216}, kPlane, 880, 27.5, 34, 3.175, kNo, kNo, kNo, 0.117, 0.5, 10, 20, 320, 2, 4},
    Motor{{"SunnySky", "X2216 1100KV", "", 72, kX2216}, kPlane, 1100, 27.5, 34, 3.175, kNo, kNo, kNo, 0.073, 0.9, 10, 24, 385, 2, 4},
    Motor{{"SunnySky", "X2216 1250KV", "", 72, kX2216}, kPlane, 1250, 27.5, 34, 3.175, kNo, kNo, kNo, 0.063, 1.1, 10, 28, 392, 2, 4},
    Motor{{"SunnySky", "X2216 1400KV", "", 72, kX2216}, kPlane, 1400, 27.5, 34, 3.175, kNo, kNo, kNo, 0.055, 1.3, 10, 33, 540, 2, 4},
    Motor{{"SunnySky", "X2216 2400KV", "", 67, kX2216}, kPlane, 2400, 27.5, 34, 3.175, kNo, kNo, kNo, 0.029, 1.7, 10, 40, 710, 3, 4},
    Motor{{"SunnySky", "X2814 V3 900KV", "SS-XV3-X2814-900", 108, kX2814Low}, kPlane, 900, 35, 36, kNo, kNo, kNo, kNo, 0.0336, 1.2, 10, 50, 680, 3, 4},
    Motor{{"SunnySky", "X2814 V3 1250KV", "SS-XV3-X2814-1250", 110, kX2814High}, kPlane, 1250, 35, 36, kNo, kNo, kNo, kNo, 0.0213, 1.7, 10, 55, 815, 3, 4},
};

constexpr std::array kGearMotors{
    GearMotor{{"Pololu", "20Dx43L 25:1 12V", "3474", 44, "https://www.pololu.com/product/3474/specs"}, 25, 12, 550, 1.9, 1.6, 20, 20, true, 16, 43.2, 4, 18},
};
// clang-format on

} // namespace

std::span<const Motor> Motors() {
    return kMotors;
}

std::span<const GearMotor> GearMotors() {
    return kGearMotors;
}

} // namespace spark3d::hobby
