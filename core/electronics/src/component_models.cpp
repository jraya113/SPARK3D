#include "component_models.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <initializer_list>
#include <regex>
#include <set>
#include <string_view>

namespace spark3d::electronics {

namespace {

constexpr double kThermalVoltage = 0.02585;

bool Contains(const std::string& text, std::string_view part) {
    return text.find(part) != std::string::npos;
}

bool ContainsAny(const std::string& text, std::initializer_list<std::string_view> parts) {
    return std::ranges::any_of(parts, [&text](std::string_view part) { return Contains(text, part); });
}

/// The letters at the start of a reference: "R" for "R12".
std::string Prefix(const std::string& reference) {
    const auto end = std::ranges::find_if_not(reference, [](char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); });
    return Upper(std::string(reference.begin(), end));
}

const Pin* FindPin(const Component& component, std::initializer_list<std::string_view> names) {
    for (const auto name : names) {
        for (const auto& pin : component.pins) {
            if (Upper(pin.name) == name) {
                return &pin;
            }
        }
    }
    return nullptr;
}

const Pin* PinNumber(const Component& component, std::string_view number) {
    const auto it = std::ranges::find(component.pins, number, &Pin::number);
    return it == component.pins.end() ? nullptr : &*it;
}

/// How many contacts a component has. Pads with the same number are one contact.
std::size_t ContactCount(const Component& component) {
    std::set<std::string> numbers;
    for (const auto& pin : component.pins) {
        numbers.insert(pin.number);
    }
    return numbers.size();
}

double ResistorPower(const std::string& package) {
    static constexpr std::array<std::pair<std::string_view, double>, 12> kRatings{{
        {"0201", 0.05}, {"0402", 0.063}, {"0603", 0.1}, {"0805", 0.125}, {"1206", 0.25}, {"1210", 0.5},
        {"2010", 0.75}, {"2512", 1.0}, {"DIN0204", 0.25}, {"DIN0207", 0.25}, {"DIN0309", 0.5}, {"DIN0414", 1.0}}};
    for (const auto& [size, watts] : kRatings) {
        if (Contains(package, size)) {
            return watts;
        }
    }
    return 0.0;
}

/// The voltage in a name such as "AMS1117-3.3", "LD1117S33", "7805", "3V3" or "BZX84C5V1".
/// `inTenths` also reads "33" as 3.3 V, which is common for regulators only.
double VoltageInName(const std::string& name, bool inTenths = false) {
    std::smatch m;
    static const std::regex separated(R"((\d{1,2})[.V](\d{1,2}))");
    static const std::regex series78(R"(78[LMS]?(\d\d))");
    static const std::regex tenths(R"((?:1117|[A-Z-])(?:[A-Z-]*)([1-9]\d)(?:0?\d)?[A-Z]*$)");
    static const std::regex whole(R"((\d{1,2})V)");
    if (std::regex_search(name, m, series78)) {
        return std::stod(m[1]);
    }
    if (std::regex_search(name, m, separated)) {
        return std::stod(m[1].str()) + std::stod(m[2].str()) / (m[2].length() == 1 ? 10.0 : 100.0);
    }
    if (std::regex_search(name, m, whole)) {
        return std::stod(m[1]);
    }
    if (!inTenths) {
        return 0.0;
    }
    static const std::regex common(R"([A-Z-]0?(5|9|12|15|24)$)");
    if (std::regex_search(name, m, common)) {
        return std::stod(m[1]);
    }
    if (std::regex_search(name, m, tenths)) {
        return std::stod(m[1]) / 10.0;
    }
    return 0.0;
}

ModelOutput NoModel(std::string reason) {
    ModelOutput out;
    out.leftOut = std::move(reason);
    return out;
}

ModelOutput TwoPins(const Component& c, const std::string& id, const std::function<std::string(const Pin&)>& node, char kind) {
    if (ContactCount(c) != 2) {
        return NoModel("It does not have two pins");
    }
    const auto value = ParseQuantity(c.value);
    if (!value || *value < 0.0 || (kind != 'r' && *value == 0.0)) {
        return NoModel("Its value \"" + c.value + "\" is not a number with a unit");
    }
    // A capacitor of 1 F or more is far more likely a value in pF without its unit.
    if (kind != 'r' && *value >= 1.0) {
        return NoModel("Its value \"" + c.value + "\" has no unit");
    }
    const auto& first = c.pins.front();
    const auto second = std::ranges::find_if(c.pins, [&first](const Pin& p) { return p.number != first.number; });
    const std::string a = node(first);
    const std::string b = node(*second);
    ModelOutput out;
    CircuitPart part;
    part.reference = c.reference;
    part.plus = a;
    part.minus = b;
    if (kind == 'r') {
        part.description = "Resistor " + c.value;
        part.resistance = std::max(*value, 1e-3);
        part.limit = ResistorPower(Upper(c.package));
        part.limitOf = part.limit > 0.0 ? CircuitPart::Limit::Power : CircuitPart::Limit::None;
        out.lines.push_back("r" + id + " " + a + " " + b + " " + SpiceNumber(part.resistance));
    } else if (kind == 'c') {
        part.description = "Capacitor " + c.value;
        part.current = "@c" + id + "[i]";
        part.powerKnown = false; // It stores energy and gives it back.
        static const std::regex rating(R"([/ ,_-](\d+(?:\.\d+)?) ?V)");
        std::smatch m;
        const std::string text = Upper(c.value);
        if (std::regex_search(text, m, rating)) {
            part.limit = std::stod(m[1]);
            part.limitOf = CircuitPart::Limit::Voltage;
        }
        // A real capacitor has some resistance. It also keeps the simulator from very steep currents.
        out.lines.push_back("r" + id + "s " + a + " " + id + "x 0.02");
        out.lines.push_back("c" + id + " " + id + "x " + b + " " + SpiceNumber(*value));
    } else {
        part.description = "Inductor " + c.value;
        part.current = "@l" + id + "[i]";
        part.powerKnown = false;
        out.lines.push_back("r" + id + "s " + a + " " + id + "x 0.05");
        out.lines.push_back("l" + id + " " + id + "x " + b + " " + SpiceNumber(*value));
    }
    out.parts.push_back(std::move(part));
    return out;
}

/// A diode that has the voltage `volts` at the current `amps`.
std::string DiodeModel(double volts, double amps, double emission, double ohms, const std::string& more) {
    const double saturation = amps / std::exp((volts - amps * ohms) / (emission * kThermalVoltage));
    return "d(is=" + SpiceNumber(saturation) + " n=" + SpiceNumber(emission) + " rs=" + SpiceNumber(ohms) + more + ")";
}

ModelOutput Diode(const Component& c, const std::string& id, const std::function<std::string(const Pin&)>& node) {
    // Pin 1 is the cathode in the libraries of KiCad.
    const Pin* cathode = FindPin(c, {"K", "C", "CATHODE"});
    const Pin* anode = FindPin(c, {"A", "ANODE"});
    if (ContactCount(c) != 2) {
        return NoModel("Only diodes with two pins have a model");
    }
    if (!cathode || !anode) {
        cathode = PinNumber(c, "1");
        anode = PinNumber(c, "2");
    }
    if (!cathode || !anode) {
        return NoModel("Its pins are not named A and K");
    }
    ModelOutput out;
    const std::string name = Upper(c.value);
    const std::string all = name + " " + Upper(c.package);
    std::string model;
    std::string kind = "Diode";
    double limit = 0.0;
    if (Contains(all, "LED")) {
        kind = "LED";
        limit = 0.02;
        double volts = 2.0;
        if (ContainsAny(name, {"BLUE", "WHITE", "UV"})) {
            volts = 3.0;
        } else if (Contains(name, "GREEN")) {
            volts = 2.1;
        } else if (Contains(name, "RED")) {
            volts = 1.9;
        } else if (!ContainsAny(name, {"YELLOW", "ORANGE", "AMBER"})) {
            out.assumptions.push_back(c.reference + " is an LED of unknown color. It is simulated with 2 V.");
        }
        model = DiodeModel(volts, 0.01, 2.0, 5.0, " cjo=20p");
    } else if (ContainsAny(name, {"ZENER", "BZX", "BZV", "BZT", "1N47", "MMSZ"})) {
        const double volts = VoltageInName(name);
        if (volts <= 0.0) {
            return NoModel("The voltage of this Zener diode is not in its value");
        }
        kind = "Zener diode";
        model = DiodeModel(0.75, 0.01, 1.7, 1.0, " bv=" + SpiceNumber(volts) + " ibv=5m cjo=50p");
    } else if (ContainsAny(name, {"1N58", "SS1", "SS2", "SS3", "SK3", "MBR", "B5819"})) {
        kind = "Schottky diode";
        limit = 1.0;
        model = DiodeModel(0.45, 1.0, 1.05, 0.05, " cjo=100p");
    } else if (ContainsAny(name, {"BAT", "SCHOTTKY"})) {
        kind = "Schottky diode";
        limit = 0.2;
        model = DiodeModel(0.38, 0.01, 1.05, 3.0, " cjo=7p");
    } else if (ContainsAny(name, {"1N400", "M7", "S1M", "GS1", "US1"})) {
        limit = 1.0;
        model = DiodeModel(0.93, 1.0, 1.7, 0.04, " cjo=15p tt=5u");
    } else {
        if (Contains(name, "4148") || Contains(name, "1N914")) {
            limit = 0.2;
        } else {
            out.assumptions.push_back(c.reference + " (" + c.value + ") is simulated as a small silicon diode.");
        }
        model = DiodeModel(0.72, 0.01, 1.8, 0.6, " cjo=1p tt=4n");
    }
    out.lines.push_back(".model m" + id + " " + model);
    out.lines.push_back("d" + id + " " + node(*anode) + " " + node(*cathode) + " m" + id);
    CircuitPart part;
    part.reference = c.reference;
    part.description = kind + " " + c.value;
    part.plus = node(*anode);
    part.minus = node(*cathode);
    part.current = "@d" + id + "[id]";
    part.limit = limit;
    part.limitOf = limit > 0.0 ? CircuitPart::Limit::Current : CircuitPart::Limit::None;
    out.parts.push_back(std::move(part));
    return out;
}

struct FieldEffect {
    std::string_view name;
    bool isN;
    double threshold;  // V
    double resistance; // Ohm when switched on
    double at;         // Gate voltage for that resistance
    double amps;
};

// Typical values, rounded.
constexpr std::array<FieldEffect, 13> kFieldEffects{{
    {"2N7000", true, 2.1, 2.0, 10.0, 0.2},
    {"2N7002", true, 2.1, 2.5, 10.0, 0.2},
    {"BSS138", true, 1.3, 1.4, 4.5, 0.2},
    {"AO3400", true, 1.0, 0.03, 4.5, 5.0},
    {"IRLML6344", true, 0.8, 0.03, 4.5, 5.0},
    {"IRLZ44", true, 1.5, 0.025, 5.0, 40.0},
    {"IRF540", true, 3.0, 0.05, 10.0, 25.0},
    {"AO3401", false, 0.9, 0.06, 4.5, 4.0},
    {"IRLML6402", false, 0.8, 0.06, 4.5, 3.5},
    {"BSS84", false, 1.7, 5.0, 10.0, 0.13},
    {"IRF9540", false, 3.0, 0.12, 10.0, 18.0},
    {"NMOS", true, 2.0, 0.05, 10.0, 0.0},
    {"PMOS", false, 2.0, 0.05, 10.0, 0.0},
}};

ModelOutput Transistor(const Component& c, const std::string& id, const std::function<std::string(const Pin&)>& node) {
    const std::string name = Upper(c.value);
    ModelOutput out;
    CircuitPart part;
    part.reference = c.reference;
    const Pin* gate = FindPin(c, {"G"});
    const Pin* drain = FindPin(c, {"D"});
    const Pin* source = FindPin(c, {"S"});
    if (gate && drain && source) {
        const auto type = std::ranges::find_if(kFieldEffects, [&name](const FieldEffect& f) { return Contains(name, f.name); });
        if (type == kFieldEffects.end()) {
            return NoModel("There is no model of this transistor");
        }
        const double sign = type->isN ? 1.0 : -1.0;
        const double gain = 1.0 / (type->resistance * (type->at - type->threshold));
        out.lines.push_back(".model m" + id + (type->isN ? " nmos" : " pmos") + "(level=1 vto=" + SpiceNumber(sign * type->threshold) +
                            " kp=" + SpiceNumber(gain) + " lambda=0.01 cgso=0 cgdo=0)");
        const std::string s = node(*source);
        const std::string d = node(*drain);
        const std::string g = node(*gate);
        out.lines.push_back("m" + id + " " + d + " " + g + " " + s + " " + s + " m" + id + " w=1 l=1");
        // The gate takes charge, more of it in a larger transistor, and there is a diode in every one.
        const double charge = std::clamp(5e-11 / std::sqrt(type->resistance), 2e-11, 2e-9);
        out.lines.push_back("c" + id + "g " + g + " " + s + " " + SpiceNumber(charge));
        out.lines.push_back(".model b" + id + " " + DiodeModel(0.8, 0.5, 1.5, 0.05, " cjo=50p"));
        out.lines.push_back("d" + id + "b " + (type->isN ? s + " " + d : d + " " + s) + " b" + id);
        part.description = "Transistor " + c.value;
        part.plus = d;
        part.minus = s;
        part.current = "@m" + id + "[id]";
        part.currentSign = 1.0;
        part.limit = type->amps;
    } else {
        const Pin* base = FindPin(c, {"B"});
        const Pin* collector = FindPin(c, {"C"});
        const Pin* emitter = FindPin(c, {"E"});
        if (!base || !collector || !emitter) {
            return NoModel("Its pins are not named B, C, E or G, D, S");
        }
        const bool isN = ContainsAny(name, {"NPN", "2N3904", "2N2222", "BC237", "BC337", "BC54", "BC817", "BC84", "MMBT3904", "MMBT2222",
                                            "S8050", "SS8050", "TIP31", "TIP41", "2N3055", "BD139"});
        const bool isP = ContainsAny(name, {"PNP", "2N3906", "2N2907", "BC307", "BC327", "BC55", "BC807", "BC85", "MMBT3906", "MMBT2907",
                                            "S8550", "SS8550", "TIP32", "TIP42", "MJ2955", "BD140"});
        if (isN == isP) {
            return NoModel("There is no model of this transistor");
        }
        const bool isLarge = ContainsAny(name, {"TIP", "3055", "2955", "BD1"});
        out.lines.push_back(".model m" + id + (isN ? " npn(" : " pnp(") +
                            (isLarge ? "is=1e-12 bf=80 vaf=100 rb=1 rc=0.1 cje=200p cjc=100p tf=20n tr=500n)"
                                     : "is=2e-14 bf=200 vaf=100 ikf=0.3 rb=10 rc=0.5 cje=12p cjc=5p tf=500p tr=80n)"));
        out.lines.push_back("q" + id + " " + node(*collector) + " " + node(*base) + " " + node(*emitter) + " m" + id);
        part.description = "Transistor " + c.value;
        part.plus = node(*collector);
        part.minus = node(*emitter);
        part.current = "@q" + id + "[ic]";
        part.limit = isLarge ? 0.0 : 0.2;
    }
    part.limitOf = part.limit > 0.0 ? CircuitPart::Limit::Current : CircuitPart::Limit::None;
    out.parts.push_back(std::move(part));
    return out;
}

struct Regulator {
    const Pin* in = nullptr;
    const Pin* out = nullptr;
    const Pin* ground = nullptr;
    double volts = 0.0;
};

/// A linear regulator with a fixed output. Switching regulators need parts around them that this
/// model would ignore, so they are not taken for one.
Regulator FindRegulator(const Component& c) {
    Regulator r;
    r.in = FindPin(c, {"VI", "IN", "VIN"});
    r.out = FindPin(c, {"VO", "OUT", "VOUT"});
    r.ground = FindPin(c, {"GND", "VSS"});
    if (!r.in || !r.out || !r.ground || FindPin(c, {"FB", "SW", "LX", "BOOT", "BST"})) {
        return {};
    }
    r.volts = VoltageInName(Upper(c.value), true);
    return r.volts > 0.0 ? r : Regulator{};
}

ModelOutput LinearRegulator(
    const Component& c, const Regulator& r, const std::string& id, const std::function<std::string(const Pin&)>& node) {
    const std::string name = Upper(c.value);
    const double dropout = std::regex_search(name, std::regex("78[LMS]?\\d\\d")) ? 1.7 : Contains(name, "1117") ? 1.1 : 0.3;
    const std::string in = node(*r.in);
    const std::string to = node(*r.out);
    const std::string ground = node(*r.ground);
    ModelOutput out;
    // Passes as much current as holds the output at its voltage, up to a limit, and none backwards.
    // The input has to be higher than the output by the dropout. A little current runs the part.
    const std::string most = std::regex_search(name, std::regex("78[LMS]?\\d\\d|1117")) ? "1.2" : "0.4";
    out.lines.push_back("v" + id + " " + in + " " + id + "a 0");
    out.lines.push_back("b" + id + " " + id + "a " + to + " i=min(" + most + ",max(0,50*(min(" + SpiceNumber(r.volts) + ",v(" + in + "," + ground +
                        ")-" + SpiceNumber(dropout) + ")-v(" + to + "," + ground + "))))");
    out.lines.push_back("b" + id + "i " + in + " " + ground + " i=(v(" + in + "," + ground + ")>1?0.002:0)");
    CircuitPart part;
    part.reference = c.reference;
    part.description = "Voltage regulator " + c.value;
    part.plus = in;
    part.minus = to;
    part.current = "v" + id + "#branch";
    out.parts.push_back(std::move(part));
    return out;
}

ModelOutput OperationalAmplifier(const Component& c, const std::string& id, const std::function<std::string(const Pin&)>& node) {
    // The pins of these types are always in the same places. Each row: output, minus, plus.
    static constexpr std::array<std::array<std::string_view, 3>, 2> kDual{{{"1", "2", "3"}, {"7", "6", "5"}}};
    static constexpr std::array<std::array<std::string_view, 3>, 4> kQuad{
        {{"1", "2", "3"}, {"7", "6", "5"}, {"8", "9", "10"}, {"14", "13", "12"}}};
    const std::string name = Upper(c.value);
    const bool isRailToRail = ContainsAny(name, {"MCP6002", "MCP6004", "MCP602", "LMV358", "LMV324", "TLV2372"});
    const bool isQuad = ContainsAny(name, {"LM324", "LMV324", "TL074", "TL084", "MCP6004", "MCP604"});
    const Pin* positive = PinNumber(c, isQuad ? "4" : "8");
    const Pin* negative = PinNumber(c, isQuad ? "11" : "4");
    if (!positive || !negative) {
        return NoModel("Its pins are not where this amplifier has them");
    }
    const std::string p = node(*positive);
    const std::string n = node(*negative);
    ModelOutput out;
    const auto add = [&](const std::array<std::string_view, 3>& pins, int unit) {
        const Pin* to = PinNumber(c, pins[0]);
        const Pin* minus = PinNumber(c, pins[1]);
        const Pin* plus = PinNumber(c, pins[2]);
        if (!to || !minus || !plus) {
            return;
        }
        const std::string u = id + static_cast<char>('a' + unit);
        const std::string x = u + "x";
        // Gain 100,000, bandwidth 1 MHz and 0.5 V/µs. The inner node stays near the supply voltages,
        // so the amplifier comes out of its limits quickly.
        out.lines.push_back("b" + u + "g 0 " + x + " i=5u*tanh(12.57*v(" + node(*plus) + "," + node(*minus) + "))");
        out.lines.push_back("b" + u + "l " + x + " 0 i=1m*(max(0,v(" + x + ")-v(" + p + "))-max(0,v(" + n + ")-v(" + x + ")))");
        out.lines.push_back("r" + u + "g " + x + " 0 1.6g");
        out.lines.push_back("c" + u + "g " + x + " 0 10p");
        out.lines.push_back("b" + u + "o " + u + "o 0 v=max(v(" + n + ")+0.02,min(v(" + p + ")-" + (isRailToRail ? "0.02" : "1.4") + ",v(" + x +
                            ")))");
        out.lines.push_back("r" + u + "o " + u + "o " + u + "i 50");
        out.lines.push_back("v" + u + " " + u + "i " + node(*to) + " 0");
        out.lines.push_back("b" + u + "p " + p + " 0 i=max(0,i(v" + u + "))+0.5m");
        out.lines.push_back("b" + u + "n 0 " + n + " i=max(0,-i(v" + u + "))+0.5m");
        CircuitPart part;
        part.reference = c.reference;
        part.description = "Amplifier " + c.value + ", output pin " + std::string(pins[0]);
        part.plus = p;
        part.minus = node(*to);
        part.current = "v" + u + "#branch";
        part.powerKnown = false; // The heat also depends on where the current comes from.
        out.parts.push_back(std::move(part));
    };
    int unit = 0;
    if (isQuad) {
        for (const auto& pins : kQuad) {
            add(pins, unit++);
        }
    } else {
        for (const auto& pins : kDual) {
            add(pins, unit++);
        }
    }
    return out;
}

ModelOutput Potentiometer(const Component& c, const std::string& id, const std::function<std::string(const Pin&)>& node) {
    const Pin* first = PinNumber(c, "1");
    const Pin* wiper = PinNumber(c, "2");
    const Pin* last = PinNumber(c, "3");
    const auto value = ParseQuantity(c.value);
    if (!first || !wiper || !last || !value || *value <= 0.0) {
        return NoModel("Its value or its pins could not be read");
    }
    ModelOutput out;
    out.assumptions.push_back(c.reference + " is set to its middle position.");
    const std::string half = SpiceNumber(*value / 2.0);
    out.lines.push_back("r" + id + "a " + node(*first) + " " + node(*wiper) + " " + half);
    out.lines.push_back("r" + id + "b " + node(*wiper) + " " + node(*last) + " " + half);
    return out;
}

ModelOutput Battery(const Component& c, const std::string& id, const std::function<std::string(const Pin&)>& node) {
    const Pin* plus = FindPin(c, {"+", "PLUS", "POS"});
    const Pin* minus = FindPin(c, {"-", "MINUS", "NEG"});
    if (!plus || !minus) {
        plus = PinNumber(c, "1");
        minus = PinNumber(c, "2");
    }
    const double volts = VoltageInName(Upper(c.value));
    if (!plus || !minus || volts <= 0.0) {
        return NoModel("The voltage of this battery is not in its value");
    }
    ModelOutput out;
    out.lines.push_back("v" + id + " " + id + "a " + node(*minus) + " " + SpiceNumber(volts));
    out.lines.push_back("r" + id + " " + id + "a " + node(*plus) + " 0.1");
    CircuitPart part;
    part.reference = c.reference;
    part.description = "Battery " + c.value;
    part.plus = node(*plus);
    part.minus = node(*minus);
    part.current = "v" + id + "#branch";
    part.currentSign = -1.0;
    out.parts.push_back(std::move(part));
    return out;
}

} // namespace

std::string Upper(std::string text) {
    std::ranges::transform(text, text.begin(), [](char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c; });
    return text;
}

std::string SpiceNumber(double value) {
    std::array<char, 32> buffer{};
    const auto [end, error] = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value, std::chars_format::scientific, 9);
    return error == std::errc() ? std::string(buffer.data(), end) : std::string("0");
}

bool HasNoFunction(const Component& c) {
    const std::string prefix = Prefix(c.reference);
    return c.pins.empty() || prefix == "H" || prefix == "MH" || prefix == "TP" || prefix == "FID" || prefix == "LOGO";
}

const Pin* RegulatorOutput(const Component& component) {
    const std::string prefix = Prefix(component.reference);
    return prefix == "U" || prefix == "IC" ? FindRegulator(component).out : nullptr;
}

bool IsBattery(const Component& component) {
    const std::string prefix = Prefix(component.reference);
    return prefix == "BT" || prefix == "BAT";
}

ModelOutput ModelComponent(const Component& c, const std::string& id, const std::function<std::string(const Pin&)>& node) {
    const std::string prefix = Prefix(c.reference);
    const std::string value = Upper(c.value);
    if (value == "DNP" || value == "DNF" || Contains(value, "DNP")) {
        return NoModel("It is marked as not fitted");
    }
    if (prefix == "R") {
        return TwoPins(c, id, node, 'r');
    }
    if (prefix == "C") {
        return TwoPins(c, id, node, 'c');
    }
    if (prefix == "L") {
        return TwoPins(c, id, node, 'l');
    }
    if (prefix == "D" || prefix == "LED") {
        return Diode(c, id, node);
    }
    if (prefix == "Q" || prefix == "T") {
        return Transistor(c, id, node);
    }
    if (prefix == "RV" || prefix == "VR") {
        return Potentiometer(c, id, node);
    }
    if (IsBattery(c)) {
        return Battery(c, id, node);
    }
    if (prefix == "FB" || prefix == "F") {
        if (ContactCount(c) != 2) {
            return NoModel("It does not have two pins");
        }
        ModelOutput out;
        out.lines.push_back("r" + id + " " + node(c.pins.front()) + " " + node(c.pins.back()) + " 0.05");
        return out;
    }
    if (prefix == "SW" || prefix == "S" || prefix == "JP" || prefix == "K") {
        return NoModel("Switches, jumpers and relays are taken as open");
    }
    if (prefix == "U" || prefix == "IC") {
        if (const auto regulator = FindRegulator(c); regulator.in) {
            return LinearRegulator(c, regulator, id, node);
        }
        if (ContainsAny(value, {"LM358", "LM324", "LM2904", "LMV358", "LMV324", "TL072", "TL074", "TL082", "TL084", "NE5532", "MCP6002",
                                "MCP6004", "MCP602", "MCP604", "TLV2372"})) {
            return OperationalAmplifier(c, id, node);
        }
    }
    return NoModel("There is no model of this component");
}

} // namespace spark3d::electronics
