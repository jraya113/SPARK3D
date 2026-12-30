#include "spark3d/bim/building_edit.hpp"

#include "run_joints.hpp"
#include "service_moves.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/part_details.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/bim/site_parts.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <numbers>
#include <random>
#include <set>
#include <string_view>
#include <utility>
#include <vector>

namespace spark3d::bim {

namespace {

constexpr const char* kSiteStays = "The terrain and the property line stay where they are. Edit Part changes them.";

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
    case IfcElementType::Railing: return "RAIL_";
    case IfcElementType::Ramp: return "RAMP_";
    case IfcElementType::Ceiling: return "CEIL_";
    case IfcElementType::CurtainWall: return "GLASS_";
    case IfcElementType::Rebar: return "BAR_";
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

/// Six letters and digits. Without them, a new part could get the ID of a deleted one, or of one that somebody else has added
/// to a copy of the building, and versions could not be compared.
std::string RandomEnd() {
    static constexpr std::string_view kSigns = "0123456789abcdefghijklmnopqrstuvwxyz";
    thread_local std::mt19937_64 random{(static_cast<std::uint64_t>(std::random_device{}()) << 32U) ^ std::random_device{}()};
    std::uniform_int_distribution<std::size_t> pick(0, kSigns.size() - 1);
    std::string out;
    for (int i = 0; i < 6; ++i) {
        out += kSigns[pick(random)];
    }
    return out;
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
    const std::string first = start + std::to_string(FreeNumber(building, start, [](const auto& each) -> const std::string& { return each.globalId; })) + "_";
    std::string id;
    do {
        id = first + RandomEnd();
    } while (building.FindElement(id));
    return id;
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
    case IfcElementType::Railing: return "Railing";
    case IfcElementType::Ramp: return "Ramp";
    case IfcElementType::Ceiling: return "Ceiling";
    case IfcElementType::CurtainWall: return "Glass Wall";
    case IfcElementType::Rebar: return "Reinforcement";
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
    if (IsSitePart(*part)) {
        return Result<bool>::Failure(kSiteStays);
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
    if (IsSitePart(*part)) {
        return Result<std::string>::Failure(kSiteStays);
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

namespace {

constexpr const char* kTopLevel = "TopLevel"; // The property that BimConstraints::AdjustLevelElevation looks at

/// Without those that go along with their wall
std::vector<std::string> WithoutHosted(const IfcDocument& building, const std::vector<std::string>& ids) {
    const std::set<std::string_view> all(ids.begin(), ids.end());
    std::set<std::string_view> along;
    for (const auto& part : building.Elements()) {
        if (!part.hostGlobalId.empty() && all.contains(part.hostGlobalId) && all.contains(part.globalId)) {
            along.insert(part.globalId);
        }
    }
    std::vector<std::string> out;
    std::copy_if(ids.begin(), ids.end(), std::back_inserter(out), [&](const auto& id) { return !along.contains(id); });
    return out;
}

} // namespace

Result<bool> MoveParts(IfcDocument& building, const std::vector<std::string>& ids, const Vec3& by) {
    IfcDocument moved = building;
    for (const auto& id : WithoutHosted(building, ids)) {
        if (auto done = MovePart(moved, id, by); !done) {
            return done;
        }
    }
    building = std::move(moved);
    return Result<bool>::Success(true);
}

namespace {

bool HasEnds(const IfcElement& part) {
    return part.type == IfcElementType::Wall || part.type == IfcElementType::Beam || part.type == IfcElementType::Duct || part.type == IfcElementType::Pipe;
}

/// The two ends of a part that has them
std::optional<PartForm> RunOf(const IfcElement& part) {
    auto form = HasEnds(part) && !IsDetail(part) ? FormOf(part) : std::nullopt;
    return form && form->line.size() == 2 ? form : std::nullopt;
}

constexpr double kSamePlace = 0.001;

bool IsSamePlace(const Vec3& a, const Vec3& b) {
    return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z) < kSamePlace;
}

/// Where an end that touches this line goes when the line moves
std::optional<Vec3> Followed(const std::vector<Vec3>& line, const Vec3& by, const Vec3& end, const Vec3& other) {
    if (IsSamePlace(line[0], end) || IsSamePlace(line[1], end)) {
        return Vec3{end.x + by.x, end.y + by.y, end.z + by.z};
    }
    const Vec3 way{line[1].x - line[0].x, line[1].y - line[0].y, 0.0};
    const double length = std::hypot(way.x, way.y);
    const Vec3 across{-way.y / length, way.x / length, 0.0};
    const Vec3 to{end.x - line[0].x, end.y - line[0].y, end.z - line[0].z};
    const double along = (to.x * way.x + to.y * way.y) / length;
    if (std::abs(to.x * across.x + to.y * across.y) > kSamePlace || std::abs(to.z) > kSamePlace || along < 0.0 || along > length) {
        return std::nullopt;
    }
    // It ends at the side, so it only gets longer or shorter.
    const Vec3 own{end.x - other.x, end.y - other.y, 0.0};
    const double slope = own.x * across.x + own.y * across.y;
    if (std::abs(slope) < 1e-3 * std::hypot(own.x, own.y)) {
        return std::nullopt;
    }
    const double at = (by.x * across.x + by.y * across.y) / slope;
    return Vec3{end.x + at * own.x, end.y + at * own.y, end.z + by.z};
}

} // namespace

Result<bool> MoveEnd(IfcDocument& building, std::string_view id, std::size_t end, const Vec3& to) {
    const auto part = building.FindElement(id);
    const auto form = part ? RunOf(*part) : std::nullopt;
    if (!form || end > 1) {
        return Result<bool>::Failure("This part has no ends to move.");
    }
    const Vec3 from = form->line[end];
    IfcDocument moved = building;
    for (const auto& each : building.Elements()) {
        const bool isJoined = each.type == part->type && (each.levelGlobalId == part->levelGlobalId || IsServiceRun(each));
        auto own = isJoined ? RunOf(each) : std::nullopt;
        if (!own) {
            continue;
        }
        bool isChanged = false;
        for (std::size_t i = 0; i < 2; ++i) {
            if (each.globalId == id ? i == end : IsSamePlace(own->line[i], from)) {
                own->line[i] = {to.x, to.y, own->line[i].z};
                isChanged = true;
            }
        }
        if (isChanged) {
            if (auto done = ChangeForm(moved, each.globalId, std::move(*own)); !done) {
                return done;
            }
        }
    }
    building = std::move(moved);
    return Result<bool>::Success(true);
}

Result<bool> MoveJoined(IfcDocument& building, const std::vector<std::string>& ids, const Vec3& by) {
    IfcDocument moved = building;
    if (auto done = MoveParts(moved, ids, by); !done) {
        return done;
    }
    const std::set<std::string_view> all(ids.begin(), ids.end());
    struct Line {
        IfcElementType type{};
        std::string level;
        std::vector<Vec3> ends;
    };
    std::vector<Line> lines;
    for (const auto& id : ids) {
        const auto part = building.FindElement(id);
        if (auto form = part && !IsServiceRun(*part) ? RunOf(*part) : std::nullopt) {
            lines.push_back({part->type, part->levelGlobalId, std::move(form->line)});
        }
    }
    for (const auto& each : building.Elements()) {
        if (lines.empty() || !HasEnds(each) || all.contains(each.globalId)) {
            continue;
        }
        const auto old = RunOf(each);
        if (!old) {
            continue;
        }
        auto own = *old;
        for (std::size_t i = 0; i < 2; ++i) {
            for (const auto& line : lines) {
                const auto to = line.type == each.type && line.level == each.levelGlobalId ? Followed(line.ends, by, old->line[i], old->line[1 - i]) : std::nullopt;
                if (to) {
                    own.line[i] = *to;
                    break;
                }
            }
        }
        if (own.line != old->line) {
            if (auto done = ChangeForm(moved, each.globalId, std::move(own)); !done) {
                return done;
            }
        }
    }
    if (auto done = FollowServices(building, moved, ids, by); !done) {
        return done;
    }
    building = std::move(moved);
    return Result<bool>::Success(true);
}

Result<bool> TurnParts(IfcDocument& building, const std::vector<std::string>& ids, const Vec3& middle, double degrees) {
    for (const auto& id : ids) {
        if (const auto part = building.FindElement(id); part && IsSitePart(*part)) {
            return Result<bool>::Failure(kSiteStays);
        }
    }
    const double angle = std::remainder(degrees, 360.0) * std::numbers::pi / 180.0;
    // Exact for quarter turns, so that walls along the axes stay plain boxes
    const double quarters = std::remainder(degrees, 360.0) / 90.0;
    const bool isExact = std::abs(quarters - std::round(quarters)) < 1e-9;
    const double c = isExact ? std::round(std::cos(angle)) : std::cos(angle);
    const double s = isExact ? std::round(std::sin(angle)) : std::sin(angle);
    const auto turn = [&](Vec3& p) {
        const double x = p.x - middle.x;
        const double y = p.y - middle.y;
        p.x = middle.x + c * x - s * y;
        p.y = middle.y + s * x + c * y;
    };
    IfcDocument turned = building;
    for (const auto& id : WithoutHosted(building, ids)) {
        auto part = turned.FindElement(id);
        if (!part) {
            return Result<bool>::Failure("This part is no longer in the building.");
        }
        if (!part->hostGlobalId.empty()) {
            return Result<bool>::Failure(part->name + " is in a wall. Turn the wall.");
        }
        if (auto form = FormOf(*part)) {
            std::for_each(form->line.begin(), form->line.end(), turn);
            for (auto& edge : form->outline) {
                std::for_each(edge.begin(), edge.end(), turn);
            }
            if (!form->section.IsEmpty() && form->line.empty()) {
                form->turn = std::remainder(form->turn + degrees, 360.0);
            }
            if (auto changed = ChangeForm(turned, id, std::move(*form)); !changed) {
                return changed;
            }
        } else {
            auto shape = ShapeOf(*part);
            std::for_each(shape.points.begin(), shape.points.end(), turn);
            SetShape(*part, std::move(shape));
            turned.UpdateElement(*part);
        }
    }
    building = std::move(turned);
    return Result<bool>::Success(true);
}

Result<std::vector<std::string>> CopyParts(IfcDocument& building, const std::vector<std::string>& ids, const Rows& rows, std::string_view level) {
    using Answer = Result<std::vector<std::string>>;
    IfcDocument with = building;
    std::vector<std::string> made;
    const auto parts = WithoutHosted(building, ids);
    for (int row = 0; row < rows.rows; ++row) {
        for (int i = row == 0 ? 1 : 0; i <= rows.copies; ++i) {
            const Vec3 by{i * rows.step.x + row * rows.rowStep.x, i * rows.step.y + row * rows.rowStep.y, i * rows.step.z + row * rows.rowStep.z};
            for (const auto& id : parts) {
                const auto copy = CopyPart(with, id, by, level);
                if (!copy) {
                    return Answer::Failure(copy.error);
                }
                made.push_back(copy.value);
            }
        }
    }
    building = std::move(with);
    return Answer::Success(std::move(made));
}

void TieTop(IfcElement& part, const std::string& level) {
    if (level.empty()) {
        part.properties.erase(kTopLevel);
    } else {
        part.properties[kTopLevel] = level;
    }
}

std::string TopLevelOf(const IfcElement& part) {
    const auto known = part.properties.find(kTopLevel);
    return known == part.properties.end() ? std::string() : known->second;
}

} // namespace spark3d::bim
