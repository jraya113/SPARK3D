#include "device_program.hpp"

#include "spark3d/electronics/circuit.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace spark3d::electronics;

/// A component whose pins are given as number, name and connection.
Component Part(std::string reference, std::string value, std::vector<std::vector<std::string>> pins, std::string package = {}) {
    Component c;
    c.reference = std::move(reference);
    c.value = std::move(value);
    c.package = std::move(package);
    for (auto& pin : pins) {
        c.pins.push_back({pin[0], pin[1], pin[2], {}});
    }
    return c;
}

Component Two(std::string reference, std::string value, std::string a, std::string b, std::string package = {}) {
    return Part(std::move(reference), std::move(value), {{"1", "", std::move(a)}, {"2", "", std::move(b)}}, std::move(package));
}

Device Board(std::vector<Component> components) {
    Device d;
    d.name = "Test";
    d.components = std::move(components);
    return d;
}

TEST(CircuitTest, ReadsComponentValues) {
    const std::vector<std::pair<const char*, double>> good{
        {"10k", 1e4},       {"4k7", 4700.0},   {"4R7", 4.7},      {"R47", 0.47},          {"100R", 100.0},  {"1M", 1e6},
        {"220 Ohm", 220.0}, {"0.1", 0.1},      {"5,1K", 5100.0},  {"100nF", 1e-7},        {"4u7", 4.7e-6},  {"100nF/50V", 1e-7},
        {"22 pF", 2.2e-11}, {"100µF", 1e-4},   {"10µH", 1e-5},    {"2.2meg", 2.2e6},      {"10k 1%", 1e4},  {"47Ω", 47.0},
        {"0", 0.0},         {"10m", 0.01},     {"220uF", 2.2e-4}, {"100n_0603", 1e-7}};
    for (const auto& [text, expected] : good) {
        const auto value = ParseQuantity(text);
        ASSERT_TRUE(value.has_value()) << text;
        EXPECT_NEAR(*value, expected, expected * 1e-9) << text;
    }
    for (const char* text : {"", "R", "LED", "k", "10k7k", "1.5k2", "~", "ATmega328P", "DNP", "."}) {
        EXPECT_FALSE(ParseQuantity(text).has_value()) << text;
    }
}

TEST(CircuitTest, SuggestsGroundAndSupplies) {
    const auto device = Board({Two("R1", "1k", "+12V", "GND"), Two("R2", "1k", "/power/+3V3", "GND"), Two("R3", "1k", "-5V", "AGND"),
                               Part("U1", "7805", {{"1", "VI", "+12V"}, {"2", "GND", "GND"}, {"3", "VO", "VCC"}}), Two("R4", "1k", "D12", "RX5")});
    const auto setup = SuggestSetup(device);
    EXPECT_EQ(setup.ground, "GND");
    ASSERT_EQ(setup.supplies.size(), 3u); // VCC comes from the regulator
    const auto volts = [&setup](const std::string& net) {
        const auto it = std::ranges::find(setup.supplies, net, &Supply::net);
        return it == setup.supplies.end() ? 0.0 : it->volts;
    };
    EXPECT_DOUBLE_EQ(volts("+12V"), 12.0);
    EXPECT_DOUBLE_EQ(volts("/power/+3V3"), 3.3);
    EXPECT_DOUBLE_EQ(volts("-5V"), -5.0);

    const auto back = ParseCircuitSetup(Serialize(setup));
    ASSERT_TRUE(back) << back.error;
    EXPECT_EQ(Serialize(back.value), Serialize(setup));
    EXPECT_FALSE(ParseCircuitSetup("{}"));
    EXPECT_FALSE(ParseCircuitSetup("["));
}

TEST(CircuitTest, SetupThatMakesNoSenseIsRefused) {
    const auto device = Board({Two("R1", "1k", "VCC", "GND")});
    EXPECT_FALSE(BuildCircuit(device, {"", {}, 0.01}));
    EXPECT_FALSE(BuildCircuit(device, {"GND", {{"GND", 5.0}}, 0.01}));
    EXPECT_FALSE(BuildCircuit(device, {"GND", {{"Other", 5.0}}, 0.01}));
    EXPECT_FALSE(BuildCircuit(device, {"GND", {{"VCC", 5.0}, {"VCC", 3.0}}, 0.01}));
    EXPECT_FALSE(BuildCircuit(device, {"GND", {{"VCC", 5.0}}, 0.0}));
    EXPECT_FALSE(BuildCircuit(device, {"GND", {{"VCC", NAN}}, 0.01}));
    EXPECT_TRUE(BuildCircuit(device, {"GND", {{"VCC", 5.0}}, 0.01}));
}

TEST(CircuitTest, ComponentsWithoutAModelAreNamed) {
    const auto circuit = BuildCircuit(
        Board({Two("R1", "secret", "VCC", "GND"), Two("C1", "100", "VCC", "GND"), Part("U1", "ESP32", {{"1", "GND", "GND"}}),
               Two("SW1", "Reset", "VCC", "GND"), Two("R2", "10k DNP", "VCC", "GND"), Part("H1", "Hole", {}), Two("R3", "1k", "VCC", "GND"),
               Part("Q1", "Unknown", {{"1", "B", "VCC"}, {"2", "E", "GND"}, {"3", "C", "VCC"}}), Two("D1", "LED", "GND", "VCC")}),
        {"GND", {}, 0.01});
    ASSERT_TRUE(circuit) << circuit.error;
    std::vector<std::string> names;
    for (const auto& item : circuit.value.leftOut) {
        names.push_back(item.reference);
        EXPECT_FALSE(item.reason.empty());
    }
    EXPECT_EQ(names, (std::vector<std::string>{"R1", "C1", "U1", "SW1", "R2", "Q1"}));
    ASSERT_EQ(circuit.value.assumptions.size(), 1u); // The color of the LED
}

TEST(FirmwareTest, HexFileIsReadAndDamageIsNoticed) {
    const auto program = ReadIntelHex(kDeviceProgram);
    ASSERT_TRUE(program) << program.error;
    EXPECT_EQ(program.value.size(), 462u);

    // Two records, the second one 64 KB further on, with the line ends of Windows.
    const auto distant = ReadIntelHex(":020000000102FB\r\n:020000040001F9\r\n:0100000003FC\r\n:00000001FF\r\n");
    ASSERT_TRUE(distant) << distant.error;
    ASSERT_EQ(distant.value.size(), 65537u);
    EXPECT_EQ(distant.value[1], 2);
    EXPECT_EQ(distant.value[2], 0xFF);
    EXPECT_EQ(distant.value[65536], 3);

    std::string changed = kDeviceProgram;
    changed[12] = changed[12] == '0' ? '1' : '0';
    EXPECT_FALSE(ReadIntelHex(changed));
    EXPECT_FALSE(ReadIntelHex(std::string(kDeviceProgram).substr(0, 200)));
    for (const char* text : {"", "hello", ":", ":00000001FF", ":020000000102FB\n", ":02000000010G5B\n:00000001FF"}) {
        EXPECT_FALSE(ReadIntelHex(text)) << text;
    }
}

Component Chip(std::vector<std::vector<std::string>> pins) {
    pins.push_back({"7", "VCC", "VCC"});
    pins.push_back({"8", "GND", "GND"});
    return Part("U1", "ATmega328P-PU", std::move(pins));
}

TEST(FirmwareTest, ChipsAndTheirClockAreFound) {
    const auto device = Board({Chip({{"9", "XTAL1/PB6", "X1"}, {"10", "XTAL2/PB7", "X2"}}), Two("Y1", "12 MHz", "X1", "X2"),
                               Part("U2", "ATtiny85-20PU", {{"4", "GND", "GND"}}), Part("U3", "ESP32", {}), Two("Y2", "20MHz", "A", "B")});
    const auto chips = FindProgrammable(device);
    ASSERT_EQ(chips.size(), 2u);
    EXPECT_EQ(chips[0].reference, "U1");
    EXPECT_EQ(chips[0].chip, "atmega328p");
    EXPECT_DOUBLE_EQ(chips[0].hertz, 12e6);
    EXPECT_EQ(chips[1].chip, "attiny85");
    EXPECT_DOUBLE_EQ(chips[1].hertz, 8e6);
}

TEST(FirmwareTest, ProgramIsKeptInTheSetup) {
    const CircuitSetup setup{"GND", {{"VCC", 5.0}}, 0.01, {{"U1", "blink.hex", kDeviceProgram, 16e6}}};
    const auto back = ParseCircuitSetup(Serialize(setup));
    ASSERT_TRUE(back) << back.error;
    ASSERT_EQ(back.value.firmware.size(), 1u);
    EXPECT_EQ(back.value.firmware[0].name, "blink.hex");
    EXPECT_EQ(back.value.firmware[0].hex, kDeviceProgram);
    EXPECT_DOUBLE_EQ(back.value.firmware[0].hertz, 16e6);
}

TEST(FirmwareTest, ChipWithoutProgramIsLeftOutAndBadOnesAreRefused) {
    const auto device = Board({Chip({}), Two("R1", "1k", "VCC", "GND")});
    const auto without = BuildCircuit(device, {"GND", {{"VCC", 5.0}}, 0.01});
    ASSERT_TRUE(without) << without.error;
    ASSERT_EQ(without.value.leftOut.size(), 1u);
    EXPECT_NE(without.value.leftOut[0].reason.find("no program"), std::string::npos);
    EXPECT_FALSE(BuildCircuit(device, {"GND", {{"VCC", 5.0}}, 0.01, {{"U1", "a.hex", "nothing", 16e6}}}));
    EXPECT_FALSE(BuildCircuit(device, {"GND", {{"VCC", 5.0}}, 0.01, {{"U1", "a.hex", kDeviceProgram, 0.0}}}));
}

TEST(CircuitTest, MissingProgramIsReported) {
    const auto result = RunCircuit("no-such-program", {});
    EXPECT_FALSE(result);
    EXPECT_NE(result.error.find("missing"), std::string::npos) << result.error;
}

#ifdef SPARK3D_CIRCUIT_PROGRAM
CircuitResult Simulate(std::vector<Component> components, std::vector<Supply> supplies, double seconds = 0.01) {
    const auto circuit = BuildCircuit(Board(std::move(components)), {"GND", std::move(supplies), seconds});
    EXPECT_TRUE(circuit) << circuit.error;
    EXPECT_TRUE(circuit.value.leftOut.empty()) << circuit.value.leftOut.front().reference << ": " << circuit.value.leftOut.front().reason;
    auto result = RunCircuit(SPARK3D_CIRCUIT_PROGRAM, circuit.value);
    EXPECT_TRUE(result) << result.error;
    return std::move(result.value);
}

double Last(const CircuitResult& result, const std::string& net) {
    const auto it = result.volts.find(net);
    return it == result.volts.end() || it->second.empty() ? NAN : it->second.back();
}

PartResult Find(const CircuitResult& result, const std::string& reference) {
    const auto it = std::ranges::find(result.parts, reference, &PartResult::reference);
    EXPECT_NE(it, result.parts.end()) << reference;
    return it == result.parts.end() ? PartResult{} : *it;
}

TEST(CircuitSimulationTest, DividerFollowsOhmsLawAndHeatIsCheckedAgainstTheSize) {
    const auto result =
        Simulate({Two("R1", "100", "VCC", "MID", "Resistor_SMD:R_0603"), Two("R2", "300", "MID", "GND", "Resistor_SMD:R_1206")}, {{"VCC", 12.0}});
    EXPECT_NEAR(Last(result, "MID"), 9.0, 0.003);
    EXPECT_NEAR(Find(result, "R1").peakCurrent, 0.03, 1e-5);
    EXPECT_NEAR(Find(result, "R1").averagePower.value_or(0), 0.09, 0.001);
    EXPECT_FALSE(Find(result, "R1").overLimit); // 0.09 of 0.1 W
    EXPECT_NEAR(Find(result, "R2").averagePower.value_or(0), 0.27, 0.002);
    EXPECT_TRUE(Find(result, "R2").overLimit); // 0.27 of 0.25 W
    EXPECT_NEAR(Find(result, "VCC").averagePower.value_or(0), 0.36, 0.002);
}

TEST(CircuitSimulationTest, CapacitorChargesWithItsTimeConstant) {
    const auto result = Simulate({Two("R1", "1k", "VCC", "OUT"), Two("C1", "1uF/6.3V", "OUT", "GND")}, {{"VCC", 10.0}}, 0.01);
    const auto& volts = result.volts.at("OUT");
    const auto at = static_cast<std::size_t>(std::ranges::lower_bound(result.seconds, 0.001) - result.seconds.begin());
    EXPECT_NEAR(volts[at], 10.0 * (1.0 - std::exp(-result.seconds[at] / 0.001)), 0.05);
    EXPECT_NEAR(Last(result, "OUT"), 10.0, 0.01);
    EXPECT_TRUE(Find(result, "C1").overLimit); // 10 V on a 6.3 V part
}

TEST(CircuitSimulationTest, LedGetsTheCurrentItsResistorAllows) {
    const auto led = [](const char* resistor) {
        return Simulate({Two("R1", resistor, "VCC", "A"), Part("D1", "RED LED", {{"1", "K", "GND"}, {"2", "A", "A"}})}, {{"VCC", 5.0}});
    };
    const auto normal = led("330");
    EXPECT_NEAR(Find(normal, "D1").peakCurrent, (5.0 - 1.9) / 330.0, 3e-4);
    EXPECT_FALSE(Find(normal, "D1").overLimit);
    EXPECT_TRUE(Find(led("47"), "D1").overLimit);
}

TEST(CircuitSimulationTest, RegulatorHoldsItsVoltageAndTakesTheCurrentFromItsInput) {
    const auto regulator = [](double volts) {
        return Simulate({Part("U1", "LM7805", {{"1", "VI", "VIN"}, {"2", "GND", "GND"}, {"3", "VO", "+5V"}}), Two("C1", "10uF", "+5V", "GND"),
                         Two("R1", "50", "+5V", "GND")},
                        {{"VIN", volts}}, 0.1);
    };
    const auto normal = regulator(12.0);
    EXPECT_NEAR(Last(normal, "+5V"), 5.0, 0.01);
    EXPECT_NEAR(Find(normal, "U1").averagePower.value_or(0), 0.7, 0.02); // (12 V - 5 V) * 0.1 A
    EXPECT_NEAR(Last(regulator(5.0), "+5V"), 3.3, 0.05);                 // Too little to work with
}

TEST(CircuitSimulationTest, TransistorsSwitch) {
    const auto lamp = [](double gate) {
        return Simulate({Two("R1", "100", "VCC", "D"), Part("Q1", "2N7000", {{"1", "S", "GND"}, {"2", "G", "IN"}, {"3", "D", "D"}}),
                         Two("R2", "1k", "VCC", "C"), Two("R3", "10k", "IN", "B"),
                         Part("Q2", "BC547", {{"1", "C", "C"}, {"2", "B", "B"}, {"3", "E", "GND"}}), Two("R4", "1k", "C2", "GND"),
                         Two("R5", "10k", "IN", "B2"), Part("Q3", "BC557", {{"1", "C", "C2"}, {"2", "B", "B2"}, {"3", "E", "VCC"}})},
                        {{"VCC", 5.0}, {"IN", gate}});
    };
    const auto on = lamp(5.0);
    EXPECT_LT(Last(on, "D"), 0.5);
    EXPECT_LT(Last(on, "C"), 0.3);
    EXPECT_LT(Last(on, "C2"), 0.1);
    const auto off = lamp(0.001);
    EXPECT_GT(Last(off, "D"), 4.9);
    EXPECT_GT(Last(off, "C"), 4.9);
    EXPECT_GT(Last(off, "C2"), 4.7);
    EXPECT_GT(Find(off, "Q3").peakCurrent, 0.004);
}

TEST(CircuitSimulationTest, AmplifierAmplifiesUntilItsSupplyEnds) {
    const auto amplifier = [](double in) {
        return Simulate({Part("U1", "LM358", {{"1", "", "OUT"}, {"2", "-", "FB"}, {"3", "+", "IN"}, {"4", "V-", "GND"}, {"5", "+", "OUT"},
                                              {"6", "-", "FOLLOW"}, {"7", "", "FOLLOW"}, {"8", "V+", "VCC"}}),
                         Two("R1", "9k", "OUT", "FB"), Two("R2", "1k", "FB", "GND")},
                        {{"VCC", 12.0}, {"IN", in}});
    };
    const auto normal = amplifier(0.5);
    EXPECT_NEAR(Last(normal, "OUT"), 5.0, 0.01);
    EXPECT_NEAR(Last(normal, "FOLLOW"), 5.0, 0.01);
    EXPECT_NEAR(Last(amplifier(2.0), "OUT"), 10.6, 0.1);
}

TEST(CircuitSimulationTest, ZenerDiodeLimitsTheVoltage) {
    const auto result = Simulate({Two("R1", "1k", "VCC", "Z"), Part("D1", "BZX84C5V1", {{"1", "K", "Z"}, {"2", "A", "GND"}})}, {{"VCC", 12.0}});
    EXPECT_NEAR(Last(result, "Z"), 5.1, 0.1);
}

TEST(CircuitSimulationTest, PartWithoutConnectionDoesNotStopTheSimulation) {
    const auto result = Simulate({Two("R1", "1k", "VCC", ""), Two("C1", "1uF", "A", "B"), Two("L1", "10uH", "VCC", "GND2"), Two("R2", "1k", "GND2", "GND")},
                                 {{"VCC", 5.0}});
    EXPECT_NEAR(Last(result, "GND2"), 5.0, 0.01);
    EXPECT_NEAR(Find(result, "R1").peakCurrent, 0.0, 1e-6);
}

/// How often a connection changes between low and high.
int Changes(const CircuitResult& result, const std::string& net) {
    int count = 0;
    bool wasHigh = false;
    for (const double v : result.volts.at(net)) {
        if (wasHigh ? v < 1.0 : v > 4.0) {
            wasHigh = !wasHigh;
            ++count;
        }
    }
    return count;
}

CircuitResult RunFirmware(std::vector<Component> components, std::vector<Supply> supplies, double seconds) {
    const auto circuit = BuildCircuit(Board(std::move(components)), {"GND", std::move(supplies), seconds, {{"U1", "test.hex", kDeviceProgram, 16e6}}});
    EXPECT_TRUE(circuit) << circuit.error;
    EXPECT_TRUE(circuit.value.leftOut.empty()) << circuit.value.leftOut.front().reason;
    auto result = RunCircuit(SPARK3D_CIRCUIT_PROGRAM, circuit.value);
    EXPECT_TRUE(result) << result.error;
    return std::move(result.value);
}

TEST(FirmwareSimulationTest, ProgramAndCircuitActOnEachOther) {
    const auto run = [](const char* button) {
        return RunFirmware({Chip({{"19", "PB5", "LED"}, {"12", "PD6", "PWM"}, {"23", "PC0", "SENSE"}, {"11", "PD5", "FULL"}, {"4", "PD2", "BUTTON"},
                                  {"14", "PB0", "OUT"}, {"3", "PD1/TXD", "TX"}}),
                            Two("R1", "330", "LED", "A"), Part("D1", "RED LED", {{"1", "K", "GND"}, {"2", "A", "A"}}), Two("R2", "1k", "PWM", "SENSE"),
                            Two("C1", "1uF", "SENSE", "GND"), Two("R3", "10k", "FULL", "GND"), Two("R4", button, "BUTTON", "GND"),
                            Two("R5", "10k", "OUT", "GND"), Two("R6", "10k", "TX", "GND")},
                           {{"VCC", 5.0}}, 0.03);
    };
    const auto up = run("10M");
    EXPECT_NEAR(Last(up, "SENSE"), 2.5, 0.1); // The program holds it, through the circuit and back.
    EXPECT_NEAR(Changes(up, "LED"), 29, 1);   // Every millisecond
    EXPECT_NEAR(Find(up, "D1").peakCurrent, 3.1 / 355.0, 5e-4);
    EXPECT_GT(Last(up, "FULL"), 4.9);
    EXPECT_GT(Last(up, "BUTTON"), 4.5); // Through the resistor in the chip
    EXPECT_LT(Last(up, "OUT"), 0.1);
    ASSERT_TRUE(up.serial.contains("U1"));
    EXPECT_EQ(up.serial.at("U1"), "ready\n");
    EXPECT_TRUE(up.notes.empty());
    EXPECT_LE(up.seconds.size(), 20001u);

    const auto pressed = run("10");
    EXPECT_LT(Last(pressed, "BUTTON"), 0.1);
    EXPECT_GT(Last(pressed, "OUT"), 4.5);
}

TEST(FirmwareSimulationTest, OverloadedPinIsFound) {
    const auto result = RunFirmware({Chip({{"11", "PD5", "FULL"}}), Two("R1", "10", "FULL", "GND")}, {{"VCC", 5.0}}, 0.002);
    EXPECT_TRUE(std::ranges::any_of(result.parts, [](const PartResult& p) { return p.reference == "U1" && p.overLimit; }));
}

TEST(FirmwareSimulationTest, ChipWithoutPowerDoesNothing) {
    const auto result = RunFirmware({Chip({{"11", "PD5", "FULL"}}), Two("R1", "10k", "FULL", "GND")}, {{"VCC", 1.5}}, 0.002);
    EXPECT_NEAR(Last(result, "FULL"), 0.0, 0.01);
    EXPECT_TRUE(result.serial.empty());
}

TEST(FirmwareSimulationTest, ArduinoBoardIsSuppliedThroughItsRegulator) {
    auto board = Part("U1", "Arduino_UNO_R3", {{"1", "NC", ""}, {"2", "IOREF", ""}, {"3", "~{RESET}", ""}, {"4", "3V3", "LOW"}, {"5", "+5V", "+5V"},
                                              {"6", "GND", "GND"}, {"8", "VIN", "VIN"}, {"9", "A0", "SENSE"}, {"21", "D6", "PWM"}, {"20", "D5", ""},
                                              {"28", "D13", "LED"}, {"17", "D2", ""}});
    const auto result = RunFirmware({board, Two("R1", "1k", "LED", "GND"), Two("R2", "1k", "PWM", "SENSE"), Two("C1", "1uF", "SENSE", "GND"),
                                     Two("R3", "1k", "+5V", "GND"), Two("R4", "1k", "LOW", "GND")},
                                    {{"VIN", 9.0}}, 0.03);
    EXPECT_NEAR(Last(result, "+5V"), 5.0, 0.05);
    EXPECT_NEAR(Last(result, "LOW"), 3.3, 0.05);
    EXPECT_NEAR(Last(result, "SENSE"), 2.5, 0.1);
    EXPECT_NEAR(Changes(result, "LED"), 29, 1);
}

TEST(CircuitSimulationTest, ErrorOfTheSimulatorIsReported) {
    Circuit broken;
    broken.netlist = {"* broken", "r1 a 0 1k", "x1 a 0 nothing", ".tran 1u 1m", ".end"};
    const auto result = RunCircuit(SPARK3D_CIRCUIT_PROGRAM, broken);
    EXPECT_FALSE(result);
    EXPECT_NE(result.error.find("could not be simulated"), std::string::npos) << result.error;
}
#endif

} // namespace
