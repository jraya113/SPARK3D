#include "displays.hpp"

#include "pi_computer.hpp"

#include <algorithm>
#include <array>
#include <regex>
#include <set>
#include <string_view>
#include <utility>

namespace spark3d::electronics {

namespace {

const Pin* FindName(const Component& c, std::initializer_list<std::string_view> names) {
    for (const auto name : names) {
        const auto it = std::ranges::find_if(c.pins, [name](const Pin& p) { return Upper(p.name) == name && !p.net.empty(); });
        if (it != c.pins.end()) {
            return &*it;
        }
    }
    return nullptr;
}

std::string ValueAndPackage(const Component& c) {
    return Upper(c.value + " " + c.package);
}

bool HasPixels(const Component& c) {
    const std::string text = ValueAndPackage(c);
    return (text.find("SSD1306") != std::string::npos || text.find("SH1106") != std::string::npos) && FindName(c, {"SDA", "SDA/MOSI"}) &&
           FindName(c, {"SCL", "SCK", "SCL/SCK"});
}

const Pin* DataPin(const Component& c, int bit) {
    const std::string number = std::to_string(bit);
    return FindName(c, {"DB" + number, "D" + number});
}

bool HasTextOnWires(const Component& c) {
    return FindName(c, {"RS"}) && FindName(c, {"E", "EN"}) && DataPin(c, 4) && DataPin(c, 7);
}

bool HasTextOnI2c(const Component& c) {
    const std::string text = ValueAndPackage(c);
    return (text.find("LCD") != std::string::npos || text.find("HD44780") != std::string::npos) && FindName(c, {"SDA"}) && FindName(c, {"SCL"});
}

/// The columns and lines of a text display, from a value such as "LCD-016N002L" or "LCD2004".
std::pair<int, int> TextSize(const Component& c, bool& isKnown) {
    static const std::regex pattern(R"((?:^|[^0-9])0?(8|08|16|20|40)(?:0?N0?0?|X|0)([124])(?:[^0-9]|$))");
    const std::string text = ValueAndPackage(c);
    std::smatch m;
    static const std::regex linesFirst(R"((?:^|[^0-9])0([124])(08|16|20|40)(?:[^0-9]|$))");
    if (std::regex_search(text, m, linesFirst)) { // "NHD-0420H1Z"
        isKnown = true;
        return {std::stoi(m[2]), std::stoi(m[1])};
    }
    isKnown = std::regex_search(text, m, pattern);
    return isKnown ? std::pair{std::stoi(m[1]), std::stoi(m[2])} : std::pair{16, 2};
}

/// The pins that the I2C hardware of a chip uses: data and clock.
std::pair<std::string_view, std::string_view> I2cPins(const std::string& chip) {
    const auto isOneOf = [&chip](std::initializer_list<std::string_view> names) {
        return std::ranges::any_of(names, [&chip](std::string_view name) { return chip.starts_with(name); });
    };
    if (chip == kPiComputer) {
        return {"02", "03"};
    }
    if (isOneOf({"atmega128", "atmega2560", "atmega2561", "atmega32u4"}) && !chip.starts_with("atmega1284")) {
        return {"D1", "D0"};
    }
    if (isOneOf({"atmega48", "atmega88", "atmega168", "atmega328"}) || chip == "atmega8") {
        return {"C4", "C5"};
    }
    if (isOneOf({"atmega164", "atmega324", "atmega644", "atmega1284"}) || chip == "atmega16" || chip == "atmega32") {
        return {"C1", "C0"};
    }
    return {};
}

} // namespace

JoinedNodes::JoinedNodes(const Circuit& circuit, const Device& device) {
    for (const auto& link : device.links) {
        const std::string from = Root(circuit.nodeOfNet.at(link.from));
        const std::string to = Root(circuit.nodeOfNet.at(link.to));
        if (from != to) {
            parent_[from] = to;
        }
    }
}

std::string JoinedNodes::Root(std::string node) const {
    for (auto it = parent_.find(node); it != parent_.end(); it = parent_.find(node)) {
        node = it->second;
    }
    return node;
}

bool IsProgramDisplay(const Component& component) {
    return HasPixels(component) || HasTextOnWires(component) || HasTextOnI2c(component);
}

void AddProgramDisplay(Circuit& circuit, const Device& device, const Component& component) {
    const auto leaveOut = [&](std::string reason) { circuit.leftOut.push_back({component.reference, std::move(reason)}); };
    const std::string text = ValueAndPackage(component);
    if (Upper(component.value).find("DNP") != std::string::npos) {
        leaveOut("It is marked as not fitted");
        return;
    }
    const Pin* supply = FindName(component, {"VDD", "VCC", "VIN", "5V", "3V3", "+5V", "+3V3"});
    const Pin* ground = FindName(component, {"VSS", "GND"});
    if (!supply || !ground) {
        leaveOut("Its supply pins are not named VDD and VSS, or are not connected");
        return;
    }

    const JoinedNodes joined(circuit, device);
    const auto root = [&joined](std::string node) { return joined.Root(std::move(node)); };
    const auto end = [&](const Pin* pin) { return pin ? root(circuit.nodeOfNet.at(pin->net)) : std::string(); };

    ProgramDisplay out;
    out.reference = component.reference;
    out.supply = circuit.nodeOfNet.at(supply->net);
    out.ground = circuit.nodeOfNet.at(ground->net);
    const auto pinAt = [&](const Controller& controller, const Pin* pin) {
        const std::string node = end(pin);
        if (node.empty() || node == root("0")) {
            return ProgramDisplay::Pin{};
        }
        const auto it = std::ranges::find_if(controller.pins, [&](const Controller::Pin& p) { return p.bit >= 0 && root(p.node) == node; });
        return it == controller.pins.end() ? ProgramDisplay::Pin{} : ProgramDisplay::Pin{it->port, it->bit};
    };

    const bool hasPixels = HasPixels(component);
    const bool isOnI2c = hasPixels || !HasTextOnWires(component);
    if (hasPixels) {
        out.kind = ProgramDisplay::Kind::Pixels;
        out.columns = 128;
        out.rows = text.find("128X32") != std::string::npos || text.find("12832") != std::string::npos ? 32 : 64;
        out.isSh1106 = text.find("SH1106") != std::string::npos;
        out.address = 0x3C;
    } else {
        bool isKnown = false;
        std::tie(out.columns, out.rows) = TextSize(component, isKnown);
        if (!isKnown) {
            circuit.assumptions.push_back(component.reference + " is taken as a display with 2 lines of 16 characters. Write another size in its value, such as LCD2004.");
        }
        if (isOnI2c) {
            out.address = 0x27;
        }
    }
    if (isOnI2c) {
        static const std::regex address("0X([0-7][0-9A-F])");
        std::smatch m;
        const std::string value = Upper(component.value);
        if (std::regex_search(value, m, address)) {
            out.address = std::stoi(m[1], nullptr, 16);
        }
    }

    bool hasOtherChip = false;
    for (const auto& controller : circuit.controllers) {
        if (!controller.hex.empty() && controller.chip != kPiComputer) {
            hasOtherChip = true;
            continue;
        }
        if (isOnI2c) {
            const auto [data, clock] = I2cPins(controller.chip);
            const auto isAt = [](const ProgramDisplay::Pin& pin, std::string_view name) {
                return !name.empty() && pin.port == name[0] && pin.bit == name[1] - '0';
            };
            if (!isAt(pinAt(controller, FindName(component, {"SDA", "SDA/MOSI"})), data) ||
                !isAt(pinAt(controller, FindName(component, {"SCL", "SCK", "SCL/SCK"})), clock)) {
                continue;
            }
        } else {
            out.pins.clear();
            for (const Pin* pin : {FindName(component, {"RS"}), FindName(component, {"R/W", "RW", "R/~{W}"}), FindName(component, {"E", "EN"})}) {
                out.pins.push_back(pinAt(controller, pin));
            }
            for (int bit = 0; bit < 8; ++bit) {
                out.pins.push_back(pinAt(controller, DataPin(component, bit)));
            }
            const bool isComplete = out.pins[0].port && out.pins[2].port && std::all_of(out.pins.end() - 4, out.pins.end(), [](const auto& p) { return p.port != 0; });
            if (!isComplete) {
                continue;
            }
        }
        out.controller = controller.reference;
        circuit.assumptions.push_back(component.reference + " gets what the program of " + controller.reference + " sends directly. " +
                                      (isOnI2c ? "Its I2C signals are not in the graph, and its address is 0x" +
                                                     std::string(1, "0123456789ABCDEF"[out.address / 16]) + "0123456789ABCDEF"[out.address % 16] + "."
                                               : std::string("Its own current is not simulated.")));
        circuit.displays.push_back(std::move(out));
        return;
    }
    leaveOut(circuit.controllers.empty() ? "A display shows something only when a microcontroller with a program drives it"
             : hasOtherChip              ? "Text and pixel displays only work with a Raspberry Pi and with 8-bit AVR chips, such as those of an Arduino Uno"
             : isOnI2c                   ? "It is not connected to the I2C pins of a microcontroller with a program"
                                         : "Its pins RS, E and D4 to D7 are not all connected to one microcontroller with a program");
}

} // namespace spark3d::electronics
