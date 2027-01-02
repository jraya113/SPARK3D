// The parts of the building with their shapes and openings, and their groups.
#include "ifc_reader.hpp"

#include "ifc_classes.hpp"
#include "ifc_file.hpp"
#include "ifc_shapes.hpp"
#include "mesh_cut.hpp"
#include "spark3d/bim/building_types.hpp"
#include "spark3d/bim/design_options.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/bim/shared_building.hpp"
#include "spark3d/bim/steel_sections.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace spark3d::bim {

namespace {

constexpr int kDeepest = 16; // Parts in parts, or storeys in buildings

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
    if (!drawn.shape || !element.shape) {
        return false; // A damaged file can have sizes that give no shape.
    }
    return drawn.shape->triangles.size() == element.shape->triangles.size() &&
           std::abs(SolidVolume(drawn) - SolidVolume(element)) <= 1e-6 * box;
}

} // namespace

bool IfcReader::IsPartOnly(int id) const {
    const int whole = Find(whole_, id);
    return names_.contains(whole) && !levels_.contains(whole) && step_.TypeOf(whole) != "IFCSPACE" && step_.ValueOf(whole, 6).id == 0;
}

std::string IfcReader::LevelOf(int id) const {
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

void IfcReader::AddShape(int id, ElementMesh& mesh, int depth) {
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

void IfcReader::CutOpenings(int id, ElementMesh& mesh) {
    const auto openings = openingsIn_.find(id);
    if (openings == openingsIn_.end() || mesh.triangles.empty() || step_.Program() == kProgram || step_.Program() == kEarlierProgram) {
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

IfcElementType IfcReader::KindOf(std::string_view entity, int type) const {
    if (entity != "IFCFLOWSEGMENT" && entity != "IFCFLOWFITTING") {
        return TypeFor(entity);
    }
    return TypeFor(ObjectOf(step_.TypeOf(type)));
}

std::string IfcReader::ClassFor(std::string_view entity, const std::vector<StepValue>& values, int type, IfcElementType kind) const {
    if (entity.starts_with("IFCFLOW") && type != 0) {
        const auto object = ObjectOf(step_.TypeOf(type));
        if (!object.empty() && TypeFor(object) == kind) {
            return TypeClassOf(object, step_.ValuesOf(type), kind);
        }
    }
    return ClassOf(entity, values, kind);
}

void IfcReader::ReadElement(int id) {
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

bool IfcReader::PutBar(int placement, IfcElement& element) const {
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

void IfcReader::AddToGroup(int object, int group) {
    if (parts_[group].empty()) {
        groups_.push_back(group);
    }
    parts_[group].push_back(object);
}

bool IfcReader::IsAssembly(int id, std::string_view entity) const {
    return entity == "IFCELEMENTASSEMBLY" && step_.ValueOf(id, 6).id == 0 && parts_.contains(id);
}

void IfcReader::ReadGroups() {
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

void IfcReader::PutShape(int id, const Properties& own, int placement, IfcElement& element) {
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

} // namespace spark3d::bim
