#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace spark3d::bim {

struct Vec3 {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

struct Aabb3 {
    Vec3 min{};
    Vec3 max{};

    [[nodiscard]] double SizeX() const noexcept { return max.x - min.x; }
    [[nodiscard]] double SizeY() const noexcept { return max.y - min.y; }
    [[nodiscard]] double SizeZ() const noexcept { return max.z - min.z; }
    [[nodiscard]] double Volume() const noexcept {
        return (SizeX() > 0.0 && SizeY() > 0.0 && SizeZ() > 0.0)
                   ? (SizeX() * SizeY() * SizeZ())
                   : 0.0;
    }
    [[nodiscard]] Vec3 Center() const noexcept {
        return {(min.x + max.x) * 0.5, (min.y + max.y) * 0.5, (min.z + max.z) * 0.5};
    }
    [[nodiscard]] bool Intersects(const Aabb3& other, double clearance = 0.0) const noexcept {
        return (min.x < other.max.x + clearance && max.x + clearance > other.min.x) &&
               (min.y < other.max.y + clearance && max.y + clearance > other.min.y) &&
               (min.z < other.max.z + clearance && max.z + clearance > other.min.z);
    }
};

enum class IfcDiscipline {
    Architecture,
    Structure,
    MEP,
    Site,
};

enum class IfcElementType {
    Wall,
    Slab,
    Column,
    Beam,
    Footing,
    Door,
    Window,
    Roof,
    Stair,
    Duct,
    Pipe,
    Space,
    Generic,
};

enum class BimPhase {
    Existing,
    NewConstruction,
    Demolished,
};

enum class PhaseFilter {
    ShowAll,
    ShowPreviousAndNew,
    ShowExistingOnly,
    ShowDemoOnly,
};

enum class UnitSystem {
    Metric,
    Imperial,
};

struct IfcFamilyType {
    std::string typeId;
    std::string familyName;
    std::string typeName;
    IfcElementType category = IfcElementType::Generic;
    std::string materialName;
    double defaultWidthOrThicknessM = 0.20;
    double defaultHeightOrDepthM = 3.00;
    double unitCostPerM3 = 0.0;
    std::string fireRating;
    double thermalRValue = 0.0;
};

struct IfcLevel {
    std::string globalId;
    std::string name;
    double elevationMeters = 0.0;
};

struct IfcGridLine {
    std::string label;
    Vec3 start{};
    Vec3 end{};
};

struct ElementMesh {
    std::vector<Vec3> points;
    std::vector<std::array<std::uint32_t, 3>> triangles; // Counterclockwise from outside
};

struct IfcElement {
    std::string globalId;
    std::string name;
    IfcElementType type = IfcElementType::Generic;
    IfcDiscipline discipline = IfcDiscipline::Architecture;
    std::string levelGlobalId;
    std::string hostGlobalId; // e.g., Wall GlobalId hosting a Door or Window
    std::string materialName;
    std::string familyTypeId;
    BimPhase phase = BimPhase::NewConstruction;
    Aabb3 bounds{};
    std::map<std::string, std::string> properties;
    /// Its points go from 0 to 1 within the bounds, so the shape follows when these move or change.
    /// Empty for a plain box. See element_shape.hpp.
    std::shared_ptr<const ElementMesh> shape{};
};

struct SectionBox3D {
    bool enabled = false;
    Aabb3 bounds{};
};

struct ClashIssue {
    std::string id;
    std::string elementAGlobalId;
    std::string elementBGlobalId;
    std::string elementAName;
    std::string elementBName;
    IfcDiscipline disciplineA = IfcDiscipline::Structure;
    IfcDiscipline disciplineB = IfcDiscipline::MEP;
    double penetrationDepthMeters = 0.0;
    Vec3 midpoint{};
    std::string description;
};

struct BcfTopic {
    std::string guid;
    std::string title;
    std::string description;
    std::string status = "Open";
    std::vector<std::string> componentGlobalIds;
    Vec3 cameraTarget{};
};

struct ScheduleRow {
    IfcElementType type = IfcElementType::Generic;
    std::string levelName;
    std::string materialName;
    int count = 0;
    double totalVolumeM3 = 0.0;
    double totalFootprintM2 = 0.0;
    double estimatedCost = 0.0;
};

template <typename T>
struct Result {
    bool ok = false;
    T value{};
    std::string error;

    [[nodiscard]] explicit operator bool() const noexcept { return ok; }

    static Result<T> Success(T v) {
        Result<T> r;
        r.ok = true;
        r.value = std::move(v);
        return r;
    }

    static Result<T> Failure(std::string msg) {
        Result<T> r;
        r.ok = false;
        r.error = std::move(msg);
        return r;
    }
};

[[nodiscard]] inline const char* ToIfcEntityName(IfcElementType type) noexcept {
    switch (type) {
    case IfcElementType::Wall:    return "IFCWALL";
    case IfcElementType::Slab:    return "IFCSLAB";
    case IfcElementType::Column:  return "IFCCOLUMN";
    case IfcElementType::Beam:    return "IFCBEAM";
    case IfcElementType::Footing: return "IFCFOOTING";
    case IfcElementType::Door:    return "IFCDOOR";
    case IfcElementType::Window:  return "IFCWINDOW";
    case IfcElementType::Roof:    return "IFCROOF";
    case IfcElementType::Stair:   return "IFCSTAIR";
    case IfcElementType::Duct:    return "IFCDUCTSEGMENT";
    case IfcElementType::Pipe:    return "IFCPIPESEGMENT";
    case IfcElementType::Space:   return "IFCSPACE";
    case IfcElementType::Generic:
    default:                      return "IFCBUILDINGELEMENTPROXY";
    }
}

[[nodiscard]] inline const char* ToDisciplineLabel(IfcDiscipline d) noexcept {
    switch (d) {
    case IfcDiscipline::Architecture: return "Architecture";
    case IfcDiscipline::Structure:    return "Structure";
    case IfcDiscipline::MEP:          return "MEP";
    case IfcDiscipline::Site:         return "Site";
    default:                          return "Unknown";
    }
}

[[nodiscard]] inline const char* ToPhaseLabel(BimPhase p) noexcept {
    switch (p) {
    case BimPhase::Existing:        return "Existing";
    case BimPhase::NewConstruction: return "New Construction";
    case BimPhase::Demolished:      return "Demolished";
    default:                        return "New Construction";
    }
}

[[nodiscard]] inline BimPhase ParsePhaseLabel(std::string_view s) noexcept {
    if (s == "Existing") return BimPhase::Existing;
    if (s == "Demolished") return BimPhase::Demolished;
    return BimPhase::NewConstruction;
}

[[nodiscard]] inline bool PassesPhaseFilter(BimPhase phase, PhaseFilter filter) noexcept {
    switch (filter) {
    case PhaseFilter::ShowAll:            return true;
    case PhaseFilter::ShowPreviousAndNew: return phase == BimPhase::Existing || phase == BimPhase::NewConstruction;
    case PhaseFilter::ShowExistingOnly:   return phase == BimPhase::Existing;
    case PhaseFilter::ShowDemoOnly:       return phase == BimPhase::Demolished;
    default:                              return true;
    }
}

} // namespace spark3d::bim
