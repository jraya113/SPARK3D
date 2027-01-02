#include "spark3d/mbd/annotation_rules.hpp"
#include "spark3d/package/json_numbers.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <stdexcept>

// Saves the rules of annotations, and reads them.
namespace spark3d::mbd {

using nlohmann::json;

namespace {

constexpr int kVersion = 1;
// In the order of the enumerations
constexpr std::array<const char*, 10> kTargets{"holes", "screwHoles", "threadedHoles", "steppedHoles", "shafts", "firstDatum", "otherDatums", "oppositeFace", "outerSizes", "flatFaces"};
constexpr std::array<const char*, 7> kWrites{"size", "holeCallout", "position", "form", "direction", "runout", "texture"};

template <typename Enum, std::size_t Count>
Enum ValueOf(const std::array<const char*, Count>& names, const json& j) {
    const auto text = j.get<std::string>();
    const auto it = std::find(names.begin(), names.end(), text);
    if (it == names.end()) {
        throw std::runtime_error("unknown name " + text);
    }
    return static_cast<Enum>(it - names.begin());
}

} // namespace

std::string Serialize(const RuleSet& set) {
    json rules = json::array();
    for (const auto& rule : set.rules) {
        json j{{"for", kTargets[static_cast<std::size_t>(rule.target)]}, {"writes", kWrites[static_cast<std::size_t>(rule.writes)]}};
        if (rule.from > 0.0) {
            j["from"] = rule.from;
        }
        if (rule.to > 0.0) {
            j["to"] = rule.to;
        }
        if (!rule.value.empty()) {
            j["value"] = rule.value;
        }
        rules.push_back(std::move(j));
    }
    json out{{"annotationRules", kVersion}, {"name", set.name}, {"about", set.about}, {"unit", set.isInch ? "in" : "mm"}, {"standard", set.standard == drawing::DimensionStandard::Iso ? "iso" : "asme"}, {"general", GeneralToleranceKey(set.general)}, {"notes", set.notes}, {"rules", std::move(rules)}};
    if (set.byDecimals != DecimalTolerances{}) {
        out["byDecimals"] = {{"lengths", set.byDecimals.lengths}, {"angle", set.byDecimals.angle}};
    }
    return out.dump(2, ' ', false, json::error_handler_t::replace);
}

kernel::Result<RuleSet> ParseRules(std::string_view text) {
    using Read = kernel::Result<RuleSet>;
    try {
        const json j = json::parse(text);
        if (package::WholeNumber(j.at("annotationRules")) > kVersion) {
            return Read::Failure("They were made with a newer version of Spark Designer");
        }
        RuleSet set;
        set.name = j.at("name").get<std::string>();
        set.about = j.value("about", std::string());
        set.isInch = ValueOf<int>(std::array{"mm", "in"}, j.at("unit")) == 1;
        set.standard = ValueOf<int>(std::array{"asme", "iso"}, j.at("standard")) == 1 ? drawing::DimensionStandard::Iso : drawing::DimensionStandard::Asme;
        const auto general = j.at("general").get<std::string>();
        const auto known = std::find_if(kGeneralTolerances.begin(), kGeneralTolerances.end(), [&](auto value) { return general == GeneralToleranceKey(value); });
        if (known == kGeneralTolerances.end()) {
            throw std::runtime_error("unknown name " + general);
        }
        set.general = *known;
        if (const auto rows = j.find("byDecimals"); rows != j.end()) {
            for (std::size_t i = 0; i < set.byDecimals.lengths.size(); ++i) {
                set.byDecimals.lengths[i] = std::max(0.0, rows->at("lengths").at(i).get<double>());
            }
            set.byDecimals.angle = std::max(0.0, rows->at("angle").get<double>());
        }
        set.notes = j.value("notes", std::string());
        for (const auto& each : j.at("rules")) {
            AnnotationRule rule;
            rule.target = ValueOf<RuleTarget>(kTargets, each.at("for"));
            rule.writes = ValueOf<RuleWrites>(kWrites, each.at("writes"));
            rule.from = each.value("from", 0.0);
            rule.to = each.value("to", 0.0);
            rule.value = each.value("value", std::string());
            if (const auto problem = ProblemOf(rule); !problem.empty()) {
                throw std::runtime_error("rule " + std::to_string(set.rules.size() + 1) + ": " + problem);
            }
            set.rules.push_back(std::move(rule));
        }
        return Read::Success(std::move(set));
    } catch (const std::exception& e) {
        return Read::Failure(std::string("The rules cannot be read: ") + e.what());
    }
}

} // namespace spark3d::mbd
