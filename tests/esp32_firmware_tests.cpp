#include "esp32_programs.hpp"

#include "spark3d/electronics/circuit.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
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
    char number; // In every program for the chip
    std::size_t start;
    const char* bootPin;
};

const ChipCase kCases[] = {
    {"ESP32-WROOM-32E", "esp32", kESP32Program, 0, 0x1000, "IO0"},
    {"ESP32-S3-WROOM-1", "esp32s3", kESP32S3Program, 9, 0, "IO0"},
    {"ESP32-C3-WROOM-02", "esp32c3", kESP32C3Program, 5, 0, "IO9"},
    {"ESP32-C6-WROOM-1", "esp32c6", kESP32C6Program, 13, 0, "IO9"},
};

std::vector<Component> Parts(const ChipCase& c) {
    auto chip = Part("U1", c.value, {{"3V3", "+3V3"}, {"GND", "GND"}, {"EN", "EN"}, {"IO5", "LED"}, {"IO4", "BUTTON"}, {"IO18", "ECHO"}, {"IO19", "PWM"}, {"IO2", "SENSE"}, {c.bootPin, "BOOT"}});
    while (chip.pins.size() < 24) {
        chip.pins.push_back({std::to_string(chip.pins.size() + 1), "NC", "", {}});
    }
    return {chip, Two("R1", "1k", "LED", "GND"), Two("SW1", "SW_Push", "BUTTON", "GND"), Two("R3", "10k", "ECHO", "GND"), Two("R4", "10k", "+3V3", "SENSE"),
            Two("R5", "5k", "SENSE", "GND"), Two("R6", "1k", "PWM", "AVERAGE"), Two("C1", "1uF", "AVERAGE", "GND"), Two("R7", "10k", "+3V3", "EN"),
            Two("SW2", "SW_Push", "EN", "GND"), Two("SW3", "SW_Push", "BOOT", "GND")};
}

Device Board(std::vector<Component> components) {
    Device d;
    d.name = "Test";
    d.components = std::move(components);
    return d;
}

std::string ChipOfBoard(const char* value) {
    auto part = Part("U1", value, {});
    part.pins.resize(38);
    const auto found = FindProgrammable(Board({part}));
    return found.empty() ? std::string() : found[0].chip;
}

TEST(Esp32FirmwareTest, ModulesAndBoardsAreFound) {
    for (const auto& c : kCases) {
        EXPECT_EQ(ChipOfBoard(c.value), c.chip);
        EXPECT_EQ(SimulatorOf(c.chip), ChipSimulator::BuiltIn);
        EXPECT_TRUE(SetsOwnClock(c.chip));
    }
    for (const char* value : {"ESP32", "ESP32-PICO-D4", "ESP32-D0WDQ6", "ESP32-DevKitC", "esp32_devkit_v1", "ESP32-U4WDH", "ESP32-WROVER"}) {
        EXPECT_EQ(ChipOfBoard(value), "esp32") << value;
    }
    EXPECT_EQ(ChipOfBoard("ESP32-S3FN8"), "esp32s3");
    // Chips without a simulation, and boards that count their pins in another way
    for (const char* value : {"ESP32-S2", "ESP32-C2", "ESP32-H2", "ESP32-P4", "Arduino_Nano_ESP32", "XIAO-ESP32-C3", "Adafruit_Feather_HUZZAH32_ESP32", "ESP8266"}) {
        EXPECT_EQ(ChipOfBoard(value), "") << value;
    }
    EXPECT_FALSE(SetsOwnClock("atmega328p"));
}

TEST(Esp32FirmwareTest, PinsAreInTheCircuit) {
    for (const auto& c : kCases) {
        const auto circuit = BuildCircuit(Board(Parts(c)), {"GND", {{"+3V3", 3.3}}, 0.01, {{"U1", "test.bin", c.program, 160e6}}});
        ASSERT_TRUE(circuit) << circuit.error;
        ASSERT_EQ(circuit.value.controllers.size(), 1u);
        const auto& controller = circuit.value.controllers[0];
        EXPECT_EQ(controller.pins.size(), 6u);
        EXPECT_FALSE(controller.enable.empty());
        EXPECT_GT(controller.interval, 0.0);
    }
    // Names of pins on boards
    auto board = Part("U1", "ESP32-DevKitC", {{"3V3", "A"}, {"GND", "GND"}, {"VP", "A"}, {"VN", "A"}, {"TX0", "A"}, {"RX0", "A"}, {"D13", "A"}, {"GPIO27", "A"}, {"SD2", "A"}});
    board.pins.resize(38);
    const auto circuit = BuildCircuit(Board({board, Two("R1", "1k", "A", "GND")}), {"GND", {{"A", 3.3}}, 0.01, {{"U1", "test.bin", kESP32Program, 240e6}}});
    ASSERT_TRUE(circuit) << circuit.error;
    std::vector<int> pins;
    for (const auto& pin : circuit.value.controllers.at(0).pins) {
        pins.push_back(pin.bit);
    }
    EXPECT_EQ(pins, (std::vector{36, 39, 1, 3, 13, 27}));
}

TEST(Esp32FirmwareTest, ProgramOfAnotherChipIsRefused) {
    for (const auto& c : kCases) {
        for (const auto& other : kCases) {
            const auto program = ReadProgramFile(c.program, other.chip);
            EXPECT_EQ(static_cast<bool>(program), &c == &other) << c.chip << " on " << other.chip;
            if (&c != &other) {
                EXPECT_NE(program.error.find("not for the ESP32"), std::string::npos) << program.error;
            }
        }
    }
}

/// The start of a program, with the number of its chip.
std::string Image(char number, std::size_t size) {
    std::string out(size, 'x');
    out[0] = '\xE9';
    out[3] = '\x10'; // For 2 MB
    out[12] = number;
    out[13] = '\0';
    return out;
}

/// The list of the parts of the flash memory: settings, and the program at `place`.
std::string Partitions(std::size_t place, char subtype) {
    const auto entry = [](char type, char kind, std::size_t at) {
        std::string out(32, '\0');
        out[0] = '\xAA';
        out[1] = '\x50';
        out[2] = type;
        out[3] = kind;
        for (std::size_t i = 0; i < 4; ++i) {
            out[4 + i] = static_cast<char>(at >> (8 * i) & 0xFF);
        }
        return out;
    };
    return entry(1, 2, 0x9000) + entry(0, 0x11, 0x200000) + entry(0, subtype, place) + std::string(32, '\xFF');
}

TEST(Esp32FirmwareTest, FilesOfTheCompilersAreRead) {
    namespace fs = std::filesystem;
    const fs::path folder = fs::path(testing::TempDir()) / "spark3d_esp32_files";
    const auto write = [&folder](const fs::path& name, const std::string& content) {
        fs::create_directories((folder / name).parent_path());
        std::ofstream(folder / name, std::ios::binary) << content;
        return folder / name;
    };
    for (const auto& c : kCases) {
        fs::remove_all(folder);
        std::string whole(0x10000, '\xFF');
        whole.replace(c.start, 300, Image(c.number, 300));
        const auto list = Partitions(0x10000, 0x10);
        whole.replace(0x8000, list.size(), list);
        whole += Image(c.number, 5000);
        const auto merged = OpenProgramFile(write("sketch.ino.merged.bin", whole), c.chip);
        ASSERT_TRUE(merged) << merged.error;
        EXPECT_TRUE(ReadProgramFile(merged.value, c.chip));
        EXPECT_LT(merged.value.size(), 20000u); // Without the empty parts

        const auto app = write("sketch.ino.bin", Image(c.number, 5000));
        EXPECT_FALSE(OpenProgramFile(app, c.chip)); // Without the two others
        write("sketch.ino.bootloader.bin", Image(c.number, 300));
        write("sketch.ino.partitions.bin", list);
        const auto joined = OpenProgramFile(app, c.chip);
        ASSERT_TRUE(joined) << joined.error;
        EXPECT_EQ(joined.value, merged.value);

        const auto idf = write("build/app.bin", Image(c.number, 5000)); // As ESP-IDF names them
        write("build/bootloader/bootloader.bin", Image(c.number, 300));
        write("build/partition_table/partition-table.bin", Partitions(0x10000, 0));
        EXPECT_TRUE(OpenProgramFile(idf, c.chip));

        EXPECT_FALSE(OpenProgramFile(write("other.bin", Image(2, 5000)), c.chip)); // Of an ESP32-S2
        EXPECT_FALSE(OpenProgramFile(write("text.bin", "Hello"), c.chip));
        EXPECT_FALSE(OpenProgramFile(folder / "missing.bin", c.chip));
    }
    fs::remove_all(folder);
}

#ifdef SPARK3D_ESP32_SIMULATION
class Esp32SimulationTest : public testing::TestWithParam<ChipCase> {
protected:
    static CircuitResult Run(double seconds, std::vector<Operation> operations) {
        const auto& c = GetParam();
        const auto circuit = BuildCircuit(Board(Parts(c)), {"GND", {{"+3V3", 3.3}}, seconds, {{"U1", "test.bin", c.program, 160e6}}, std::move(operations)});
        EXPECT_TRUE(circuit) << circuit.error;
        auto result = RunCircuit(SPARK3D_CIRCUIT_PROGRAM, circuit.value);
        EXPECT_TRUE(result) << result.error;
        return std::move(result.value);
    }

    static double At(const CircuitResult& result, const std::string& net, double seconds) {
        const auto place = std::ranges::lower_bound(result.seconds, seconds) - result.seconds.begin();
        const auto& volts = result.volts.at(net);
        return volts.empty() ? NAN : volts[std::min(static_cast<std::size_t>(place), volts.size() - 1)];
    }

    static int Changes(const CircuitResult& result, const std::string& net, double from, double to) {
        int count = 0;
        bool wasHigh = At(result, net, from) > 1.65;
        for (std::size_t i = 0; i < result.seconds.size(); ++i) {
            const double v = result.volts.at(net)[i];
            if (result.seconds[i] > from && result.seconds[i] < to && (wasHigh ? v < 1.0 : v > 2.0)) {
                wasHigh = !wasHigh;
                ++count;
            }
        }
        return count;
    }
};

TEST_P(Esp32SimulationTest, ProgramAndCircuitActOnEachOther) {
    // The button is pressed from 50 to 60 ms, the one that holds the chip at its start from 70 to 75 ms.
    const auto result = Run(0.12, {{"SW1", 1.0, 0.05, 0.06}, {"SW2", 1.0, 0.07, 0.075}});
    ASSERT_FALSE(result.seconds.empty());
    const auto& text = result.serial.at("U1");
    const auto first = text.find("Ready");
    ASSERT_NE(first, std::string::npos) << text;
    EXPECT_NE(text.find("Ready", first + 1), std::string::npos) << text;
    EXPECT_NEAR(Changes(result, "LED", 0.055, 0.065), 10, 1);
    EXPECT_GT(At(result, "BUTTON", 0.049), 3.0); // Through the resistor in the chip
    EXPECT_GT(At(result, "ECHO", 0.049), 3.0);
    EXPECT_LT(At(result, "BUTTON", 0.059), 0.1);
    EXPECT_LT(At(result, "ECHO", 0.059), 0.1);
    EXPECT_GT(At(result, "ECHO", 0.069), 3.0);
    EXPECT_LT(At(result, "ECHO", 0.074), 0.1); // Held at the start, no pin does anything.
    EXPECT_GT(At(result, "ECHO", 0.119), 3.0);
    if (std::string(GetParam().chip) != "esp32c6") {
        EXPECT_NEAR(At(result, "AVERAGE", 0.069), 3.3 / 4.0, 0.06);
    }
    if (std::string(GetParam().chip) == "esp32c3") {
        const auto value = std::stoi(text.substr(first + 6));
        EXPECT_NEAR(value, 1600, 60) << text; // 1.1 V
    }
    EXPECT_TRUE(std::ranges::none_of(result.parts, &PartResult::overLimit));
}

TEST_P(Esp32SimulationTest, LowBootPinKeepsTheProgramFromStarting) {
    const auto result = Run(0.02, {{"SW3", 1.0, 0.0, 0.02}});
    ASSERT_FALSE(result.seconds.empty());
    ASSERT_EQ(result.notes.size(), 1u);
    EXPECT_NE(result.notes[0].find("did not start"), std::string::npos) << result.notes[0];
    EXPECT_LT(At(result, "ECHO", 0.019), 0.1);
}

INSTANTIATE_TEST_SUITE_P(Chips, Esp32SimulationTest, testing::ValuesIn(kCases), [](const auto& c) { return std::string(c.param.chip); });
#endif

} // namespace
