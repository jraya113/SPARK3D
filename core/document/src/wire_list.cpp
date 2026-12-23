#include "spark3d/document/wire_list.hpp"

#include "parameter_sheet_text.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <string_view>
#include <utility>

namespace spark3d::document {

namespace {

using generators::ConnectorKind;
using generators::HarnessPlan;

constexpr const char* kSheetName = "Wires";
constexpr std::size_t kNone = std::numeric_limits<std::size_t>::max();

struct Columns {
    std::size_t wire = kNone;
    std::size_t from = kNone;
    std::size_t fromPin = kNone;
    std::size_t to = kNone;
    std::size_t toPin = kNone;
    std::size_t size = kNone;
    std::size_t color = kNone;
    std::size_t signal = kNone;
    bool gauge = false; // A size without a unit is an American wire gauge
};

/// Small letters and digits only, without what stands in brackets: "From Pin (A)" becomes "frompin".
std::string Key(std::string_view text) {
    std::string key;
    for (const char c : text.substr(0, text.find('('))) {
        if (std::isalnum(static_cast<unsigned char>(c)) != 0) {
            key += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
    }
    return key;
}

/// Nothing when the row does not say where the wires start and end.
std::optional<Columns> ReadHeading(const std::vector<std::string>& row) {
    using Names = std::vector<std::string_view>;
    Columns columns;
    const std::array<std::pair<std::size_t*, Names>, 8> known{{
        {&columns.wire, {"wire", "wirename", "wireno", "wirenumber", "wireid", "name", "no", "number", "id"}},
        {&columns.from, {"from", "fromconnector", "fromdevice", "fromrefdes", "source", "sourceconnector", "connector1", "end1"}},
        {&columns.fromPin, {"frompin", "fromcontact", "fromterminal", "sourcepin", "pin1"}},
        {&columns.to, {"to", "toconnector", "todevice", "torefdes", "destination", "target", "targetconnector", "connector2", "end2"}},
        {&columns.toPin, {"topin", "tocontact", "toterminal", "destinationpin", "targetpin", "pin2"}},
        {&columns.size, {"size", "wiresize", "area", "copper", "copperarea", "crosssection", "gauge", "wiregauge", "awg"}},
        {&columns.color, {"color", "colour", "wirecolor", "wirecolour"}},
        {&columns.signal, {"signal", "signalname", "net", "netname", "function", "connection"}},
    }};
    for (std::size_t i = 0; i < row.size(); ++i) {
        const std::string key = Key(row[i]);
        for (const auto& [column, names] : known) {
            if (*column == kNone && std::find(names.begin(), names.end(), key) != names.end()) {
                *column = i;
                if (column == &columns.size) {
                    columns.gauge = key.find("gauge") != std::string::npos || ToLower(row[i]).find("awg") != std::string::npos;
                }
                break;
            }
        }
    }
    return columns.from == kNone || columns.to == kNone ? std::nullopt : std::optional(columns);
}

bool Same(std::string_view a, std::string_view b) {
    return ToLower(std::string(a)) == ToLower(std::string(b));
}

std::string Listed(const std::vector<std::string>& names) {
    constexpr std::size_t kShown = 5;
    std::string text;
    for (std::size_t i = 0; i < names.size() && i < kShown; ++i) {
        text += (i == 0 ? "" : ", ") + names[i];
    }
    return names.size() > kShown ? text + " and " + std::to_string(names.size() - kShown) + " more" : text;
}

/// Numbered pins that no wire uses are pins too: with 1, 2 and 4 there is a 3.
void FillGaps(std::vector<std::string>& pins) {
    int highest = 0;
    for (const auto& pin : pins) {
        const auto number = ParseNumber(pin);
        if (!number || *number < 1.0 || *number > static_cast<double>(generators::kMostPins) || std::to_string(static_cast<int>(*number)) != pin) {
            return;
        }
        highest = std::max(highest, static_cast<int>(*number));
    }
    pins.clear();
    for (int pin = 1; pin <= highest; ++pin) {
        pins.push_back(std::to_string(pin));
    }
}

} // namespace

kernel::Result<WireList> WiresFromSheet(const SheetCells& cells, const HarnessPlan& current, int ends) {
    using Out = kernel::Result<WireList>;
    std::optional<Columns> columns;
    std::size_t start = 0;
    constexpr std::size_t kMostTitleRows = 10; // Lists often start with the name of the harness.
    for (; start < std::min(cells.rows.size(), kMostTitleRows) && !columns; ++start) {
        columns = ReadHeading(cells.rows[start]);
    }
    if (!columns) {
        return Out::Failure("The first row has to name the columns: Wire, From, From pin, To, To pin, Size, Color, Signal");
    }

    WireList list;
    auto& plan = list.plan;
    plan.connectors = current.connectors;
    std::set<std::size_t> isNew;
    std::vector<std::string> added;
    std::set<int> taken;
    for (const auto& connector : plan.connectors) {
        taken.insert(connector.end);
    }
    std::vector<std::string> withoutSize;
    std::set<std::string> used;

    for (std::size_t i = start; i < cells.rows.size(); ++i) {
        const auto& row = cells.rows[i];
        const std::string where = "Row " + std::to_string(i + 1) + ": ";
        generators::PlanWire wire;
        const auto readEnd = [&](std::size_t column, std::size_t pinColumn, int& index, std::string& pin) -> std::string {
            auto name = CellAt(row, column);
            pin = CellAt(row, pinColumn);
            if (pinColumn == kNone) {
                const auto dot = name.find_last_of(".:/-");
                if (dot == std::string_view::npos || dot == 0 || dot + 1 == name.size()) {
                    return "'" + std::string(name) + "' has no pin. Write it as J1.3, or add columns for the pins";
                }
                pin = Trimmed(name.substr(dot + 1));
                name = Trimmed(name.substr(0, dot));
            }
            if (name.empty() || pin.empty()) {
                return name.empty() ? "a connector is missing" : "a pin of " + std::string(name) + " is missing";
            }
            auto it = std::find_if(plan.connectors.begin(), plan.connectors.end(), [&](const auto& c) { return Same(c.name, name); });
            if (it == plan.connectors.end()) {
                isNew.insert(plan.connectors.size());
                added.emplace_back(name);
                plan.connectors.push_back({std::string(name), -1, ConnectorKind::OneRow, {}, {}});
                it = plan.connectors.end() - 1;
            }
            index = static_cast<int>(it - plan.connectors.begin());
            used.insert(it->name);
            const auto known = std::find_if(it->pins.begin(), it->pins.end(), [&](const auto& p) { return Same(p, pin); });
            if (known == it->pins.end()) {
                it->pins.push_back(pin);
            } else {
                pin = *known;
            }
            return {};
        };
        const bool isEmpty = CellAt(row, columns->from).empty() && CellAt(row, columns->to).empty();
        if (isEmpty || (!row.empty() && Trimmed(row.front()).starts_with('#'))) {
            continue;
        }
        for (const auto& problem : {readEnd(columns->from, columns->fromPin, wire.from, wire.fromPin),
                                    readEnd(columns->to, columns->toPin, wire.to, wire.toPin)}) {
            if (!problem.empty()) {
                return Out::Failure(where + problem);
            }
        }
        wire.name = CellAt(row, columns->wire);
        if (wire.name.empty()) {
            wire.name = "W" + std::to_string(plan.wires.size() + 1);
        }
        wire.color = CellAt(row, columns->color);
        wire.signal = CellAt(row, columns->signal);
        if (const auto size = CellAt(row, columns->size); size.empty()) {
            withoutSize.push_back(wire.name);
        } else if (const auto area = generators::ReadWireArea(size, columns->gauge)) {
            wire.area = *area;
        } else {
            return Out::Failure(where + "'" + std::string(size) + "' is no size of a wire. Write 0.75 mm2 or 18 AWG");
        }
        plan.wires.push_back(std::move(wire));
        if (plan.wires.size() > generators::kMostPlanWires) {
            break; // ProblemOf says how many there can be.
        }
    }
    if (plan.wires.empty()) {
        return Out::Failure("The list has no wires");
    }

    // A connector that the list does not know makes room when there are not enough ends.
    int free = ends - static_cast<int>(taken.size());
    std::vector<std::string> removed;
    for (std::size_t c = 0; c < plan.connectors.size() && free < static_cast<int>(isNew.size());) {
        if (isNew.contains(c) || used.contains(plan.connectors[c].name)) {
            ++c;
            continue;
        }
        removed.push_back(plan.connectors[c].name);
        taken.erase(plan.connectors[c].end);
        plan.connectors.erase(plan.connectors.begin() + static_cast<std::ptrdiff_t>(c));
        std::set<std::size_t> moved;
        for (const std::size_t index : isNew) {
            moved.insert(index > c ? index - 1 : index);
        }
        isNew = std::move(moved);
        for (auto& wire : plan.wires) {
            wire.from -= wire.from > static_cast<int>(c) ? 1 : 0;
            wire.to -= wire.to > static_cast<int>(c) ? 1 : 0;
        }
        ++free;
    }
    if (free < static_cast<int>(isNew.size())) {
        return Out::Failure("The list has " + std::to_string(plan.connectors.size()) + " connectors, but the route has " + std::to_string(ends) +
                            " ends. Add a branch for each connector");
    }
    int end = 0;
    for (const std::size_t index : isNew) {
        while (taken.contains(end)) {
            ++end;
        }
        taken.insert(end);
        auto& connector = plan.connectors[index];
        connector.end = end;
        FillGaps(connector.pins);
        constexpr std::size_t kMostInOneRow = 8;
        connector.kind = connector.pins.size() > kMostInOneRow ? ConnectorKind::TwoRows : ConnectorKind::OneRow;
    }
    if (!added.empty()) {
        list.notes.push_back("Check at which end these connectors are: " + Listed(added));
    }
    if (!removed.empty()) {
        list.notes.push_back("Not in the list, so removed: " + Listed(removed));
    }
    if (!withoutSize.empty()) {
        list.notes.push_back("No size given, so 0.5 mm² is used: " + Listed(withoutSize));
    }
    if (const auto problem = generators::ProblemOf(plan, ends)) {
        return Out::Failure(*problem);
    }
    return Out::Success(std::move(list));
}

kernel::Result<WireList> ReadWireList(const std::filesystem::path& file, const HarnessPlan& current, int ends) {
    const auto cells = ReadCells(file, kSheetName);
    return cells ? WiresFromSheet(cells.value, current, ends) : kernel::Result<WireList>::Failure(cells.error);
}

kernel::Result<bool> WriteWireList(const HarnessPlan& plan, const std::vector<double>& lengths, const std::filesystem::path& file) {
    const auto nameOf = [&](int index) {
        return index >= 0 && index < static_cast<int>(plan.connectors.size()) ? plan.connectors[static_cast<std::size_t>(index)].name
                                                                              : std::string();
    };
    std::vector<std::vector<std::string>> rows{{"Wire", "From", "From pin", "To", "To pin", "Size (mm2)", "Color", "Signal"}};
    const bool withLengths = lengths.size() == plan.wires.size();
    if (withLengths) {
        rows.front().push_back("Length (mm)");
    }
    for (std::size_t i = 0; i < plan.wires.size(); ++i) {
        const auto& wire = plan.wires[i];
        rows.push_back({wire.name, nameOf(wire.from), wire.fromPin, nameOf(wire.to), wire.toPin,
                        NumberText(std::round(wire.area * 1.0e4) / 1.0e4), wire.color, wire.signal});
        if (withLengths) {
            rows.back().push_back(NumberText(std::round(lengths[i] * 10.0) / 10.0));
        }
    }
    return WriteCells(rows, file, kSheetName);
}

} // namespace spark3d::document
