#include "pi_computer.hpp"

#include "component_models.hpp"
#include "displays.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <initializer_list>
#include <regex>
#include <utility>

namespace spark3d::electronics {

namespace {

/// The pins of the connector, from 1 to 40
constexpr auto kHeader = std::to_array<std::string_view>({
    "3V3",    "5V",     "GPIO2",  "5V",    "GPIO3", "GND",    "GPIO4",  "GPIO14", "GND",    "GPIO15", "GPIO17", "GPIO18", "GPIO27", "GND",
    "GPIO22", "GPIO23", "3V3",    "GPIO24", "GPIO10", "GND",  "GPIO9",  "GPIO25", "GPIO11", "GPIO8",  "GND",    "GPIO7",  "GPIO0",  "GPIO1",
    "GPIO5",  "GND",    "GPIO6",  "GPIO12", "GPIO13", "GND",  "GPIO19", "GPIO16", "GPIO26", "GPIO20", "GND",    "GPIO21",
});

const Pin* FindName(const Component& c, std::initializer_list<std::string_view> names) {
    for (const auto name : names) {
        const auto it = std::ranges::find_if(c.pins, [name](const Pin& p) { return Upper(p.name) == name && !p.net.empty(); });
        if (it != c.pins.end()) {
            return &*it;
        }
    }
    return nullptr;
}

} // namespace

bool IsPiComputer(std::string_view text) {
    static const std::regex pi("RASPBERRY[ _-]?PI|(^|[^A-Z])RPI([^A-Z]|$)");
    static const std::regex other("PICO|RP2[0-9]|CAMERA|DISPLAY|TOUCH");
    const std::string upper = Upper(std::string(text));
    return std::regex_search(upper, pi) && !std::regex_search(upper, other);
}

unsigned PiRevision(std::string_view text) {
    const std::string upper = Upper(std::string(text));
    static const std::regex model("(?:RASPBERRY[ _-]?PI|RPI)[ _-]?(?:(ZERO|0)[ _-]?(2)?|(?:MODEL[ _-]?)?(?:2[ _-])?([1-5]))");
    std::smatch m;
    if (!std::regex_search(upper, m, model)) {
        return 0xC03111;
    }
    if (m[1].matched) {
        return m[2].matched ? 0x902120 : 0x9000C1;
    }
    switch (m[3].str().front()) {
        case '1': return 0x900032;
        case '2': return 0xA01041;
        case '3': return 0xA02082;
        case '5': return 0xD04170;
        default: return 0xC03111;
    }
}

Component WithPiNames(Component component) {
    if (std::ranges::any_of(component.pins, [](const Pin& p) { return Upper(p.name).find("GPIO") != std::string::npos; })) {
        return component;
    }
    for (auto& pin : component.pins) {
        std::size_t number = 0;
        const auto* end = pin.number.data() + pin.number.size();
        const auto [next, error] = std::from_chars(pin.number.data(), end, number);
        if (error == std::errc() && next == end && number >= 1 && number <= kHeader.size()) {
            pin.name = kHeader[number - 1];
        }
    }
    return component;
}

std::string CheckPiProgram(std::string_view text) {
    constexpr std::size_t kMostBytes = std::size_t{1} << 20;
    const bool isText = !text.starts_with(':') && std::ranges::none_of(text, [](char c) { return c >= 0 && c < ' ' && c != '\n' && c != '\r' && c != '\t' && c != '\f'; });
    if (!isText || text.find_first_not_of(" \r\n\t") == std::string_view::npos) {
        return "This is not a Python program. A Raspberry Pi in Spark Designer runs .py files";
    }
    return text.size() > kMostBytes ? "The program is too long" : std::string();
}

bool IsProgramConverter(const Component& component) {
    static const std::regex converter("MCP3[02]0[48]");
    return std::regex_search(Upper(component.value), converter) && FindName(component, {"CH0"}) && FindName(component, {"CH1"});
}

void AddProgramConverter(Circuit& circuit, const Device& device, const Component& component, int number) {
    const auto leaveOut = [&](std::string reason) { circuit.leftOut.push_back({component.reference, std::move(reason)}); };
    const Pin* supply = FindName(component, {"VDD", "VCC"});
    const Pin* ground = FindName(component, {"AGND", "DGND", "VSS", "GND"});
    const Pin* reference = FindName(component, {"VREF", "VDD"});
    if (!supply || !ground || !reference) {
        leaveOut("Its supply pins are not named VDD and AGND, or are not connected");
        return;
    }
    const auto node = [&circuit](const Pin* pin) { return circuit.nodeOfNet.at(pin->net); };
    const JoinedNodes joined(circuit, device);
    const auto isAt = [&](const Controller& pi, const Pin* pin, int bit) {
        return pin && std::ranges::any_of(pi.pins, [&](const Controller::Pin& p) { return p.bit == bit && joined.Root(p.node) == joined.Root(node(pin)); });
    };
    const std::string value = Upper(component.value);
    for (const auto& controller : circuit.controllers) {
        const Pin* select = FindName(component, {"~{CS}/SHDN", "CS/SHDN", "~{CS}", "CS", "~CS", "NCS", "CS/~{SHDN}"});
        const int chosen = isAt(controller, select, 8) ? 8 : isAt(controller, select, 7) ? 7 : 0;
        if (controller.chip != kPiComputer || chosen == 0 || !isAt(controller, FindName(component, {"CLK", "SCLK", "SCK"}), 11) ||
            !isAt(controller, FindName(component, {"DIN", "DI", "MOSI"}), 10) || !isAt(controller, FindName(component, {"DOUT", "DO", "MISO"}), 9)) {
            continue;
        }
        ProgramConverter out;
        out.reference = component.reference;
        out.controller = controller.reference;
        out.select = chosen;
        out.bits = value.find("MCP32") != std::string::npos ? 12 : 10;
        const int count = value.find("08") != std::string::npos ? 8 : 4;
        const std::string name = "adc" + std::to_string(number);
        for (int i = 0; i < count; ++i) {
            const Pin* input = FindName(component, {"CH" + std::to_string(i)});
            out.inputs.push_back(input ? node(input) : "0");
            if (input) {
                circuit.netlist.push_back("r" + name + "i" + std::to_string(i) + " " + node(input) + " " + node(ground) + " 1e8");
            }
        }
        out.analogReference = node(reference);
        out.ground = node(ground);
        circuit.netlist.push_back("r" + name + "s " + node(supply) + " " + out.ground + " 10k"); // About 0.4 mA
        circuit.assumptions.push_back(component.reference + " gives its values to the program of " + controller.reference + " directly. Its SPI signals are not in the graph.");
        circuit.converters.push_back(std::move(out));
        return;
    }
    leaveOut("It only works on the SPI pins of a Raspberry Pi with a program: GPIO9, GPIO10 and GPIO11, and GPIO8 or GPIO7 at CS");
}

} // namespace spark3d::electronics
