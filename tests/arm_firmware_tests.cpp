#include "arm_programs.hpp"
#include "device_program.hpp"

#include "spark3d/electronics/circuit.hpp"

#include <gtest/gtest.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <system_error>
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
    {"RP2040", "rp2040", kRP2040Program, "GPIO25", "GPIO14", "GPIO15", "GPIO27_ADC1", "GPIO16"},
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
    while (pins.size() < 24) { // As many as a real chip has at least
        pins.emplace_back("NC", "");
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
        EXPECT_EQ(SimulatorOf(c.chip), std::string(c.chip) == "rp2040" ? ChipSimulator::Node : ChipSimulator::Renode);
        const auto circuit = BuildCircuit(board, SetupFor(c.program, chips[0].hertz, 0.01));
        ASSERT_TRUE(circuit) << circuit.error;
        ASSERT_EQ(circuit.value.controllers.size(), 1u);
        EXPECT_EQ(circuit.value.controllers[0].pins.size(), c.analogPin ? 5u : 3u) << c.value;
        EXPECT_FALSE(circuit.value.controllers[0].hex.empty());
        EXPECT_GT(circuit.value.controllers[0].interval, 0.0);
        EXPECT_FALSE(BuildCircuit(board, SetupFor(c.program, 1e9, 0.01)));
    }
    EXPECT_EQ(SimulatorOf("atmega328p"), ChipSimulator::BuiltIn);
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

/// The bytes of a program in the Intel HEX format from its start address on. It has no gaps.
std::string Bytes(std::string_view hex) {
    std::string out;
    for (std::size_t at = 0; at < hex.size(); at = hex.find('\n', at) + 1) {
        const auto byte = [&](std::size_t place) { return std::stoi(std::string(hex.substr(at + place, 2)), nullptr, 16); };
        for (int i = 0; byte(7) == 0 && i < byte(1); ++i) {
            out += static_cast<char>(byte(9 + 2 * static_cast<std::size_t>(i)));
        }
    }
    return out;
}

std::string Uf2(const std::string& content, std::uint32_t family) {
    std::string out;
    for (std::size_t at = 0; at < content.size(); at += 256) {
        std::string block(512, '\0');
        const auto put = [&block](std::size_t place, std::uint32_t value) {
            for (std::size_t i = 0; i < 4; ++i) {
                block[place + i] = static_cast<char>(value >> (8 * i) & 0xFF);
            }
        };
        put(0, 0x0A324655);
        put(4, 0x9E5D5157);
        put(8, 0x2000);
        put(12, 0x10000000 + static_cast<std::uint32_t>(at));
        put(16, 256);
        put(28, family);
        const auto part = content.substr(at, 256);
        block.replace(32, part.size(), part);
        put(508, 0x0AB16F30);
        out += block;
    }
    return out;
}

TEST(ArmFirmwareTest, Uf2FilesOfAPicoAreConverted) {
    const auto content = Bytes(kRP2040Program);
    ASSERT_GT(content.size(), 256u);
    const auto hex = ReadProgramFile(Uf2(content, 0xE48BFF56), "rp2040");
    ASSERT_TRUE(hex) << hex.error;
    EXPECT_TRUE(Bytes(hex.value).starts_with(content));
    EXPECT_FALSE(ReadProgramFile(Uf2(content, 0xE48BFF59), "rp2040")); // Of a Pico 2
    EXPECT_FALSE(ReadProgramFile(Uf2(content, 0xE48BFF56).substr(0, 700), "rp2040"));
    auto damaged = content;
    damaged[10] = static_cast<char>(damaged[10] + 1);
    EXPECT_FALSE(ReadProgramFile(Uf2(damaged, 0xE48BFF56), "rp2040"));
}

TEST(ArmFirmwareTest, OnlyBoardsWithThePinsOfAPicoAreOne) {
    const auto chip = [](const char* value, std::size_t pins) {
        auto part = Part("U1", value, {});
        part.pins.resize(pins);
        const auto found = FindProgrammable(Board({part}));
        return found.empty() ? std::string() : found[0].chip;
    };
    for (const char* value : {"RP2040", "RaspberryPi_Pico", "Raspberry Pi Pico W", "Pico", "Pico_WH"}) {
        EXPECT_EQ(chip(value, 40), "rp2040") << value;
    }
    for (const char* value : {"RaspberryPi_Pico_2", "Pico2", "RP2350A", "Arduino_Nano_RP2040_Connect", "PicoBlade", "XIAO RP2040"}) {
        EXPECT_NE(chip(value, 40), "rp2040") << value;
    }
    EXPECT_NE(chip("Pico", 4), "rp2040");
}

#ifdef SPARK3D_CIRCUIT_PROGRAM
class ArmFirmwareSimulationTest : public testing::TestWithParam<ChipCase> {
protected:
    void SetUp() override {
        const bool isPico = std::string(GetParam().chip) == "rp2040";
        if (isPico ? FindNode().empty() : FindRenode().empty()) {
            GTEST_SKIP() << (isPico ? "Node.js" : "Renode") << " is not installed";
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

/// Keeps every other program from the history that all Renodes of a person share, as one of them
/// does while it reads or writes it. What the file holds stays as it is.
class HeldRenodeHistory {
public:
    HeldRenodeHistory() {
        std::error_code ec;
#ifdef _WIN32
        // Renode takes this folder from Windows, not from the environment, so it is the real one.
        std::wstring root(32768, L'\0');
        root.resize(GetEnvironmentVariableW(L"APPDATA", root.data(), static_cast<DWORD>(root.size())));
        if (root.empty()) {
            return;
        }
        folder_ = std::filesystem::path(root) / L"renode";
        isNewFolder_ = std::filesystem::create_directory(folder_, ec);
        isNewFile_ = !std::filesystem::exists(folder_ / L"history", ec);
        file_ = CreateFileW((folder_ / L"history").c_str(), GENERIC_READ, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
#else
        if (const char* old = std::getenv("XDG_CONFIG_HOME")) {
            before_ = old;
        }
        settings_ = std::filesystem::temp_directory_path(ec) / ("spark3d-renode-history-" + std::to_string(getpid()));
        folder_ = settings_ / "renode";
        std::filesystem::create_directories(folder_, ec);
        setenv("XDG_CONFIG_HOME", settings_.c_str(), 1);
        file_ = open((folder_ / "history").c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
        isHeld_ = file_ >= 0 && flock(file_, LOCK_EX | LOCK_NB) == 0; // Renode looks for such a lock.
#endif
    }
    ~HeldRenodeHistory() {
        std::error_code ec;
#ifdef _WIN32
        if (file_ != INVALID_HANDLE_VALUE) {
            CloseHandle(file_);
            if (isNewFile_) {
                std::filesystem::remove(folder_ / L"history", ec);
            }
        }
        if (isNewFolder_) {
            std::filesystem::remove(folder_, ec); // Only when it is empty
        }
#else
        if (file_ >= 0) {
            close(file_);
        }
        if (before_.empty()) {
            unsetenv("XDG_CONFIG_HOME");
        } else {
            setenv("XDG_CONFIG_HOME", before_.c_str(), 1);
        }
        std::filesystem::remove_all(settings_, ec);
#endif
    }
    HeldRenodeHistory(const HeldRenodeHistory&) = delete;
    HeldRenodeHistory& operator=(const HeldRenodeHistory&) = delete;

    [[nodiscard]] bool IsHeld() const {
#ifdef _WIN32
        return file_ != INVALID_HANDLE_VALUE;
#else
        return isHeld_;
#endif
    }

private:
    std::filesystem::path folder_;
#ifdef _WIN32
    HANDLE file_ = INVALID_HANDLE_VALUE;
    bool isNewFolder_ = false;
    bool isNewFile_ = false;
#else
    std::filesystem::path settings_;
    std::string before_;
    int file_ = -1;
    bool isHeld_ = false;
#endif
};

TEST(RenodeStartTest, WorksWhileAnotherRenodeUsesTheSharedHistory) {
    if (FindRenode().empty()) {
        GTEST_SKIP() << "Renode is not installed";
    }
    const HeldRenodeHistory held;
    ASSERT_TRUE(held.IsHeld());
    const auto& c = kCases[2];
    const auto circuit = BuildCircuit(Board(Parts(c, "10M")), SetupFor(c.program, 84e6, 0.003));
    ASSERT_TRUE(circuit) << circuit.error;
    const auto result = RunCircuit(SPARK3D_CIRCUIT_PROGRAM, circuit.value, std::chrono::minutes(5));
    ASSERT_TRUE(result) << result.error;
    EXPECT_TRUE(result.value.serial.at("U1").starts_with("Ready\n"));
}

using ArmBoardSimulationTest = ArmFirmwareSimulationTest;

TEST_P(ArmBoardSimulationTest, BoardIsSuppliedFrom5VoltsAndStartsAgainAfterItsPowerWasGone) {
    // The switch takes the power away for a while.
    const bool isPico = std::string(GetParam().chip) == "rp2040";
    auto board = isPico ? Part("U1", "RaspberryPi_Pico", {{"VBUS", "USB"}, {"VSYS", ""}, {"3V3", "+3V3"}, {"GND", "GND"}, {"GPIO25", "LED"}, {"GPIO14", "BUTTON"}, {"GPIO15", "ECHO"}})
                        : Part("U1", "BluePill_STM32F103C", {{"5V", "USB"}, {"3V3", "+3V3"}, {"GND", "GND"}, {"C13", "LED"}, {"B0", "BUTTON"}, {"B1", "ECHO"}});
    while (board.pins.size() < 40) {
        board.pins.push_back({std::to_string(board.pins.size() + 1), "NC", "", {}});
    }
    std::vector<Component> parts{
        board,
        Two("R1", "1k", "LED", "GND"), Two("R2", "10M", "BUTTON", "GND"), Two("R3", "10k", "ECHO", "GND"), Two("R4", "100", "+3V3", "GND"),
        Two("SW1", "SW_Push_Open", "+5V", "USB")};
    const CircuitSetup setup{"GND", {{"+5V", 5.0}}, 0.015, {{"U1", "test.hex", GetParam().program, isPico ? 125e6 : 72e6}}, {{"SW1", 1.0, 0.005, 0.009}}};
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
    EXPECT_NEAR(Changes(result, "LED"), isPico ? 13 : 10, 1); // The capacitors of a Pico last longer.
    const auto& text = result.serial.at("U1");
    EXPECT_NE(text.find("Ready", 3), std::string::npos) << text;
}

TEST_P(ArmBoardSimulationTest, LedOnAPicoBlinks) {
    if (std::string(GetParam().chip) != "rp2040") {
        GTEST_SKIP() << "Only a Pico has it";
    }
    auto board = Part("U1", "Pico", {{"VSYS", "BATTERY"}, {"3V3", "+3V3"}, {"GND", "GND"}});
    board.pins.resize(40);
    const auto result = Run({board, Two("R1", "1k", "+3V3", "GND"), Two("R2", "1k", "BATTERY", "GND")},
                            {"GND", {{"BATTERY", 2.7}}, 0.01, {{"U1", "test.hex", kRP2040Program, 125e6}}});
    EXPECT_NEAR(Last(result, "+3V3"), 3.3, 0.1); // Its regulator can also raise the voltage.
    const auto led = std::ranges::find(result.parts, "LED on the board", &PartResult::description);
    ASSERT_NE(led, result.parts.end());
    EXPECT_TRUE(led->state.starts_with("Lit ")) << led->state;
    EXPECT_TRUE(result.serial.at("U1").starts_with("Ready\n"));
}

INSTANTIATE_TEST_SUITE_P(Boards, ArmBoardSimulationTest, testing::Values(kCases[0], kCases[6]), [](const auto& c) { return std::string(c.param.chip); });

INSTANTIATE_TEST_SUITE_P(Chips, ArmFirmwareSimulationTest, testing::ValuesIn(kCases), [](const auto& c) { return std::string(c.param.chip); });
#endif

} // namespace
