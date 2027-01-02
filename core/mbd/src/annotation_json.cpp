#include "spark3d/mbd/annotations.hpp"

#include "math.hpp"
#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/mbd/welds.hpp"
#include "spark3d/package/json_numbers.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <set>
#include <stdexcept>

// Saves annotations and reads them.
namespace spark3d::mbd {

using namespace math;
using nlohmann::json;

namespace {

template <typename Enum>
struct NamedValue {
    Enum value;
    const char* name;
};

// These names are in saved files. Add new ones, but never change or reuse an existing one.
constexpr std::array kSizeKinds{
    NamedValue<SizeKind>{SizeKind::Distance, "distance"}, NamedValue<SizeKind>{SizeKind::Diameter, "diameter"},
    NamedValue<SizeKind>{SizeKind::Radius, "radius"}, NamedValue<SizeKind>{SizeKind::Angle, "angle"}};
constexpr std::array kTolerances{
    NamedValue<SizeTolerance>{SizeTolerance::General, "general"}, NamedValue<SizeTolerance>{SizeTolerance::Symmetric, "symmetric"},
    NamedValue<SizeTolerance>{SizeTolerance::Deviation, "deviation"}, NamedValue<SizeTolerance>{SizeTolerance::Limits, "limits"},
    NamedValue<SizeTolerance>{SizeTolerance::Fit, "fit"}, NamedValue<SizeTolerance>{SizeTolerance::Exact, "exact"},
    NamedValue<SizeTolerance>{SizeTolerance::Reference, "reference"}};
constexpr std::array kStandards{
    NamedValue<drawing::DimensionStandard>{drawing::DimensionStandard::Asme, "asme"}, NamedValue<drawing::DimensionStandard>{drawing::DimensionStandard::Iso, "iso"}};
constexpr int kVersion = 1;

template <typename Table, typename Enum>
const char* NameOf(const Table& table, Enum value) {
    return std::find_if(table.begin(), table.end(), [&](const auto& entry) { return entry.value == value; })->name;
}

template <typename Table>
auto ValueOf(const Table& table, const json& j) {
    const auto name = j.get<std::string>();
    const auto it = std::find_if(table.begin(), table.end(), [&](const auto& entry) { return name == entry.name; });
    if (it == table.end()) {
        throw std::runtime_error("unknown name " + name);
    }
    return it->value;
}

json ToJson(const Vec3& p) { return json::array({p.x, p.y, p.z}); }
json ToJson(const std::vector<Reference>& references) {
    json out = json::array();
    for (const auto& reference : references) {
        out.push_back({{"body", reference.body}, {reference.edge ? "edge" : "face", reference.item}});
    }
    return out;
}
std::vector<Reference> ReferencesFrom(const json& j) {
    std::vector<Reference> out;
    for (const auto& on : j) {
        const bool edge = on.contains("edge");
        out.push_back({on.at("body").get<std::string>(), on.at(edge ? "edge" : "face").get<std::string>(), edge});
    }
    return out;
}
double Number(const json& j) {
    const double value = j.get<double>();
    if (!std::isfinite(value)) {
        throw std::runtime_error("a number is out of range");
    }
    return value;
}
Vec3 Vec3From(const json& j) { return {Number(j.at(0)), Number(j.at(1)), Number(j.at(2))}; }

} // namespace

std::string Serialize(const AnnotationSet& set) {
    json items = json::array();
    for (const auto& item : set.items) {
        const json on = ToJson(item.on);
        json j{{"id", item.id}, {"on", on}, {"right", ToJson(item.frame.right)}, {"up", ToJson(item.frame.up)}, {"tip", ToJson(item.tip)}, {"offset", ToJson(item.offset)}, {"hidden", item.hidden}};
        if (const auto* size = std::get_if<Size>(&item.content)) {
            j["size"] = {{"kind", NameOf(kSizeKinds, size->kind)}, {"tolerance", NameOf(kTolerances, size->tolerance)}, {"upper", size->upper}, {"lower", size->lower}, {"fit", size->fit}, {"decimals", size->decimals}, {"prefix", size->prefix}, {"suffix", size->suffix}};
            if (size->wholeHole) {
                j["size"]["wholeHole"] = true;
            }
        } else if (const auto* sign = std::get_if<drawing::Sign>(&item.content)) {
            j["sign"] = json::parse(drawing::SerializeSign(*sign));
        } else {
            j["note"] = std::get<Note>(item.content).text;
        }
        if (!item.also.empty()) {
            j["also"] = ToJson(item.also);
        }
        if (item.number > 0) {
            j["number"] = item.number;
        }
        if (!item.weld.empty()) {
            j["weld"] = item.weld;
        }
        if (!item.byRule.empty()) {
            j["byRule"] = item.byRule;
        }
        items.push_back(std::move(j));
    }
    json out{{"version", kVersion}, {"nextId", set.nextId}, {"textHeight", set.textHeight}, {"general", GeneralToleranceKey(set.general)}, {"shown", set.shown}, {"items", items}};
    out["standard"] = NameOf(kStandards, set.standard);
    if (!set.notes.empty()) {
        out["notes"] = set.notes;
    }
    if (set.nextNumber > 1) {
        out["nextNumber"] = set.nextNumber;
    }
    if (set.partsShown) {
        out["partsShown"] = true;
    }
    if (!set.rules.empty()) {
        out["rules"] = set.rules;
        if (!set.rulesVersion.empty()) {
            out["rulesVersion"] = set.rulesVersion;
        }
    }
    if (set.byDecimals != DecimalTolerances{}) {
        out["byDecimals"] = {{"lengths", set.byDecimals.lengths}, {"angle", set.byDecimals.angle}};
    }
    return out.dump(-1, ' ', false, json::error_handler_t::replace);
}

kernel::Result<AnnotationSet> Parse(std::string_view text) {
    using Out = kernel::Result<AnnotationSet>;
    AnnotationSet set;
    if (text.empty()) {
        return Out::Success(std::move(set));
    }
    try {
        const json j = json::parse(text);
        if (package::WholeNumber(j.at("version")) > kVersion) {
            return Out::Failure("The annotations were made by a newer version of Spark Designer");
        }
        set.nextId = package::WholeNumber(j.at("nextId"));
        set.textHeight = Number(j.at("textHeight"));
        if (!(set.textHeight > 0.0)) {
            throw std::runtime_error("the text height is not positive");
        }
        set.shown = j.value("shown", true);
        set.notes = j.value("notes", std::string());
        set.partsShown = j.value("partsShown", false);
        set.rules = j.value("rules", std::string());
        set.rulesVersion = j.value("rulesVersion", std::string());
        const auto general = j.at("general").get<std::string>();
        const auto known = std::find_if(kGeneralTolerances.begin(), kGeneralTolerances.end(), [&](auto value) { return general == GeneralToleranceKey(value); });
        if (known == kGeneralTolerances.end()) {
            throw std::runtime_error("unknown name " + general);
        }
        set.general = *known;
        // Annotations from before there was a choice keep their look.
        const auto standard = j.find("standard");
        set.standard = standard == j.end() ? drawing::DimensionStandard::Iso : ValueOf(kStandards, *standard);
        if (const auto rows = j.find("byDecimals"); rows != j.end()) {
            for (std::size_t i = 0; i < set.byDecimals.lengths.size(); ++i) {
                set.byDecimals.lengths[i] = std::max(0.0, Number(rows->at("lengths").at(i)));
            }
            set.byDecimals.angle = std::max(0.0, Number(rows->at("angle")));
        }
        std::set<int> ids;
        for (const auto& i : j.at("items")) {
            Annotation item;
            item.id = package::WholeNumber(i.at("id"));
            if (item.id <= 0 || item.id >= set.nextId || !ids.insert(item.id).second) {
                throw std::runtime_error("an ID is used twice");
            }
            item.on = ReferencesFrom(i.at("on"));
            if (const auto also = i.find("also"); also != i.end()) {
                item.also = ReferencesFrom(*also);
            }
            item.frame = {Unit(Vec3From(i.at("right"))), Unit(Vec3From(i.at("up")))};
            item.tip = Vec3From(i.at("tip"));
            item.offset = Vec3From(i.at("offset"));
            item.hidden = i.at("hidden").get<bool>();
            if (const auto size = i.find("size"); size != i.end()) {
                item.content = Size{ValueOf(kSizeKinds, size->at("kind")), ValueOf(kTolerances, size->at("tolerance")),
                                    Number(size->at("upper")), Number(size->at("lower")), size->at("fit").get<std::string>(),
                                    std::clamp(package::WholeNumber(size->at("decimals")), 0, 6), size->at("prefix").get<std::string>(),
                                    size->at("suffix").get<std::string>(), size->value("wholeHole", false)};
            } else if (const auto sign = i.find("sign"); sign != i.end()) {
                auto parsed = drawing::ParseSign(sign->dump());
                if (!parsed) {
                    throw std::runtime_error(parsed.error);
                }
                item.content = std::move(parsed.value);
            } else {
                item.content = Note{i.at("note").get<std::string>()};
            }
            item.weld = i.value("weld", std::string());
            item.byRule = i.value("byRule", std::string());
            if (const auto number = i.find("number"); number != i.end()) {
                item.number = std::max(0, package::WholeNumber(*number));
            }
            set.items.push_back(std::move(item));
        }
        if (const auto next = j.find("nextNumber"); next != j.end()) {
            set.nextNumber = std::max(1, package::WholeNumber(*next));
        }
        return Out::Success(std::move(set));
    } catch (const std::exception& ex) {
        return Out::Failure(std::string("The annotations are damaged: ") + ex.what());
    }
}

} // namespace spark3d::mbd
