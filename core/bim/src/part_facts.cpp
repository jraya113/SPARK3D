#include "spark3d/bim/part_facts.hpp"

#include "ifc_classes.hpp"
#include "ifc_file.hpp"
#include "ifc_quantities.hpp"
#include "ifc_text.hpp"
#include "step_file.hpp"

#include <algorithm>

namespace spark3d::bim {

namespace {

void Add(std::vector<PartFact>& facts, PartFact fact) {
    const auto isSame = [&](const auto& each) { return each.name == fact.name && each.set == fact.set; };
    if (!fact.value.empty() && std::none_of(facts.begin(), facts.end(), isSame)) {
        facts.push_back(std::move(fact));
    }
}

void AddAll(std::vector<PartFact>& facts, const std::map<std::string, std::string>& properties, const PropertyHomes& all, const std::string& kind) {
    const auto homes = all.find(kind);
    for (const auto& [key, value] : properties) {
        const bool isKnown = homes != all.end() && homes->second.contains(key);
        const PropertyHome home = isKnown ? homes->second.at(key) : PropertyHome{kPropertiesSet, key, ""};
        Add(facts, {home.set.empty() ? kPropertiesSet : home.set, home.name.empty() ? key : home.name, home.measure, value});
    }
}

} // namespace

std::vector<PartFact> FactsOf(const IfcDocument& building, const IfcElement& part, const PartAmounts& amounts) {
    std::vector<PartFact> facts;
    AddAll(facts, part.properties, building.Homes(), ClassOf(part));
    if (const auto type = building.FindFamilyType(part.familyTypeId)) {
        AddAll(facts, type->properties, building.Homes(), kTypeHomes);
        const auto home = FireRatingHome(building.Homes(), type->category);
        Add(facts, {home.set, home.name, home.measure, type->fireRating});
    }
    const bool isMeasured = std::any_of(facts.begin(), facts.end(), [](const auto& fact) { return fact.measure.starts_with("IFCQUANTITY"); });
    if (!isMeasured) {
        const auto quantities = QuantitiesOf(part, amounts);
        for (const auto& each : quantities.values) {
            Add(facts, {quantities.set, each.name, each.measure, StepReal(each.value)});
        }
    }
    return facts;
}

std::string IfcKindOf(const IfcElement& part) {
    if (!part.ifcClass.empty() && TypeFor(EntityOf(part.ifcClass)) == part.type) {
        return part.ifcClass;
    }
    return ToIfcEntityName(part.type) + std::string(part.type == IfcElementType::Ceiling ? ".CEILING" : "");
}

bool IsPartKind(std::string_view entity) {
    return IsKnownEntity(entity);
}

std::string IfcIdOf(const std::string& partId) {
    return IsIfcId(partId) ? partId : IfcIdFor("element:" + partId);
}

} // namespace spark3d::bim
