#include "plc.hpp"

#include "component_models.hpp"

#include "plc_program.hpp"

#include <algorithm>
#include <initializer_list>
#include <regex>
#include <set>
#include <utility>

namespace spark3d::electronics {

namespace {

const Pin* FindPin(const Component& c, std::initializer_list<std::string_view> names) {
    for (const auto name : names) {
        const auto it = std::ranges::find_if(c.pins, [name](const Pin& p) { return Upper(p.name) == name; });
        if (it != c.pins.end()) {
            return &*it;
        }
    }
    return nullptr;
}

const Pin* SupplyPin(const Component& c) {
    return FindPin(c, {"24V", "+24V", "24VDC", "L+", "V+", "VCC", "VDD"});
}

const Pin* GroundPin(const Component& c) {
    return FindPin(c, {"GND", "0V", "M", "L-", "V-", "COM"});
}

} // namespace

std::optional<std::string> PlcPlace(std::string_view terminal) {
    static const std::regex bit(R"(%?([IQ])X?(\d{1,4})\.([0-7]))");
    static const std::regex numbered(R"((I|DI|Q|DQ|DO)_?(\d{1,4}))");
    static const std::regex word(R"((%IW|IW|AIW|AI|%QW|QW|AQW|AQ|AO)_?(\d{1,4}))");
    const std::string label = Upper(std::string(terminal));
    std::smatch m;
    if (std::regex_match(label, m, bit)) {
        return m[1].str() + "X" + std::to_string(std::stoi(m[2])) + "." + m[3].str();
    }
    if (std::regex_match(label, m, numbered)) {
        const int number = std::stoi(m[2]);
        return std::string(m[1].str().find('I') != std::string::npos ? "IX" : "QX") + std::to_string(number / 8) + "." + std::to_string(number % 8);
    }
    if (std::regex_match(label, m, word)) {
        return std::string(m[1].str().find('I') != std::string::npos ? "IW" : "QW") + std::to_string(std::stoi(m[2]));
    }
    return std::nullopt;
}

bool IsPlc(const Component& component) {
    static const std::regex name("(^|[^A-Z])(OPEN)?PLC($|[^A-Z])");
    const std::string value = Upper(component.value);
    return std::regex_search(value, name) && SupplyPin(component) && GroundPin(component) &&
           std::ranges::any_of(component.pins, [](const Pin& p) { return PlcPlace(p.name).has_value(); });
}

std::string CheckPlcProgram(std::string_view text) {
    try {
        static_cast<void>(plc::Compile(text));
        return {};
    } catch (const plc::ProgramError& e) {
        return e.what();
    }
}

double PlcInterval(std::string_view text) {
    return static_cast<double>(plc::ShortestInterval(*plc::Compile(text))) * 1e-9;
}

void AddPlc(Circuit& circuit, const Component& component, const Firmware& firmware, int number, const std::map<std::string, int>& pinCount,
            const std::function<std::string(const Pin&)>& node) {
    Controller out;
    out.reference = component.reference;
    out.chip = kPlcChip;
    out.hex = firmware.hex;
    out.supply = node(*SupplyPin(component));
    out.ground = node(*GroundPin(component));

    const std::string name = "plc" + std::to_string(number);
    auto& lines = circuit.netlist;
    // Everything the controller takes goes through this source, which measures it.
    const std::string inside = name + "v";
    lines.push_back("v" + name + "s " + out.supply + " " + inside + " 0");
    lines.push_back("b" + name + "s " + inside + " " + out.ground + " i=0.1*min(1,max(0,(v(" + inside + "," + out.ground + ")-10)/5))");
    // A coil that is switched off pushes its current through this.
    lines.push_back(".model " + name + "d d(is=1e-12 rs=0.05)");
    CircuitPart own;
    own.reference = component.reference;
    own.description = "Logic controller";
    own.plus = out.supply;
    own.minus = out.ground;
    own.current = "v" + name + "s#branch";
    own.power = CircuitPart::Power::Partial; // Part of the current goes to what its outputs feed.
    own.limitOf = CircuitPart::Limit::Voltage;
    own.limit = 30.0;
    circuit.parts.push_back(std::move(own));

    std::map<std::string, std::string> nodes; // Of each place
    int count = 0;
    for (const auto& pin : component.pins) {
        const auto place = PlcPlace(pin.name);
        if (!place) {
            continue;
        }
        const auto pins = pinCount.find(pin.net);
        const bool isConnected = pins != pinCount.end() && pins->second > 1;
        const auto [first, isNew] = nodes.try_emplace(*place, isConnected ? node(pin) : std::string());
        if (!isConnected || (!isNew && !first->second.empty())) {
            continue;
        }
        first->second = node(pin);
        const std::string id = name + "p" + std::to_string(count++);
        const bool isInput = place->front() == 'I';
        const bool isAnalog = (*place)[1] == 'W';
        Controller::Pin p;
        p.port = place->front();
        p.node = first->second;
        p.address = *place;
        if (isInput) {
            // A digital input takes 3.5 mA at 24 V.
            lines.push_back("v" + id + " " + p.node + " " + id + " 0");
            lines.push_back("r" + id + " " + id + " " + out.ground + (isAnalog ? " 100k" : " 6.8k"));
        } else {
            p.high = "v" + id + "h";
            lines.push_back(p.high + " " + id + "h 0 dc 0 external");
            lines.push_back("v" + id + " " + id + " " + p.node + " 0");
            if (isAnalog) { // The source holds the voltage of the output.
                lines.push_back("b" + id + " " + id + "o " + out.ground + " v=v(" + id + "h)");
                lines.push_back("r" + id + " " + id + "o " + id + " 10");
            } else { // The source holds how well the output conducts to the supply.
                lines.push_back("b" + id + " " + inside + " " + id + " i=v(" + id + "h)*v(" + inside + "," + id + ")");
                lines.push_back("d" + id + " " + out.ground + " " + id + " " + name + "d");
                lines.push_back("r" + id + " " + id + " " + out.ground + " 100k");
            }
        }
        CircuitPart part;
        part.reference = component.reference;
        part.description = std::string(isAnalog ? "Analog " : "") + (isInput ? (isAnalog ? "input " : "Input ") : (isAnalog ? "output " : "Output ")) + pin.name;
        part.plus = p.node;
        part.minus = out.ground;
        part.current = "v" + id + "#branch";
        part.power = CircuitPart::Power::Partial;
        part.limitOf = isInput ? CircuitPart::Limit::Voltage : CircuitPart::Limit::Current;
        part.limit = isInput ? (isAnalog ? 12.0 : 30.0) : (isAnalog ? 0.02 : 0.5);
        part.shows = isAnalog ? CircuitPart::Shows::Nothing : CircuitPart::Shows::Terminal;
        circuit.parts.push_back(std::move(part));
        out.pins.push_back(std::move(p));
    }
    std::set<std::string> missing;
    for (const auto& address : plc::UsedAddresses(*plc::Compile(firmware.hex))) {
        const std::string text = plc::ToText(address);
        if (address.area != 'M' && !nodes.contains(text.substr(1))) {
            missing.insert(text);
        }
    }
    if (!missing.empty()) {
        std::string all;
        for (const auto& text : missing) {
            all += (all.empty() ? "" : ", ") + text;
        }
        circuit.assumptions.push_back(component.reference + ": it has no terminal for " + all + ", which its program uses. Such inputs stay 0");
    }
    circuit.controllers.push_back(std::move(out));
}

} // namespace spark3d::electronics
