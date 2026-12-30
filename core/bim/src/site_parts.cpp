#include "spark3d/bim/site_parts.hpp"

#include "ground_shape.hpp"
#include "polygon.hpp"

#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/picture_places.hpp"
#include "spark3d/bim/plain_text.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace spark3d::bim {

namespace {

constexpr const char* kDepth = "TerrainDepth";
constexpr const char* kPits = "TerrainPits"; // What it was dug out for
constexpr const char* kDugOut = "DugOutVolume";
constexpr const char* kSetback = "Setback";
constexpr const char* kArea = "PropertyArea";
constexpr double kMostMeters = 1.0e6; // From the origin

bool IsUsable(const Vec3& p) {
    return std::abs(p.x) <= kMostMeters && std::abs(p.y) <= kMostMeters && std::abs(p.z) <= kMostMeters;
}

/// "x y z;x y z" with millimeters
std::string TextOf(const std::vector<Vec3>& points) {
    const auto round = [](double value) { return NumberText(std::round(value * 1000.0) / 1000.0); };
    std::string out;
    for (const auto& p : points) {
        out += (out.empty() ? "" : ";") + round(p.x) + ' ' + round(p.y) + ' ' + round(p.z);
    }
    return out;
}

/// The numbers at the start of a line, whatever is between them
std::vector<double> NumbersIn(std::string_view line) {
    std::vector<double> out;
    const char* at = line.data();
    const char* const end = at + line.size();
    while (at < end && out.size() < 4) {
        if (*at == ' ' || *at == '\t' || *at == ',' || *at == ';' || *at == '"' || *at == '\r') {
            ++at;
            continue;
        }
        double value = 0.0;
        const char* next = ReadNumber(*at == '+' ? at + 1 : at, end, value);
        if (!next || !std::isfinite(value)) {
            break;
        }
        out.push_back(value);
        at = next;
    }
    return out;
}

template <class Take>
void ForEachPiece(std::string_view text, char between, Take take) {
    while (!text.empty()) {
        const auto end = text.find(between);
        take(text.substr(0, end));
        text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
    }
}

std::vector<Vec3> PointsOf(const std::string& text) {
    std::vector<Vec3> out;
    ForEachPiece(text, ';', [&](std::string_view each) {
        const auto numbers = NumbersIn(each);
        if (numbers.size() == 3 && IsUsable({numbers[0], numbers[1], numbers[2]}) && out.size() < 4 * kMostTerrainPoints) {
            out.push_back({numbers[0], numbers[1], numbers[2]});
        }
    });
    return out;
}

const IfcElement* Find(const IfcDocument& building, const char* property) {
    const auto& parts = building.Elements();
    const auto found = std::find_if(parts.begin(), parts.end(), [&](const auto& part) { return part.properties.contains(property); });
    return found == parts.end() ? nullptr : &*found;
}

std::string TextAt(const IfcElement& part, const char* name) {
    const auto found = part.properties.find(name);
    return found == part.properties.end() ? std::string() : found->second;
}

/// The old part of this kind, or a new one on the level that is nearest to the ground
IfcElement SitePartFor(const IfcDocument& building, const char* property, const char* name, const char* ifcClass) {
    if (const auto* old = Find(building, property)) {
        return *old;
    }
    IfcElement part;
    part.globalId = NewPartId(building, IfcElementType::Generic);
    part.name = name;
    part.discipline = IfcDiscipline::Site;
    part.ifcClass = ifcClass;
    const double ground = GroundHeightOf(building);
    double nearest = std::numeric_limits<double>::infinity();
    for (const auto& level : building.Levels()) {
        if (const double far = std::abs(level.elevationMeters - ground); far < nearest) {
            nearest = far;
            part.levelGlobalId = level.globalId;
        }
    }
    return part;
}

void Put(IfcDocument& building, IfcElement part) {
    auto& parts = building.EditElements();
    const auto old = std::find_if(parts.begin(), parts.end(), [&](const auto& each) { return each.globalId == part.globalId; });
    if (old == parts.end()) {
        building.AddElement(part);
    } else {
        *old = std::move(part);
    }
}

Vec3 Low(const IfcElement& part) {
    return part.bounds.min;
}

/// What stands in the ground: the floors, and the walls around a cellar
std::vector<GroundPit> PitsOf(const IfcDocument& building, const Aabb3& ground) {
    constexpr std::size_t kMost = 150;
    std::vector<GroundPit> floors;
    std::vector<GroundPit> walls;
    for (const auto& part : building.Elements()) {
        const bool isWall = part.type == IfcElementType::Wall;
        const auto& b = part.bounds;
        if ((!isWall && part.type != IfcElementType::Slab) || part.phase == BimPhase::Demolished || !(b.min.z < ground.max.z) || b.max.z < ground.min.z || b.min.x > ground.max.x ||
            b.max.x < ground.min.x || b.min.y > ground.max.y || b.max.y < ground.min.y) {
            continue;
        }
        GroundPit pit{{}, Low(part).z};
        const auto* edges = !part.form ? nullptr : isWall ? &part.form->footprint : &part.form->outline;
        if (edges && !edges->empty()) {
            for (const auto& p : edges->front()) {
                pit.edge.push_back({p.x, p.y});
            }
        } else {
            pit.edge = {{b.min.x, b.min.y}, {b.max.x, b.min.y}, {b.max.x, b.max.y}, {b.min.x, b.max.y}};
        }
        (isWall ? walls : floors).push_back(std::move(pit));
    }
    if (floors.size() + walls.size() <= kMost) {
        floors.insert(floors.end(), walls.begin(), walls.end());
    }
    floors.resize(std::min(floors.size(), kMost));
    return floors;
}

/// The same for the same pits, on every computer
std::string KeyOf(const std::vector<GroundPit>& pits) {
    std::uint64_t key = 14695981039346656037ULL;
    const auto add = [&key](double value) {
        key = (key ^ static_cast<std::uint64_t>(std::llround(value * 1000.0))) * 1099511628211ULL;
    };
    for (const auto& pit : pits) {
        add(pit.bottom);
        for (const auto& p : pit.edge) {
            add(p.x);
            add(p.y);
        }
    }
    return std::to_string(pits.size()) + '-' + std::to_string(key);
}

void Dig(IfcElement& part, const std::vector<Vec3>& points, double depth, const std::vector<GroundPit>& pits) {
    auto made = MakeGround(points, depth, pits);
    part.properties[kPits] = KeyOf(pits);
    part.properties[kDugOut] = NumberText(std::round(made.dugOut * 100.0) / 100.0);
    SetShape(part, std::move(made.mesh));
}

Aabb3 BoundsOf(const std::vector<Vec3>& points, double depth) {
    Aabb3 b{points.front(), points.front()};
    for (const auto& p : points) {
        b.min = {std::min(b.min.x, p.x), std::min(b.min.y, p.y), std::min(b.min.z, p.z)};
        b.max = {std::max(b.max.x, p.x), std::max(b.max.y, p.y), std::max(b.max.z, p.z)};
    }
    b.min.z -= depth;
    return b;
}

Loop LoopOf(const std::vector<Vec3>& corners) {
    Loop out;
    for (const auto& p : corners) {
        out.push_back({p.x, p.y});
    }
    if (AreaOf(out) < 0.0) {
        std::reverse(out.begin(), out.end());
    }
    return out;
}

ElementMesh LineShape(const IfcDocument& building, const PropertyLine& line) {
    const auto terrain = TerrainOf(building);
    const GroundHeights heights(terrain ? terrain->points : std::vector<Vec3>{}, GroundHeightOf(building));
    const Loop edge = LoopOf(line.corners);
    ElementMesh mesh;
    AddRibbon(mesh, edge, 0.12, 0.0, heights);
    if (line.setback > 0.0) {
        AddRibbon(mesh, Inset(edge, line.setback), 0.06, 0.5, heights);
    }
    return mesh;
}

} // namespace

bool IsSitePart(const IfcElement& part) {
    return part.discipline == IfcDiscipline::Site && (part.properties.contains(kTerrain) || part.properties.contains(kPropertyLine));
}

bool HasSiteParts(const IfcDocument& building) {
    return std::any_of(building.Elements().begin(), building.Elements().end(), IsSitePart);
}

IfcDocument WithoutSite(const IfcDocument& building) {
    IfcDocument out = building;
    std::erase_if(out.EditElements(), IsSitePart);
    return out;
}

Result<std::string> SetTerrain(IfcDocument& building, const Terrain& terrain) {
    using Made = Result<std::string>;
    if (!std::all_of(terrain.points.begin(), terrain.points.end(), IsUsable)) {
        return Made::Failure("The points are too far away from the building. Move them closer to its origin.");
    }
    const auto points = Thinned(terrain.points);
    const double depth = std::clamp(terrain.depth, 0.05, 1000.0);
    if (GroundHeights(points, 0.0).IsEmpty()) {
        return Made::Failure("The ground needs at least three points that are not on one line.");
    }
    auto part = SitePartFor(building, kTerrain, "Terrain", "IFCGEOGRAPHICELEMENT.TERRAIN");
    part.materialName = "Grass";
    part.properties[kTerrain] = TextOf(points);
    part.properties[kDepth] = NumberText(depth);
    Dig(part, points, depth, PitsOf(building, BoundsOf(points, depth)));
    const std::string id = part.globalId;
    Put(building, std::move(part));
    if (const auto line = PropertyLineOf(building)) {
        SetPropertyLine(building, *line); // It lies on the ground.
    }
    return Made::Success(id);
}

Result<std::string> SetPropertyLine(IfcDocument& building, const PropertyLine& line) {
    using Made = Result<std::string>;
    const Loop edge = LoopOf(line.corners);
    if (edge.size() < 3 || AreaOf(edge) < 0.01 || !std::all_of(line.corners.begin(), line.corners.end(), IsUsable) || CrossesItself(edge)) {
        return Made::Failure("The property line needs at least three corners, and its sides must not cross.");
    }
    auto part = SitePartFor(building, kPropertyLine, "Property Line", "IFCGEOGRAPHICELEMENT.USERDEFINED");
    part.materialName = "Boundary";
    auto corners = line.corners;
    for (auto& p : corners) {
        p.z = 0.0;
    }
    part.properties[kPropertyLine] = TextOf(corners);
    part.properties[kSetback] = NumberText(std::max(0.0, line.setback));
    part.properties[kArea] = NumberText(std::round(AreaOf(edge) * 100.0) / 100.0);
    part.color = PartColor{200, 40, 40, 255};
    SetShape(part, LineShape(building, line));
    const std::string id = part.globalId;
    Put(building, std::move(part));
    return Made::Success(id);
}

std::optional<Terrain> TerrainOf(const IfcDocument& building) {
    const auto* part = Find(building, kTerrain);
    if (!part) {
        return std::nullopt;
    }
    Terrain out{PointsOf(TextAt(*part, kTerrain)), std::clamp(NumberOr(TextAt(*part, kDepth), 1.0), 0.05, 1000.0)};
    return out.points.size() < 3 ? std::nullopt : std::optional(std::move(out));
}

std::optional<PropertyLine> PropertyLineOf(const IfcDocument& building) {
    const auto* part = Find(building, kPropertyLine);
    if (!part) {
        return std::nullopt;
    }
    PropertyLine out{PointsOf(TextAt(*part, kPropertyLine)), std::max(0.0, NumberOr(TextAt(*part, kSetback), 0.0))};
    return out.corners.size() < 3 ? std::nullopt : std::optional(std::move(out));
}

std::function<double(double x, double y)> GroundOf(const IfcDocument& building) {
    auto terrain = TerrainOf(building);
    return [heights = GroundHeights(terrain ? std::move(terrain->points) : std::vector<Vec3>{}, GroundHeightOf(building))](double x, double y) { return heights.At({x, y}); };
}

double DugOut(const IfcDocument& building) {
    const auto* part = Find(building, kTerrain);
    return part ? std::max(0.0, NumberOr(TextAt(*part, kDugOut), 0.0)) : 0.0;
}

void UpdateSite(IfcDocument& building) {
    const auto* part = Find(building, kTerrain);
    const auto terrain = part ? TerrainOf(building) : std::nullopt;
    if (!terrain || !IsSitePart(*part) || GroundHeights(terrain->points, 0.0).IsEmpty()) {
        return;
    }
    const auto pits = PitsOf(building, BoundsOf(terrain->points, terrain->depth));
    if (KeyOf(pits) != TextAt(*part, kPits)) {
        auto dug = *part;
        Dig(dug, terrain->points, terrain->depth, pits);
        Put(building, std::move(dug));
    }
}

Result<std::vector<Vec3>> PointsFrom(std::string_view text) {
    using Read = Result<std::vector<Vec3>>;
    constexpr std::size_t kMostLines = 5'000'000;
    std::vector<Vec3> out;
    std::size_t lines = 0;
    ForEachPiece(text, '\n', [&](std::string_view line) {
        const auto numbers = ++lines <= kMostLines ? NumbersIn(line) : std::vector<double>{};
        if (numbers.size() >= 3) {
            const std::size_t first = numbers.size() == 4 ? 1 : 0; // The number of the point comes before its place.
            out.push_back({numbers[first], numbers[first + 1], numbers[first + 2]});
        }
    });
    return out.size() < 3 ? Read::Failure("The file has no three lines with x, y and a height.") : Read::Success(std::move(out));
}

std::vector<Vec3> CornersFrom(std::string_view text) {
    std::vector<Vec3> out;
    ForEachPiece(text, '\n', [&](std::string_view line) {
        if (const auto numbers = NumbersIn(line); numbers.size() >= 2 && out.size() < kMostTerrainPoints) {
            out.push_back({numbers[0], numbers[1], 0.0});
        }
    });
    return out;
}

double AreaOf(const PropertyLine& line) {
    return AreaOf(LoopOf(line.corners));
}

std::vector<SiteFault> SiteFaultsOf(const IfcDocument& building) {
    std::vector<SiteFault> out;
    const auto line = PropertyLineOf(building);
    if (!line) {
        return out;
    }
    constexpr double kTouches = 0.001;
    const Loop edge = LoopOf(line->corners);
    for (const auto& part : building.Elements()) {
        using enum IfcElementType;
        if (part.discipline == IfcDiscipline::Site || part.type == Space || part.phase == BimPhase::Demolished || !(part.bounds.Volume() > 0.0)) {
            continue;
        }
        const bool keepsAway = part.type == Wall || part.type == Column || part.type == CurtainWall;
        SiteFault fault{part.globalId, false, std::numeric_limits<double>::infinity()};
        double outside = 0.0;
        for (const auto& p : ShapeOf(part).points) {
            const double far = DistanceTo(edge, {p.x, p.y});
            outside = Holds(edge, {p.x, p.y}) ? outside : std::max(outside, far);
            fault.distance = std::min(fault.distance, far);
        }
        if (outside > kTouches) {
            out.push_back({part.globalId, true, outside});
        } else if (keepsAway && fault.distance < line->setback - kTouches) {
            out.push_back(fault);
        }
    }
    return out;
}

} // namespace spark3d::bim
