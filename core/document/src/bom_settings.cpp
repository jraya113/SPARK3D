#include "spark3d/document/bom_settings.hpp"
#include "spark3d/document/bom_totals.hpp"
#include "spark3d/package/json_numbers.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <charconv>
#include <set>
#include <utility>

namespace spark3d::document {

namespace {

using nlohmann::json;

constexpr char kBelow[] = " > "; // Between the levels of a path

bool IsWhole(const BomLine& line, BomStructure structure) {
    return line.children.empty() || structure == BomStructure::Purchased || structure == BomStructure::Inseparable;
}

void Add(std::vector<BomLine>& lines, BomLine line) {
    const auto same = std::find_if(lines.begin(), lines.end(), [&](const auto& other) { return IsSamePart(other, line); });
    if (same == lines.end()) {
        lines.push_back(std::move(line));
        return;
    }
    same->count += line.count;
    same->bodies.insert(same->bodies.end(), line.bodies.begin(), line.bodies.end());
}

/// The mass that the user typed for a part takes the place of the one that follows from its shape.
void UseTypedMass(BomLine& line, const BomSettings& settings) {
    if (const auto typed = MassKgIn(settings.Cell(line, kMassCell))) {
        line.massKg = *typed;
        if (line.children.empty()) {
            line.ownMassKg = *typed;
        }
    }
}

std::vector<BomLine> Weighed(std::vector<BomLine> lines, const BomSettings& settings) {
    for (auto& line : lines) {
        line.children = Weighed(std::move(line.children), settings);
        line.massKg = line.ownMassKg + TotalMassKg(line.children);
        UseTypedMass(line, settings);
    }
    return lines;
}

/// Leaves out what is for reference, and puts the parts of phantoms in their place.
std::vector<BomLine> Arranged(const std::vector<BomLine>& lines, const BomSettings& settings) {
    std::vector<BomLine> out;
    for (BomLine line : lines) {
        const auto structure = settings.StructureOf(line);
        if (structure == BomStructure::Reference) {
            continue;
        }
        line.children = Arranged(line.children, settings);
        line.volume = line.ownVolume;
        line.massKg = line.ownMassKg + TotalMassKg(line.children);
        for (const auto& child : line.children) {
            line.volume += child.count * child.volume;
        }
        UseTypedMass(line, settings);
        if (structure != BomStructure::Phantom) {
            Add(out, std::move(line));
            continue;
        }
        for (auto child : line.children) {
            child.count *= line.count;
            child.bodies = line.bodies; // Where to find it in the model
            Add(out, std::move(child));
        }
        if (line.ownVolume > 0.0) { // It has material of its own, which must not get lost.
            line.children.clear();
            line.volume = line.ownVolume;
            line.massKg = line.ownMassKg;
            Add(out, std::move(line));
        }
    }
    return out;
}

void AddSingleParts(std::vector<BomLine>& out, const std::vector<BomLine>& lines, const BomSettings& settings, int times) {
    for (const auto& line : lines) {
        if (IsWhole(line, settings.StructureOf(line))) {
            BomLine part = line;
            part.children.clear();
            part.count *= times;
            Add(out, std::move(part));
            continue;
        }
        if (line.ownVolume > 0.0) {
            BomLine part = line;
            part.children.clear();
            part.volume = part.ownVolume;
            part.massKg = part.ownMassKg;
            part.count *= times;
            Add(out, std::move(part));
        }
        AddSingleParts(out, line.children, settings, times * line.count);
    }
}

int AsNumber(const std::string& text) {
    int number = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), number);
    return error == std::errc{} && end == text.data() + text.size() ? number : 0;
}

/// Numbers first, in their order, then what is no number.
bool ComesBefore(const std::string& a, const std::string& b) {
    const int first = AsNumber(a);
    const int second = AsNumber(b);
    if (first != 0 && second != 0) {
        return first < second;
    }
    return first != second ? first != 0 : a < b;
}

std::vector<BomRow> Numbered(const std::vector<BomLine>& lines, const BomSettings& settings, const std::string& path, const std::string& prefix) {
    std::set<std::string> taken;
    std::vector<std::pair<std::string, BomRow>> rows; // With the number on its own level
    for (const auto& line : lines) {
        BomRow row;
        row.path = path + BomKey(line);
        row.line = line;
        row.structure = settings.StructureOf(line);
        const auto own = settings.items.find(row.path);
        std::string number = own == settings.items.end() ? std::string() : own->second;
        if (!number.empty() && !taken.insert(number).second) {
            number.clear();
        }
        rows.emplace_back(std::move(number), std::move(row));
    }
    int next = 0;
    for (auto& [number, row] : rows) {
        while (number.empty()) {
            if (const auto free = std::to_string(++next); taken.insert(free).second) {
                number = free;
            }
        }
        row.item = prefix + number;
        row.children = Numbered(row.line.children, settings, row.path + kBelow, row.item + ".");
        row.line.children.clear();
    }
    std::stable_sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return ComesBefore(a.first, b.first); });
    std::vector<BomRow> out;
    for (auto& [number, row] : rows) {
        out.push_back(std::move(row));
    }
    return out;
}

void ClearItems(std::vector<BomRow>& rows) {
    for (auto& row : rows) {
        row.item.clear();
        ClearItems(row.children);
    }
}

} // namespace

std::string BomKey(const BomLine& line) {
    // Without the folder, which differs from one computer to the next.
    std::string key = line.file.empty() ? "body " + line.name : line.file.substr(line.file.find_last_of("/\\") + 1);
    if (!line.configuration.empty()) {
        key += " | " + line.configuration;
    }
    return line.mirrored ? key + " | opposite" : key;
}

BomStructure BomSettings::StructureOf(const BomLine& line) const {
    const auto part = parts.find(BomKey(line));
    return part == parts.end() ? BomStructure::Normal : part->second.structure;
}

std::string BomSettings::Cell(const BomLine& line, const std::string& column) const {
    if (const auto part = parts.find(BomKey(line)); part != parts.end()) {
        if (const auto cell = part->second.cells.find(column); cell != part->second.cells.end()) {
            return cell->second;
        }
    }
    return TextOf(line.properties, column);
}

void BomSettings::SetCell(const BomLine& line, const std::string& column, const std::string& text) {
    auto& part = parts[BomKey(line)];
    if (text.empty()) {
        part.cells.erase(column);
    } else {
        part.cells[column] = text;
    }
    if (part == BomPart{}) {
        parts.erase(BomKey(line));
    }
}

void BomSettings::SetStructure(const BomLine& line, BomStructure structure) {
    auto& part = parts[BomKey(line)];
    part.structure = structure;
    if (part == BomPart{}) {
        parts.erase(BomKey(line));
    }
}

BomSettings ReadBomSettings(const ICommandSession& session) {
    const std::string text(session.Record(kBomRecord));
    if (text.empty()) {
        return {};
    }
    BomSettings settings;
    try {
        const json j = json::parse(text);
        settings.columns = j.value("columns", settings.columns);
        settings.items = j.value("items", settings.items);
        const auto saved = j.value("parts", std::map<std::string, json>{});
        for (const auto& [key, part] : saved) {
            const int structure = package::WholeNumber(part, "structure", 0);
            settings.parts[key] = {structure < 0 || structure > static_cast<int>(BomStructure::Inseparable) ? BomStructure::Normal
                                                                                                             : static_cast<BomStructure>(structure),
                                   part.value("cells", std::map<std::string, std::string>{})};
        }
    } catch (const json::exception&) {
        return {};
    }
    return settings;
}

CommandResult StoreBomSettings(ICommandSession& session, const BomSettings& settings) {
    if (settings == BomSettings{}) {
        return session.SetRecord(kBomRecord, {});
    }
    json parts = json::object();
    for (const auto& [key, part] : settings.parts) {
        parts[key] = {{"structure", static_cast<int>(part.structure)}, {"cells", part.cells}};
    }
    const json j{{"columns", settings.columns}, {"items", settings.items}, {"parts", parts}};
    return session.SetRecord(kBomRecord, j.dump(-1, ' ', false, json::error_handler_t::replace));
}

std::vector<BomRow> BomRows(const std::vector<BomLine>& lines, const BomSettings& settings, BomView view) {
    if (view == BomView::Model) {
        auto rows = Numbered(Weighed(lines, settings), settings, "model" + std::string(kBelow), {});
        ClearItems(rows);
        return rows;
    }
    const auto arranged = Arranged(lines, settings);
    if (view == BomView::Structured) {
        return Numbered(arranged, settings, {}, {});
    }
    std::vector<BomLine> single;
    AddSingleParts(single, arranged, settings, 1);
    return Numbered(single, settings, "parts" + std::string(kBelow), {});
}

void NumberInOrder(BomSettings& settings, const std::vector<BomRow>& rows) {
    int number = 0;
    for (const auto& row : rows) {
        settings.items[row.path] = std::to_string(++number);
        NumberInOrder(settings, row.children);
    }
}

double TotalMassKg(const std::vector<BomRow>& rows) {
    double sum = 0.0;
    for (const auto& row : rows) {
        sum += row.line.count * row.line.massKg;
    }
    return sum;
}

} // namespace spark3d::document
