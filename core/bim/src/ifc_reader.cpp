// Reads a building from an IFC file.
#include "ifc_reader.hpp"

#include "ifc_classes.hpp"
#include "ifc_file.hpp"
#include "ifc_shapes.hpp"
#include "ifc_values.hpp"
#include "run_joints.hpp"
#include "spark3d/bim/part_details.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/bim/steel_sections.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <numbers>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace spark3d::bim {

namespace {

/// Not an object of the building, although it is in a storey
bool IsNoElement(std::string_view entity) {
    static const std::set<std::string_view> others{"", "IFCGRID", "IFCANNOTATION", "IFCOPENINGELEMENT", "IFCOPENINGSTANDARDCASE",
                                                   "IFCVIRTUALELEMENT", "IFCPROJECT", "IFCSITE", "IFCBUILDING", "IFCBUILDINGSTOREY",
                                                   "IFCDISTRIBUTIONPORT"};
    return others.contains(entity);
}

} // namespace

IfcReader::IfcReader(const StepFile& step)
    : step_(step), units_(step), shapes_(step, units_.Meter(), units_.Radian()), meter_(units_.Meter()) {}

IfcDocument IfcReader::Run() {
    ReadProject();
    ReadRelations();
    for (const int id : step_.Ids()) {
        const auto entity = step_.TypeOf(id);
        if (entity == "IFCBUILDINGSTOREY") {
            ReadLevel(id);
        } else if (entity == "IFCGRID") {
            ReadGrid(id);
        } else if (IsType(id, entity)) {
            ReadType(id, entity);
        } else if (IsAssembly(id, entity) || (entity == "IFCGROUP" && !parts_.contains(id))) {
            groups_.push_back(id);
        } else if (entity == "IFCMATERIAL") {
            const auto values = step_.ValuesOf(id); // Name, Description, Category
            if (values.size() > 2 && !values[2].text.empty()) {
                document_.EditMaterialCategories().emplace(values[0].text, values[2].text);
            }
        } else if (IsKnownEntity(entity) || (objects_.contains(id) && !IsNoElement(entity))) {
            found_.push_back(id);
            names_[id] = NameFor(id, OwnOf(id));
        }
    }
    for (const int id : found_) {
        if (!IsPartOnly(id)) {
            ReadElement(id);
        }
    }
    ReadGroups();
    MakeForms();
    AddNotes();
    return std::move(document_);
}

void IfcReader::MakeForms() {
    const auto& elements = document_.Elements();
    if (std::none_of(elements.begin(), elements.end(), [](const auto& each) { return each.form.has_value(); })) {
        return;
    }
    const auto read = elements;
    UpdateShapes(document_);
    const auto apart = [](const Vec3& a, const Vec3& b, double most) { return std::max({std::abs(a.x - b.x), std::abs(a.y - b.y), std::abs(a.z - b.z)}) > most; };
    bool isChanged = false;
    for (std::size_t i = 0, next = 0; i < read.size(); ++i) {
        if (IsDetail(read[i])) { // Made anew
            continue;
        }
        while (IsDetail(document_.Elements()[next])) {
            ++next;
        }
        auto& each = document_.EditElements()[next++];
        const double most = IsServiceRun(each) ? 0.001 + each.form->width * 0.02 : 0.001; // Round ones have more or fewer corners.
        if (each.form && (apart(each.bounds.min, read[i].bounds.min, most) || apart(each.bounds.max, read[i].bounds.max, most))) {
            each = read[i];
            each.form.reset();
            isChanged = true;
        }
    }
    if (isChanged) {
        UpdateShapes(document_);
    }
}

void IfcReader::ReadProject() {
    for (const int id : step_.Ids()) {
        if (step_.TypeOf(id) != "IFCPROJECT") {
            continue;
        }
        const auto values = step_.ValuesOf(id);
        if (values.size() > 2 && !values[2].text.empty()) {
            document_.SetProjectName(values[2].text);
        }
        ReadSite(ListAt(values, 7));
        break;
    }
}

std::optional<double> IfcReader::AngleOf(const std::vector<StepValue>& parts) {
    double degrees = 0.0;
    double unit = 1.0;
    for (std::size_t i = 0; i < parts.size() && i < 4; ++i) {
        degrees += parts[i].number * unit;
        unit /= i < 2 ? 60.0 : 1e6;
    }
    return parts.size() >= 3 ? std::optional(degrees) : std::nullopt;
}

void IfcReader::ReadSite(const std::vector<StepValue>& contexts) {
    for (const int id : step_.Ids()) {
        if (step_.TypeOf(id) != "IFCSITE") {
            continue;
        }
        const auto values = step_.ValuesOf(id);
        const auto latitude = AngleOf(ListAt(values, 9));
        const auto longitude = AngleOf(ListAt(values, 10));
        if (!latitude || !longitude) {
            return;
        }
        SitePlace place{*latitude, *longitude, 0.0};
        for (const auto& context : contexts) {
            const auto settings = step_.ValuesOf(context.id); // The last value is the way to true north.
            const auto north = step_.ValuesOf(IdAt(settings, 5));
            const auto& way = ListAt(north, 0);
            if (way.size() >= 2 && std::hypot(way[0].number, way[1].number) > 0.0) {
                place.north = std::atan2(way[0].number, way[1].number) * 180.0 / std::numbers::pi;
                break;
            }
        }
        if (IsPossible(place)) {
            document_.SetSite(place);
        }
        return;
    }
}

void IfcReader::ReadRelations() {
    for (const int id : step_.Ids()) {
        const auto entity = step_.TypeOf(id);
        if (!entity.starts_with("IFCREL")) {
            continue;
        }
        const auto values = step_.ValuesOf(id);
        const int one = IdAt(values, 4);
        const int other = IdAt(values, 5);
        if (entity == "IFCRELAGGREGATES" || entity == "IFCRELNESTS") {
            for (const auto& part : ListAt(values, 5)) {
                whole_[part.id] = one;
                parts_[one].push_back(part.id);
                objects_.insert(part.id);
            }
        } else if (entity == "IFCRELVOIDSELEMENT") {
            hostOf_[other] = one; // Opening to wall
            openingsIn_[one].push_back(other);
        } else if (entity == "IFCRELFILLSELEMENT") {
            openingOf_[other] = one;
        } else {
            for (const auto& object : ListAt(values, 4)) {
                if (entity == "IFCRELCONTAINEDINSPATIALSTRUCTURE") {
                    placeOf_[object.id] = other;
                    objects_.insert(object.id);
                } else if (entity == "IFCRELDEFINESBYTYPE") {
                    typeOf_[object.id] = other;
                    usedTypes_.insert(other);
                } else if (entity == "IFCRELASSOCIATESMATERIAL") {
                    materialOf_[object.id] = other;
                } else if (entity == "IFCRELASSIGNSTOGROUP" && values.size() > 6) {
                    AddToGroup(object.id, values[6].id);
                } else if (entity == "IFCRELDEFINESBYPROPERTIES") {
                    AddSets(object.id, values.size() > 5 ? values[5] : StepValue{});
                }
            }
        }
    }
}

void IfcReader::AddSets(int object, const StepValue& sets) {
    if (sets.id != 0) {
        setsOf_[object].push_back(sets.id);
    }
    for (const auto& set : sets.items) {
        setsOf_[object].push_back(set.id);
    }
}

int IfcReader::Find(const std::unordered_map<int, int>& from, int id) {
    const auto found = from.find(id);
    return found == from.end() ? 0 : found->second;
}

Properties IfcReader::OwnOf(int object, Properties* other, std::map<std::string, PropertyHome>* homes) const {
    Properties own;
    if (const auto sets = setsOf_.find(object); sets != setsOf_.end()) {
        units_.ReadSets(sets->second, own, other, homes);
    }
    return own;
}

std::string IfcReader::NameFor(int id, const Properties& own) {
    std::string name = Take(own, "Id");
    if (name.empty()) {
        name = step_.ValueOf(id, 0).text;
    }
    if (name.empty()) {
        name = "Object_" + std::to_string(id);
    }
    std::string unique = name;
    for (int i = 2; !taken_.insert(unique).second; ++i) {
        unique = name + "_" + std::to_string(i);
    }
    return unique;
}

std::string IfcReader::NameOf(int id) const {
    const auto found = names_.find(id);
    return found == names_.end() ? std::string{} : found->second;
}

void IfcReader::AddNotes() {
    if (!shapes_.LeftOut().empty()) {
        std::string kinds;
        for (const auto& [kind, count] : shapes_.LeftOut()) {
            kinds += (kinds.empty() ? "" : ", ") + (kind.empty() ? "unknown" : kind) + " (" + std::to_string(count) + ")";
        }
        document_.AddImportNote("Some shapes were left out, because Spark Designer can't read their kind yet: " + kinds + ".");
    }
    if (shapes_.NotCut() > 0) {
        document_.AddImportNote("Shapes that are shown without the parts cut off them: " + std::to_string(shapes_.NotCut()) + ".");
    }
    if (withoutOpening_ > 0) {
        document_.AddImportNote("Openings that were not cut because their shapes are too complex or too far away: " + std::to_string(withoutOpening_) + ".");
    }
    if (withoutShape_ > 0) {
        document_.AddImportNote("Objects without a shape: " + std::to_string(withoutShape_) + ".");
    }
}

Result<IfcDocument> ReadIfc(const StepFile& step) {
    if (!step.Schema().starts_with("IFC") && !step.Schema().starts_with("ifc")) {
        return Result<IfcDocument>::Failure("This STEP file is not an IFC building file.");
    }
    return Result<IfcDocument>::Success(IfcReader(step).Run());
}

} // namespace spark3d::bim
