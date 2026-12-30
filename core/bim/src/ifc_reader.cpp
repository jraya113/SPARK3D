#include "ifc_file.hpp"
#include "ifc_classes.hpp"
#include "ifc_shapes.hpp"
#include "ifc_text.hpp"
#include "ifc_values.hpp"
#include "mesh_cut.hpp"
#include "run_joints.hpp"
#include "special_shapes.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/building_types.hpp"
#include "spark3d/bim/design_options.hpp"
#include "spark3d/bim/shared_building.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/part_details.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/bim/steel_sections.hpp"
#include "spark3d/bim/plain_text.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <map>
#include <numbers>
#include <optional>
#include <set>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace spark3d::bim {

namespace {

using Properties = Texts;
constexpr int kDeepest = 16; // Parts in parts, or storeys in buildings

/// Not an object of the building, although it is in a storey
bool IsNoElement(std::string_view entity) {
    static const std::set<std::string_view> others{"", "IFCGRID", "IFCANNOTATION", "IFCOPENINGELEMENT", "IFCOPENINGSTANDARDCASE",
                                                   "IFCVIRTUALELEMENT", "IFCPROJECT", "IFCSITE", "IFCBUILDING", "IFCBUILDINGSTOREY",
                                                   "IFCDISTRIBUTIONPORT"};
    return others.contains(entity);
}

IfcDiscipline DisciplineFor(std::string_view entity, IfcElementType type) {
    switch (type) {
    case IfcElementType::Column:
    case IfcElementType::Beam:
    case IfcElementType::Footing:
    case IfcElementType::Rebar:
        return IfcDiscipline::Structure;
    case IfcElementType::Duct:
    case IfcElementType::Pipe:
        return IfcDiscipline::MEP;
    default:
        break;
    }
    for (const std::string_view start : {"IFCFLOW", "IFCDUCT", "IFCPIPE", "IFCCABLE", "IFCPUMP", "IFCFAN", "IFCVALVE", "IFCAIR", "IFCSANITARY",
                                         "IFCBOILER", "IFCCHILLER", "IFCLIGHTFIXTURE", "IFCOUTLET", "IFCDISTRIBUTION", "IFCENERGY"}) {
        if (entity.starts_with(start)) {
            return IfcDiscipline::MEP;
        }
    }
    return IfcDiscipline::Architecture;
}

double ToNumber(const std::string& text, double instead) {
    double value = 0.0;
    return ReadNumber(text.data(), text.data() + text.size(), value) && std::isfinite(value) ? value : instead;
}

std::string Take(const Properties& from, const std::string& key) {
    const auto found = from.find(key);
    return found == from.end() ? std::string{} : found->second;
}

int IdAt(const std::vector<StepValue>& values, std::size_t index) {
    return index < values.size() ? values[index].id : 0;
}

const std::vector<StepValue>& ListAt(const std::vector<StepValue>& values, std::size_t index) {
    static const std::vector<StepValue> none;
    return index < values.size() ? values[index].items : none;
}

/// True when the element would look the same without a shape of its own
bool LooksTheSame(const IfcElement& element) {
    IfcElement plain = element;
    plain.shape = nullptr;
    const double box = element.bounds.Volume();
    if (std::abs(SolidVolume(element) - box) <= 1e-6 * box) {
        return IsPlainBox(plain);
    }
    IfcElement drawn = plain;
    SetShape(drawn, ShapeOf(plain));
    return drawn.shape->triangles.size() == element.shape->triangles.size() &&
           std::abs(SolidVolume(drawn) - SolidVolume(element)) <= 1e-6 * box;
}

class Reader {
public:
    explicit Reader(const StepFile& step) : step_(step), units_(step), shapes_(step, units_.Meter(), units_.Radian()), meter_(units_.Meter()) {}

    IfcDocument Run() {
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

private:
    /// Makes the shapes from the lines and outlines that SPARK3D wrote. Another program may have moved or changed a part
    /// since then without knowing them, and then the shape in the file counts.
    void MakeForms() {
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

    // --- Project and relations ---

    void ReadProject() {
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

    /// Degrees, minutes, seconds and millionths of a second
    static std::optional<double> AngleOf(const std::vector<StepValue>& parts) {
        double degrees = 0.0;
        double unit = 1.0;
        for (std::size_t i = 0; i < parts.size() && i < 4; ++i) {
            degrees += parts[i].number * unit;
            unit /= i < 2 ? 60.0 : 1e6;
        }
        return parts.size() >= 3 ? std::optional(degrees) : std::nullopt;
    }

    /// Where the building stands, and which way north is there
    void ReadSite(const std::vector<StepValue>& contexts) {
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

    void ReadRelations() {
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

    /// One set of properties, or a list of them
    void AddSets(int object, const StepValue& sets) {
        if (sets.id != 0) {
            setsOf_[object].push_back(sets.id);
        }
        for (const auto& set : sets.items) {
            setsOf_[object].push_back(set.id);
        }
    }

    static int Find(const std::unordered_map<int, int>& from, int id) {
        const auto found = from.find(id);
        return found == from.end() ? 0 : found->second;
    }

    // --- Properties, names and materials ---

    Properties OwnOf(int object, Properties* other = nullptr, std::map<std::string, PropertyHome>* homes = nullptr) const {
        Properties own;
        if (const auto sets = setsOf_.find(object); sets != setsOf_.end()) {
            units_.ReadSets(sets->second, own, other, homes);
        }
        return own;
    }

    /// The ID for the model. No two objects get the same one.
    std::string NameFor(int id, const Properties& own) {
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

    std::string NameOf(int id) const {
        const auto found = names_.find(id);
        return found == names_.end() ? std::string{} : found->second;
    }

    /// The names of the materials below this one, each once
    void AddMaterials(int id, std::vector<std::string>& names, int depth) const {
        const auto entity = step_.TypeOf(id);
        if (depth > 5 || !entity.starts_with("IFCMATERIAL")) {
            return;
        }
        const auto values = step_.ValuesOf(id);
        if (entity == "IFCMATERIAL") {
            const std::string name = values.empty() ? "" : values[0].text;
            if (!name.empty() && std::find(names.begin(), names.end(), name) == names.end()) {
                names.push_back(name);
            }
            return;
        }
        for (const auto& value : values) {
            AddMaterials(value.id, names, depth + 1);
            for (const auto& item : value.items) {
                AddMaterials(item.id, names, depth + 1);
            }
        }
    }

    std::string MaterialOf(int object) const {
        std::vector<std::string> names;
        AddMaterials(Find(materialOf_, object), names, 0);
        std::string out;
        for (const auto& name : names) {
            out += (out.empty() ? "" : " + ") + name;
        }
        return out;
    }

    /// The layers of a set, or of the use of one, with their order as SPARK3D keeps it
    std::vector<TypeLayer> LayersOf(int object) const {
        int set = Find(materialOf_, object);
        bool isUpward = false;
        if (step_.TypeOf(set) == "IFCMATERIALLAYERSETUSAGE") { // Set, Axis, Direction, Offset
            const auto use = step_.ValuesOf(set);
            isUpward = use.size() > 2 && use[1].text == "AXIS3" && use[2].text == "POSITIVE";
            set = IdAt(use, 0);
        }
        if (step_.TypeOf(set) != "IFCMATERIALLAYERSET") {
            return {};
        }
        std::vector<TypeLayer> out;
        const auto values = step_.ValuesOf(set);
        for (const auto& each : ListAt(values, 0)) {
            const auto layer = step_.ValuesOf(each.id); // Material, Thickness
            const auto material = step_.ValuesOf(IdAt(layer, 0));
            const double thickness = layer.size() > 1 && layer[1].IsNumber() ? layer[1].number * meter_ : 0.0;
            if (layer.size() > 1 && std::isfinite(thickness) && thickness >= 0.0) {
                out.push_back({material.empty() || material[0].text.empty() ? "Air" : material[0].text, thickness}); // A layer without a material is a gap.
            }
        }
        if (isUpward) {
            std::reverse(out.begin(), out.end());
        }
        return out;
    }

    // --- Levels, grids and types ---

    void ReadLevel(int id) {
        const auto values = step_.ValuesOf(id);
        IfcLevel level;
        level.globalId = NameFor(id, OwnOf(id));
        level.name = values.size() > 2 ? values[2].text : "";
        if (values.size() > 9 && values[9].IsNumber()) {
            level.elevationMeters = values[9].number * meter_;
        } else {
            level.elevationMeters = shapes_.PlacementOf(IdAt(values, 5)).origin.z * meter_;
        }
        names_[id] = level.globalId;
        levels_.insert(id);
        document_.AddLevel(level);
    }

    void ReadGrid(int id) {
        const auto values = step_.ValuesOf(id);
        const Frame frame = shapes_.PlacementOf(IdAt(values, 5));
        const auto place = [&](const Vec3& p) {
            const Vec3 moved = frame.Point(p);
            return Vec3{moved.x * meter_, moved.y * meter_, moved.z * meter_};
        };
        for (std::size_t direction = 7; direction <= 9; ++direction) {
            for (const auto& axis : ListAt(values, direction)) {
                const auto parts = step_.ValuesOf(axis.id); // Label, Curve
                const auto curve = shapes_.CurveOf(IdAt(parts, 1));
                if (curve.size() >= 2 && !parts[0].text.empty()) {
                    document_.AddGridLine({parts[0].text, place(curve.front()), place(curve.back())});
                }
            }
        }
    }

    /// The object that the type is for, such as IFCWALL for IFCWALLTYPE
    static std::string_view ObjectOf(std::string_view type) {
        for (const std::string_view end : {"TYPE", "STYLE"}) {
            if (type.ends_with(end)) {
                return type.substr(0, type.size() - end.size());
            }
        }
        return {};
    }

    /// Coverings are ceilings, floor finishes and claddings. `at` is where their kind is.
    bool IsCeiling(int id, std::size_t at) const {
        const auto values = step_.ValuesOf(id);
        return values.size() > at && values[at].text == "CEILING";
    }

    bool IsType(int id, std::string_view entity) const {
        return usedTypes_.contains(id) || IsKnownEntity(ObjectOf(entity)) || (entity == "IFCCOVERINGTYPE" && IsCeiling(id, 9));
    }

    void ReadType(int id, std::string_view entity) {
        const auto values = step_.ValuesOf(id);
        std::vector<int> sets;
        for (const auto& set : ListAt(values, 5)) {
            sets.push_back(set.id);
        }
        IfcFamilyType type;
        type.category = entity == "IFCCOVERINGTYPE" && IsCeiling(id, 9) ? IfcElementType::Ceiling : TypeFor(ObjectOf(entity));
        type.ifcClass = TypeClassOf(ObjectOf(entity), entity.ends_with("TYPE") ? values : std::vector<StepValue>{}, type.category);
        Properties own;
        Properties& other = type.properties;
        units_.ReadSets(sets, own, &other, &document_.EditHomes()[kTypeHomes]);
        type.ifcClass = own.contains("Class") ? own["Class"] : type.ifcClass;
        type.typeId = NameFor(id, own);
        const std::string name = values.size() > 2 ? values[2].text : "";
        const auto colon = name.find(':');
        type.familyName = own.contains("Family") ? own["Family"] : name.substr(0, colon);
        type.typeName = own.contains("Type") ? own["Type"] : colon == std::string::npos ? "" : name.substr(colon + 1);
        type.materialName = own.contains("Material") ? own["Material"] : MaterialOf(id);
        const std::string rating = Take(other, "FireRating");
        type.fireRating = own.contains("FireRating") ? own["FireRating"] : rating;
        other.erase("FireRating"); // It has a field of its own.
        type.defaultWidthOrThicknessM = ToNumber(Take(own, "Width"), 0.0);
        type.defaultHeightOrDepthM = ToNumber(Take(own, "Height"), type.defaultHeightOrDepthM);
        if (HasLayers(type.category)) {
            type.layers = LayersOf(id);
        }
        type.unitCostPerM3 = ToNumber(Take(own, "CostPerM3"), 0.0);
        type.thermalRValue = ToNumber(Take(own, "ThermalRValue"), 0.0);
        if (type.defaultWidthOrThicknessM <= 0.0) {
            type.defaultWidthOrThicknessM = type.layers.empty() ? 0.20 : ThicknessOf(type.layers);
        }
        type.section = SectionFrom(own);
        names_[id] = type.typeId;
        document_.AddFamilyType(type);
    }

    // --- Elements ---

    /// True for a part of an object that has no shape itself, such as a flight of a stair. The object takes its shape.
    bool IsPartOnly(int id) const {
        const int whole = Find(whole_, id);
        return names_.contains(whole) && !levels_.contains(whole) && step_.TypeOf(whole) != "IFCSPACE" && step_.ValueOf(whole, 6).id == 0;
    }

    std::string LevelOf(int id) const {
        for (int i = 0; i < kDeepest && id != 0; ++i) {
            if (levels_.contains(id)) {
                return NameOf(id);
            }
            int next = Find(placeOf_, id);
            next = next != 0 ? next : Find(whole_, id);
            id = next != 0 ? next : Find(hostOf_, Find(openingOf_, id));
        }
        return {};
    }

    /// Adds the shape of the object and of its parts, in meters
    void AddShape(int id, ElementMesh& mesh, int depth) {
        const auto values = step_.ValuesOf(id);
        if (const int shape = IdAt(values, 6); shape != 0) {
            const Frame frame = shapes_.PlacementOf(IdAt(values, 5));
            ElementMesh read = shapes_.MeshOf(shape);
            for (auto& p : read.points) {
                const Vec3 moved = frame.Point(p);
                p = {moved.x * meter_, moved.y * meter_, moved.z * meter_};
            }
            CutOpenings(id, read);
            const auto first = static_cast<std::uint32_t>(mesh.points.size());
            mesh.points.insert(mesh.points.end(), read.points.begin(), read.points.end());
            const auto before = static_cast<std::uint32_t>(mesh.triangles.size());
            for (const auto& t : read.triangles) {
                mesh.triangles.push_back({first + t[0], first + t[1], first + t[2]});
            }
            std::vector<std::string> materials;
            AddMaterials(Find(materialOf_, id), materials, 0);
            FillColors(read, materials.empty() ? std::nullopt : shapes_.Styles().OfMaterial(materials.front()));
            for (const auto& run : read.colors) {
                mesh.colors.push_back({before + run.first, run.color});
            }
            return;
        }
        if (const auto parts = parts_.find(id); parts != parts_.end() && depth < kDeepest) {
            for (const int part : parts->second) {
                if (names_.contains(part)) {
                    AddShape(part, mesh, depth + 1);
                }
            }
            CutOpenings(id, mesh);
        }
    }

    /// Other programs give a wall without its openings, and each opening as a shape of its own. SPARK3D gives the
    /// walls as they are, so that every part comes back unchanged.
    void CutOpenings(int id, ElementMesh& mesh) {
        const auto openings = openingsIn_.find(id);
        if (openings == openingsIn_.end() || mesh.triangles.empty() || step_.Program() == "SPARK3D") {
            return;
        }
        for (const int opening : openings->second) {
            ElementMesh hole;
            if (opening != id && !openingsIn_.contains(opening)) {
                AddShape(opening, hole, 0);
            }
            const double work = static_cast<double>(mesh.triangles.size()) * static_cast<double>(hole.triangles.size());
            if (work > cutsLeft_ || !CutHole(mesh, hole)) {
                ++withoutOpening_;
            } else {
                cutsLeft_ -= work;
            }
        }
    }

    /// IFC2x3 has only IfcFlowSegment and IfcFlowFitting for all networks. Their type says whether it is a duct or a pipe.
    IfcElementType KindOf(std::string_view entity, int type) const {
        if (entity != "IFCFLOWSEGMENT" && entity != "IFCFLOWFITTING") {
            return TypeFor(entity);
        }
        return TypeFor(ObjectOf(step_.TypeOf(type)));
    }

    /// The type for parts that have layers and no type. Parts with the same layers share it.
    std::string TypeWith(const IfcElement& element, std::vector<TypeLayer> layers) {
        std::string key = std::to_string(static_cast<int>(element.type));
        for (const auto& layer : layers) {
            key += "|" + layer.material + "|" + StepReal(layer.thickness);
        }
        auto& id = madeTypes_[key];
        if (id.empty()) {
            IfcFamilyType type;
            const std::string kind = KindName(element.type);
            for (int i = static_cast<int>(madeTypes_.size()); id.empty() || !taken_.insert(id).second; ++i) {
                id = kind + "_Layers_" + std::to_string(i);
            }
            type.typeId = id;
            type.familyName = kind;
            type.typeName = std::to_string(std::lround(ThicknessOf(layers) * 1000.0)) + " mm, " + bim::MaterialOf(layers);
            type.category = element.type;
            SetLayers(type, std::move(layers));
            document_.AddFamilyType(type);
        }
        return id;
    }

    /// The kind of object for the element. Flow segments and others of IFC2x3 are what their type is.
    std::string ClassFor(std::string_view entity, const std::vector<StepValue>& values, int type, IfcElementType kind) const {
        if (entity.starts_with("IFCFLOW") && type != 0) {
            const auto object = ObjectOf(step_.TypeOf(type));
            if (!object.empty() && TypeFor(object) == kind) {
                return TypeClassOf(object, step_.ValuesOf(type), kind);
            }
        }
        return ClassOf(entity, values, kind);
    }

    /// Many programs name the layers only at the walls and not at their type.
    void GiveLayers(IfcElement& element, std::vector<TypeLayer> layers) {
        if (element.familyTypeId.empty() && !layers.empty()) {
            element.familyTypeId = TypeWith(element, std::move(layers));
            return;
        }
        if (layers.empty() || !layeredTypes_.insert(element.familyTypeId).second) {
            return;
        }
        if (auto type = document_.FindFamilyType(element.familyTypeId); type && type->layers.empty() && type->category == element.type) {
            SetLayers(*type, std::move(layers));
            document_.UpdateFamilyType(*type, false);
        }
    }

    void ReadElement(int id) {
        const auto entity = step_.TypeOf(id);
        const auto values = step_.ValuesOf(id);
        IfcElement element;
        element.globalId = names_[id];
        const int type = Find(typeOf_, id);
        element.type = entity == "IFCCOVERING" && (IsCeiling(id, 8) || (type != 0 && IsCeiling(type, 9))) ? IfcElementType::Ceiling : KindOf(entity, type);
        element.ifcClass = ClassFor(entity, values, type, element.type);
        const Properties own = OwnOf(id, &element.properties, &document_.EditHomes()[ClassOf(element)]);
        if (own.contains("Class")) {
            element.ifcClass = Take(own, "Class");
        }
        element.name = values.size() > 2 ? values[2].text : "";
        if (element.type == IfcElementType::Space && values.size() > 7 && !values[7].text.empty()) {
            element.name = values[7].text;
        }
        const std::string discipline = Take(own, "Discipline");
        element.discipline = DisciplineFor(entity, element.type);
        for (const auto known : {IfcDiscipline::Architecture, IfcDiscipline::Structure, IfcDiscipline::MEP, IfcDiscipline::Site}) {
            if (discipline == ToDisciplineLabel(known)) {
                element.discipline = known;
            }
        }
        element.phase = ParsePhaseLabel(Take(own, "Phase"));
        element.levelGlobalId = LevelOf(id);
        if (element.levelGlobalId.empty()) {
            element.levelGlobalId = Take(own, "Level");
        }
        element.hostGlobalId = NameOf(Find(hostOf_, Find(openingOf_, id)));
        if (element.hostGlobalId.empty()) {
            element.hostGlobalId = Take(own, "Host");
        }
        element.familyTypeId = type != 0 ? NameOf(type) : Take(own, "FamilyType");
        element.materialName = MaterialOf(id);
        if (element.materialName.empty()) {
            element.materialName = own.contains("Material") ? Take(own, "Material") : MaterialOf(type);
        }
        if (HasLayers(element.type)) {
            GiveLayers(element, LayersOf(id));
        }
        PutShape(id, own, IdAt(values, 5), element);
        if (!element.form) {
            element.form = FormFrom(own);
        }
        if (element.form && !ProblemOfForm(element.type, *element.form).empty()) {
            element.form.reset(); // The shape in the file stays.
        }
        if (element.form) {
            element.form->box = element.bounds;
        }
        document_.AddElement(element);
        read_.push_back(id);
    }

    /// A bar that is given by its line
    bool PutBar(int placement, IfcElement& element) const {
        if (shapes_.Rods().size() != 1) {
            return false;
        }
        const auto& rod = shapes_.Rods().front();
        const Frame frame = shapes_.PlacementOf(placement);
        PartForm form;
        for (const auto& p : rod.line) {
            const Vec3 moved = frame.Point(p);
            form.line.push_back({moved.x * meter_, moved.y * meter_, moved.z * meter_});
        }
        form.width = form.height = 2.0 * rod.radius * meter_;
        if (!ProblemOfForm(element.type, form).empty()) {
            return false;
        }
        SetForm(element, std::move(form));
        return element.shape != nullptr;
    }

    // --- Systems and other groups ---

    void AddToGroup(int object, int group) {
        if (parts_[group].empty()) {
            groups_.push_back(group);
        }
        parts_[group].push_back(object);
    }

    /// Parts that are put together, such as a cage of bars. Each of them stays a part, and the assembly becomes a group.
    bool IsAssembly(int id, std::string_view entity) const {
        return entity == "IFCELEMENTASSEMBLY" && step_.ValueOf(id, 6).id == 0 && parts_.contains(id);
    }

    void ReadGroups() {
        std::unordered_map<int, std::size_t> places; // Of the elements
        for (std::size_t i = 0; i < read_.size(); ++i) {
            places.emplace(read_[i], i);
        }
        for (const int id : groups_) {
            std::vector<std::size_t> members;
            for (int each : parts_[id]) {
                for (int i = 0; i < kDeepest && each != 0 && !places.contains(each); ++i) {
                    each = Find(whole_, each); // A part that gave its shape to a larger one
                }
                if (const auto place = places.find(each); place != places.end()) {
                    members.push_back(place->second);
                }
            }
            const auto values = step_.ValuesOf(id);
            const std::string purpose = values.size() > 4 ? values[4].text : "";
            if (members.empty() && !IsOptionPurpose(purpose) && !IsTeamPurpose(purpose)) {
                continue;
            }
            BuildingSystem system{NameFor(id, OwnOf(id)), values.size() > 2 ? values[2].text : "", GroupClassOf(step_.TypeOf(id), values), purpose};
            for (const auto place : members) {
                auto& systems = document_.EditElements()[place].systems;
                if (std::find(systems.begin(), systems.end(), system.id) == systems.end()) {
                    systems.push_back(system.id);
                }
            }
            document_.EditSystems().push_back(std::move(system));
        }
    }

    void PutShape(int id, const Properties& own, int placement, IfcElement& element) {
        ElementMesh mesh;
        AddShape(id, mesh, 0);
        element.color = SettleColors(mesh);
        if (element.type == IfcElementType::Rebar && PutBar(placement, element)) {
            return;
        }
        if (!mesh.triangles.empty()) {
            const bool isOneColor = mesh.colors.empty();
            SetShape(element, std::move(mesh));
            if (isOneColor && LooksTheSame(element)) {
                element.shape = nullptr;
            }
            return;
        }
        std::istringstream bounds(Take(own, "Bounds"));
        Aabb3 box;
        if (bounds >> box.min.x >> box.min.y >> box.min.z >> box.max.x >> box.max.y >> box.max.z) {
            element.bounds = box;
            return;
        }
        ++withoutShape_;
        const Vec3 at = shapes_.PlacementOf(placement).origin;
        element.bounds.min = {at.x * meter_, at.y * meter_, at.z * meter_};
        element.bounds.max = element.bounds.min;
    }

    void AddNotes() {
        if (!shapes_.LeftOut().empty()) {
            std::string kinds;
            for (const auto& [kind, count] : shapes_.LeftOut()) {
                kinds += (kinds.empty() ? "" : ", ") + (kind.empty() ? "unknown" : kind) + " (" + std::to_string(count) + ")";
            }
            document_.AddImportNote("Some shapes were left out, because SPARK3D can't read their kind yet: " + kinds + ".");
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

    const StepFile& step_;
    IfcValues units_;
    IfcShapes shapes_;
    IfcDocument document_;
    double meter_ = 1.0;
    int withoutShape_ = 0;
    int withoutOpening_ = 0;
    double cutsLeft_ = 5.0e7; // Pairs of triangles, so that a damaged file can't take forever
    std::vector<int> found_;
    std::vector<int> read_;   // In the order of the elements
    std::vector<int> groups_; // Their members are in parts_.
    std::map<std::string, std::string> madeTypes_; // By their layers
    std::unordered_set<int> objects_;
    std::unordered_set<int> usedTypes_;
    std::unordered_set<int> levels_;
    std::set<std::string> taken_;
    std::unordered_map<int, std::string> names_;
    std::unordered_map<int, int> whole_;
    std::unordered_map<int, int> placeOf_;
    std::unordered_map<int, int> hostOf_;
    std::unordered_map<int, int> openingOf_;
    std::unordered_map<int, std::vector<int>> openingsIn_; // Of a wall, floor or roof
    std::unordered_map<int, int> typeOf_;
    std::unordered_map<int, int> materialOf_;
    std::unordered_set<std::string> layeredTypes_; // That were given the layers of a part
    std::unordered_map<int, std::vector<int>> parts_;
    std::unordered_map<int, std::vector<int>> setsOf_;
};

} // namespace

Result<IfcDocument> ReadIfc(const StepFile& step) {
    if (!step.Schema().starts_with("IFC") && !step.Schema().starts_with("ifc")) {
        return Result<IfcDocument>::Failure("This STEP file is not an IFC building file.");
    }
    return Result<IfcDocument>::Success(Reader(step).Run());
}

} // namespace spark3d::bim
