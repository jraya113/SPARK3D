#include "spark3d/bim_engines/requirements.hpp"

#include "ids_values.hpp"
#include "spark3d/bim/part_facts.hpp"
#include "xml_tree.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <set>

namespace spark3d::bim_engines {

namespace {

using bim::Result;

std::string Upper(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return text;
}

/// A part with what its IFC file would say. The facts are only gathered when they are asked for.
class Subject {
public:
    Subject(const bim::IfcDocument& building, const bim::IfcElement& part, const bim::PartAmounts& amounts)
        : building_(building), part_(part), amounts_(amounts) {}

    [[nodiscard]] const bim::IfcDocument& Building() const { return building_; }
    [[nodiscard]] const bim::IfcElement& Part() const { return part_; }
    [[nodiscard]] const std::vector<bim::PartFact>& Facts() const {
        if (!facts_) {
            facts_ = bim::FactsOf(building_, part_, amounts_);
        }
        return *facts_;
    }

private:
    const bim::IfcDocument& building_;
    const bim::IfcElement& part_;
    const bim::PartAmounts& amounts_;
    mutable std::optional<std::vector<bim::PartFact>> facts_;
};

/// One condition of an IDS file about a part
class Facet {
public:
    virtual ~Facet() = default;
    /// Empty when the part fits. Otherwise what is missing or wrong.
    [[nodiscard]] virtual std::string Problem(const Subject& subject) const = 0;
    /// Whether the part has what the facet is about, whatever its value is
    [[nodiscard]] virtual bool IsThere(const Subject& subject) const { return Problem(subject).empty(); }
    [[nodiscard]] virtual std::string Name() const = 0;
};

std::optional<std::string> BehindPoint(const std::string& kind) {
    const auto point = kind.find('.');
    return point == std::string::npos ? std::nullopt : std::optional(kind.substr(point + 1));
}

/// Such as FLOOR for a slab. A part that does not say it is what its type says.
std::optional<std::string> PredefinedOf(const Subject& subject) {
    const auto own = BehindPoint(bim::IfcKindOf(subject.Part()));
    const auto type = own ? std::nullopt : subject.Building().FindFamilyType(subject.Part().familyTypeId);
    return type ? BehindPoint(type->ifcClass) : own;
}

class EntityFacet final : public Facet {
public:
    EntityFacet(const IdsValue& name, std::optional<IdsValue> kind) : name_(name), kind_(std::move(kind)) {}

    [[nodiscard]] std::string Problem(const Subject& subject) const override {
        const std::string whole = bim::IfcKindOf(subject.Part());
        const auto point = whole.find('.');
        const std::string entity = whole.substr(0, point);
        // IFC2x3 files name simple walls and others in this way.
        if (!name_.Allows(entity) && !name_.Allows(entity + "STANDARDCASE")) {
            return "It is " + whole + " and not " + name_.Words();
        }
        const std::string kind = PredefinedOf(subject).value_or("NOTDEFINED");
        return kind_ && !kind_->Allows(kind) ? "It is " + whole + " and not of the kind " + kind_->Words() : std::string();
    }
    [[nodiscard]] std::string Name() const override { return name_.Words(); }

private:
    IdsValue name_;
    std::optional<IdsValue> kind_;
};

/// The attributes that parts have in SPARK3D
std::optional<std::string> AttributeOf(const Subject& subject, const std::string& name) {
    const auto& part = subject.Part();
    if (name == "NAME" || name == "LONGNAME") {
        return part.name;
    }
    if (name == "GLOBALID") {
        return bim::IfcIdOf(part.globalId);
    }
    if (name == "PREDEFINEDTYPE") {
        return PredefinedOf(subject).value_or("");
    }
    return std::nullopt;
}

class AttributeFacet final : public Facet {
public:
    AttributeFacet(std::string name, std::optional<IdsValue> value) : name_(std::move(name)), value_(std::move(value)) {}

    [[nodiscard]] std::string Problem(const Subject& subject) const override {
        const auto value = AttributeOf(subject, Upper(name_)).value_or("");
        if (value.empty()) {
            return name_ + " is missing";
        }
        return value_ && !value_->Allows(value) ? name_ + " is " + value + " and not " + value_->Words() : std::string();
    }
    [[nodiscard]] bool IsThere(const Subject& subject) const override { return !AttributeOf(subject, Upper(name_)).value_or("").empty(); }
    [[nodiscard]] std::string Name() const override { return name_; }

private:
    std::string name_;
    std::optional<IdsValue> value_;
};

class PropertyFacet final : public Facet {
public:
    PropertyFacet(const IdsValue& set, const IdsValue& name, std::optional<IdsValue> value, std::string measure)
        : set_(set), name_(name), value_(std::move(value)), measure_(Upper(std::move(measure))) {}

    [[nodiscard]] std::string Problem(const Subject& subject) const override {
        std::set<std::string> lacking; // Sets that are meant and don't have it
        for (const auto& fact : subject.Facts()) {
            if (set_.Allows(fact.set)) {
                lacking.insert(fact.set);
            }
        }
        bool isFound = false;
        for (const auto& fact : subject.Facts()) {
            if (!IsMeant(fact)) {
                continue;
            }
            // A pattern can mean several. Each of them has to fit.
            const std::string own = fact.set + "." + fact.name;
            if (!HasMeasure(fact)) {
                return own + " is " + fact.measure + " and not " + measure_;
            }
            if (value_ && !AllowsValue(fact)) {
                return own + " is " + fact.value + " and not " + value_->Words();
            }
            isFound = true;
            lacking.erase(fact.set);
        }
        return !isFound ? Name() + " is missing" : lacking.empty() ? std::string() : *lacking.begin() + "." + name_.Words() + " is missing";
    }
    [[nodiscard]] bool IsThere(const Subject& subject) const override {
        return std::any_of(subject.Facts().begin(), subject.Facts().end(), [this](const auto& fact) { return IsMeant(fact); });
    }
    [[nodiscard]] std::string Name() const override { return set_.Words() + "." + name_.Words(); }

private:
    [[nodiscard]] bool IsMeant(const bim::PartFact& fact) const {
        const bool isUnknown = fact.measure == "IFCLOGICAL" && fact.value == "U";
        return !isUnknown && set_.Allows(fact.set) && name_.Allows(fact.name);
    }

    static bool IsList(const bim::PartFact& fact) { return fact.measure == "IFCPROPERTYENUMERATEDVALUE" || fact.measure == "IFCPROPERTYLISTVALUE"; }

    /// One value of a list is enough.
    [[nodiscard]] bool AllowsValue(const bim::PartFact& fact) const {
        constexpr std::string_view kBetween = ", ";
        std::string_view rest = fact.value;
        while (IsList(fact) && rest.find(kBetween) != std::string_view::npos) {
            if (value_->Allows(std::string(rest.substr(0, rest.find(kBetween))))) {
                return true;
            }
            rest.remove_prefix(rest.find(kBetween) + kBetween.size());
        }
        return value_->Allows(std::string(rest));
    }

    /// Quantities have other names for the same measures, as in IFCQUANTITYAREA and IFCAREAMEASURE.
    [[nodiscard]] bool HasMeasure(const bim::PartFact& fact) const {
        constexpr std::string_view kQuantity = "IFCQUANTITY";
        if (measure_.empty() || fact.measure.empty() || fact.measure == measure_ || IsList(fact)) {
            return true;
        }
        if (!fact.measure.starts_with(kQuantity)) {
            return false;
        }
        const std::string kind = fact.measure.substr(kQuantity.size());
        return measure_ == "IFC" + (kind == "WEIGHT" ? std::string("MASS") : kind) + "MEASURE";
    }

    IdsValue set_;
    IdsValue name_;
    std::optional<IdsValue> value_;
    std::string measure_;
};

class MaterialFacet final : public Facet {
public:
    explicit MaterialFacet(std::optional<IdsValue> value) : value_(std::move(value)) {}

    [[nodiscard]] std::string Problem(const Subject& subject) const override {
        std::vector<std::string> names;
        const auto add = [&](const std::string& name) {
            names.push_back(name);
            if (const auto category = subject.Building().MaterialCategories().find(name); category != subject.Building().MaterialCategories().end()) {
                names.push_back(category->second);
            }
        };
        if (!subject.Part().materialName.empty()) {
            add(subject.Part().materialName);
        }
        if (const auto type = subject.Building().FindFamilyType(subject.Part().familyTypeId)) {
            for (const auto& layer : type->layers) {
                add(layer.material);
            }
        }
        if (names.empty()) {
            return "The material is missing";
        }
        const bool fits = !value_ || std::any_of(names.begin(), names.end(), [this](const auto& name) { return value_->Allows(name); });
        return fits ? std::string() : "The material is " + names.front() + " and not " + value_->Words();
    }
    [[nodiscard]] bool IsThere(const Subject& subject) const override { return !subject.Part().materialName.empty(); }
    [[nodiscard]] std::string Name() const override { return "the material"; }

private:
    std::optional<IdsValue> value_;
};

/// What the part is in: a storey, a system, an assembly, or a wall for a door
class WholeFacet final : public Facet {
public:
    WholeFacet(std::string relation, const IdsValue& entity, std::optional<IdsValue> kind)
        : relation_(std::move(relation)), entity_(entity), kind_(std::move(kind)) {}

    [[nodiscard]] std::string Problem(const Subject& subject) const override {
        const bool isIn = IsInStorey(subject) || IsInHost(subject) || IsInSystem(subject);
        return isIn ? std::string() : "It is not in any " + entity_.Words();
    }
    [[nodiscard]] std::string Name() const override { return entity_.Words(); }

private:
    /// Without a relation in the file each one will do.
    [[nodiscard]] bool IsBy(std::string_view relation) const { return relation_.empty() || relation_.starts_with(relation); }
    [[nodiscard]] bool Fits(const std::string& whole) const {
        return entity_.Allows(whole.substr(0, whole.find('.'))) && (!kind_ || kind_->Allows(BehindPoint(whole).value_or("NOTDEFINED")));
    }

    [[nodiscard]] bool IsInStorey(const Subject& subject) const {
        const bool isRoom = subject.Part().type == bim::IfcElementType::Space; // A room is a piece of its storey.
        return IsBy(isRoom ? "IFCRELAGGREGATES" : "IFCRELCONTAINEDINSPATIALSTRUCTURE") && !subject.Part().levelGlobalId.empty() && Fits("IFCBUILDINGSTOREY");
    }
    [[nodiscard]] bool IsInHost(const Subject& subject) const {
        const auto host = IsBy("IFCRELVOIDSELEMENT") ? subject.Building().FindElement(subject.Part().hostGlobalId) : std::nullopt;
        return host && Fits(bim::IfcKindOf(*host));
    }
    [[nodiscard]] bool IsInSystem(const Subject& subject) const {
        const auto& own = subject.Part().systems;
        const auto& all = subject.Building().Systems();
        return !own.empty() && std::any_of(all.begin(), all.end(), [&](const auto& system) {
            const bool isAssembly = system.kind.starts_with("IFCELEMENTASSEMBLY");
            return std::find(own.begin(), own.end(), system.id) != own.end() && IsBy(isAssembly ? "IFCRELAGGREGATES" : "IFCRELASSIGNSTOGROUP") && Fits(system.kind);
        });
    }

    std::string relation_;
    IdsValue entity_;
    std::optional<IdsValue> kind_;
};

/// SPARK3D joins the pieces of a stair, and does not keep in which room a part is.
bool IsWholeKept(const std::string& relation, const IdsValue& entity) {
    if (relation == "IFCRELNESTS" || (relation == "IFCRELCONTAINEDINSPATIALSTRUCTURE" && entity.Allows("IFCSPACE"))) {
        return false;
    }
    constexpr std::array<std::string_view, 4> kKept{"IFCELEMENTASSEMBLY", "IFCBUILDINGSTOREY", "IFCSYSTEM", "IFCZONE"};
    return relation != "IFCRELAGGREGATES" || std::any_of(kKept.begin(), kKept.end(), [&](const auto each) { return entity.Allows(std::string(each)); });
}

struct ReadFacet {
    std::unique_ptr<Facet> facet; // Null when SPARK3D cannot check it
    std::string cardinality;
    std::string open;
};

ReadFacet FacetFrom(const XmlElement& from) {
    ReadFacet out;
    out.cardinality = from.Attribute("cardinality");
    const auto value = IdsValueAt(from, "value");
    bool isKnown = !value || value->IsKnown();
    const auto keep = [&](std::initializer_list<const IdsValue*> used, auto make) {
        isKnown = isKnown && std::all_of(used.begin(), used.end(), [](const auto* each) { return each->IsKnown(); });
        if (isKnown) {
            out.facet = make();
        }
    };
    const auto name = IdsValueAt(from, "name");
    if (from.name == "entity" && name) {
        const auto kind = IdsValueAt(from, "predefinedType");
        keep({&*name, kind ? &*kind : &*name}, [&] { return std::make_unique<EntityFacet>(*name, kind); });
    } else if (from.name == "attribute" && name) {
        const std::string word = name->Words();
        constexpr std::array<std::string_view, 4> kKnown{"NAME", "LONGNAME", "GLOBALID", "PREDEFINEDTYPE"};
        if (std::find(kKnown.begin(), kKnown.end(), Upper(word)) != kKnown.end()) {
            keep({&*name}, [&] { return std::make_unique<AttributeFacet>(word, value); });
        } else {
            out.open = "Spark Designer does not keep the attribute " + word + ".";
        }
    } else if (from.name == "property") {
        const auto set = IdsValueAt(from, "propertySet");
        const auto base = IdsValueAt(from, "baseName");
        if (set && base) {
            keep({&*set, &*base}, [&] { return std::make_unique<PropertyFacet>(*set, *base, value, from.Attribute("dataType")); });
        }
    } else if (from.name == "material") {
        keep({}, [&] { return std::make_unique<MaterialFacet>(value); });
    } else if (const auto* entity = from.Child("entity"); from.name == "partOf" && entity) {
        if (const auto whole = IdsValueAt(*entity, "name")) {
            const auto kind = IdsValueAt(*entity, "predefinedType");
            const std::string relation = Upper(from.Attribute("relation"));
            if (IsWholeKept(relation, *whole)) {
                keep({&*whole, kind ? &*kind : &*whole}, [&] { return std::make_unique<WholeFacet>(relation, *whole, kind); });
            } else {
                out.open = "Spark Designer does not keep which " + whole->Words() + " a part belongs to in this way.";
            }
        }
    }
    if (!out.facet && out.open.empty()) {
        out.open = from.name == "classification" ? "Spark Designer does not keep classifications." : "Spark Designer does not know this kind of condition: " + from.name + ".";
    }
    return out;
}

std::vector<ReadFacet> FacetsOf(const XmlElement* from, RequirementResult& result) {
    std::vector<ReadFacet> facets;
    for (const auto& child : from ? from->children : std::vector<XmlElement>{}) {
        auto facet = FacetFrom(child);
        if (!facet.facet) {
            result.open += (result.open.empty() ? "" : " ") + facet.open;
        }
        facets.push_back(std::move(facet));
    }
    return facets;
}

std::string ProblemWith(const ReadFacet& each, const Subject& subject) {
    if (!each.facet) {
        return {};
    }
    if (each.cardinality == "prohibited") {
        return each.facet->Problem(subject).empty() ? "It must not have " + each.facet->Name() : std::string();
    }
    if (each.cardinality == "optional" && !each.facet->IsThere(subject)) {
        return {};
    }
    return each.facet->Problem(subject);
}

bool IsStopped(const std::atomic<bool>* stop) {
    return stop && stop->load();
}

RequirementResult Check(const XmlElement& specification, const std::vector<Subject>& subjects, const std::atomic<bool>* stop) {
    RequirementResult result;
    result.name = specification.Attribute("name");
    result.description = specification.Attribute("description").empty() ? specification.Attribute("instructions") : specification.Attribute("description");
    const auto* applicability = specification.Child("applicability");
    const auto conditions = FacetsOf(applicability, result);
    if (conditions.empty() || !result.open.empty()) {
        result.open = result.open.empty() ? "It does not say which parts it is about." : result.open;
        return result; // Nobody knows which parts are meant.
    }
    const auto wanted = FacetsOf(specification.Child("requirements"), result);
    const bool isForbidden = applicability->Attribute("maxOccurs") == "0";
    for (const auto& subject : subjects) {
        if (IsStopped(stop)) {
            return result;
        }
        if (std::any_of(conditions.begin(), conditions.end(), [&](const auto& each) { return !each.facet->Problem(subject).empty(); })) {
            continue;
        }
        ++result.checked;
        if (isForbidden) {
            result.failures.push_back({subject.Part().globalId, "There must be no such part"});
            continue;
        }
        for (const auto& each : wanted) {
            if (auto problem = ProblemWith(each, subject); !problem.empty()) {
                result.failures.push_back({subject.Part().globalId, std::move(problem)});
            }
        }
    }
    // At least one, when the file does not say another number
    if (result.checked == 0 && !isForbidden && applicability->Attribute("minOccurs") != "0") {
        const auto* entity = applicability->Child("entity");
        const auto name = entity ? IdsValueAt(*entity, "name") : std::nullopt;
        if (name && !bim::IsPartKind(name->Words())) {
            result.open = "Spark Designer checks parts and rooms, but not " + name->Words() + ".";
        } else {
            result.failures.push_back({"", "The building has no such part"});
        }
    }
    return result;
}

} // namespace

Result<std::vector<RequirementResult>> CheckRequirements(const bim::IfcDocument& building, const std::string& idsText, const std::atomic<bool>* stop) {
    using Answer = Result<std::vector<RequirementResult>>;
    const auto read = ParseXml(idsText);
    if (!read || read->name != "ids") {
        return Answer::Failure("This is no IDS file, or it is damaged.");
    }
    const bim::PartAmounts amounts(building);
    std::vector<Subject> subjects;
    subjects.reserve(building.Elements().size());
    for (const auto& part : building.Elements()) {
        subjects.emplace_back(building, part, amounts);
    }
    std::vector<RequirementResult> results;
    for (const auto* specification : read->Every("specification")) {
        results.push_back(Check(*specification, subjects, stop));
        if (IsStopped(stop)) {
            return Answer::Failure("The check was stopped.");
        }
    }
    return results.empty() ? Answer::Failure("The file has no specifications.") : Answer::Success(std::move(results));
}

Result<std::vector<RequirementResult>> CheckRequirementsFile(const bim::IfcDocument& building, const std::filesystem::path& file, const std::atomic<bool>* stop) {
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        return Result<std::vector<RequirementResult>>::Failure("The file could not be opened.");
    }
    return CheckRequirements(building, {std::istreambuf_iterator<char>(in), {}}, stop);
}

} // namespace spark3d::bim_engines
