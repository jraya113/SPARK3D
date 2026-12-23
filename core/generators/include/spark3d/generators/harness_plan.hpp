#pragma once

#include "spark3d/generators/routes.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::generators {

/// A plug, or loose wire ends, at one end of a cable. Its pins have names.
struct PlanConnector {
    std::string name; // "J1". No two connectors have the same
    int end = 0;      // Of the route, by its place in HarnessEnds
    ConnectorKind kind = ConnectorKind::OneRow;
    std::string part;              // Number of the real connector, or nothing
    std::vector<std::string> pins; // In the order of the contacts. All different

    bool operator==(const PlanConnector&) const = default;
};

struct PlanWire {
    std::string name; // "W1"
    int from = 0;     // Place in HarnessPlan::connectors
    std::string fromPin;
    int to = 1;
    std::string toPin;
    double area = 0.5; // Of the copper, mm^2
    std::string color;
    std::string signal; // What the wire carries, such as "+12V"

    bool operator==(const PlanWire&) const = default;
};

/// Which pin each wire of a cable goes to.
struct HarnessPlan {
    std::vector<PlanConnector> connectors;
    std::vector<PlanWire> wires;

    bool operator==(const HarnessPlan&) const = default;
};

inline constexpr std::size_t kMostPlanWires = 500;
inline constexpr std::size_t kMostPins = 200; // Of one connector

/// Why no cable can be made from the plan, or nothing. `ends` is the number of ends of the route, or
/// less than 0 when it is not known.
[[nodiscard]] std::optional<std::string> ProblemOf(const HarnessPlan& plan, int ends);
/// What may be a mistake, such as two wires at one pin.
[[nodiscard]] std::vector<std::string> NotesOn(const HarnessPlan& plan);

/// A plan for a cable that only says which ends its wires connect: connectors J1, J2 and so on with
/// numbered pins, and wires W1, W2 and so on, each at a pin of its own.
[[nodiscard]] HarnessPlan PlanFor(const HarnessSpec& spec, int ends);
/// Puts the wires and connectors of the plan into `spec`.
void UsePlan(const HarnessPlan& plan, HarnessSpec& spec);

/// The names in a text such as "1-4, GND", where "1-4" stands for 1, 2, 3 and 4.
[[nodiscard]] std::vector<std::string> PinsFrom(std::string_view text);
/// The other way round. Numbers in a row become "1-4".
[[nodiscard]] std::string PinsText(const std::vector<std::string>& pins);

/// Copper of an American wire gauge in mm^2. 0 is 1/0, -1 is 2/0 and so on.
[[nodiscard]] double AreaOfGauge(int gauge);
/// Reads "0.75", "0.75 mm²", "18 AWG", "AWG 2/0". A number alone is a gauge when `gauge` is set.
[[nodiscard]] std::optional<double> ReadWireArea(std::string_view text, bool gauge);

} // namespace spark3d::generators
