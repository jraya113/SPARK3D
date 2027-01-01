// Electronics that fly along: flight controllers, receivers, GPS, cameras, and altimeters.
#include "spark3d/hobby/hobby_parts.hpp"

#include <array>
#include <optional>
#include <span>

namespace spark3d::hobby {

namespace {

constexpr auto kBare = BoardForm::Bare;
constexpr std::nullopt_t kNo = std::nullopt; // Not published

constexpr std::string_view kO4 = "https://www.dji.com/o4-air-unit/specs";

// clang-format off
constexpr std::array kBoards{
    Board{{"SpeedyBee", "F405 V4", "", 10.5, "https://oscarliang.com/speedybee-f405-v4/"}, BoardKind::FlightController, kBare, {41.6, 39.4, 7.8}, "3S to 6S", "STM32F405, gyro ICM42688P", 30.5, 4},
    Board{{"Matek", "H743-SLIM V3", "H743-SLIM V3", 7, "https://www.getfpv.com/mateksys-h743-slim-v3-flight-controller.html"}, BoardKind::FlightController, kBare, {36, 36, 5}, "6 to 36 V", "STM32H743", 30.5, 4},
    Board{{"Matek", "H743-WING V3", "H743-WING V3", 30, "https://www.getfpv.com/mateksys-h743-wing-v3-flight-controller.html"}, BoardKind::FlightController, kBare, {54, 36, 13}, "", "STM32H743, for airplanes", 30.5, 4},
    Board{{"Holybro", "Pixhawk 6C Mini", "", 39.2, "https://docs.px4.io/main/en/flight_controller/pixhawk6c_mini.html"}, BoardKind::FlightController, BoardForm::Case, {53.3, 39, 16.2}, "4.9 to 5.5 V", "STM32H743"},

    Board{{"RadioMaster", "RP4TD", "RP4TD", 1.4, "https://radiomasterrc.com/collections/rp-series-receivers/products/rp4td-expresslrs-2-4ghz-diversity-receiver"}, BoardKind::Receiver, kBare, {23.7, 16.3, 4.0}, "4.5 to 12 V", "ExpressLRS 2.4 GHz, two receivers"},
    Board{{"RadioMaster", "RP4TD-M", "RP4TD-M", 1.0, "https://radiomasterrc.com/collections/rp-series-receivers/products/rp4td-m-expresslrs-2-4ghz-mini-true-diversity-receiver"}, BoardKind::Receiver, kBare, {18.1, 16.0, kNo}, "5 V", "ExpressLRS 2.4 GHz, two receivers"},
    Board{{"BETAFPV", "ELRS Nano", "", 0.7, "https://betafpv.com/products/elrs-nano-receiver"}, BoardKind::Receiver, kBare, {19, 12, kNo}, "5 V", "ExpressLRS 2.4 GHz or 900 MHz"},
    Board{{"FrSky", "R-XSR", "R-XSR", 1.5, "https://www.horusrc.com/en/frsky-r-xsr-ultra-mini-redundancy-receiver.html"}, BoardKind::Receiver, kBare, {16, 11, 5.4}, "3 to 10 V", "2.4 GHz, 16 channels"},
    Board{{"FrSky", "Archer Plus SR8", "", 9.8, "https://lindinger.at/en/RC-Electronics/RC-Systems/Receivers/FrSky-Receiver-Archer-Plus-SR8-2-4Ghz/9796186"}, BoardKind::Receiver, BoardForm::Case, {54, 20, 10}, "3.5 to 10 V", "2.4 GHz, 8 servos, with a gyro"},
    Board{{"Spektrum", "AR620", "SPMAR620", 8, "https://horizonhobby.com/ar620-6-channel-sport-receiver-spmar620"}, BoardKind::Receiver, BoardForm::Case, {32.1, 26.4, 17.9}, "3.5 to 9 V", "DSMX 2.4 GHz, 6 channels"},
    Board{{"Spektrum", "AR630", "SPMAR630", 10, "https://www.lindinger.at/en/RC-Electronics/RC-Systems/Receivers/SPEKTRUM-AR630-6-Kanal-DSM-X-AS3X-SAFE-Receiver/9780513"}, BoardKind::Receiver, BoardForm::Case, {47, 25, 13}, "", "DSMX 2.4 GHz, 6 channels, with a gyro"},

    Board{{"Holybro", "M10 GPS", "12042", 32, "https://holybro.com/products/m10-gps"}, BoardKind::Gps, BoardForm::RoundCase, {14.4, 50, 50}, "4.7 to 5.2 V", "u-blox M10, with a compass"},
    Board{{"Holybro", "Micro M10 GPS", "12097", 16, "https://holybro.com/products/micro-m10-m9n-gps"}, BoardKind::Gps, BoardForm::Case, {34, 28, 11}, "4.7 to 5.2 V", "u-blox M10, with a compass, in its case"},
    Board{{"Matek", "M10Q-5883", "M10Q-5883", 8, "https://flymod.net/en/item/matek_gnss-m10q-5883"}, BoardKind::Gps, kBare, {20, 20, 12.4}, "4 to 9 V", "u-blox M10, with a compass"},

    Board{{"RunCam", "Phoenix 2", "PHOENIX2-SL", 9, "https://runcam.com/products/runcam-phoenix-2"}, BoardKind::Camera, BoardForm::Camera, {19, 19, 19}, "5 to 36 V", "Analog, 1000 TVL, 155 degrees wide"},
    Board{{"DJI", "O4 Camera", "", kNo, kO4}, BoardKind::Camera, BoardForm::Camera, {13.44, 12.36, 16.5}, "", "Camera and video unit together weigh 8.2 g"},
    Board{{"DJI", "O4 Pro Camera", "", kNo, kO4}, BoardKind::Camera, BoardForm::Camera, {25.55, 20, 23.3}, "", "Camera and video unit together weigh 32 g"},
    Board{{"DJI", "O4 Air Unit", "", 5.1, kO4}, BoardKind::VideoUnit, kBare, {30, 30, 6}, "", "Without its camera"},
    Board{{"DJI", "O4 Air Unit Pro", "", 15.6, kO4}, BoardKind::VideoUnit, BoardForm::Case, {33.5, 33.5, 13}, "", "Without its camera"},

    Board{{"Holybro", "Remote ID Module, board", "", 4, "https://docs.holybro.com/radio/remote-id/overview-and-spec.md"}, BoardKind::RemoteId, kBare, {35.3, 23.5, kNo}, "5 V", "Needs a flight controller with ArduPilot or PX4"},
    Board{{"Holybro", "Remote ID Module, case", "", 27.5, "https://docs.holybro.com/radio/remote-id/overview-and-spec.md"}, BoardKind::RemoteId, BoardForm::Case, {38, 26.5, 11.5}, "5 V", "Needs a flight controller with ArduPilot or PX4. Weight with the antenna"},

    Board{{"PerfectFlite", "StratoLoggerCF", "", 10.8, "https://dept.aem.umn.edu/~./faculty/flaten/Rocketry_Remote_Lessons_Fall_2021/StratoLoggerCF_info.pdf"}, BoardKind::Altimeter, kBare, {50.8, 21.3, 12.7}, "9 V battery", "Two charges, up to 100,000 ft"},
    Board{{"Featherweight", "Raven4", "", 6.6, "https://dept.aem.umn.edu/~./faculty/flaten/Rocketry_Remote_Lessons_Fall_2021/Raven4_user_manual_2020aug15.pdf"}, BoardKind::Altimeter, kBare, {45.0, 20.1, 12.7}, "3.8 to 16 V", "Four charges, up to 100,000 ft"},
    Board{{"Altus Metrum", "EasyMini 3.0", "", 6.5, "https://altusmetrum.org/EasyMini/"}, BoardKind::Altimeter, kBare, {38.1, 20.3, kNo}, "3.7 to 12 V", "Two charges, up to 100,000 ft"},
    Board{{"Missile Works", "RRC3+", "EL-RRC3+", 14, "https://locprecision.com/products/missile-works-rrc3"}, BoardKind::Altimeter, kBare, {65, 25.5, kNo}, "3.5 to 10 V", "Three outputs, usually up to 40,000 ft"},
    Board{{"Missile Works", "RRC3 Sport", "", 17, "https://giantleaprocketry.com/products/missleworks-rrc3"}, BoardKind::Altimeter, kBare, {99.5, 23.5, kNo}, "3.5 to 10 V", "Three outputs, up to 40,000 ft"},
    Board{{"Eggtimer Rocketry", "Quantum", "", 12, "https://eggtimerrocketry.com/eggtimer-quantum/"}, BoardKind::Altimeter, kBare, {66, 25, kNo}, "", "Two charges, up to 60,000 ft, set up over WiFi"},
    Board{{"Eggtimer Rocketry", "Quark", "", 7, "https://eggtimerrocketry.com/eggtimer-quark/"}, BoardKind::Altimeter, kBare, {44, 17.75, kNo}, "6 to 15 V", "Two charges, a kit to solder"},

    Board{{"Schurter", "0033.4504", "0033.4504", kNo, "https://uk.rs-online.com/web/p/rotary-switches/8650155"}, BoardKind::Switch, BoardForm::RoundCase, {25.8, 15.2, 15.2}, "", "Turned with a screwdriver, for two wires, 6.3 A"},

    Board{{"Bambu Lab", "CyberBrick Receiver Shield", "XA004", 6, "https://eu.store.bambulab.com/en-pl/products/remote-control-receiver-shield-1pcs"}, BoardKind::RemoteControl, kBare, {30, 29, kNo}, "7.4 to 12.6 V", "Two motors, four servos, two lamps, 3 A"},
};
// clang-format on

} // namespace

std::span<const Board> Boards() {
    return kBoards;
}

} // namespace spark3d::hobby
