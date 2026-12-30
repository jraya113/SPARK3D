#include "spark3d/bim/building_edit.hpp"

#include <algorithm>
#include <utility>
#include <vector>

namespace spark3d::bim {

namespace {

Aabb3 Moved(Aabb3 box, const Vec3& by) {
    for (Vec3* corner : {&box.min, &box.max}) {
        corner->x += by.x;
        corner->y += by.y;
        corner->z += by.z;
    }
    return box;
}

const char* IdPrefix(IfcElementType type) noexcept {
    switch (type) {
    case IfcElementType::Wall: return "WALL_";
    case IfcElementType::Slab: return "SLAB_";
    case IfcElementType::Column: return "COL_";
    case IfcElementType::Beam: return "BEAM_";
    case IfcElementType::Footing: return "FTG_";
    case IfcElementType::Door: return "DOOR_";
    case IfcElementType::Window: return "WIN_";
    case IfcElementType::Roof: return "ROOF_";
    case IfcElementType::Stair: return "STAIR_";
    case IfcElementType::Duct: return "DUCT_";
    case IfcElementType::Pipe: return "PIPE_";
    case IfcElementType::Space: return "ROOM_";
    case IfcElementType::Generic: break;
    }
    return "PART_";
}

std::vector<IfcElement> HostedBy(const IfcDocument& building, std::string_view id) {
    std::vector<IfcElement> out;
    std::copy_if(building.Elements().begin(), building.Elements().end(), std::back_inserter(out),
                 [&](const auto& each) { return each.hostGlobalId == id && each.globalId != id; });
    return out;
}

} // namespace

IfcDocument EmptyBuilding(const std::string& name, int levels, double storyHeight) {
    IfcDocument building(name);
    for (int i = 0; i < std::max(1, levels); ++i) {
        building.AddLevel({"LVL_" + std::to_string(i + 1), "Level " + std::to_string(i + 1), i * storyHeight});
    }
    return building;
}

std::string NewPartId(const IfcDocument& building, IfcElementType type) {
    for (std::size_t i = 1;; ++i) {
        std::string id = IdPrefix(type) + std::to_string(i);
        if (!building.FindElement(id)) {
            return id;
        }
    }
}

std::string NewLevelId(const IfcDocument& building) {
    for (std::size_t i = 1;; ++i) {
        std::string id = "LVL_" + std::to_string(i);
        if (!building.FindLevel(id)) {
            return id;
        }
    }
}

const char* KindName(IfcElementType type) noexcept {
    switch (type) {
    case IfcElementType::Wall: return "Wall";
    case IfcElementType::Slab: return "Floor";
    case IfcElementType::Column: return "Column";
    case IfcElementType::Beam: return "Beam";
    case IfcElementType::Footing: return "Footing";
    case IfcElementType::Door: return "Door";
    case IfcElementType::Window: return "Window";
    case IfcElementType::Roof: return "Roof";
    case IfcElementType::Stair: return "Stair";
    case IfcElementType::Duct: return "Duct";
    case IfcElementType::Pipe: return "Pipe";
    case IfcElementType::Space: return "Room";
    case IfcElementType::Generic: break;
    }
    return "Part";
}

std::string NewPartName(const IfcDocument& building, IfcElementType type) {
    const auto& parts = building.Elements();
    for (std::size_t i = 1;; ++i) {
        std::string name = std::string(KindName(type)) + " " + std::to_string(i);
        if (std::none_of(parts.begin(), parts.end(), [&](const auto& each) { return each.name == name; })) {
            return name;
        }
    }
}

Result<bool> MovePart(IfcDocument& building, std::string_view id, const Vec3& by) {
    auto part = building.FindElement(id);
    if (!part) {
        return Result<bool>::Failure("This part is no longer in the building.");
    }
    if (!part->hostGlobalId.empty()) {
        // An opening stays in its wall.
        if (const auto host = building.FindElement(part->hostGlobalId)) {
            const auto to = Moved(part->bounds, by);
            constexpr double kGap = 1e-6;
            if (to.min.x < host->bounds.min.x - kGap || to.max.x > host->bounds.max.x + kGap || to.min.y < host->bounds.min.y - kGap ||
                to.max.y > host->bounds.max.y + kGap || to.min.z < host->bounds.min.z - kGap || to.max.z > host->bounds.max.z + kGap) {
                return Result<bool>::Failure("The opening would leave its wall.");
            }
        }
    }
    for (auto& each : HostedBy(building, id)) {
        each.bounds = Moved(each.bounds, by);
        building.UpdateElement(each);
    }
    part->bounds = Moved(part->bounds, by);
    building.UpdateElement(*part);
    return Result<bool>::Success(true);
}

Result<std::string> CopyPart(IfcDocument& building, std::string_view id, const Vec3& by, std::string_view level) {
    const auto part = building.FindElement(id);
    if (!part) {
        return Result<std::string>::Failure("This part is no longer in the building.");
    }
    Vec3 way = by;
    std::string to = part->levelGlobalId;
    if (!level.empty() && level != part->levelGlobalId) {
        const auto from = building.FindLevel(part->levelGlobalId);
        const auto target = building.FindLevel(level);
        if (!target) {
            return Result<std::string>::Failure("This level is no longer in the building.");
        }
        way.z += target->elevationMeters - (from ? from->elevationMeters : 0.0);
        to = target->globalId;
    }
    const auto add = [&](IfcElement copy, const std::string& host) {
        copy.globalId = NewPartId(building, copy.type);
        copy.name = NewPartName(building, copy.type);
        copy.levelGlobalId = to;
        copy.hostGlobalId = host;
        copy.bounds = Moved(copy.bounds, way);
        building.AddElement(copy);
        return copy.globalId;
    };
    const auto hosted = HostedBy(building, id);
    const std::string copy = add(*part, part->hostGlobalId);
    for (const auto& each : hosted) {
        add(each, copy);
    }
    return Result<std::string>::Success(copy);
}

} // namespace spark3d::bim
