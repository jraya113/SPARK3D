#include "controllers.hpp"

#include "esp32_chips.hpp"
#include "pi_computer.hpp"
#include "pico_chip.hpp"
#include "plc.hpp"
#include "renode_chips.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <optional>
#include <regex>
#include <set>
#include <string_view>
#include <utility>

namespace spark3d::electronics {

namespace {

/// Chips that simavr knows. A longer name comes before the shorter ones it begins with.
constexpr auto kChips = std::to_array<std::string_view>({
    "atmega1280", "atmega1281", "atmega1284p", "atmega1284", "atmega128rfa1", "atmega128", "atmega164pa",
    "atmega164p", "atmega164", "atmega168pa", "atmega168p", "atmega168", "atmega169p", "atmega16m1",
    "atmega16", "atmega2560", "atmega2561", "atmega324pa", "atmega324p", "atmega324a", "atmega324",
    "atmega328pb", "atmega328p", "atmega328", "atmega32u4", "atmega32", "atmega48pa", "atmega48p",
    "atmega48", "atmega644p", "atmega644", "atmega88pa", "atmega88p", "atmega88", "atmega8",
    "attiny13", "attiny2313", "attiny4313", "attiny24", "attiny25", "attiny44", "attiny45",
    "attiny84", "attiny85",
});

std::string Lower(std::string text) {
    std::ranges::transform(text, text.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
    return text;
}

bool IsArduinoMega(const Component& c) {
    return Lower(c.value + c.package).find("mega") != std::string::npos;
}

bool IsArduino(const Component& c) {
    return Lower(c.value + c.package).find("arduino") != std::string::npos;
}

/// Where a pin of the chip is, by the numbers that are printed on an Arduino.
std::string ArduinoPort(char kind, int number, bool isMega) {
    // Pairs of a port and a bit, in the order of the numbers.
    static constexpr std::string_view kUnoDigital = "D0D1D2D3D4D5D6D7B0B1B2B3B4B5";
    static constexpr std::string_view kUnoAnalog = "C0C1C2C3C4C5";
    static constexpr std::string_view kMegaDigital = "E0E1E4E5G5E3H3H4H5H6B4B5B6B7J1J0H1H0D3D2D1D0A0A1A2A3A4A5A6A7C7C6C5C4C3C2C1C0"
                                                     "D7G2G1G0L7L6L5L4L3L2L1L0B3B2B1B0";
    static constexpr std::string_view kMegaAnalog = "F0F1F2F3F4F5F6F7K0K1K2K3K4K5K6K7";
    const auto table = kind == 'D' ? (isMega ? kMegaDigital : kUnoDigital) : (isMega ? kMegaAnalog : kUnoAnalog);
    const auto at = static_cast<std::size_t>(number) * 2;
    return at + 2 <= table.size() ? std::string(table.substr(at, 2)) : std::string();
}

/// The input of the analog converter that shares a pin, or -1.
int AnalogChannel(std::string_view chip, char port, int bit) {
    if (chip == "attiny85" || chip == "attiny45" || chip == "attiny25" || chip == "attiny13") {
        static constexpr std::array<int, 6> kChannels{-1, -1, 1, 3, 2, 0};
        return port == 'B' && bit < 6 ? kChannels[static_cast<std::size_t>(bit)] : -1;
    }
    if (chip.starts_with("atmega1280") || chip.starts_with("atmega2560")) {
        return port == 'F' ? bit : port == 'K' ? bit + 8 : -1;
    }
    if (chip.starts_with("atmega128") || chip.starts_with("atmega169") || chip.starts_with("atmega2561") || chip.starts_with("atmega32u4")) {
        return chip.starts_with("atmega1284") ? (port == 'A' ? bit : -1) : port == 'F' ? bit : -1;
    }
    if (chip == "attiny84" || chip == "attiny44" || chip == "attiny24" || chip.starts_with("atmega164") || chip == "atmega16" || chip.starts_with("atmega324") || chip == "atmega32" ||
        chip.starts_with("atmega644")) {
        return port == 'A' ? bit : -1;
    }
    if (chip.starts_with("atmega48") || chip.starts_with("atmega8") || chip.starts_with("atmega168") || chip.starts_with("atmega328")) {
        return port == 'C' && bit < 6 ? bit : -1;
    }
    return -1;
}

const Pin* FirstPin(const Component& c, std::initializer_list<std::string_view> names) {
    for (const auto name : names) {
        const auto it = std::ranges::find_if(c.pins, [name](const Pin& p) { return Upper(p.name) == name; });
        if (it != c.pins.end()) {
            return &*it;
        }
    }
    return nullptr;
}

/// The frequency of a crystal, from a value such as "16MHz" or "16M".
double CrystalHertz(const std::string& value) {
    static const std::regex pattern(R"((\d+(?:[.,]\d+)?)\s*(K|M)(?:HZ)?)");
    std::smatch m;
    const std::string text = Upper(value);
    if (!std::regex_search(text, m, pattern)) {
        return 0.0;
    }
    std::string number = m[1];
    std::ranges::replace(number, ',', '.');
    const double hertz = std::stod(number) * (m[2] == "M" ? 1e6 : 1e3);
    // A slow crystal is for a clock with the time of day, not for the program.
    return hertz >= 4e5 && hertz <= 2.4e7 ? hertz : 0.0;
}

/// The number of a pin of an ESP32 that is named after what it is used for, or -1.
int Esp32Pin(const Esp32Chip& chip, std::string_view label) {
    static constexpr std::pair<std::string_view, int> kFirst[] = {
        {"SENSOR_VP", 36}, {"VP", 36}, {"SVP", 36}, {"SENSOR_VN", 39}, {"VN", 39}, {"SVN", 39}, {"SENSOR_CAPP", 37}, {"SENSOR_CAPN", 38}, {"RX2", 16}, {"TX2", 17}};
    if (chip.number == 0) {
        if (const auto* it = std::ranges::find(kFirst, label, &std::pair<std::string_view, int>::first); it != std::end(kFirst)) {
            return it->second;
        }
    }
    const auto is = [label](std::initializer_list<std::string_view> names) { return std::ranges::find(names, label) != names.end(); };
    return is({"TXD0", "TX0", "U0TXD", "TX", "TXD"}) ? chip.serialSend : is({"RXD0", "RX0", "U0RXD", "RX", "RXD"}) ? chip.serialReceive : -1;
}

} // namespace

std::optional<std::string> ChipOf(const Component& component) {
    if (IsPlc(component)) {
        return std::string(kPlcChip);
    }
    const std::string value = Lower(component.value);
    // A connector or a memory can have a similar name, but not so many pins.
    if (const auto* chip = component.pins.size() > 15 ? FindEsp32Chip(value + " " + component.package) : nullptr) {
        return std::string(chip->name);
    }
    if (component.pins.size() > 20 && IsPico(value + " " + component.package)) {
        return std::string(kPicoChip);
    }
    if (component.pins.size() > 25 && IsPiComputer(component.value + " " + component.package)) {
        return std::string(kPiComputer);
    }
    if (const auto* chip = FindRenodeChip(value)) {
        return std::string(chip->name);
    }
    if (const auto* chip = component.pins.size() > 10 ? FindRenodeChip(component.package) : nullptr) {
        return std::string(chip->name);
    }
    for (const auto chip : kChips) {
        if (value.find(chip) != std::string::npos) {
            return std::string(chip);
        }
    }
    if (IsArduino(component) && component.pins.size() > 10) {
        const std::string all = Lower(component.value + component.package);
        if (IsArduinoMega(component)) {
            return "atmega2560";
        }
        if (all.find("uno") != std::string::npos || all.find("nano") != std::string::npos || all.find("mini") != std::string::npos) {
            // Boards with the same shape and another processor have more in their name.
            const bool isOther = std::ranges::any_of(std::array{"r4", "every", "esp32", "33", "rp2040"},
                                                     [&all](const char* word) { return all.find(word) != std::string::npos; });
            return isOther ? std::nullopt : std::optional<std::string>("atmega328p");
        }
    }
    return std::nullopt;
}

std::vector<Programmable> FindProgrammable(const Device& device) {
    std::vector<Programmable> out;
    for (const auto& component : device.components) {
        const auto chip = ChipOf(component);
        if (!chip) {
            continue;
        }
        // The clock of these chips is a multiple of the crystal, which the program chooses.
        const auto* renode = RenodeChipNamed(*chip);
        const auto* esp32 = Esp32ChipNamed(*chip);
        double hertz = esp32 ? esp32->hertz : *chip == kPicoChip ? kPicoHertz : *chip == kPiComputer ? kPiHertz : renode ? renode->hertz : IsArduino(component) ? 16e6 : 0.0;
        for (const auto& other : device.components) {
            if (hertz > 0.0 || !(other.reference.starts_with("Y") || other.reference.starts_with("X"))) {
                continue;
            }
            const bool isConnected = std::ranges::any_of(other.pins, [&component](const Pin& p) {
                return !p.net.empty() && Upper(p.net) != "GND" && std::ranges::find(component.pins, p.net, &Pin::net) != component.pins.end();
            });
            hertz = isConnected ? CrystalHertz(other.value) : 0.0;
        }
        out.push_back({component.reference, *chip, hertz > 0.0 ? hertz : 8e6});
    }
    return out;
}

kernel::Result<std::vector<unsigned char>> ReadIntelHex(std::string_view text) {
    using Res = kernel::Result<std::vector<unsigned char>>;
    constexpr std::size_t kMostBytes = 1 << 18; // The largest chip has 256 KB.
    const auto damaged = [] { return Res::Failure("This is not a complete program file in the .hex format"); };
    std::vector<unsigned char> out;
    std::size_t base = 0;
    bool hasEnded = false;
    while (!text.empty() && !hasEnded) {
        const auto end = std::min(text.find('\n'), text.size());
        std::string_view line = text.substr(0, end);
        text.remove_prefix(std::min(end + 1, text.size()));
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) {
            line.remove_suffix(1);
        }
        if (line.empty()) {
            continue;
        }
        if (line.front() != ':' || line.size() < 11 || line.size() % 2 == 0) {
            return damaged();
        }
        std::vector<unsigned char> bytes;
        unsigned sum = 0;
        for (std::size_t i = 1; i < line.size(); i += 2) {
            unsigned value = 0;
            const auto [next, error] = std::from_chars(line.data() + i, line.data() + i + 2, value, 16);
            if (error != std::errc() || next != line.data() + i + 2) {
                return damaged();
            }
            bytes.push_back(static_cast<unsigned char>(value));
            sum += value;
        }
        const std::size_t count = bytes[0];
        if (sum % 256 != 0 || bytes.size() != count + 5) {
            return damaged();
        }
        const std::size_t address = bytes[1] * 256U + bytes[2];
        switch (bytes[3]) {
            case 0:
                if (base + address + count > kMostBytes) {
                    return Res::Failure("The program is too large for the chip");
                }
                out.resize(std::max(out.size(), base + address + count), 0xFF);
                std::copy_n(bytes.begin() + 4, count, out.begin() + static_cast<std::ptrdiff_t>(base + address));
                break;
            case 1: hasEnded = true; break;
            case 2:
            case 4:
                if (count != 2) {
                    return damaged();
                }
                base = (bytes[4] * 256U + bytes[5]) * (bytes[3] == 2 ? 16U : 65536U);
                break;
            default: break; // Where the program starts, which these chips do not use
        }
    }
    return hasEnded && !out.empty() ? Res::Success(std::move(out)) : damaged();
}

double MostHertz(std::string_view chip) {
    if (chip == kPicoChip) {
        return kPicoMostHertz;
    }
    if (chip == kPiComputer) {
        return kPiHertz;
    }
    if (const auto* esp32 = Esp32ChipNamed(chip)) {
        return esp32->hertz;
    }
    const auto* renode = RenodeChipNamed(chip);
    return renode ? renode->mostHertz : 4e7;
}

ChipSimulator SimulatorOf(std::string_view chip) {
    return chip == kPiComputer ? ChipSimulator::Python : chip == kPicoChip ? ChipSimulator::Node : RenodeChipNamed(chip) ? ChipSimulator::Renode : ChipSimulator::BuiltIn;
}

bool SetsOwnClock(std::string_view chip) {
    return chip == kPicoChip || chip == kPlcChip || chip == kPiComputer || Esp32ChipNamed(chip);
}

bool IsLogicController(std::string_view chip) {
    return chip == kPlcChip;
}

kernel::Result<std::string> OpenProgramFile(const std::filesystem::path& file, std::string_view chip) {
    constexpr std::streamsize kMostBytes = 64 << 20; // An .elf file also holds data for finding errors.
    std::ifstream in(file, std::ios::binary);
    std::string content;
    if (in) {
        std::error_code ec;
        const auto size = std::filesystem::file_size(file, ec);
        content.resize(static_cast<std::size_t>(std::min<std::uintmax_t>(ec ? 0 : size, kMostBytes)));
        in.read(content.data(), static_cast<std::streamsize>(content.size()));
        content.resize(static_cast<std::size_t>(in.gcount()));
    }
    if (content.empty()) {
        return kernel::Result<std::string>::Failure("The file could not be opened");
    }
    const auto* esp32 = Esp32ChipNamed(chip);
    return esp32 && !content.starts_with(':') ? HexFromEsp32File(*esp32, content, file) : ReadProgramFile(content, chip);
}

kernel::Result<std::string> ReadProgramFile(std::string_view content, std::string_view chip) {
    using Res = kernel::Result<std::string>;
    if (chip == kPlcChip) {
        auto error = CheckPlcProgram(content);
        return error.empty() ? Res::Success(std::string(content)) : Res::Failure(std::move(error));
    }
    if (chip == kPiComputer) {
        auto error = CheckPiProgram(content);
        return error.empty() ? Res::Success(std::string(content)) : Res::Failure(std::move(error));
    }
    if (const auto* esp32 = Esp32ChipNamed(chip)) {
        if (!content.starts_with(':')) {
            return HexFromEsp32File(*esp32, content, {});
        }
        const auto image = ReadProgramImage(content);
        const auto flash = image ? Esp32Flash(*esp32, image.value) : kernel::Result<std::vector<unsigned char>>::Failure(image.error);
        return flash ? Res::Success(std::string(content)) : Res::Failure(flash.error);
    }
    std::string hex(content);
    if (content.starts_with("\x7F" "ELF")) {
        auto converted = HexFromElf(content);
        if (!converted) {
            return converted;
        }
        hex = std::move(converted.value);
    } else if (content.starts_with("UF2\n")) {
        auto converted = HexFromUf2(content);
        if (!converted) {
            return converted;
        }
        hex = std::move(converted.value);
    }
    if (chip == kPicoChip) {
        const auto image = ReadProgramImage(hex);
        if (!image) {
            return Res::Failure(image.error);
        }
        const auto flash = PicoFlash(image.value);
        return flash ? Res::Success(std::move(hex)) : Res::Failure(flash.error);
    }
    if (const auto* renode = RenodeChipNamed(chip)) {
        const auto image = ReadProgramImage(hex);
        if (!image) {
            return Res::Failure(image.error);
        }
        const auto start = FindStart(*renode, image.value);
        return start ? Res::Success(std::move(hex)) : Res::Failure(start.error);
    }
    const auto program = ReadIntelHex(hex);
    return program ? Res::Success(std::move(hex)) : Res::Failure(program.error);
}

namespace {

/// Adds the chip of a controller and what it needs to a circuit
class ControllerParts {
public:
    ControllerParts(Circuit& circuit, const Component& drawn, const Firmware& firmware, int number,
                    const std::map<std::string, int>& pinCount, const std::function<std::string(const Pin&)>& node)
        : circuit_(circuit), drawn_(drawn), firmware_(firmware), number_(number), pinCount_(pinCount), node_(node) {}

    void Run();

private:
    void LeaveOut(std::string reason);
    void AddChip();
    void Connect(Controller::Pin p, const std::string& label);
    void ConnectPins();

    Circuit& circuit_;
    const Component& drawn_;
    const Firmware& firmware_;
    int number_;
    const std::map<std::string, int>& pinCount_;
    const std::function<std::string(const Pin&)>& node_;
    bool isPi_ = false;
    Component component_;
    const RenodeChip* renode_ = nullptr;
    bool isPico_ = false;
    const Esp32Chip* esp32_ = nullptr;
    bool isLow_ = false;
    Controller out_;
    std::string name_;
    std::vector<std::string>* lines_ = nullptr;
    std::string inside_;
    bool isArduino_ = false;
    const Pin* system_ = nullptr;
    std::regex portName_;
    std::regex arduinoName_;
    std::regex stm32Name_;
    std::regex nordicName_;
    std::regex siFiveName_;
    std::regex picoName_;
    std::regex esp32Name_;
    std::regex analogName_;
    std::map<std::pair<char, int>, std::string> used_;
    int count_ = 0;
};

void ControllerParts::Run() {
    isPi_ = ChipOf(drawn_) == kPiComputer;
    component_ = isPi_ ? WithPiNames(drawn_) : drawn_;
    if (IsPlc(component_)) {
        AddPlc(circuit_, component_, firmware_, number_, pinCount_, node_);
        return;
    }
    const Pin* ground = FirstPin(component_, {"GND", "VSS", "AGND"});
    renode_ = RenodeChipNamed(ChipOf(component_).value_or(""));
    isPico_ = ChipOf(component_) == kPicoChip;
    esp32_ = Esp32ChipNamed(ChipOf(component_).value_or(""));
    isLow_ = renode_ || isPico_ || esp32_ || isPi_; // For 3.3 V
    const Pin* supply = isLow_ ? FirstPin(component_, {"VDD", "VDD33", "VDD3P3", "VDDA", "3V3", "+3V3", "3.3V", "IVDD", "IOVDD",
                                                       "VDDIO", "VCC", "3V3_OUT", "3V3(OUT)", "3V3 OUT"})
                               : FirstPin(component_, {"VCC", "+5V", "5V", "VDD", "AVCC"});
    if (!ground || !supply) {
        LeaveOut(isLow_ ? "Its supply pins are not named VDD and VSS" : "Its supply pins are not named VCC and GND");
        return;
    }
    out_.reference = component_.reference;
    out_.chip = ChipOf(component_).value_or("");
    out_.hertz = firmware_.hertz;
    if (isPi_) {
        out_.name = firmware_.name;
        out_.revision = PiRevision(component_.value + " " + component_.package);
    }
    auto program = ReadProgramFile(firmware_.hex, out_.chip).value;
    if (isLow_) {
        out_.hex = std::move(program);
    } else {
        out_.program = ReadIntelHex(program).value;
    }
    out_.supply = node_(*supply);
    out_.ground = node_(*ground);
    if (const Pin* reference = FirstPin(component_, {"AREF", "VREF+", "ADC_VREF", "ADC_AVDD"}); reference && pinCount_.at(reference->net) > 1) {
        out_.analogReference = node_(*reference);
    }

    name_ = "mcu" + std::to_string(number_);
    lines_ = &circuit_.netlist;
    AddChip();

    portName_ = std::regex(R"((?:^|[^A-Z0-9])P([A-L])([0-7])(?:$|[^0-9]))");
    arduinoName_ = std::regex(R"((?:^|[^A-Z0-9])([DA])(\d{1,2})(?:$|[^0-9]))");
    stm32Name_ = std::regex(R"((?:^|[^A-Z0-9])P?([A-K])(\d{1,2})(?:$|[^0-9]))"); // "PA0", or "A0" on a small board
    nordicName_ = std::regex(R"((?:^|[^A-Z0-9])P?([01])\.(\d{1,2})(?:$|[^0-9]))");
    siFiveName_ = std::regex(R"((?:^|[^A-Z0-9])GPIO_?(\d{1,2})(?:$|[^0-9]))");
    picoName_ = std::regex(R"((?:^|[^A-Z0-9])(?:GPIO|GP|IO)_?(\d{1,2})(?:$|[^0-9]))");
    esp32Name_ = std::regex(R"((?:^|[^A-Z0-9])(?:GPIO|IO|D|G)_?(\d{1,2})(?:$|[^0-9]))");
    analogName_ = std::regex(R"((?:^|[^A-Z0-9])ADC(\d{1,2})(?:$|[^0-9]))");
    ConnectPins();
    if (system_ && !HasWireless(component_.value) && !used_.contains({'0', kPicoLed})) {
        // The LED on the board, which most first programs blink
        Controller::Pin p;
        p.port = '0';
        p.bit = kPicoLed;
        p.node = name_ + "led";
        Connect(p, {});
        lines_->push_back("r" + name_ + "led " + p.node + " " + name_ + "leda 470");
        lines_->push_back("d" + name_ + "led " + name_ + "leda " + name_ + "ledk " + name_ + "ledm");
        lines_->push_back("v" + name_ + "led " + name_ + "ledk " + out_.ground + " 0");
        lines_->push_back(".model " + name_ + "ledm d(is=1e-19 n=2)");
        CircuitPart led;
        led.reference = component_.reference;
        led.description = "LED on the board";
        led.plus = name_ + "leda";
        led.minus = name_ + "ledk";
        led.current = "v" + name_ + "led#branch";
        led.power = CircuitPart::Power::Heat;
        led.shows = CircuitPart::Shows::Led;
        circuit_.parts.push_back(std::move(led));
    }
    circuit_.controllers.push_back(std::move(out_));
}

void ControllerParts::LeaveOut(std::string reason) {
    circuit_.leftOut.push_back({component_.reference, std::move(reason)});
}

void ControllerParts::AddChip() {
    // Everything the chip takes goes through this source, which measures it.
    inside_ = name_ + "v";
    lines_->push_back("v" + name_ + "s " + out_.supply + " " + inside_ + " 0");
    lines_->push_back("b" + name_ + "s " + inside_ + " " + out_.ground + " i=" + (esp32_ ? "0.045" : "0.01") + "*min(1,max(0,v(" +
                      inside_ + "," + out_.ground + ")-1.8))");
    CircuitPart chip;
    chip.reference = component_.reference;
    chip.description = (isPi_ ? "" : "Microcontroller ") + component_.value;
    chip.plus = out_.supply;
    chip.minus = out_.ground;
    chip.current = "v" + name_ + "s#branch";
    chip.power = CircuitPart::Power::Partial; // Part of the current goes to what its pins feed.
    chip.limitOf = CircuitPart::Limit::Voltage;
    chip.limit = isLow_ ? 3.6 : 6.0;
    circuit_.parts.push_back(std::move(chip));

    isArduino_ = !isLow_ && IsArduino(component_) && !Lower(component_.value).starts_with("at");
    const Pin* usb = isLow_ ? FirstPin(component_, {"5V", "+5V", "VBUS", "VIN", "5V0", "EXT_5V"}) : nullptr; // Only boards with a chip have it.
    system_ = isPico_ ? FirstPin(component_, {"VSYS"}) : nullptr; // Only the Pico itself has it.
    if (isArduino_ || usb || system_) {
        // The regulators on the board, and the capacitors beside them.
        lines_->push_back("c" + name_ + "s " + out_.supply + " " + out_.ground + (isLow_ ? " 10u" : " 47u"));
        const auto regulator = [&](const std::string& from, const std::string& to, const std::string& volts, const char* amps, const char* suffix) {
            // The smaller of two voltages, and no current backwards. Both are without a corner, where
            // the simulator could get stuck. It has no good slope for "^", so there are products.
            const auto smooth = [](const std::string& value, const char* width) { return "sqrt(" + value + "*" + value + "+" + width + ")"; };
            const std::string most = "(v(" + from + "," + out_.ground + ")-1)";
            const std::string target = "0.5*(" + volts + "+" + most + "-" + smooth("(" + volts + "-" + most + ")", "1e-3") + ")";
            const std::string wanted = "(50*(" + target + "-v(" + to + "," + out_.ground + ")))";
            lines_->push_back("b" + name_ + suffix + " " + from + " " + to + " i=min(" + amps + ",0.5*(" + wanted + "+" +
                              smooth(wanted, "1e-5") + "))");
        };
        if (system_) {
            // USB feeds VSYS through a diode, and the regulator behind it also works with less than 3.3 V.
            const std::string from = node_(*system_);
            if (usb) {
                const std::string plug = node_(*usb);
                lines_->push_back("b" + name_ + "ru " + plug + " " + from + " i=max(0,20*(v(" + plug + "," + from + ")-0.3))");
            }
            lines_->push_back("b" + name_ + "r3 " + from + " " + out_.supply + " i=min(0.8,max(0,50*(min(3.3,2*v(" + from + "," +
                              out_.ground + "))-v(" + out_.supply + "," + out_.ground + "))))");
            lines_->push_back("c" + name_ + "y " + from + " " + out_.ground + " 10u");
            if (!out_.analogReference.empty()) {
                lines_->push_back("r" + name_ + "a " + out_.supply + " " + out_.analogReference + " 200");
            }
        } else if (usb) {
            regulator(node_(*usb), out_.supply, "3.3", esp32_ ? "0.8" : isPi_ ? "0.5"
                                                                              : "0.15",
                      "r3");
        } else if (const Pin* in = FirstPin(component_, {"VIN"})) {
            regulator(node_(*in), out_.supply, "5", "0.8", "r5");
        }
        if (const Pin* low = isLow_ ? nullptr : FirstPin(component_, {"3V3", "+3V3", "3.3V"})) {
            regulator(out_.supply, node_(*low), "3.3", "0.15", "r3");
            lines_->push_back("c" + name_ + "l " + node_(*low) + " " + out_.ground + " 1u");
        }
    }

    if (isPi_ && usb) {
        // The computer takes its power from 5 V. How much depends on the model and on what it does.
        const std::string from = node_(*usb);
        lines_->push_back("b" + name_ + "pi " + from + " " + out_.ground + " i=0.6*min(1,max(0,v(" + from + "," + out_.ground + ")-3.5))");
        lines_->push_back("c" + name_ + "pi " + from + " " + out_.ground + " 10u");
        circuit_.assumptions.push_back(component_.reference + " takes 0.6 A from 5 V, as a Raspberry Pi 4 does without much to do.");
    }

    if (const Pin* enable = esp32_ ? FirstPin(component_, {"EN", "CHIP_PU", "CHIP_EN", "RST", "RESET", "~{RST}", "~{RESET}"}) : nullptr) {
        if (pinCount_.contains(enable->net) && pinCount_.at(enable->net) > 1) {
            out_.enable = node_(*enable);
            if (usb) { // Boards have these two parts. A module or a chip needs them beside it.
                lines_->push_back("r" + name_ + "e " + out_.supply + " " + out_.enable + " 10k");
                lines_->push_back("c" + name_ + "e " + out_.enable + " " + out_.ground + " 100n");
            }
        }
    }
}

void ControllerParts::Connect(Controller::Pin p, const std::string& label) {
    const std::string own = name_ + "p" + std::to_string(count_++);
    if (const auto [first, isNew] = used_.try_emplace({p.port, p.bit}, p.node); !isNew) {
        if (first->second != p.node) { // The same pin of the chip at two places of an Arduino
            lines_->push_back("r" + own + " " + first->second + " " + p.node + " 0.01");
        }
        return;
    }
    // The pin conducts to the supply, to ground, weakly to the supply or not at all. The
    // program sets how well, through two sources that carry a conductance instead of a voltage.
    p.high = "v" + own + "h";
    p.low = "v" + own + "l";
    lines_->push_back(p.high + " " + own + "h 0 dc 0 external");
    lines_->push_back(p.low + " " + own + "l 0 dc 0 external");
    lines_->push_back("b" + own + "h " + inside_ + " " + own + " i=v(" + own + "h)*v(" + inside_ + "," + own + ")");
    lines_->push_back("b" + own + "l " + own + " " + out_.ground + " i=v(" + own + "l)*v(" + own + "," + out_.ground + ")");
    lines_->push_back("v" + own + " " + own + " " + p.node + " 0");
    lines_->push_back("r" + own + " " + own + " 0 1e8");
    CircuitPart part;
    part.reference = component_.reference;
    part.description = std::string("Pin P") + p.port + std::to_string(p.bit) + (isArduino_ ? " (" + label + ")" : "");
    if (isPico_ || esp32_ || isPi_) {
        part.description = "Pin GPIO" + std::to_string(p.bit);
    } else if (renode_ && renode_->ports == RenodeChip::Ports::Nrf52) {
        part.description = std::string("Pin P") + p.port + (p.bit < 10 ? ".0" : ".") + std::to_string(p.bit);
    } else if (renode_ && renode_->ports == RenodeChip::Ports::SiFive) {
        part.description = "Pin GPIO_" + std::to_string(p.bit);
    }
    part.plus = p.node;
    part.minus = out_.ground;
    part.current = "v" + own + "#branch";
    part.power = CircuitPart::Power::Partial;
    part.limitOf = CircuitPart::Limit::Current;
    part.limit = isPi_ ? 0.016 : isPico_ ? 0.012
                             : renode_   ? renode_->pinAmps
                                         : 0.04;
    circuit_.parts.push_back(std::move(part));
    out_.pins.push_back(std::move(p));
}

void ControllerParts::ConnectPins() {
    for (const auto& pin : component_.pins) {
        const auto pins = pinCount_.find(pin.net);
        if (pin.net.empty() || pins == pinCount_.end() || pins->second < 2) {
            continue;
        }
        const std::string label = Upper(pin.name);
        Controller::Pin p;
        p.node = node_(pin);
        std::smatch m;
        if (esp32_) {
            p.port = '0';
            p.bit = std::regex_search(label, m, esp32Name_) ? std::stoi(m[1]) : Esp32Pin(*esp32_, label);
            if (p.bit < 0 || p.bit >= esp32_->pins) {
                continue;
            }
        } else if (isPico_ || isPi_) {
            if (!std::regex_search(label, m, picoName_) || std::stoi(m[1]) >= (isPi_ ? kPiPins : kPicoPins)) {
                continue;
            }
            p.port = '0';
            p.bit = std::stoi(m[1]);
        } else if (renode_) {
            const bool isSiFive = renode_->ports == RenodeChip::Ports::SiFive;
            const auto& pattern = isSiFive ? siFiveName_ : renode_->ports == RenodeChip::Ports::Nrf52 ? nordicName_
                                                                                                      : stm32Name_;
            if (!std::regex_search(label, m, pattern)) {
                continue;
            }
            p.port = isSiFive ? '0' : m[1].str().front();
            p.bit = std::stoi(m[isSiFive ? 1 : 2]);
            const bool isStm32 = !isSiFive && renode_->ports != RenodeChip::Ports::Nrf52;
            if (p.bit >= (isStm32 ? 16 : 32) || p.port - (isStm32 ? 'A' : '0') >= renode_->portCount) {
                continue;
            }
        } else if (isArduino_ && std::regex_search(label, m, arduinoName_)) {
            const int index = std::stoi(m[2]);
            const auto port = ArduinoPort(m[1].str().front(), index, IsArduinoMega(component_));
            if (!port.empty()) {
                p.port = port[0];
                p.bit = port[1] - '0';
            } else if (m[1] == "A" && index < 8) {
                p.channel = index; // A6 and A7 of a Nano
            }
        } else if (!isArduino_ && std::regex_search(label, m, portName_)) {
            p.port = m[1].str().front();
            p.bit = std::stoi(m[2]);
        } else if (std::regex_search(label, m, analogName_)) {
            p.channel = std::stoi(m[1]);
        }
        const bool isClock = label.find("XTAL") != std::string::npos && !isArduino_ && !isLow_;
        if ((p.bit < 0 && p.channel < 0) || label.find("RESET") != std::string::npos || (isClock && firmware_.hertz != 8e6)) {
            continue;
        }
        if (p.bit < 0) {
            out_.pins.push_back(std::move(p));
            continue;
        }
        p.channel = esp32_ ? (IsEsp32Analog(*esp32_, p.bit) ? 0 : -1) : isPi_ ? -1
                                                                    : isPico_ ? (p.bit >= 26 ? p.bit - 26 : -1)
                                                                    : renode_ ? AnalogChannel(*renode_, p.port, p.bit)
                                                                              : AnalogChannel(out_.chip, p.port, p.bit);
        if (isPi_ && (p.bit == 2 || p.bit == 3)) { // For I2C, the board has these.
            lines_->push_back("r" + name_ + "u" + std::to_string(p.bit) + " " + out_.supply + " " + p.node + " 1.8k");
        }
        Connect(std::move(p), pin.name);
    }
}

} // namespace

void AddController(
    Circuit& circuit,
    const Component& drawn,
    const Firmware& firmware,
    int number,
    const std::map<std::string, int>& pinCount,
    const std::function<std::string(const Pin&)>& node) {
    ControllerParts(circuit, drawn, firmware, number, pinCount, node).Run();
}

} // namespace spark3d::electronics
