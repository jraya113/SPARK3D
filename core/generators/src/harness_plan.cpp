#include "spark3d/generators/harness_plan.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <map>
#include <set>
#include <utility>

namespace spark3d::generators {

namespace {

std::string_view Trimmed(std::string_view text) {
    const auto isSpace = [](char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; };
    while (!text.empty() && isSpace(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && isSpace(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

/// The number that the whole text is, without a sign or leading zeros.
std::optional<int> Plain(std::string_view text) {
    int value = 0;
    const auto [end, problem] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (problem != std::errc{} || end != text.data() + text.size() || std::to_string(value) != text || value < 0) {
        return std::nullopt;
    }
    return value;
}

std::string NameOf(const PlanWire& wire, std::size_t index) {
    return "Wire " + (wire.name.empty() ? std::to_string(index + 1) : wire.name);
}

bool Has(const std::vector<std::string>& pins, const std::string& pin) {
    return std::find(pins.begin(), pins.end(), pin) != pins.end();
}

} // namespace

std::optional<std::string> ProblemOf(const HarnessPlan& plan, int ends) {
    if (plan.wires.empty()) {
        return "Add at least one wire";
    }
    if (plan.wires.size() > kMostPlanWires) {
        return "A cable can have up to " + std::to_string(kMostPlanWires) + " wires";
    }
    std::set<std::string> names;
    std::map<int, std::string> at;
    for (const auto& connector : plan.connectors) {
        if (connector.name.empty()) {
            return "Each connector needs a name";
        }
        if (!names.insert(connector.name).second) {
            return "Two connectors have the name " + connector.name;
        }
        if (connector.end < 0 || (ends >= 0 && connector.end >= ends)) {
            return connector.name + " is at an end that the route does not have";
        }
        if (const auto [other, isNew] = at.emplace(connector.end, connector.name); !isNew) {
            return other->second + " and " + connector.name + " are at the same end";
        }
        if (connector.pins.size() > kMostPins) {
            return connector.name + " has more than " + std::to_string(kMostPins) + " pins";
        }
        std::set<std::string> pins;
        for (const auto& pin : connector.pins) {
            if (pin.empty() || !pins.insert(pin).second) {
                return pin.empty() ? connector.name + " has a pin without a name" : connector.name + " has two pins with the name " + pin;
            }
        }
    }
    const auto count = static_cast<int>(plan.connectors.size());
    for (std::size_t i = 0; i < plan.wires.size(); ++i) {
        const auto& wire = plan.wires[i];
        const std::string name = NameOf(wire, i);
        for (const auto& [index, pin] : {std::pair{wire.from, &wire.fromPin}, std::pair{wire.to, &wire.toPin}}) {
            if (index < 0 || index >= count) {
                return name + " has no connector at one end";
            }
            const auto& connector = plan.connectors[static_cast<std::size_t>(index)];
            if (!Has(connector.pins, *pin)) {
                return connector.name + (pin->empty() ? " needs a pin for " + name : " has no pin " + *pin + " for " + name);
            }
        }
        if (wire.from == wire.to) {
            return name + " starts and ends at " + plan.connectors[static_cast<std::size_t>(wire.from)].name;
        }
        if (!(wire.area > 0.0) || WireDiameter(wire.area) <= 0.0) {
            return name + " has no such size. Wires can have up to " + std::to_string(std::lround(WireSizes().back().area)) + " mm²";
        }
    }
    return std::nullopt;
}

std::vector<std::string> NotesOn(const HarnessPlan& plan) {
    std::map<std::pair<int, std::string>, int> uses;
    std::map<std::string, int> names;
    for (const auto& wire : plan.wires) {
        ++uses[{wire.from, wire.fromPin}];
        ++uses[{wire.to, wire.toPin}];
        ++names[wire.name];
    }
    std::vector<std::string> notes;
    for (const auto& [name, count] : names) {
        if (count > 1) {
            notes.push_back(std::to_string(count) + (name.empty() ? " wires have no name" : " wires have the name " + name));
        }
    }
    for (const auto& [place, count] : uses) {
        if (count > 1 && place.first >= 0 && place.first < static_cast<int>(plan.connectors.size())) {
            notes.push_back(plan.connectors[static_cast<std::size_t>(place.first)].name + " pin " + place.second + " has " +
                            std::to_string(count) + " wires");
        }
    }
    return notes;
}

HarnessPlan PlanFor(const HarnessSpec& spec, int ends) {
    HarnessPlan plan;
    for (int end = 0; end < ends; ++end) {
        const auto index = static_cast<std::size_t>(end);
        const bool known = index < spec.connectors.size();
        plan.connectors.push_back({"J" + std::to_string(end + 1), end, known ? spec.connectors[index] : ConnectorKind::None, {}, {}});
    }
    const auto next = [&](int end) {
        auto& pins = plan.connectors[static_cast<std::size_t>(end)].pins;
        pins.push_back(std::to_string(pins.size() + 1));
        return pins.back();
    };
    for (const auto& wire : spec.wires) {
        if (wire.from < 0 || wire.to < 0 || wire.from >= ends || wire.to >= ends) {
            continue;
        }
        plan.wires.push_back({"W" + std::to_string(plan.wires.size() + 1), wire.from, next(wire.from), wire.to, next(wire.to), wire.area, {}, {}});
    }
    return plan;
}

void UsePlan(const HarnessPlan& plan, HarnessSpec& spec) {
    spec.wires.clear();
    spec.connectors.clear();
    spec.contacts.clear();
    for (const auto& connector : plan.connectors) {
        const auto end = static_cast<std::size_t>(std::max(0, connector.end));
        if (end >= spec.connectors.size()) {
            spec.connectors.resize(end + 1, ConnectorKind::None);
            spec.contacts.resize(end + 1, 0);
        }
        spec.connectors[end] = connector.kind;
        spec.contacts[end] = static_cast<int>(connector.pins.size());
    }
    const auto endOf = [&](int index) {
        return index >= 0 && index < static_cast<int>(plan.connectors.size()) ? plan.connectors[static_cast<std::size_t>(index)].end : -1;
    };
    for (const auto& wire : plan.wires) {
        spec.wires.push_back({endOf(wire.from), endOf(wire.to), wire.area});
    }
}

std::vector<std::string> PinsFrom(std::string_view text) {
    std::vector<std::string> pins;
    while (true) {
        const auto comma = text.find_first_of(",;");
        const auto part = Trimmed(text.substr(0, comma));
        const auto dash = part.find('-');
        const auto first = dash == std::string_view::npos ? std::nullopt : Plain(Trimmed(part.substr(0, dash)));
        const auto last = first ? Plain(Trimmed(part.substr(dash + 1))) : std::nullopt;
        if (first && last && *first <= *last) {
            // One too many is enough to refuse the connector.
            for (int pin = *first; pin <= *last && pins.size() <= kMostPins; ++pin) {
                pins.push_back(std::to_string(pin));
            }
        } else if (!part.empty()) {
            pins.emplace_back(part);
        }
        if (comma == std::string_view::npos) {
            return pins;
        }
        text.remove_prefix(comma + 1);
    }
}

std::string PinsText(const std::vector<std::string>& pins) {
    std::string text;
    for (std::size_t i = 0; i < pins.size();) {
        std::size_t last = i;
        if (const auto first = Plain(pins[i])) {
            while (last + 1 < pins.size() && Plain(pins[last + 1]) == *first + static_cast<int>(last + 1 - i)) {
                ++last;
            }
        }
        if (last < i + 2) {
            last = i; // "1, 2" reads better than "1-2".
        }
        text += (text.empty() ? "" : ", ") + pins[i] + (last > i ? "-" + pins[last] : "");
        i = last + 1;
    }
    return text;
}

double AreaOfGauge(int gauge) {
    const double diameter = 0.127 * std::pow(92.0, (36.0 - gauge) / 39.0); // ASTM B258
    return std::acos(-1.0) * 0.25 * diameter * diameter;
}

std::optional<double> ReadWireArea(std::string_view text, bool gauge) {
    std::string plain;
    for (const char c : text) {
        if (std::isspace(static_cast<unsigned char>(c)) == 0) {
            plain += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
    }
    const auto drop = [&](std::string_view word) {
        const auto at = plain.find(word);
        if (at == std::string::npos) {
            return false;
        }
        plain.erase(at, word.size());
        return true;
    };
    if (drop("mm²") || drop("mm^2") || drop("mm2") || drop("sqmm")) {
        gauge = false;
    } else if (drop("awg") || drop("ga")) {
        gauge = true;
    }
    if (gauge) {
        if (plain.ends_with("/0")) {
            const auto zeros = Plain(std::string_view(plain).substr(0, plain.size() - 2));
            return zeros && *zeros >= 1 && *zeros <= 4 ? std::optional(AreaOfGauge(1 - *zeros)) : std::nullopt;
        }
        const auto number = Plain(plain);
        return number && *number <= 40 ? std::optional(AreaOfGauge(*number)) : std::nullopt;
    }
    std::replace(plain.begin(), plain.end(), ',', '.');
    double area = 0.0;
    std::size_t digits = 0;
    double place = 0.0; // Of the next digit after the point
    for (const char c : plain) { // std::from_chars for double is missing on some systems.
        if (c == '.' && place == 0.0) {
            place = 0.1;
        } else if (c >= '0' && c <= '9') {
            ++digits;
            area = place == 0.0 ? 10.0 * area + (c - '0') : area + place * (c - '0');
            place *= 0.1;
        } else {
            return std::nullopt;
        }
    }
    return digits > 0 && area > 0.0 ? std::optional(std::round(area * 1.0e6) / 1.0e6) : std::nullopt;
}

} // namespace spark3d::generators
