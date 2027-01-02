#include "spark3d/package/json_numbers.hpp"
#include "stack_model.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <locale>
#include <map>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>

// Saves stack-ups, and writes them as a table.
namespace spark3d::mbd {

using nlohmann::json;

namespace {

constexpr std::array<const char*, 3> kSpreads{"normal", "triangle", "even"};

json ToJson(const Reference& reference) {
    json out{{"body", reference.body}, {reference.edge ? "edge" : "face", reference.item}};
    return out;
}

Reference ReferenceFrom(const json& j) {
    const bool edge = j.contains("edge");
    return {j.at("body").get<std::string>(), j.at(edge ? "edge" : "face").get<std::string>(), edge};
}

} // namespace

const StackUp* StackUpSet::Find(int id) const {
    const auto it = std::find_if(items.begin(), items.end(), [id](const auto& item) { return item.id == id; });
    return it == items.end() ? nullptr : &*it;
}

std::string Serialize(const StackUpSet& set) {
    json items = json::array();
    for (const auto& item : set.items) {
        json j{{"id", item.id}, {"name", item.name}, {"from", ToJson(item.from)}, {"to", ToJson(item.to)}, {"spread", kSpreads[static_cast<std::size_t>(item.spread)]}, {"capability", item.capability}};
        if (item.lowest) {
            j["lowest"] = *item.lowest;
        }
        if (item.highest) {
            j["highest"] = *item.highest;
        }
        if (!item.tried.empty()) {
            j["tried"] = item.tried;
        }
        items.push_back(std::move(j));
    }
    return json{{"version", 1}, {"nextId", set.nextId}, {"items", std::move(items)}}.dump();
}

kernel::Result<StackUpSet> ParseStackUps(std::string_view text) {
    StackUpSet set;
    if (text.empty()) {
        return kernel::Result<StackUpSet>::Success(std::move(set));
    }
    try {
        const json j = json::parse(text);
        if (package::WholeNumber(j.at("version")) > 1) {
            return kernel::Result<StackUpSet>::Failure("They were made with a newer version of Spark Designer");
        }
        set.nextId = package::WholeNumber(j.at("nextId"));
        for (const auto& i : j.at("items")) {
            StackUp item;
            item.id = package::WholeNumber(i.at("id"));
            item.name = i.at("name").get<std::string>();
            item.from = ReferenceFrom(i.at("from"));
            item.to = ReferenceFrom(i.at("to"));
            const auto spread = std::find(kSpreads.begin(), kSpreads.end(), i.at("spread").get<std::string>());
            if (spread == kSpreads.end()) {
                return kernel::Result<StackUpSet>::Failure("A stack-up has an unknown spread");
            }
            item.spread = static_cast<Spread>(spread - kSpreads.begin());
            item.capability = i.at("capability").get<double>();
            if (i.contains("lowest")) {
                item.lowest = i["lowest"].get<double>();
            }
            if (i.contains("highest")) {
                item.highest = i["highest"].get<double>();
            }
            if (i.contains("tried")) {
                item.tried = i["tried"].get<std::map<std::string, double>>();
            }
            set.nextId = std::max(set.nextId, item.id + 1);
            set.items.push_back(std::move(item));
        }
    } catch (const json::exception& e) {
        return kernel::Result<StackUpSet>::Failure(std::string("The stack-ups are damaged: ") + e.what());
    }
    return kernel::Result<StackUpSet>::Success(std::move(set));
}

std::string ReportCsv(const StackUp& stack, const StackResult& result, document::LengthUnit unit) {
    const auto quoted = [](std::string text) {
        for (std::size_t at = 0; (at = text.find('"', at)) != std::string::npos; at += 2) {
            text.insert(at, 1, '"');
        }
        return '"' + text + '"';
    };
    const bool isInch = unit == document::LengthUnit::Inch;
    const auto size = [&](double mm) {
        return isInch ? drawing::NumberText(mm / document::MillimetersIn(unit), 5) : Number(mm);
    };
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << "Stack-up," << quoted(stack.name) << (isInch ? "\nUnit,in" : "") << "\n\nStep,Nominal,Upper,Lower,Share worst case %,Share statistical %\n";
    for (const auto& step : result.chain) {
        out << quoted(step.name) << ',' << size(step.nominal) << ',' << size(step.limits.upper) << ',' << size(step.limits.lower) << ','
            << drawing::NumberText(100.0 * step.worstShare, 1) << ',' << drawing::NumberText(100.0 * step.statisticalShare, 1) << '\n';
    }
    out << "\nResult,Lowest,Highest\n";
    if (stack.lowest || stack.highest) {
        out << "Wanted," << (stack.lowest ? size(*stack.lowest) : "") << ',' << (stack.highest ? size(*stack.highest) : "") << '\n';
    }
    out << "Nominal," << size(result.nominal) << ',' << size(result.nominal) << '\n';
    out << "Worst case," << size(result.lowest) << ',' << size(result.highest) << '\n';
    out << "Statistical (3 standard deviations)," << size(result.statisticalLowest) << ',' << size(result.statisticalHighest) << '\n';
    out << "Simulated," << size(result.simulatedLowest) << ',' << size(result.simulatedHighest) << '\n';
    if (result.cp) {
        out << "Cp," << drawing::NumberText(*result.cp, 2) << '\n';
    }
    if (result.cpk) {
        out << "Cpk," << drawing::NumberText(*result.cpk, 2) << '\n';
    }
    if (result.rejected) {
        out << "Outside per million," << std::llround(1.0e6 * *result.rejected) << '\n';
    }
    for (const auto& note : result.notes) {
        out << quoted(note) << '\n';
    }
    return out.str();
}

} // namespace spark3d::mbd
