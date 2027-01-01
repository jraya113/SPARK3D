#include "ifc_values.hpp"

#include "ifc_file.hpp"
#include "spark3d/bim/plain_text.hpp"
#include "spark3d/constants/physical_constants.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <set>

namespace spark3d::bim {

namespace {

constexpr int kDeepest = 8; // Units in units
constexpr double kCelsius = constants::kZeroCelsius;

constexpr std::array kUnits{
    WrittenUnit{"LENGTHUNIT", "", "METRE"},
    WrittenUnit{"AREAUNIT", "", "SQUARE_METRE"},
    WrittenUnit{"VOLUMEUNIT", "", "CUBIC_METRE"},
    WrittenUnit{"PLANEANGLEUNIT", "", "RADIAN"},
    WrittenUnit{"MASSUNIT", "KILO", "GRAM"},
    WrittenUnit{"TIMEUNIT", "", "SECOND"},
    WrittenUnit{"THERMODYNAMICTEMPERATUREUNIT", "", "DEGREE_CELSIUS"},
    WrittenUnit{"FREQUENCYUNIT", "", "HERTZ"},
    WrittenUnit{"ELECTRICCURRENTUNIT", "", "AMPERE"},
    WrittenUnit{"ELECTRICVOLTAGEUNIT", "", "VOLT"},
    WrittenUnit{"POWERUNIT", "", "WATT"},
    WrittenUnit{"FORCEUNIT", "", "NEWTON"},
    WrittenUnit{"PRESSUREUNIT", "", "PASCAL"},
    WrittenUnit{"ENERGYUNIT", "", "JOULE"},
    WrittenUnit{"ILLUMINANCEUNIT", "", "LUX"},
    WrittenUnit{"LUMINOUSFLUXUNIT", "", "LUMEN"},
    WrittenUnit{"LUMINOUSINTENSITYUNIT", "", "CANDELA"},
    WrittenUnit{"MASSDENSITYUNIT", "", "", {{{"GRAM", 1}, {"METRE", -3}}}},
    WrittenUnit{"THERMALTRANSMITTANCEUNIT", "", "", {{{"WATT", 1}, {"METRE", -2}, {"KELVIN", -1}}}},
    WrittenUnit{"THERMALCONDUCTANCEUNIT", "", "", {{{"WATT", 1}, {"METRE", -1}, {"KELVIN", -1}}}},
    WrittenUnit{"VOLUMETRICFLOWRATEUNIT", "", "", {{{"CUBIC_METRE", 1}, {"SECOND", -1}}}},
    WrittenUnit{"LINEARVELOCITYUNIT", "", "", {{{"METRE", 1}, {"SECOND", -1}}}},
    WrittenUnit{"LINEARFORCEUNIT", "", "", {{{"NEWTON", 1}, {"METRE", -1}}}},
    WrittenUnit{"PLANARFORCEUNIT", "", "", {{{"NEWTON", 1}, {"METRE", -2}}}},
};

bool IsWritten(std::string_view kind) {
    return std::any_of(kUnits.begin(), kUnits.end(), [&](const WrittenUnit& unit) { return unit.kind == kind; });
}

double PrefixOf(const std::string& word) {
    static const std::map<std::string_view, double> prefixes{{"GIGA", 1e9},  {"MEGA", 1e6},   {"KILO", 1e3},   {"HECTO", 1e2}, {"DECA", 1e1},
                                                             {"DECI", 1e-1}, {"CENTI", 1e-2}, {"MILLI", 1e-3}, {"MICRO", 1e-6}};
    const auto found = prefixes.find(word);
    return found == prefixes.end() ? 1.0 : found->second;
}

/// The kind of unit that a measure has, such as LENGTHUNIT for IFCPOSITIVELENGTHMEASURE. Empty for one without a unit.
std::string KindOf(std::string_view measure) {
    if (measure.starts_with("IFCQUANTITY")) {
        const auto what = measure.substr(11);
        return what == "COUNT" ? std::string() : what == "WEIGHT" ? "MASSUNIT" : std::string(what) + "UNIT";
    }
    static const std::set<std::string_view> bare{"IFCCOUNTMEASURE", "IFCRATIOMEASURE", "IFCPOSITIVERATIOMEASURE", "IFCNORMALISEDRATIOMEASURE",
                                                 "IFCMONETARYMEASURE", "IFCDESCRIPTIVEMEASURE", "IFCNUMERICMEASURE", "IFCCONTEXTDEPENDENTMEASURE"};
    if (!measure.starts_with("IFC") || !measure.ends_with("MEASURE") || bare.contains(measure)) {
        return {};
    }
    auto what = measure.substr(3, measure.size() - 10);
    for (const std::string_view start : {"POSITIVE", "NONNEGATIVE"}) {
        if (what.starts_with(start)) {
            what.remove_prefix(start.size());
        }
    }
    return std::string(what) + "UNIT";
}

int IdAt(const std::vector<StepValue>& values, std::size_t at) {
    return at < values.size() ? values[at].id : 0;
}

/// A property under its own name, or under one with its set when that name is used for something else already
void Put(const std::string& set, const std::string& name, const std::string& measure, const std::string& value, Texts& other,
         std::map<std::string, PropertyHome>* homes) {
    if (name.empty() || value.empty()) {
        return;
    }
    const auto isTaken = [&](const std::string& key) {
        const auto there = other.find(key);
        const auto home = homes ? homes->find(key) : std::map<std::string, PropertyHome>::iterator();
        return (there != other.end() && there->second != value) || (homes && home != homes->end() && (home->second.set != set || home->second.name != name));
    };
    if (const auto there = other.find(name); there != other.end() && there->second == value) {
        return; // Some programs repeat a property in several sets.
    }
    const std::string key = isTaken(name) ? set + "." + name : name;
    other[key] = value;
    if (homes && set != kPropertiesSet) {
        homes->try_emplace(key, PropertyHome{set, name, measure});
    }
}

/// Numbers would need their unit.
bool IsListOfTexts(std::string_view entity, const StepValue& values) {
    return entity == "IFCPROPERTYLISTVALUE" &&
           std::all_of(values.items.begin(), values.items.end(), [](const auto& each) { return each.kind == StepValue::Kind::Text; });
}

/// With 12 digits, so that 105.906000000004 becomes 105.906
double WithoutNoise(double number) {
    const double digits = std::pow(10.0, 11.0 - std::floor(std::log10(std::abs(number))));
    const double rounded = std::round(number * digits) / digits;
    return number != 0.0 && std::isfinite(rounded) ? rounded : number;
}

/// With all of its digits
std::string ExactReal(double number) {
    std::string out = NumberText(number);
    const auto exponent = std::min(out.find('e'), out.size());
    if (exponent < out.size()) {
        out[exponent] = 'E';
    }
    return out.find('.') == std::string::npos ? out.insert(exponent, ".") : out;
}

std::optional<double> WholeNumber(const std::string& value) {
    double number = 0.0;
    const char* const end = value.data() + value.size();
    return ReadNumber(value.data(), end, number) == end && std::isfinite(number) ? std::optional(number) : std::nullopt;
}

} // namespace

std::string TextOf(const StepValue& value) {
    switch (value.kind) {
    case StepValue::Kind::Number:
        return NumberText(value.number);
    case StepValue::Kind::Text:
        return value.text;
    case StepValue::Kind::Word:
        return value.text == "T" ? "true" : value.text == "F" ? "false" : value.text;
    case StepValue::Kind::List: {
        std::string out;
        for (const auto& item : value.items) {
            out += (out.empty() ? "" : ", ") + TextOf(item);
        }
        return out;
    }
    default:
        return {};
    }
}

IfcValues::IfcValues(const StepFile& step) : step_(step) {
    for (const int id : step.Ids()) {
        if (step.TypeOf(id) != "IFCPROJECT") {
            continue;
        }
        for (const auto& unit : step.ValueOf(step.ValueOf(id, 8).id, 0).items) {
            const std::string kind = step.ValueOf(unit.id, 1).text;
            if (IsWritten(kind)) {
                units_.emplace(kind, UnitOf(unit.id, 0));
            }
        }
        break;
    }
}

double IfcValues::FactorOf(const std::string& kind) const {
    const auto found = units_.find(kind);
    return found == units_.end() ? 1.0 : found->second.factor;
}

IfcValues::Unit IfcValues::UnitOf(int id, int depth) const {
    if (depth > kDeepest) {
        return {};
    }
    const auto type = step_.TypeOf(id);
    const auto values = step_.ValuesOf(id);
    if (type == "IFCSIUNIT" && values.size() > 3) { // Dimensions, UnitType, Prefix, Name
        const std::string& name = values[3].text;
        const double prefix = PrefixOf(values[2].text);
        if (name == "KELVIN" && values[1].text == "THERMODYNAMICTEMPERATUREUNIT") {
            return {prefix, -kCelsius};
        }
        return {name == "SQUARE_METRE" ? prefix * prefix : name == "CUBIC_METRE" ? prefix * prefix * prefix : name == "GRAM" ? prefix * 1e-3 : prefix};
    }
    if (type.starts_with("IFCCONVERSIONBASEDUNIT")) {
        const auto measure = step_.ValuesOf(IdAt(values, 3)); // Value, Unit
        if (measure.size() > 1 && measure[0].number > 0.0) {
            Unit unit{measure[0].number * UnitOf(measure[1].id, depth + 1).factor};
            if (values.size() > 4 && values[4].IsNumber()) { // The offset is in this unit.
                unit.added = values[4].number * unit.factor;
            }
            if (values[1].text == "THERMODYNAMICTEMPERATUREUNIT") {
                unit.added -= kCelsius;
            }
            return unit;
        }
    }
    if (type == "IFCDERIVEDUNIT") { // Elements, UnitType
        Unit unit;
        for (const auto& element : step_.ValueOf(id, 0).items) {
            const auto parts = step_.ValuesOf(element.id); // Unit, Exponent
            const double exponent = parts.size() > 1 && std::abs(parts[1].number) <= 10.0 ? parts[1].number : 0.0;
            unit.factor *= std::pow(UnitOf(IdAt(parts, 0), depth + 1).factor, exponent);
        }
        return std::isfinite(unit.factor) ? unit : Unit{};
    }
    return {};
}

std::string IfcValues::Converted(const StepValue& value, int unit, std::string& measure) const {
    const std::string kind = KindOf(measure);
    if (!value.IsNumber()) {
        return TextOf(value);
    }
    if (kind.empty() || !IsWritten(kind)) {
        measure = kind.empty() ? measure : "IFCREAL";
        return NumberText(WithoutNoise(value.number));
    }
    const auto known = units_.find(kind);
    const Unit used = unit != 0 ? UnitOf(unit, 0) : known == units_.end() ? Unit{} : known->second;
    return NumberText(WithoutNoise(value.number * used.factor + used.added));
}

void IfcValues::ReadSets(const std::vector<int>& sets, Texts& own, Texts* other, std::map<std::string, PropertyHome>* homes) const {
    for (const int id : sets) {
        const auto entity = step_.TypeOf(id);
        const auto values = step_.ValuesOf(id);
        const std::string set = values.size() > 2 ? values[2].text : "";
        if (entity == "IFCELEMENTQUANTITY" && other && values.size() > 5 && values[4].text != kOwnMethod) {
            for (const auto& quantity : values[5].items) {
                ReadQuantity(quantity.id, set, *other, homes);
            }
        }
        if (entity != "IFCPROPERTYSET" || values.size() < 5) {
            continue;
        }
        const bool isOurs = set == kOwnSet || set == "SPARK3D_Host";
        for (const auto& property : values[4].items) {
            if (isOurs) {
                if (const std::string value = TextOf(step_.ValueOf(property.id, 2)); !value.empty()) {
                    own[step_.ValueOf(property.id, 0).text] = value;
                }
            } else if (other) {
                ReadProperty(property.id, set, *other, homes);
            }
        }
    }
}

void IfcValues::ReadProperty(int id, const std::string& set, Texts& other, std::map<std::string, PropertyHome>* homes) const {
    const auto entity = step_.TypeOf(id);
    const auto values = step_.ValuesOf(id); // Name, Description, Value, Unit
    if (values.size() < 3 || (entity != "IFCPROPERTYSINGLEVALUE" && entity != "IFCPROPERTYENUMERATEDVALUE" && !IsListOfTexts(entity, values[2]))) {
        return;
    }
    const bool isSingle = entity == "IFCPROPERTYSINGLEVALUE";
    std::string measure = isSingle ? values[2].measure : std::string(entity);
    const std::string value = isSingle ? Converted(values[2], IdAt(values, 3), measure) : TextOf(values[2]);
    Put(set, values[0].text, measure, value, other, homes);
}

void IfcValues::ReadQuantity(int id, const std::string& set, Texts& other, std::map<std::string, PropertyHome>* homes) const {
    std::string measure(step_.TypeOf(id));
    const auto values = step_.ValuesOf(id); // Name, Description, Unit, Value
    if (measure.starts_with("IFCQUANTITY") && values.size() > 3 && values[3].IsNumber()) {
        const std::string value = Converted(values[3], IdAt(values, 2), measure);
        Put(set, values[0].text, measure, value, other, homes);
    }
}

// --- Writing ---

std::span<const WrittenUnit> WrittenUnits() {
    return kUnits;
}

bool IsQuantity(const PropertyHome& home) {
    return home.measure.starts_with("IFCQUANTITY");
}

std::string TypedText(std::string_view measure, const std::string& value) {
    const auto as = [&](const std::string& text) { return std::string(measure) + "(" + text + ")"; };
    static const std::set<std::string_view> texts{"IFCLABEL", "IFCIDENTIFIER", "IFCDESCRIPTIVEMEASURE", "IFCDATE", "IFCDATETIME", "IFCTIME", "IFCDURATION"};
    if (texts.contains(measure)) {
        return as(StepText(value));
    }
    if (measure == "IFCBOOLEAN" || measure == "IFCLOGICAL") {
        const bool isUnknown = measure == "IFCLOGICAL" && (value == "U" || value == "unknown");
        if (value == "true" || value == "false" || isUnknown) {
            return as(value == "true" ? ".T." : isUnknown ? ".U." : ".F.");
        }
    } else if (measure == "IFCREAL" || measure == "IFCINTEGER" || (measure.starts_with("IFC") && measure.ends_with("MEASURE"))) {
        const auto number = WholeNumber(value);
        const bool isWhole = measure == "IFCINTEGER";
        if (number && isWhole && *number == std::round(*number) && std::abs(*number) < 1e15) {
            return as(std::to_string(static_cast<long long>(*number)));
        }
        if (number && !isWhole) {
            return as(ExactReal(*number));
        }
    }
    return "IFCTEXT(" + StepText(value) + ")";
}

WrittenProperty WriteProperty(const PropertyHome& home, const std::string& value) {
    const std::string name = StepText(home.name);
    if (IsQuantity(home)) {
        const auto number = WholeNumber(value);
        static const std::set<std::string_view> known{"IFCQUANTITYLENGTH", "IFCQUANTITYAREA", "IFCQUANTITYVOLUME", "IFCQUANTITYWEIGHT", "IFCQUANTITYTIME", "IFCQUANTITYCOUNT"};
        return number && known.contains(home.measure) ? WrittenProperty{home.measure, name + ",$,$," + ExactReal(*number) + ",$"} : WrittenProperty{};
    }
    if (home.measure != "IFCPROPERTYENUMERATEDVALUE" && home.measure != "IFCPROPERTYLISTVALUE") {
        return {"IFCPROPERTYSINGLEVALUE", name + ",$," + TypedText(home.measure, value) + ",$"};
    }
    std::string words;
    for (std::size_t from = 0; from <= value.size();) {
        const std::size_t to = std::min(value.find(", ", from), value.size());
        words += (words.empty() ? "" : ",") + TypedText("IFCLABEL", value.substr(from, to - from));
        from = to + 2;
    }
    return {home.measure, name + ",$,(" + words + "),$"};
}

} // namespace spark3d::bim
