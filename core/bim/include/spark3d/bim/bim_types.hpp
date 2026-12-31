#pragma once

#include "spark3d/bim/exchange_types.hpp"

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

    bool operator==(const Vec3&) const = default;
};

struct Aabb3 {
    Vec3 min{};
    Vec3 max{};

    bool operator==(const Aabb3&) const = default;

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
    // Files keep the numbers, so new kinds come at the end.
    Railing,
    Ramp,
    Ceiling,
    CurtainWall,
    Rebar,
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

/// One layer of a wall, a floor or a roof
struct TypeLayer {
    std::string material;
    double thickness = 0.0; // In meters. 0 for a membrane

    bool operator==(const TypeLayer&) const = default;
};

/// The section of a steel beam or column, such as IPE 200. Its edges are in meters around its middle, x across and y up,
/// the outer edge first and after it the holes. See steel_sections.hpp.
struct SteelSection {
    std::string name;
    std::vector<std::vector<Vec3>> edges;

    [[nodiscard]] bool IsEmpty() const noexcept { return edges.empty(); }
    bool operator==(const SteelSection&) const = default;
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
    /// Of walls from their left side to their right one, seen along their line, and of floors and roofs from the top down.
    /// Their sum is the thickness. Empty for parts of one material. See building_types.hpp.
    std::vector<TypeLayer> layers{};
    std::string ifcClass{}; // The kind of its parts in IFC when another program made it, see IfcElement
    std::map<std::string, std::string> properties{};
    SteelSection section{}; // Beams and columns that are no plain rectangles

    bool operator==(const IfcFamilyType&) const = default;
};

struct IfcLevel {
    std::string globalId;
    std::string name;
    double elevationMeters = 0.0;

    bool operator==(const IfcLevel&) const = default;
};

struct IfcGridLine {
    std::string label;
    Vec3 start{};
    Vec3 end{};

    bool operator==(const IfcGridLine&) const = default;
};

struct ElementMesh {
    std::vector<Vec3> points;
    std::vector<std::array<std::uint32_t, 3>> triangles; // Counterclockwise from outside
    std::vector<ColorRun> colors{};                      // Empty when all triangles have the color of the part
};

/// What a part was drawn from, in meters. Its shape and its bounds are made from it, see part_form.hpp.
struct PartForm {
    /// Walls, beams, ducts, doors and windows: where the middle starts and ends. For walls, doors and windows this is
    /// at the bottom, for beams, ducts and pipes in the middle of their height. Stairs, ramps and railings have a corner
    /// wherever they turn. Reinforcement bars have their middle.
    std::vector<Vec3> line;
    /// Floors, roofs, ceilings, rooms, columns and footings: the outer edge at the bottom, and after it the edges of holes.
    std::vector<std::vector<Vec3>> outline;
    double width = 0.0; // Across the line
    double height = 0.0;
    /// Sloped roofs: the angle in degrees of each side of the outer edge, 90 for a gable. Empty for flat roofs.
    std::vector<double> slopes{};
    int steps = 0;       // Stairs: how many times one steps up
    double frame = 0.0;  // Stairs and ramps: thickness of the slab. Railings and glass walls: width of posts and frames
    double across = 0.0; // Railings: from post to post at most. Glass walls: width of a pane at most
    double up = 0.0;     // Railings: from bar to bar at most, 0 without bars. Glass walls: height of a pane at most
    SteelSection section{}; // Beams and columns: not turned. Goes away when the part gets other sizes by hand.
    bool isRound = false;   // Ducts. Pipes are round without it.
    double turn = 0.0;      // Of the section around the line, in degrees counterclockwise
    /// Made from the rest: what the part covers seen from above, with its joints to other walls. Empty when it does not
    /// stand upright, such as a duct that rises.
    std::vector<std::vector<Vec3>> footprint{};
    Aabb3 box{}; // The bounds that go with the values above

    bool operator==(const PartForm&) const = default;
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
    /// Missing for parts from other programs, which have only their shape
    std::optional<PartForm> form{};

    std::optional<PartColor> color{};   // From another program. Without it, the kind of the part gives the color.
    std::string ifcClass{};             // Its kind in IFC when `type` does not say it all, such as "IFCVALVE.ISOLATING"
    std::vector<std::string> systems{}; // The IDs of the systems that it belongs to

    /// Shapes are the same only when they are the same object.
    bool operator==(const IfcElement&) const = default;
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
    case IfcElementType::Railing: return "IFCRAILING";
    case IfcElementType::Ramp:    return "IFCRAMP";
    case IfcElementType::Ceiling: return "IFCCOVERING";
    case IfcElementType::CurtainWall: return "IFCCURTAINWALL";
    case IfcElementType::Rebar:   return "IFCREINFORCINGBAR";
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
