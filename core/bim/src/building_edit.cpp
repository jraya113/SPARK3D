#include "spark3d/bim/building_edit.hpp"

#include "spark3d/bim/part_form.hpp"

#include <algorithm>
#include <cmath>
#include <set>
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

/// The lowest number that no part has yet behind `start`
template <typename TextOf>
std::size_t FreeNumber(const IfcDocument& building, const std::string& start, const TextOf& textOf) {
    std::set<std::string_view> taken;
    for (const auto& each : building.Elements()) {
        const std::string_view text = textOf(each);
        if (text.starts_with(start)) {
            taken.insert(text.substr(start.size()));
        }
    }
    std::size_t number = 1;
    while (taken.contains(std::to_string(number))) {
        ++number;
    }
    return number;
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
    const std::string start = IdPrefix(type);
    return start + std::to_string(FreeNumber(building, start, [](const auto& each) -> const std::string& { return each.globalId; }));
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
    const std::string start = std::string(KindName(type)) + " ";
    return start + std::to_string(FreeNumber(building, start, [](const auto& each) -> const std::string& { return each.name; }));
}

Result<bool> MovePart(IfcDocument& building, std::string_view id, const Vec3& by) {
    auto part = building.FindElement(id);
    if (!part) {
        return Result<bool>::Failure("This part is no longer in the building.");
    }
    const auto host = part->hostGlobalId.empty() ? std::nullopt : building.FindElement(part->hostGlobalId);
    auto place = host ? PlaceIn(*host, *part) : std::nullopt;
    if (place) {
        // An opening stays in its wall and goes along it.
        const auto line = FormOf(*host)->line;
        const double length = std::hypot(line[1].x - line[0].x, line[1].y - line[0].y);
        const Vec3 way{(line[1].x - line[0].x) / length, (line[1].y - line[0].y) / length, 0.0};
        const bool isAlongAxis = std::min(std::abs(way.x), std::abs(way.y)) < 1e-6;
        place->offset += by.x * way.x + by.y * way.y;
        place->sill += by.z;
        if ((isAlongAxis && std::abs(by.y * way.x - by.x * way.y) > 1e-6) || !PutInto(*host, *part, *place)) {
            return Result<bool>::Failure("The opening would leave its wall.");
        }
    } else {
        part->bounds = Moved(part->bounds, by);
    }
    for (auto& each : HostedBy(building, id)) {
        each.bounds = Moved(each.bounds, by);
        building.UpdateElement(each);
    }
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
