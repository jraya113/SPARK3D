#include "loads.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <regex>
#include <set>
#include <string_view>
#include <utility>

namespace spark3d::electronics {

namespace {

using NodeOf = std::function<std::string(const Pin&)>;

bool Contains(const std::string& text, std::string_view part) {
    return text.find(part) != std::string::npos;
}

ModelOutput NoModel(std::string reason) {
    ModelOutput out;
    out.leftOut = std::move(reason);
    return out;
}

const Pin* Named(const Component& c, std::initializer_list<std::string_view> names) {
    for (const auto name : names) {
        const auto it = std::ranges::find_if(c.pins, [name](const Pin& p) { return Upper(p.name) == name; });
        if (it != c.pins.end()) {
            return &*it;
        }
    }
    return nullptr;
}

const Pin* Numbered(const Component& c, std::string_view number) {
    const auto it = std::ranges::find(c.pins, number, &Pin::number);
    return it == c.pins.end() ? nullptr : &*it;
}

/// A number with this unit in a text such as "12V 0.5A 3000rpm", or 0. A small m before the unit
/// makes it a thousandth.
double Rating(std::string text, const std::string& unit) {
    std::ranges::replace(text, ',', '.');
    const std::regex pattern("(\\d+(?:\\.\\d+)?)\\s*(m?)" + unit + "(?![A-Za-z])", std::regex::icase);
    std::smatch m;
    // "12VDC" has the kind of current after the unit.
    if (!std::regex_search(text, m, pattern) &&
        !(unit == "V" && std::regex_search(text, m, std::regex("(\\d+(?:\\.\\d+)?)\\s*(m?)V(?:DC|AC)", std::regex::icase)))) {
        return 0.0;
    }
    return std::stod(m[1]) * (m[2].length() > 0 ? 1e-3 : 1.0);
}

// --- Switches and relays ---

/// Two connections that a switch joins, when it is pressed or when it is not.
struct Contact {
    const Pin* a = nullptr;
    const Pin* b = nullptr;
    bool whenPressed = true;
};

std::string NameAndPackage(const Component& c) {
    return Upper(c.value + " " + c.package);
}

/// Empty when the pins are not those of a switch that is known.
std::vector<Contact> ContactsOf(const Component& c) {
    // A switch with a lamp has pins 1 and 2 for itself. Shields and tabs take no part.
    std::vector<const Pin*> pins;
    std::set<std::string> numbers;
    const bool hasLamp = Named(c, {"1"}) && Named(c, {"2"});
    for (const auto& pin : c.pins) {
        const bool isPlain = !pin.number.empty() && std::ranges::all_of(pin.number, [](char d) { return d >= '0' && d <= '9'; });
        if (isPlain && !(hasLamp && (pin.name == "A" || pin.name == "K" || pin.name == "L")) && numbers.insert(pin.number).second) {
            pins.push_back(&pin);
        }
    }
    std::ranges::sort(pins, {}, [](const Pin* p) { return p->number.size() * 1000 + static_cast<std::size_t>(p->number.back()); });
    const bool opens = Contains(NameAndPackage(c), "PUSH_OPEN");
    const auto at = [&pins](const char* number) { return *std::ranges::find(pins, std::string(number), [](const Pin* p) { return p->number; }); };
    if (pins.size() == 2) {
        return {{pins[0], pins[1], !opens}};
    }
    if (Contains(NameAndPackage(c), "ROTARY") || Contains(NameAndPackage(c), "ENCODER") || pins.empty()) {
        return {};
    }
    if (Contains(NameAndPackage(c), "DIP") && pins.size() % 2 == 0) {
        std::vector<Contact> out;
        for (std::size_t i = 1; i <= pins.size() / 2; ++i) {
            const auto* a = Numbered(c, std::to_string(i));
            const auto* b = Numbered(c, std::to_string(pins.size() + 1 - i));
            if (!a || !b) {
                return {};
            }
            out.push_back({a, b, true});
        }
        return out;
    }
    if (pins.size() == 4) {
        // Two pins with the same name are one contact inside the switch.
        std::map<std::string, std::vector<const Pin*>> groups;
        for (const auto* pin : pins) {
            groups[pin->name].push_back(pin);
        }
        if (groups.size() == 2 && groups.begin()->second.size() == 2) {
            const auto& first = groups.begin()->second;
            const auto& second = std::next(groups.begin())->second;
            return {{first[0], second[0], !opens}, {first[1], second[1], !opens}, {first[0], first[1], true}, {first[0], first[1], false},
                    {second[0], second[1], true}, {second[0], second[1], false}};
        }
        if (!Numbered(c, "4")) {
            return {};
        }
        return {{at("1"), at("2"), !opens}, {at("3"), at("4"), !opens}};
    }
    if (pins.size() == 3 && Numbered(c, "3")) {
        return {{at("2"), at("1"), false}, {at("2"), at("3"), true}};
    }
    if (pins.size() == 6 && Numbered(c, "6") && Contains(NameAndPackage(c), "DPDT")) {
        return {{at("2"), at("1"), false}, {at("2"), at("3"), true}, {at("5"), at("4"), false}, {at("5"), at("6"), true}};
    }
    return {};
}

bool IsSwitch(const std::string& prefix) {
    return prefix == "SW" || prefix == "S" || prefix == "JP" || prefix == "BTN";
}

ModelOutput Switch(const Component& c, const std::string& id, const NodeOf& node, const Operation* operation) {
    const auto contacts = ContactsOf(c);
    if (contacts.empty()) {
        return NoModel("There is no model of this kind of switch");
    }
    ModelOutput out;
    const double position = operation ? operation->position : Contains(NameAndPackage(c), "BRIDGED") ? 1.0 : 0.0;
    const bool isTimed = operation && operation->IsTimed() && position > 0.5;
    if (isTimed) {
        // 1 while it is pressed. The contact closes within a microsecond and does not bounce.
        const double from = std::max(operation->from, 1e-6);
        const double until = std::max(operation->until, from + 2e-6);
        out.lines.push_back("v" + id + "t " + id + "t 0 pwl(0 0 " + SpiceNumber(from) + " 0 " + SpiceNumber(from + 1e-6) + " 1 " + SpiceNumber(until) +
                            " 1 " + SpiceNumber(until + 1e-6) + " 0)");
    }
    int number = 0;
    for (const auto& contact : contacts) {
        const std::string own = id + "k" + std::to_string(++number);
        const std::string a = node(*contact.a);
        const std::string b = node(*contact.b);
        if (a == b) {
            continue;
        }
        const std::string inside = own + "i";
        if (isTimed) {
            const std::string pressed = contact.whenPressed ? "v(" + id + "t)" : "(1-v(" + id + "t))";
            out.lines.push_back("b" + own + " " + a + " " + inside + " i=v(" + a + "," + inside + ")*(1e-9+50*" + pressed + ")");
        } else {
            const bool isClosed = (position > 0.5) == contact.whenPressed;
            out.lines.push_back("r" + own + " " + a + " " + inside + (isClosed ? " 0.02" : " 1e9"));
        }
        out.lines.push_back("v" + own + " " + inside + " " + b + " 0");
        if (number <= 2) { // The other ones of a switch with four pins only join two of them.
            CircuitPart part;
            part.reference = c.reference;
            part.description = "Switch " + c.value + (contacts.size() > 1 ? ", pins " + contact.a->number + " and " + contact.b->number : "");
            part.plus = a;
            part.minus = b;
            part.current = "v" + own + "#branch";
            out.parts.push_back(std::move(part));
        }
    }
    return out;
}

ModelOutput Relay(const Component& c, const std::string& id, const NodeOf& node) {
    const Pin* coil = Numbered(c, "A1");
    const Pin* end = Numbered(c, "A2");
    std::vector<Contact> contacts;
    if (coil && end) {
        // EN 50005: the first figure counts the contacts. 1 is common, 2 opens, 3 and 4 close.
        for (const char* row : {"1", "2", "3", "4"}) {
            const Pin* common = Numbered(c, std::string(row) + "1");
            const Pin* opens = Numbered(c, std::string(row) + "2");
            const Pin* starts = Numbered(c, std::string(row) + "3");
            const Pin* closes = Numbered(c, std::string(row) + "4");
            if (common && opens) {
                contacts.push_back({common, opens, false});
            }
            if ((common || starts) && closes) {
                contacts.push_back({common ? common : starts, closes, true});
            }
        }
    } else if (Contains(NameAndPackage(c), "SRD")) {
        coil = Numbered(c, "2");
        end = Numbered(c, "5");
        const Pin* common = Numbered(c, "1");
        if (const Pin* closes = Numbered(c, "3"); common && closes) {
            contacts.push_back({common, closes, true});
        }
        if (const Pin* opens = Numbered(c, "4"); common && opens) {
            contacts.push_back({common, opens, false});
        }
    }
    if (!coil || !end || contacts.empty() || Numbered(c, "B1") || Contains(NameAndPackage(c), "LATCHING")) {
        return NoModel("There is no model of this kind of relay");
    }
    ModelOutput out;
    double volts = Rating(c.value, "V");
    if (volts <= 0.0) {
        volts = 5.0;
        out.assumptions.push_back(c.reference + " is taken as a relay with a coil for 5 V. Write another voltage in its value, such as 12V.");
    }
    const double ohms = volts * volts / 0.36; // Usual for small relays
    const std::string a = node(*coil);
    const std::string b = node(*end);
    out.lines.push_back("v" + id + " " + a + " " + id + "a 0");
    out.lines.push_back("r" + id + " " + id + "a " + id + "b " + SpiceNumber(ohms));
    out.lines.push_back("l" + id + " " + id + "b " + b + " " + SpiceNumber(ohms * 2e-3));
    out.lines.push_back("r" + id + "e " + id + "b " + b + " " + SpiceNumber(ohms * 50.0)); // Losses in its iron
    // The armature, from 0 at rest to 1. It is pulled in at 70 % of the voltage and falls back at
    // 25 %, and needs a few milliseconds for its way.
    const std::string x = "armature" + id; // The simulator renames nodes that start with a number.
    out.lines.push_back("b" + id + "x 0 " + x + " i=0.5+0.5*tanh(40*(abs(i(v" + id + "))*" + SpiceNumber(ohms / volts) + "-0.7+0.45*v(" + x + ")))-v(" + x +
                        ")");
    out.lines.push_back("c" + id + "x " + x + " 0 3m");
    int number = 0;
    for (const auto& contact : contacts) {
        const std::string own = id + "k" + std::to_string(++number);
        const std::string from = node(*contact.a);
        const std::string to = node(*contact.b);
        const std::string closed = contact.whenPressed ? "(v(" + x + ")-0.8)" : "(0.2-v(" + x + "))";
        out.lines.push_back("b" + own + " " + from + " " + own + "i i=v(" + from + "," + own + "i)*(1e-9+50*min(1,max(0,20*" + closed + ")))");
        out.lines.push_back("v" + own + " " + own + "i " + to + " 0");
        CircuitPart part;
        part.reference = c.reference;
        part.description = "Relay contact, pins " + contact.a->number + " and " + contact.b->number;
        part.plus = from;
        part.minus = to;
        part.current = "v" + own + "#branch";
        out.parts.push_back(std::move(part));
    }
    CircuitPart part;
    part.reference = c.reference;
    part.description = "Relay coil " + c.value;
    part.plus = a;
    part.minus = b;
    part.current = "v" + id + "#branch";
    part.shows = CircuitPart::Shows::Contact;
    part.shown = x;
    out.parts.insert(out.parts.begin(), std::move(part));
    return out;
}

// --- Lamps, motors and buzzers ---

/// The two supply pins of a load.
std::pair<const Pin*, const Pin*> SupplyPins(const Component& c) {
    const Pin* plus = Named(c, {"+", "V+", "VCC", "PLUS"});
    const Pin* minus = Named(c, {"-", "V-", "GND", "MINUS"});
    if (!plus || !minus) {
        plus = Numbered(c, "1");
        minus = Numbered(c, "2");
    }
    return {plus, minus};
}

ModelOutput Lamp(const Component& c, const std::string& id, const NodeOf& node) {
    const auto [plus, minus] = SupplyPins(c);
    const double volts = Rating(c.value, "V");
    double watts = Rating(c.value, "W");
    if (watts <= 0.0) {
        watts = volts * Rating(c.value, "A");
    }
    if (!plus || !minus) {
        return NoModel("It does not have two pins");
    }
    if (volts <= 0.0 || watts <= 0.0) {
        return NoModel("Write its voltage and power in its value, such as 12V 5W");
    }
    ModelOutput out;
    CircuitPart part;
    part.reference = c.reference;
    part.description = "Lamp " + c.value;
    part.plus = node(*plus);
    part.minus = node(*minus);
    part.resistance = volts * volts / watts;
    part.limit = watts * 1.15; // It burns out soon above that.
    part.limitOf = CircuitPart::Limit::Power;
    part.shows = CircuitPart::Shows::Lamp;
    part.rated = watts;
    out.lines.push_back("r" + id + " " + part.plus + " " + part.minus + " " + SpiceNumber(part.resistance));
    out.parts.push_back(std::move(part));
    return out;
}

ModelOutput Servo(const Component& c, const std::string& id, const NodeOf& node, const Pin& signal, const Pin& plus, const Pin& minus) {
    ModelOutput out;
    const std::string s = node(signal);
    const std::string m = node(minus);
    CircuitPart part;
    part.reference = c.reference;
    part.description = "Servo " + c.value;
    part.plus = node(plus);
    part.minus = m;
    part.resistance = 500.0; // At rest
    part.shows = CircuitPart::Shows::Angle;
    part.shown = "signal" + id;
    out.lines.push_back("r" + id + " " + part.plus + " " + m + " 500");
    out.lines.push_back("r" + id + "i " + s + " " + m + " 1e5");
    out.lines.push_back("e" + id + " signal" + id + " 0 " + s + " " + m + " 1");
    out.assumptions.push_back(c.reference + " is a servo. Its angle follows from the length of the pulses, 0.544 ms for 0° and 2.4 ms for 180°. The current for moving is not simulated.");
    out.parts.push_back(std::move(part));
    return out;
}

ModelOutput Motor(const Component& c, const std::string& id, const NodeOf& node) {
    const auto [plus, minus] = SupplyPins(c);
    const std::string all = NameAndPackage(c);
    if (Contains(all, "STEPPER") || Contains(all, "MOTOR_AC") || !plus || !minus) {
        return NoModel("Only motors for direct current and servos have a model");
    }
    if (const Pin* signal = Named(c, {"PWM"}); signal && !Contains(all, "FAN")) {
        return Servo(c, id, node, *signal, *plus, *minus);
    }
    const double volts = Rating(c.value, "V");
    double amps = Rating(c.value, "A");
    if (amps <= 0.0 && volts > 0.0) {
        amps = Rating(c.value, "W") / volts;
    }
    if (volts <= 0.0 || amps <= 0.0) {
        return NoModel("Write its voltage and current in its value, such as 12V 0.5A 3000rpm");
    }
    ModelOutput out;
    // Six times the current when it stands still, as usual for small motors.
    const double ohms = volts / (6.0 * amps);
    const std::string w = "speed" + id; // Its speed, 1 at the rated one
    const std::string p = node(*plus);
    const std::string m = node(*minus);
    out.lines.push_back("v" + id + " " + p + " " + id + "a 0");
    out.lines.push_back("r" + id + " " + id + "a " + id + "b " + SpiceNumber(ohms));
    out.lines.push_back("l" + id + " " + id + "b " + id + "c " + SpiceNumber(ohms * 3e-4));
    out.lines.push_back("r" + id + "e " + id + "b " + id + "c " + SpiceNumber(ohms * 300.0));
    out.lines.push_back("b" + id + "e " + id + "c " + m + " v=" + SpiceNumber(volts * 5.0 / 6.0) + "*v(" + w + ")");
    out.lines.push_back("b" + id + "w 0 " + w + " i=i(v" + id + ")*" + SpiceNumber(1.0 / amps) + "-v(" + w + ")");
    out.lines.push_back("c" + id + "w " + w + " 0 0.3");
    CircuitPart part;
    part.reference = c.reference;
    part.description = "Motor " + c.value;
    part.plus = p;
    part.minus = m;
    part.current = "v" + id + "#branch";
    part.powerKnown = false; // Most of it is work and not heat.
    part.shows = CircuitPart::Shows::Speed;
    part.shown = w;
    part.rated = Rating(c.value, "rpm");
    out.assumptions.push_back(c.reference + " is a motor with a load that takes its rated current at its rated speed. It starts within about 0.15 s.");
    out.parts.push_back(std::move(part));
    return out;
}

ModelOutput Buzzer(const Component& c, const std::string& id, const NodeOf& node, bool isSpeaker) {
    const auto [plus, minus] = SupplyPins(c);
    if (!plus || !minus) {
        return NoModel("It does not have two pins");
    }
    ModelOutput out;
    const bool isActive = !isSpeaker && Contains(Upper(c.value), "ACTIVE") && !Contains(Upper(c.value), "PASSIVE");
    const double ohms = isSpeaker ? ParseQuantity(c.value).value_or(8.0) : isActive ? 170.0 : 42.0;
    if (!isSpeaker && !isActive) {
        out.assumptions.push_back(c.reference + " is a buzzer that needs a tone from the circuit. If it makes its own, write \"active\" in its value.");
    }
    CircuitPart part;
    part.reference = c.reference;
    part.description = (isSpeaker ? "Speaker " : "Buzzer ") + c.value;
    part.plus = node(*plus);
    part.minus = node(*minus);
    part.resistance = std::max(ohms, 0.1);
    part.shows = isActive ? CircuitPart::Shows::Buzz : CircuitPart::Shows::Tone;
    out.lines.push_back("r" + id + " " + part.plus + " " + part.minus + " " + SpiceNumber(part.resistance));
    out.parts.push_back(std::move(part));
    return out;
}

// --- Displays of digits ---

struct SegmentPin {
    int digit = 0; // 0: of all digits
    int segment = 0;
    const Pin* pin = nullptr;
};

struct SegmentPins {
    std::vector<SegmentPin> segments;
    std::map<int, const Pin*> commons;
    std::vector<std::pair<const Pin*, const Pin*>> joined; // More pins for the same common
    bool isAnode = false;
    int digits = 0;
};

/// Reads the names of the pins: "A" or "DIG2_A" or "2A", "DP", "CA", "CC1", "DIG1_CA", "CA_D2" and so on.
SegmentPins FindSegments(const Component& c) {
    static const std::regex common(R"((?:DIG|D)?(\d?)_?C\.?(A|C|K)\.?(?:_?(?:DIG|D)?(\d))?)");
    static const std::regex segment(R"((?:(?:DIG)?(\d)_?)?([A-G]))");
    static const std::regex point(R"((?:(?:DIG)?(\d)_?)?D\.?P\.?[X]?(\d)?)");
    SegmentPins out;
    int anodes = 0;
    std::set<int> withSegments;
    for (const auto& pin : c.pins) {
        const std::string name = Upper(pin.name);
        std::smatch m;
        const auto digit = [&m](std::size_t first, std::size_t second) {
            const std::string text = m[first].length() > 0 ? m[first].str() : second < m.size() ? m[second].str() : std::string();
            return text.empty() ? 0 : text.front() - '0';
        };
        if (std::regex_match(name, m, common)) {
            if (const auto [first, isNew] = out.commons.try_emplace(digit(1, 3), &pin); !isNew) {
                out.joined.emplace_back(first->second, &pin);
            }
            anodes += m[2] == "A" ? 1 : 0;
        } else if (std::regex_match(name, m, segment)) {
            out.segments.push_back({digit(1, 9), m[2].str().front() - 'A', &pin});
            withSegments.insert(out.segments.back().digit);
        } else if (std::regex_match(name, m, point)) {
            out.segments.push_back({digit(1, 2), 7, &pin});
        }
    }
    const auto count = std::ranges::count_if(out.segments, [](const SegmentPin& s) { return s.segment < 7; });
    if (out.commons.empty() || count < 7 || count % 7 != 0) {
        return {};
    }
    out.isAnode = anodes > 0;
    out.digits = std::max(1, std::max(out.commons.rbegin()->first, *withSegments.rbegin()));
    return out;
}

ModelOutput Digits(const Component& c, const SegmentPins& pins, const std::string& id, const NodeOf& node) {
    ModelOutput out;
    // About 2 V at 10 mA, like a red or yellow one.
    out.lines.push_back(".model m" + id + " d(is=" + SpiceNumber(0.01 / std::exp((2.0 - 0.05) / (2.0 * 0.02585))) + " n=2 rs=5 cjo=20p)");
    int joined = 0;
    for (const auto& [first, second] : pins.joined) {
        if (const std::string a = node(*first), b = node(*second); a != b) {
            out.lines.push_back("r" + id + "j" + std::to_string(++joined) + " " + a + " " + b + " 0.01");
        }
    }
    DigitDisplay display;
    display.reference = c.reference;
    display.currents.assign(static_cast<std::size_t>(pins.digits), std::vector<std::string>(8));
    for (const auto& [number, common] : pins.commons) {
        for (const auto& segment : pins.segments) {
            if (number != 0 && segment.digit != 0 && number != segment.digit) {
                continue;
            }
            // One common pin for all digits, or one for each
            const int digit = std::max(1, std::max(number, segment.digit));
            const std::string own = id + "s" + std::to_string(digit) + static_cast<char>('a' + segment.segment);
            auto& current = display.currents[static_cast<std::size_t>(digit - 1)][static_cast<std::size_t>(segment.segment)];
            if (!current.empty()) {
                continue;
            }
            CircuitPart part;
            part.plus = node(pins.isAnode ? *common : *segment.pin);
            part.minus = node(pins.isAnode ? *segment.pin : *common);
            current = "@d" + own + "[id]";
            out.lines.push_back("d" + own + " " + part.plus + " " + part.minus + " m" + id);
            part.reference = c.reference;
            part.description = "Display " + c.value + ", its brightest segment";
            part.current = current;
            part.limit = 0.025;
            part.limitOf = CircuitPart::Limit::Current;
            part.group = c.reference;
            out.parts.push_back(std::move(part));
        }
    }
    out.digits.push_back(std::move(display));
    return out;
}

} // namespace

std::optional<ModelOutput> ModelLoad(const Component& c, const std::string& id, const NodeOf& node, const Operation* operation) {
    const std::string prefix = Prefix(c.reference);
    if (IsSwitch(prefix)) {
        return Switch(c, id, node, operation);
    }
    if (prefix == "K" || prefix == "RL") {
        return Relay(c, id, node);
    }
    if (prefix == "LA" || (prefix == "DS" && c.pins.size() == 2)) {
        return Lamp(c, id, node);
    }
    if (prefix == "M" || prefix == "MOT") {
        return Motor(c, id, node);
    }
    if (prefix == "BZ" || prefix == "LS") {
        return Buzzer(c, id, node, prefix == "LS");
    }
    if (prefix == "U" || prefix == "DS" || prefix == "D" || prefix == "AFF" || prefix == "DISP") {
        if (const auto pins = FindSegments(c); pins.digits > 0) {
            return Digits(c, pins, id, node);
        }
    }
    return std::nullopt;
}

ModelOutput ModelPotentiometer(const Component& c, const std::string& id, const NodeOf& node, double position) {
    const Pin* first = Numbered(c, "1");
    const Pin* wiper = Numbered(c, "2");
    const Pin* last = Numbered(c, "3");
    const auto value = ParseQuantity(c.value);
    if (!first || !wiper || !last || !value || *value <= 0.0) {
        return NoModel("Its value or its pins could not be read");
    }
    ModelOutput out;
    const auto part = [&](const char* name, const Pin& from, const Pin& to, double share) {
        out.lines.push_back("r" + id + name + " " + node(from) + " " + node(to) + " " + SpiceNumber(std::max(1.0, *value * share)));
    };
    const double at = std::clamp(position, 0.0, 1.0);
    part("a", *first, *wiper, at);
    part("b", *wiper, *last, 1.0 - at);
    return out;
}

std::vector<Operable> FindOperable(const Device& device) {
    std::vector<Operable> out;
    for (const auto& c : device.components) {
        const std::string prefix = Prefix(c.reference);
        if (Contains(Upper(c.value), "DNP")) {
            continue;
        }
        if (IsSwitch(prefix) && !ContactsOf(c).empty()) {
            out.push_back({c.reference, c.value, Operable::Kind::Switch, Contains(NameAndPackage(c), "BRIDGED") ? 1.0 : 0.0});
        } else if ((prefix == "RV" || prefix == "VR") && Numbered(c, "3")) {
            out.push_back({c.reference, c.value, Operable::Kind::Potentiometer, 0.5});
        }
    }
    return out;
}

} // namespace spark3d::electronics
