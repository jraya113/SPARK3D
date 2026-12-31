#include "spark3d/bim/part_pieces.hpp"

#include "part_shape.hpp"
#include "special_shapes.hpp"
#include "spark3d/bim/building_types.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/part_form.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <map>
#include <numeric>
#include <unordered_map>
#include <utility>

namespace spark3d::bim {

namespace {

bool FillsOpening(IfcElementType type) {
    return type == IfcElementType::Door || type == IfcElementType::Window;
}

bool IsOfGlass(const std::string& material) {
    std::string low = material;
    std::transform(low.begin(), low.end(), low.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return low.find("glass") != std::string::npos || low.find("glazing") != std::string::npos;
}

Vec3 NormalOf(const ElementMesh& mesh, const std::array<std::uint32_t, 3>& t) {
    const Vec3& a = mesh.points[t[0]];
    const Vec3& b = mesh.points[t[1]];
    const Vec3& c = mesh.points[t[2]];
    const Vec3 u{b.x - a.x, b.y - a.y, b.z - a.z};
    const Vec3 v{c.x - a.x, c.y - a.y, c.z - a.z};
    return {u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x}; // Twice the area long
}

double LengthOf(const Vec3& v) {
    return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
}

/// Splits the triangles by a number for each one. The pieces have all points of the mesh that they use.
template <typename KeyOf>
std::map<int, ElementMesh> Split(const ElementMesh& mesh, const KeyOf& keyOf) {
    std::map<int, ElementMesh> out;
    std::map<int, std::unordered_map<std::uint32_t, std::uint32_t>> places; // Of the points in the pieces
    for (std::size_t i = 0; i < mesh.triangles.size(); ++i) {
        const int key = keyOf(i);
        auto& piece = out[key];
        auto& place = places[key];
        std::array<std::uint32_t, 3> triangle{};
        for (std::size_t k = 0; k < 3; ++k) {
            const auto point = mesh.triangles[i][k];
            const auto [known, isNew] = place.emplace(point, static_cast<std::uint32_t>(piece.points.size()));
            if (isNew) {
                piece.points.push_back(mesh.points[point]);
            }
            triangle[k] = known->second;
        }
        piece.triangles.push_back(triangle);
    }
    return out;
}

// --- Doors and windows ---

/// Upright boxes along the line of a door or a window
class Opening {
public:
    Opening(const PlanLine& line, const PartForm& form) : line_(line), bottom_(form.line.front().z), depth_(std::min(0.07, form.width)) {}

    /// From `from` to `to` along the line, and `low` to `high` above its bottom. `beside` moves it to the left of the line.
    void Add(ElementMesh& mesh, double from, double to, double low, double high, double thickness, double beside = 0.0) const {
        if (to - from < 1e-4 || high - low < 1e-4) {
            return;
        }
        const double half = thickness * 0.5;
        const std::vector<std::array<double, 2>> outline{{from, beside - half}, {to, beside - half}, {to, beside + half}, {from, beside + half}};
        AddPushed(mesh, outline, {{0, 1, 2}, {0, 2, 3}}, {0.0, 0.0, high - low}, [&](double along, double side) {
            const Point2 p = line_.At(along, side);
            return Vec3{p.x, p.y, bottom_ + low};
        });
    }
    [[nodiscard]] double Depth() const { return depth_; }

private:
    const PlanLine& line_;
    double bottom_ = 0.0;
    double depth_ = 0.0;
};

std::vector<PartPiece> WindowPieces(const IfcElement& part, const PlanLine& line, const PartForm& form) {
    constexpr double kWidest = 1.1; // Of one pane
    const double width = line.length;
    const double height = form.height;
    const double frame = std::min(0.06, 0.15 * std::min(width, height));
    const Opening place(line, form);
    PartPiece frames{PieceUse::Frame, part.materialName, {}, {}};
    PartPiece glass{PieceUse::Glass, part.materialName, {}, {}};
    place.Add(frames.mesh, 0.0, width, 0.0, frame, place.Depth());
    place.Add(frames.mesh, 0.0, width, height - frame, height, place.Depth());
    const int panes = std::clamp(static_cast<int>(std::ceil((width - frame) / kWidest)), 1, 200);
    const double step = (width - frame) / panes;
    for (int i = 0; i <= panes; ++i) {
        place.Add(frames.mesh, i * step, i * step + frame, frame, height - frame, place.Depth());
        if (i < panes) {
            place.Add(glass.mesh, i * step + frame, (i + 1) * step, frame, height - frame, std::min(0.024, 0.5 * place.Depth()));
        }
    }
    return {std::move(frames), std::move(glass)};
}

std::vector<PartPiece> DoorPieces(const IfcElement& part, const PlanLine& line, const PartForm& form) {
    const double width = line.length;
    const double height = form.height;
    const double frame = std::min(0.06, 0.15 * std::min(width, height));
    const double thickness = std::min(0.045, 0.7 * form.width);
    const Opening place(line, form);
    PartPiece frames{PieceUse::Frame, part.materialName, {}, {}};
    PartPiece leaves{PieceUse::Leaf, part.materialName, {}, {}};
    PartPiece glass{PieceUse::Glass, part.materialName, {}, {}};
    PartPiece handles{PieceUse::Handle, {}, {}, {}};
    place.Add(frames.mesh, 0.0, frame, 0.0, height, place.Depth());
    place.Add(frames.mesh, width - frame, width, 0.0, height, place.Depth());
    place.Add(frames.mesh, frame, width - frame, height - frame, height, place.Depth());
    const int count = width > 1.3 ? 2 : 1;
    const double leaf = (width - 2.0 * frame) / count;
    const double top = height - frame;
    for (int i = 0; i < count; ++i) {
        const double from = frame + i * leaf + 0.002;
        const double to = from + leaf - 0.004;
        if (const double edge = 0.1; IsOfGlass(part.materialName) && leaf > 4.0 * edge && top > 4.0 * edge) {
            place.Add(leaves.mesh, from, from + edge, 0.005, top - 0.002, thickness);
            place.Add(leaves.mesh, to - edge, to, 0.005, top - 0.002, thickness);
            place.Add(leaves.mesh, from + edge, to - edge, 0.005, edge, thickness);
            place.Add(leaves.mesh, from + edge, to - edge, top - edge, top - 0.002, thickness);
            place.Add(glass.mesh, from + edge, to - edge, edge, top - edge, 0.5 * thickness);
        } else {
            place.Add(leaves.mesh, from, to, 0.005, top - 0.002, thickness);
        }
        if (leaf > 0.5 && top > 1.5) {
            const double lock = i == 0 ? to - 0.05 : from + 0.05;
            const double end = i == 0 ? lock - 0.12 : lock + 0.12;
            for (const double side : {-1.0, 1.0}) {
                place.Add(handles.mesh, lock - 0.01, lock + 0.01, 1.04, 1.06, 0.05, side * (thickness * 0.5 + 0.025));
                place.Add(handles.mesh, std::min(lock, end), std::max(lock, end), 1.04, 1.06, 0.015, side * (thickness * 0.5 + 0.05));
            }
        }
    }
    std::vector<PartPiece> out{std::move(frames), std::move(leaves)};
    for (auto* more : {&glass, &handles}) {
        if (!more->mesh.triangles.empty()) {
            out.push_back(std::move(*more));
        }
    }
    return out;
}

// --- Shapes from other programs ---

/// Numbers the triangles that hang together by their points
std::vector<int> GroupsOf(const ElementMesh& mesh) {
    // Points at the same place count as one.
    std::map<std::array<long long, 3>, std::uint32_t> places;
    std::vector<std::uint32_t> root(mesh.points.size());
    std::iota(root.begin(), root.end(), 0U);
    const auto find = [&root](std::uint32_t i) {
        while (root[i] != i) {
            root[i] = root[root[i]];
            i = root[i];
        }
        return i;
    };
    for (std::uint32_t i = 0; i < root.size(); ++i) {
        const auto& p = mesh.points[i];
        const std::array key{std::llround(p.x * 1e5), std::llround(p.y * 1e5), std::llround(p.z * 1e5)};
        root[i] = places.emplace(key, i).first->second;
    }
    for (const auto& t : mesh.triangles) {
        const auto first = find(t[0]);
        root[find(t[1])] = first;
        root[find(t[2])] = find(first);
    }
    std::vector<int> out;
    out.reserve(mesh.triangles.size());
    std::transform(mesh.triangles.begin(), mesh.triangles.end(), std::back_inserter(out), [&](const auto& t) { return static_cast<int>(find(t[0])); });
    return out;
}

/// A thin plate, wide in both other directions
bool IsPane(const ElementMesh& mesh) {
    double surface = 0.0;
    double sixfold = 0.0;
    Vec3 widest{};
    for (const auto& t : mesh.triangles) {
        const Vec3 n = NormalOf(mesh, t);
        surface += LengthOf(n) * 0.5;
        const Vec3& a = mesh.points[t[0]];
        sixfold += n.x * a.x + n.y * a.y + n.z * a.z;
        widest = LengthOf(n) > LengthOf(widest) ? n : widest;
    }
    const double side = surface * 0.5;
    const double length = LengthOf(widest);
    if (side <= 0.0 || length <= 0.0 || std::abs(sixfold) / 6.0 / side > 0.045) {
        return false;
    }
    // Its size across the widest side: along the horizon, and upward on it
    const Vec3 n{widest.x / length, widest.y / length, widest.z / length};
    const double flat = std::hypot(n.x, n.y);
    const Vec3 u = flat > 1e-6 ? Vec3{-n.y / flat, n.x / flat, 0.0} : Vec3{1.0, 0.0, 0.0};
    const Vec3 v{n.y * u.z - n.z * u.y, n.z * u.x - n.x * u.z, n.x * u.y - n.y * u.x};
    std::array<double, 4> range{1e9, -1e9, 1e9, -1e9};
    for (const auto& p : mesh.points) {
        const double x = p.x * u.x + p.y * u.y + p.z * u.z;
        const double y = p.x * v.x + p.y * v.y + p.z * v.z;
        range = {std::min(range[0], x), std::max(range[1], x), std::min(range[2], y), std::max(range[3], y)};
    }
    const double wide = range[1] - range[0];
    const double high = range[3] - range[2];
    return std::min(wide, high) > 0.12 && side > 0.7 * wide * high;
}

std::vector<PartPiece> PiecesByColor(const IfcElement& part, const ElementMesh& mesh) {
    constexpr int kClear = 200; // Less opaque ones are glass.
    std::vector<int> runs(mesh.triangles.size(), 0);
    for (std::size_t i = 0; i < mesh.colors.size(); ++i) {
        const std::size_t end = i + 1 < mesh.colors.size() ? mesh.colors[i + 1].first : runs.size();
        for (std::size_t t = mesh.colors[i].first; t < std::min(end, runs.size()); ++t) {
            runs[t] = static_cast<int>(i) + 1;
        }
    }
    std::vector<PartPiece> out;
    for (auto& [run, piece] : Split(mesh, [&](std::size_t i) { return runs[i]; })) {
        const auto color = run == 0 ? part.color : std::optional(mesh.colors[static_cast<std::size_t>(run) - 1].color);
        const bool isClear = color && color->opacity < kClear;
        out.push_back({isClear ? PieceUse::Glass : FillsOpening(part.type) ? PieceUse::Frame : PieceUse::Material, part.materialName, color, std::move(piece)});
    }
    return out;
}

std::vector<PartPiece> PiecesByShape(const IfcElement& part, const ElementMesh& mesh) {
    const bool isDoor = part.type == IfcElementType::Door;
    const auto groups = GroupsOf(mesh);
    PartPiece solid{isDoor ? PieceUse::Leaf : PieceUse::Frame, part.materialName, part.color, {}};
    PartPiece glass{PieceUse::Glass, part.materialName, part.color, {}};
    for (const auto& [group, piece] : Split(mesh, [&](std::size_t i) { return groups[i]; })) {
        auto& to = (isDoor ? IsOfGlass(part.materialName) && IsPane(piece) : IsPane(piece)) ? glass.mesh : solid.mesh;
        const auto first = static_cast<std::uint32_t>(to.points.size());
        to.points.insert(to.points.end(), piece.points.begin(), piece.points.end());
        std::transform(piece.triangles.begin(), piece.triangles.end(), std::back_inserter(to.triangles),
                       [first](const auto& t) { return std::array{t[0] + first, t[1] + first, t[2] + first}; });
    }
    std::vector<PartPiece> out;
    for (auto* each : {&solid, &glass}) {
        if (!each->mesh.triangles.empty()) {
            out.push_back(std::move(*each));
        }
    }
    return out;
}

// --- Layers ---

/// The first and the last layer, without membranes. Nothing when there are none, or when nobody knows which side is which.
std::optional<std::pair<std::string, std::string>> OuterLayers(const IfcElement& part, const IfcFamilyType* type) {
    if (!type || !part.form || !HasLayers(part.type)) {
        return std::nullopt;
    }
    const auto isThick = [](const TypeLayer& layer) { return layer.thickness > 0.0; };
    const auto first = std::find_if(type->layers.begin(), type->layers.end(), isThick);
    const auto last = std::find_if(type->layers.rbegin(), type->layers.rend(), isThick);
    if (first == type->layers.end()) {
        return std::nullopt;
    }
    return std::pair{first->material, last->material};
}

std::vector<PartPiece> PiecesByLayer(const IfcElement& part, const ElementMesh& mesh, const std::pair<std::string, std::string>& layers, bool isCeiling) {
    // Layers run from the left side of a wall, or from the top of a floor.
    Vec3 toFirst{0.0, 0.0, 1.0};
    double least = isCeiling ? -0.2 : 0.2; // Of the way to that side. A roof can be steep, and its upright ends are seen from outside.
    if (part.type == IfcElementType::Wall) {
        const auto line = PlanLineOf(*part.form);
        if (!line) {
            return {{PieceUse::Material, layers.first, {}, mesh}};
        }
        toFirst = {-line->way.y, line->way.x, 0.0};
        least = 0.9; // The slanted ends in a corner are no sides.
    }
    std::vector<PartPiece> out;
    for (auto& [side, piece] : Split(mesh, [&](std::size_t i) {
             const Vec3 n = NormalOf(mesh, mesh.triangles[i]);
             const double toward = n.x * toFirst.x + n.y * toFirst.y + n.z * toFirst.z;
             return toward > least * LengthOf(n) ? 0 : 1;
         })) {
        out.push_back({PieceUse::Material, side == 0 ? layers.first : layers.second, {}, std::move(piece)});
    }
    return out;
}

} // namespace

std::vector<PartPiece> PiecesOf(const IfcElement& part, const IfcFamilyType* type, const std::vector<Aabb3>& openings) {
    if (part.type == IfcElementType::CurtainWall && part.form && PlanLineOf(*part.form)) {
        auto wall = GlassWallOf(*part.form);
        if (!wall.panes.triangles.empty()) {
            return {{PieceUse::Frame, part.materialName, {}, std::move(wall.frames)}, {PieceUse::Glass, part.materialName, {}, std::move(wall.panes)}};
        }
    }
    const bool isBox = IsPlainBox(part);
    if (FillsOpening(part.type) && (part.form || isBox)) {
        const auto form = FormOf(part);
        const auto line = form && IsLevel(*form) && form->height > 0.0 ? PlanLineOf(*form) : std::nullopt;
        if (line) {
            return part.type == IfcElementType::Window ? WindowPieces(part, *line, *form) : DoorPieces(part, *line, *form);
        }
    }
    const auto mesh = isBox && part.type == IfcElementType::Wall && !openings.empty() ? BoxWithOpenings(part.bounds, openings) : ShapeOf(part);
    if (mesh.triangles.empty()) {
        return {};
    }
    if (!mesh.colors.empty()) {
        return PiecesByColor(part, mesh);
    }
    if (FillsOpening(part.type) || part.type == IfcElementType::CurtainWall) {
        return PiecesByShape(part, mesh);
    }
    auto layers = OuterLayers(part, type);
    const bool isSloped = part.type == IfcElementType::Roof && ((part.form && !part.form->slopes.empty()) || IsGableRoof(part));
    const bool isCeiling = isSloped && (!layers || layers->first == layers->second);
    if (isCeiling) {
        const std::string outside = layers ? layers->first : part.materialName;
        layers.emplace(outside, "Gypsum Plaster"); // Nobody sees the tiles from the room below.
    }
    if (layers) {
        return PiecesByLayer(part, mesh, *layers, isCeiling);
    }
    return {{PieceUse::Material, part.materialName, part.color, mesh}};
}

} // namespace spark3d::bim
