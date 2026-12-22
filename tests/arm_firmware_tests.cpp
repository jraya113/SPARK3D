#include "arm_programs.hpp"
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

/// A component whose pins are given as name and connection.
Component Part(std::string reference, std::string value, const std::vector<std::pair<std::string, std::string>>& pins) {
    Component c;
    c.reference = std::move(reference);
    c.value = std::move(value);
    for (const auto& [name, net] : pins) {
        c.pins.push_back({std::to_string(c.pins.size() + 1), name, net, {}});
    }
    return c;
}

Component Two(std::string reference, std::string value, std::string a, std::string b) {
    return Part(std::move(reference), std::move(value), {{"", std::move(a)}, {"", std::move(b)}});
}

struct ChipCase {
    const char* value;
    const char* chip;
    const char* program;
    const char* ledPin;
    const char* buttonPin;
    const char* echoPin;
    const char* analogPin; // Or nothing
    const char* pwmPin;    // Or nothing
};

const ChipCase kCases[] = {
    {"STM32F103C8Tx", "stm32f1", kSTM32F103Program, "PC13", "PB0", "PB1", "PA1", "PA2"},
    {"STM32F407VGTx", "stm32f4", kSTM32F407Program, "PD12", "PB0", "PB1", "PA1", "PA2"},
    {"STM32F746ZGTx", "stm32f7", kSTM32F746Program, "PD12", "PB0", "PB1", "PA1", "PA2"},
    {"STM32F072RBTx", "stm32f0", kSTM32F072Program, "PA5", "PB0", "PB1", "PA1", "PA6"},
    {"STM32G071RBTx", "stm32g0", kSTM32G071Program, "PA5", "PB0", "PB1", "PA1", "PA6"},
    {"nRF52840", "nrf52840", kNRF52840Program, "P0.13", "P0.11", "P1.02", nullptr, nullptr},
    {"FE310-G002", "fe310", kFE310Program, "GPIO_5", "GPIO_9/SPI_CS2", "GPIO_10", nullptr, nullptr},
};

std::vector<Component> Parts(const ChipCase& c, const char* button) {
    std::vector<std::pair<std::string, std::string>> pins{{"VDD", "+3V3"}, {"VSS", "GND"}, {c.ledPin, "LED"}, {c.buttonPin, "BUTTON"}, {c.echoPin, "ECHO"}};
    std::vector<Component> out{Two("R1", "330", "LED", "A"), Part("D1", "RED LED", {{"K", "GND"}, {"A", "A"}}), Two("R2", button, "BUTTON", "GND"),
                               Two("R3", "10k", "ECHO", "GND")};
    if (c.analogPin) {
        pins.emplace_back(c.analogPin, "SENSE");
        pins.emplace_back(c.pwmPin, "PWM");
        out.push_back(Two("R4", "10k", "+3V3", "SENSE"));
        out.push_back(Two("R5", "5k", "SENSE", "GND"));
        out.push_back(Two("R6", "1k", "PWM", "AVERAGE"));
        out.push_back(Two("C1", "2.2uF", "AVERAGE", "GND"));
    }
    out.push_back(Part("U1", c.value, pins));
    return out;
}

CircuitSetup SetupFor(const char* program, double hertz, double seconds) {
    return {"GND", {{"+3V3", 3.3}}, seconds, {{"U1", "test.hex", program, hertz}}};
}

Device Board(std::vector<Component> components) {
    Device d;
    d.name = "Test";
    d.components = std::move(components);
    return d;
}

TEST(ArmFirmwareTest, ChipsAreFoundAndTheirPinsAreInTheCircuit) {
    for (const auto& c : kCases) {
        const auto board = Board(Parts(c, "10M"));
        const auto chips = FindProgrammable(board);
        ASSERT_EQ(chips.size(), 1u) << c.value;
        EXPECT_EQ(chips[0].chip, c.chip);
        EXPECT_TRUE(NeedsRenode(c.chip));
        const auto circuit = BuildCircuit(board, SetupFor(c.program, chips[0].hertz, 0.01));
        ASSERT_TRUE(circuit) << circuit.error;
        ASSERT_EQ(circuit.value.controllers.size(), 1u);
        EXPECT_EQ(circuit.value.controllers[0].pins.size(), c.analogPin ? 5u : 3u) << c.value;
        EXPECT_FALSE(circuit.value.controllers[0].hex.empty());
        EXPECT_GT(circuit.value.controllers[0].interval, 0.0);
        EXPECT_FALSE(BuildCircuit(board, SetupFor(c.program, 1e9, 0.01)));
    }
    EXPECT_FALSE(NeedsRenode("atmega328p"));
}

TEST(ArmFirmwareTest, ProgramOfAnotherChipIsRefused) {
    EXPECT_TRUE(ReadProgramFile(kSTM32F103Program, "stm32f1"));
    EXPECT_TRUE(ReadProgramFile(kDeviceProgram, "atmega328p"));
    for (const auto& [program, chip] : {std::pair{kDeviceProgram, "stm32f1"}, {kNRF52840Program, "stm32f1"}, {kSTM32F103Program, "nrf52840"},
                                        {kSTM32F103Program, "atmega328p"}, {kSTM32F103Program, "fe310"}, {"", "stm32f1"}}) {
        EXPECT_FALSE(ReadProgramFile(program, chip)) << chip;
    }
}

/// A file of the ELF format with one part.
std::string Elf(char machine, std::uint32_t address, const std::string& content) {
    std::string out(52 + 32, '\0');
    out.replace(0, 6, "\x7F" "ELF\x01\x01");
    const auto put = [&out](std::size_t at, std::uint32_t value) {
        for (std::size_t i = 0; i < 4; ++i) {
            out[at + i] = static_cast<char>(value >> (8 * i) & 0xFF);
        }
    };
    out[18] = machine;
    put(28, 52);
    out[42] = 32;
    out[44] = 1;
    put(52, 1);
    put(56, 84);
    put(64, address);
    put(68, static_cast<std::uint32_t>(content.size()));
    return out + content;
}

TEST(ArmFirmwareTest, ElfFilesAreConverted) {
    std::string content("\x00\x10\x00\x20\x09\x00\x00\x08\xFE\xE7", 10);
    const auto hex = ReadProgramFile(Elf(40, 0x08000000, content), "stm32f1");
    ASSERT_TRUE(hex) << hex.error;
    EXPECT_EQ(hex.value, ":020000040800F2\n:0A0000000010002009000008FEE7D0\n:00000001FF\n");
    EXPECT_TRUE(ReadProgramFile(Elf(83, 0, content), "atmega328p"));
    EXPECT_FALSE(ReadProgramFile(Elf(83, 0x810000, content), "atmega328p"));
    EXPECT_FALSE(ReadProgramFile(Elf(40, 0x08000000, content).substr(0, 90), "stm32f1"));
    EXPECT_FALSE(ReadProgramFile(Elf(40, 0x08000000, content).substr(0, 60), "stm32f1"));
}

#ifdef SPARK3D_CIRCUIT_PROGRAM
class ArmFirmwareSimulationTest : public testing::TestWithParam<ChipCase> {
protected:
    void SetUp() override {
        if (FindRenode().empty()) {
            GTEST_SKIP() << "Renode is not installed";
        }
    }

    static CircuitResult Run(std::vector<Component> parts, CircuitSetup setup) {
        const auto circuit = BuildCircuit(Board(std::move(parts)), setup);
        EXPECT_TRUE(circuit) << circuit.error;
        auto result = RunCircuit(SPARK3D_CIRCUIT_PROGRAM, circuit.value, std::chrono::minutes(5));
        EXPECT_TRUE(result) << result.error;
        return std::move(result.value);
    }

    static double Last(const CircuitResult& result, const std::string& net) {
        const auto it = result.volts.find(net);
        return it == result.volts.end() || it->second.empty() ? NAN : it->second.back();
    }

    static int Changes(const CircuitResult& result, const std::string& net) {
        int count = 0;
        bool wasHigh = false;
        for (const double v : result.volts.at(net)) {
            if (wasHigh ? v < 1.0 : v > 2.0) {
                wasHigh = !wasHigh;
                ++count;
            }
        }
        return count;
    }
};

TEST_P(ArmFirmwareSimulationTest, ProgramAndCircuitActOnEachOther) {
    const auto& c = GetParam();
    const double hertz = FindProgrammable(Board(Parts(c, "10M")))[0].hertz;
    // The programs set their milliseconds for this clock.
    const double clock = std::string(c.chip) == "stm32f7" ? 84e6 : std::string(c.chip) == "stm32g0" ? 48e6 : hertz;
    const auto up = Run(Parts(c, "10M"), SetupFor(c.program, clock, 0.012));
    ASSERT_FALSE(up.seconds.empty());
    EXPECT_NEAR(Changes(up, "LED"), 11, 1);
    EXPECT_GT(Last(up, "BUTTON"), 3.0); // Through the resistor in the chip
    EXPECT_GT(Last(up, "ECHO"), 3.0);
    ASSERT_TRUE(up.serial.contains("U1"));
    const auto& text = up.serial.at("U1");
    EXPECT_TRUE(text.starts_with("Ready\n")) << text;
    if (c.analogPin) {
        ASSERT_GE(text.size(), 11u) << text;
        EXPECT_NEAR(std::stoi(text.substr(6)), 4095 / 3, 8) << text;
        EXPECT_NEAR(Last(up, "AVERAGE"), 3.3 / 4.0, 0.06);
    }
    EXPECT_TRUE(std::ranges::none_of(up.parts, &PartResult::overLimit));

    const auto pressed = Run(Parts(c, "10"), SetupFor(c.program, clock, 0.003));
    EXPECT_LT(Last(pressed, "BUTTON"), 0.1);
    EXPECT_LT(Last(pressed, "ECHO"), 0.1);
}

using ArmBoardSimulationTest = ArmFirmwareSimulationTest;

TEST_P(ArmBoardSimulationTest, BoardIsSuppliedFrom5VoltsAndStartsAgainAfterItsPowerWasGone) {
    // The switch takes the power away for a while.
    std::vector<Component> parts{
        Part("U1", "BluePill_STM32F103C", {{"5V", "USB"}, {"3V3", "+3V3"}, {"GND", "GND"}, {"C13", "LED"}, {"B0", "BUTTON"}, {"B1", "ECHO"}}),
        Two("R1", "1k", "LED", "GND"), Two("R2", "10M", "BUTTON", "GND"), Two("R3", "10k", "ECHO", "GND"), Two("R4", "100", "+3V3", "GND"),
        Two("SW1", "SW_Push_Open", "+5V", "USB")};
    const CircuitSetup setup{"GND", {{"+5V", 5.0}}, 0.015, {{"U1", "test.hex", kSTM32F103Program, 72e6}}, {{"SW1", 1.0, 0.005, 0.009}}};
    const auto result = Run(parts, setup);
    ASSERT_FALSE(result.seconds.empty());
    const auto at = [&result](const std::string& net, double seconds) {
        const auto place = std::ranges::lower_bound(result.seconds, seconds) - result.seconds.begin();
        return result.volts.at(net)[static_cast<std::size_t>(place)];
    };
    EXPECT_NEAR(at("+3V3", 0.0045), 3.3, 0.1);
    EXPECT_GT(at("ECHO", 0.0045), 3.0);
    EXPECT_LT(at("ECHO", 0.0085), 0.1);
    EXPECT_GT(Last(result, "ECHO"), 3.0);
    EXPECT_NEAR(Changes(result, "LED"), 10, 1);
    const auto& text = result.serial.at("U1");
    EXPECT_NE(text.find("Ready", 3), std::string::npos) << text;
}

INSTANTIATE_TEST_SUITE_P(Boards, ArmBoardSimulationTest, testing::Values(kCases[0]), [](const auto& c) { return std::string(c.param.chip); });

INSTANTIATE_TEST_SUITE_P(Chips, ArmFirmwareSimulationTest, testing::ValuesIn(kCases), [](const auto& c) { return std::string(c.param.chip); });
#endif

} // namespace
