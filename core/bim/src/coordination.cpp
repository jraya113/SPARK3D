#include "spark3d/bim/coordination.hpp"

#include "ifc_text.hpp"
#include "spark3d/bim/element_shape.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace spark3d::bim {

namespace {

using nlohmann::json;

constexpr std::string_view kLinkStart = "LINK:";
constexpr int kLastTrade = static_cast<int>(IfcDiscipline::Site);
constexpr int kLastKind = static_cast<int>(IfcElementType::Rebar);
constexpr double kFarthest = 1.0e6; // Meters

std::string TextAt(const json& from, const char* name) {
    const auto found = from.find(name);
    return found != from.end() && found->is_string() ? found->get<std::string>() : std::string();
}

bool FlagAt(const json& from, const char* name, bool usual) {
    const auto found = from.find(name);
    return found != from.end() && found->is_boolean() ? found->get<bool>() : usual;
}

double NumberAt(const json& from, const char* name) {
    const auto found = from.find(name);
    const double number = found != from.end() && found->is_number() ? found->get<double>() : 0.0;
    return std::abs(number) <= kFarthest ? number : 0.0;
}

template <class Kind>
std::optional<Kind> KindAt(const json& from, const char* name, int last) {
    const auto found = from.find(name);
    const double number = found != from.end() && found->is_number_integer() ? found->get<double>() : -1.0;
    return number >= 0.0 && number <= last ? std::optional(static_cast<Kind>(static_cast<int>(number))) : std::nullopt;
}

json ToJson(const PartChoice& choice) {
    json out = json::object();
    if (choice.trade) {
        out["trade"] = static_cast<int>(*choice.trade);
    }
    if (choice.kind) {
        out["kind"] = static_cast<int>(*choice.kind);
    }
    return out;
}

PartChoice ChoiceAt(const json& from, const char* name) {
    const auto found = from.find(name);
    return found == from.end() || !found->is_object()
               ? PartChoice{}
               : PartChoice{KindAt<IfcDiscipline>(*found, "trade", kLastTrade), KindAt<IfcElementType>(*found, "kind", kLastKind)};
}

template <class Take>
void ForEachAt(const json& from, const char* name, Take take) {
    if (const auto found = from.find(name); found != from.end() && found->is_array()) {
        for (const auto& each : *found) {
            if (each.is_object()) {
                take(each);
            }
        }
    }
}

std::pair<std::string, std::string> PairOf(const ClashIssue& issue) {
    return std::minmax(issue.elementAGlobalId, issue.elementBGlobalId);
}

} // namespace

std::vector<CollisionRule> UsualRules() {
    return {{"Between the trades", {}, {}}};
}

std::string WriteCoordination(const Coordination& all) {
    json out = json::object();
    if (all.rules != UsualRules()) {
        out["rules"] = json::array();
        for (const auto& rule : all.rules) {
            out["rules"].push_back({{"name", rule.name}, {"first", ToJson(rule.first)}, {"second", ToJson(rule.second)}, {"clearance", rule.clearance},
                                    {"sameTradeToo", rule.sameTradeToo}, {"isOn", rule.isOn}});
        }
    }
    for (const auto& each : all.accepted) {
        out["accepted"].push_back({{"first", each.first}, {"second", each.second}, {"depth", each.depth}, {"note", each.note}, {"date", each.date}});
    }
    for (const auto& link : all.links) {
        out["links"].push_back({{"id", link.id}, {"file", link.file}, {"x", link.move.x}, {"y", link.move.y}, {"z", link.move.z}, {"degrees", link.degrees}, {"isShown", link.isShown}});
    }
    return out.empty() ? std::string() : out.dump(-1, ' ', false, json::error_handler_t::replace);
}

Coordination ReadCoordination(std::string_view text) {
    Coordination all;
    const auto read = json::parse(text, nullptr, false);
    if (!read.is_object() || !read.contains("rules")) {
        all.rules = UsualRules();
    }
    if (!read.is_object()) {
        return all;
    }
    ForEachAt(read, "rules", [&](const json& each) {
        all.rules.push_back({TextAt(each, "name"), ChoiceAt(each, "first"), ChoiceAt(each, "second"), std::clamp(NumberAt(each, "clearance"), 0.0, 10.0),
                             FlagAt(each, "sameTradeToo", false), FlagAt(each, "isOn", true)});
    });
    ForEachAt(read, "accepted", [&](const json& each) {
        all.accepted.push_back({TextAt(each, "first"), TextAt(each, "second"), NumberAt(each, "depth"), TextAt(each, "note"), TextAt(each, "date")});
    });
    ForEachAt(read, "links", [&](const json& each) {
        LinkedBuilding link{TextAt(each, "id"), TextAt(each, "file"), {NumberAt(each, "x"), NumberAt(each, "y"), NumberAt(each, "z")}, NumberAt(each, "degrees"), FlagAt(each, "isShown", true)};
        if (!link.id.empty() && !link.file.empty()) {
            all.links.push_back(std::move(link));
        }
    });
    return all;
}

void Accept(Coordination& all, const FoundCollision& found, const std::string& note) {
    Reopen(all, found);
    auto [first, second] = PairOf(found.issue);
    all.accepted.push_back({std::move(first), std::move(second), found.depth, note, Now().substr(0, 10)});
}

void Reopen(Coordination& all, const FoundCollision& found) {
    const auto pair = PairOf(found.issue);
    std::erase_if(all.accepted, [&](const auto& each) { return each.first == pair.first && each.second == pair.second; });
}

void AddLinkedParts(IfcDocument& building, const IfcDocument& linked, const LinkedBuilding& link) {
    const double angle = std::remainder(link.degrees, 360.0) * std::numbers::pi / 180.0;
    const double c = std::cos(angle);
    const double s = std::sin(angle);
    const std::string start = std::string(kLinkStart) + link.id + ":";
    for (auto part : linked.Elements()) {
        part.form.reset();
        if (link.degrees == 0.0) {
            for (Vec3* p : {&part.bounds.min, &part.bounds.max}) { // The shape goes along.
                *p = {p->x + link.move.x, p->y + link.move.y, p->z + link.move.z};
            }
        } else {
            auto mesh = ShapeOf(part);
            for (auto& p : mesh.points) {
                p = {c * p.x - s * p.y + link.move.x, s * p.x + c * p.y + link.move.y, p.z + link.move.z};
            }
            SetShape(part, std::move(mesh));
        }
        part.globalId = start + part.globalId;
        part.hostGlobalId = part.hostGlobalId.empty() ? "" : start + part.hostGlobalId;
        part.levelGlobalId = start + part.levelGlobalId;
        part.familyTypeId.clear();
        part.systems.clear();
        building.AddElement(part);
    }
}

bool IsLinkedPart(std::string_view id) {
    return id.starts_with(kLinkStart);
}

} // namespace spark3d::bim
