#include "render_building.hpp"

#include "spark3d/bim/part_pieces.hpp"
#include "spark3d/bim/site_parts.hpp"
#include "spark3d/render/building_looks.hpp"
#include "spark3d/render/trees.hpp"

#include <QCoreApplication>

#include <algorithm>
#include <cmath>
#include <map>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace spark3d::ui::desktop {

using bim::IfcElementType;

namespace {

constexpr double kMm = 1000.0; // In a meter
constexpr float kCrease = 0.82F; // The cosine of 35 degrees. Sides that meet at a smaller angle look round.
constexpr std::size_t kMostAround = 64; // Triangles at a point. More of them would take too long.

render::Vec3f ToMm(const bim::Vec3& p) {
    return {static_cast<float>(p.x * kMm), static_cast<float>(p.y * kMm), static_cast<float>(p.z * kMm)};
}

/// Adds a piece as one face. Pipes and other round things look round.
void AddPiece(render::Mesh& mesh, const bim::ElementMesh& piece, int face) {
    std::vector<render::Vec3f> sides; // Of each triangle, as long as its area
    std::vector<std::vector<std::uint32_t>> around(piece.points.size());
    sides.reserve(piece.triangles.size());
    for (const auto& triangle : piece.triangles) {
        const auto a = ToMm(piece.points[triangle[0]]);
        sides.push_back(Cross(ToMm(piece.points[triangle[1]]) - a, ToMm(piece.points[triangle[2]]) - a));
        for (const auto corner : triangle) {
            around[corner].push_back(static_cast<std::uint32_t>(sides.size() - 1));
        }
    }
    for (std::size_t i = 0; i < sides.size(); ++i) {
        if (Length(sides[i]) <= 0.0F) {
            continue;
        }
        const auto side = Normalized(sides[i]);
        const auto first = static_cast<std::uint32_t>(mesh.positions.size());
        for (const auto corner : piece.triangles[i]) {
            render::Vec3f normal{};
            if (around[corner].size() <= kMostAround) {
                for (const auto other : around[corner]) {
                    if (Dot(sides[other], side) >= kCrease * Length(sides[other])) {
                        normal = normal + sides[other];
                    }
                }
            }
            mesh.positions.push_back(ToMm(piece.points[corner]));
            mesh.normals.push_back(Length(normal) > 0.0F ? Normalized(normal) : side);
        }
        mesh.triangles.push_back({first, first + 1, first + 2});
        mesh.faceOfTriangle.push_back(face);
    }
}

/// Gives each piece its look, and keeps equal looks once.
class Looks {
public:
    explicit Looks(RenderBuilding& out) : out_(out) {}

    int Of(const bim::IfcElement& part, const bim::PartPiece& piece) {
        const auto color = piece.color.value_or(bim::PartColor{0, 0, 0, 0});
        const auto side = part.type == IfcElementType::Roof ? render::BuildingSide::Roof
                          : part.type == IfcElementType::Slab ? render::BuildingSide::Floor
                                                              : render::BuildingSide::Any;
        const std::string key = std::to_string(static_cast<int>(piece.use)) + '|' + std::to_string(static_cast<int>(side)) + '|' + std::to_string(color.red) + ',' +
                                std::to_string(color.green) + ',' + std::to_string(color.blue) + ',' + std::to_string(color.opacity) + '|' + piece.material;
        const auto [known, isNew] = known_.try_emplace(key, static_cast<int>(out_.looks.size()));
        if (isNew) {
            out_.looks.push_back(Make(piece, side));
        }
        return known->second;
    }

private:
    static const render::Material& Named(const char* id) {
        const auto* found = render::FindMaterial(id);
        return found ? *found : render::MaterialLibrary().front();
    }
    static render::Material Painted(const bim::PartColor& color) {
        render::Material paint;
        paint.color = ToLinear(QColor(color.red, color.green, color.blue));
        paint.roughness = 0.6F;
        return paint;
    }
    static render::Material Make(const bim::PartPiece& piece, render::BuildingSide side) {
        const auto* look = render::LookOfBuildingMaterial(piece.material, side);
        const bool isSolid = look && look->transmission <= 0.0F;
        switch (piece.use) {
        case bim::PieceUse::Glass: return Named("glass");
        case bim::PieceUse::Handle: return Named("brushed_stainless");
        case bim::PieceUse::Frame: return isSolid ? *look : piece.color ? Painted(*piece.color) : Named("ceramic_white");
        case bim::PieceUse::Leaf: return isSolid ? *look : piece.color ? Painted(*piece.color) : Named("wood_oak");
        case bim::PieceUse::Material: break;
        }
        if (look) {
            return *look;
        }
        constexpr int kClear = 180; // Of 255
        return !piece.color ? Named("plaster") : piece.color->opacity < kClear ? Named("glass") : Painted(*piece.color);
    }

    RenderBuilding& out_;
    std::unordered_map<std::string, int> known_;
};

/// Copies are parts of the same kind, type and material.
std::string KindOfPart(const bim::IfcElement& part) {
    return "building|" + std::to_string(static_cast<int>(part.type)) + '|' + part.familyTypeId + '|' + part.materialName;
}

void Include(kernel::BoundingBox& all, const bim::Aabb3& box, bool isFirst) {
    const kernel::Vec3 low{box.min.x * kMm, box.min.y * kMm, box.min.z * kMm};
    const kernel::Vec3 high{box.max.x * kMm, box.max.y * kMm, box.max.z * kMm};
    all.min = isFirst ? low : kernel::Vec3{std::min(all.min.x, low.x), std::min(all.min.y, low.y), std::min(all.min.z, low.z)};
    all.max = isFirst ? high : kernel::Vec3{std::max(all.max.x, high.x), std::max(all.max.y, high.y), std::max(all.max.z, high.z)};
}

} // namespace

std::shared_ptr<const RenderBuilding> MakeRenderBuilding(const bim::IfcDocument& building, const RenderBuildingFilter& filter) {
    auto out = std::make_shared<RenderBuilding>();
    auto mesh = std::make_shared<render::Mesh>();
    mesh->bodyId = kBuildingBody;
    std::unordered_map<std::string_view, std::vector<bim::Aabb3>> openings;
    std::map<std::string, std::vector<const bim::IfcElement*>> onLevel;
    for (const auto& part : building.Elements()) {
        if ((part.type == IfcElementType::Door || part.type == IfcElementType::Window) && !part.hostGlobalId.empty()) {
            openings[part.hostGlobalId].push_back(part.bounds);
        }
        const bool isShown = !filter.hiddenLevels.contains(part.levelGlobalId) && !filter.hiddenTrades.contains(part.discipline);
        if (isShown && part.type != IfcElementType::Space && !part.properties.contains(bim::kPropertyLine) && part.phase != bim::BimPhase::Demolished && part.bounds.Volume() > 0.0) {
            onLevel[building.FindLevel(part.levelGlobalId) ? part.levelGlobalId : std::string()].push_back(&part);
        }
    }
    Looks looks(*out);
    bool hasBounds = false;
    const auto addLevel = [&](const std::string& id, const QString& name) {
        const auto found = onLevel.find(id);
        if (found == onLevel.end()) {
            return;
        }
        const auto level = out->parts.size();
        const std::string path = id.empty() ? "-" : id;
        out->parts.push_back({path, name, 0, static_cast<int>(out->faces.size()), 0, {}});
        for (const auto* part : found->second) {
            const auto type = building.FindFamilyType(part->familyTypeId);
            const int first = static_cast<int>(out->faces.size());
            for (const auto& piece : bim::PiecesOf(*part, type ? &*type : nullptr, openings[part->globalId])) {
                const int face = static_cast<int>(out->faces.size());
                AddPiece(*mesh, piece.mesh, face);
                out->faces.push_back(part->globalId + ':' + std::to_string(face - first));
                out->lookOf.push_back(looks.Of(*part, piece));
            }
            const int end = static_cast<int>(out->faces.size());
            if (end > first) {
                if (!bim::IsSitePart(*part)) {
                    Include(out->bounds, part->bounds, !hasBounds);
                    hasBounds = true;
                }
                out->parts.push_back({path + '/' + part->globalId, QString::fromStdString(part->name), 1, first, end, KindOfPart(*part)});
            }
        }
        out->parts[level].endFace = static_cast<int>(out->faces.size());
    };
    for (const auto& level : building.Levels()) {
        addLevel(level.globalId, QString::fromStdString(level.name));
    }
    addLevel({}, QCoreApplication::translate("spark3d::ui::desktop::RenderPage", "Without a level"));
    if (mesh->triangles.empty()) {
        return nullptr;
    }
    out->mesh = std::move(mesh);
    out->ground = bim::GroundHeightOf(building) * kMm;
    if (const auto terrain = bim::TerrainOf(building)) {
        const auto lowest = std::min_element(terrain->points.begin(), terrain->points.end(), [](const auto& a, const auto& b) { return a.z < b.z; });
        out->ground = std::min(out->ground, (lowest->z - 0.02) * kMm); // The endless ground lies below the measured one.
        out->heightAt = bim::GroundOf(building);
    }
    out->places = bim::EyePlacesOf(building);
    out->site = building.Site();
    return out;
}

RenderSettings BuildingRenderSettings() {
    RenderSettings s;
    s.lighting = render::Lighting::SunAndSky;
    s.lightsFollowCamera = false;
    s.lightTurn = -20.0;
    s.sunHeight = 45.0;
    s.backdrop = render::Backdrop::Surroundings;
    s.groundMaterial = "grass";
    s.tone.automatic = true;
    s.trees = 8;
    return s;
}

std::optional<bim::SunAngles> SunOver(const RenderBuilding& building, const RenderSun& sun) {
    if (!building.site) {
        return std::nullopt;
    }
    constexpr int kYear = 2027; // The sun of a day hardly differs from year to year.
    return bim::SunAt(*building.site, {kYear, sun.month, sun.day, sun.hour, sun.zone.value_or(std::round(building.site->longitude / 15.0))});
}

void PlaceSurroundings(const RenderBuilding& building, const RenderSettings& settings, render::Scene& scene) {
    scene.groundHeight = static_cast<float>(building.ground);
    if (settings.edgeRadius < 0.0) {
        scene.edgeRadius = 0.0F; // Too small to be seen
    }
    const auto sun = SunOver(building, settings.sun);
    if (settings.lighting == render::Lighting::SunAndSky && settings.sun.isByPlace && sun) {
        constexpr double kDrawn = 220.0; // Where the sun of the scene stands without a turn, from the X axis to the left
        constexpr double kLowest = 1.0;
        scene.sunHeight = static_cast<float>(std::max(kLowest, sun->height));
        scene.lightTurn = static_cast<float>(90.0 - bim::SunFromY(*building.site, *sun) - kDrawn);
    }
    if (settings.trees > 0 && scene.ground == render::Ground::Surface) {
        const auto to = [](const kernel::Vec3& p) { return render::Vec3f{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)}; };
        render::TreePlaces places{to(building.bounds.min), to(building.bounds.max), {}, settings.trees, {}};
        for (const auto& place : building.places) {
            if (place.from != bim::EyePlace::From::Room) {
                places.cameras.push_back(ToMm(place.eye));
            }
        }
        if (building.heightAt) {
            places.heightAt = [&building](float x, float y) { return static_cast<float>(std::max(building.ground, building.heightAt(x / kMm, y / kMm) * kMm)); };
        }
        for (auto& tree : render::MakeTrees(places, scene.groundHeight)) {
            scene.objects.push_back(std::move(tree));
        }
    }
}

viewport::CameraState CameraAt(const bim::EyePlace& place) {
    constexpr double kInRooms = 65.0;
    constexpr double kOutside = 45.0;
    viewport::CameraState camera;
    camera.position = {place.eye.x * kMm, place.eye.y * kMm, place.eye.z * kMm};
    camera.focalPoint = {place.target.x * kMm, place.target.y * kMm, place.target.z * kMm};
    camera.viewUp = {0.0, 0.0, 1.0};
    camera.viewAngle = place.from == bim::EyePlace::From::Room ? kInRooms : kOutside;
    return camera;
}

} // namespace spark3d::ui::desktop
