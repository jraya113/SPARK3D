#include "spark3d/bim/part_amounts.hpp"

#include "ifc_quantities.hpp"
#include "outline.hpp"
#include "run_joints.hpp"
#include "special_shapes.hpp"
#include "spark3d/bim/building_types.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/plain_text.hpp"
#include "spark3d/materials/material_library.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <numbers>
#include <optional>
#include <utility>

namespace spark3d::bim {

namespace {

std::string Lower(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

bool Has(const std::string& text, std::string_view word) {
    return text.find(word) != std::string::npos;
}

/// A size that the part names itself in millimeters, else `instead`
double Named(const IfcElement& element, const char* key, double instead) {
    const auto found = element.properties.find(key);
    const double value = found == element.properties.end() ? 0.0 : NumberOr(found->second, 0.0);
    return value > 0.0 ? value / 1000.0 : instead;
}

/// The sheet or the wall of a bend or a branch
std::optional<double> FittingVolume(const IfcElement& element) {
    const auto found = element.properties.find(kSolidVolume);
    return found == element.properties.end() ? std::nullopt : std::optional(NumberOr(found->second, 0.0));
}

double SurfaceOf(const ElementMesh& mesh) {
    double sum = 0.0;
    for (const auto& t : mesh.triangles) {
        const Vec3& a = mesh.points[t[0]];
        const Vec3& b = mesh.points[t[1]];
        const Vec3& c = mesh.points[t[2]];
        const Vec3 u{b.x - a.x, b.y - a.y, b.z - a.z};
        const Vec3 v{c.x - a.x, c.y - a.y, c.z - a.z};
        sum += std::hypot(u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x) * 0.5;
    }
    return sum;
}

std::array<double, 3> SortedSides(const Aabb3& box) {
    std::array<double, 3> sides{box.SizeX(), box.SizeY(), box.SizeZ()};
    std::sort(sides.begin(), sides.end());
    return sides;
}

/// How long a round duct or pipe is between its fittings
double RoundLength(const IfcElement& element) {
    return SolidVolume(element) / (std::numbers::pi * 0.25 * element.form->width * element.form->width);
}

double DuctVolume(const IfcElement& element) {
    if (const auto fitting = FittingVolume(element)) {
        return *fitting;
    }
    if (IsServiceRun(element) && IsRound(element.type, *element.form)) {
        const double diameter = element.form->width;
        return std::numbers::pi * diameter * RoundLength(element) * Named(element, "WallThicknessMm", DuctSheetThickness(diameter));
    }
    const auto sides = SortedSides(element.bounds);
    const double sheet = Named(element, "WallThicknessMm", DuctSheetThickness(sides[1]));
    if (IsPlainBox(element)) {
        return 2.0 * (sides[0] + sides[1]) * sides[2] * sheet;
    }
    // The ends of a solid shape are counted too. That is little, and a shape that is hollow already is not made larger.
    return std::min(SurfaceOf(ShapeOf(element)) * sheet, SolidVolume(element));
}

double PipeVolume(const IfcElement& element) {
    if (const auto fitting = FittingVolume(element)) {
        return *fitting;
    }
    const auto sides = SortedSides(element.bounds);
    const bool isRun = IsServiceRun(element) && IsRound(element.type, *element.form);
    const double diameter = std::max(isRun ? element.form->width : sides[0], 1e-6);
    const double wall = Named(element, "WallThicknessMm", PipeWallThickness(diameter, element.materialName));
    if (isRun || IsPlainBox(element)) {
        return std::numbers::pi * std::max(diameter - wall, 0.0) * wall * (isRun ? RoundLength(element) : sides[2]);
    }
    return std::min(SurfaceOf(ShapeOf(element)) * wall, SolidVolume(element));
}

/// Doors, windows and glass walls: the area of the opening times the thickness of what fills it
double FillingVolume(const IfcElement& element) {
    const std::string material = Lower(element.materialName);
    const double depth = PlanSizeOf(element).width;
    double thickness = 0.0;
    if (element.type == IfcElementType::Window) {
        thickness = Named(element, "GlassThicknessMm", 0.008); // Two panes of 4 mm
    } else if (Has(material, "glass") || Has(material, "glazing")) {
        thickness = 0.010;
    } else if (Has(material, "steel") || Has(material, "metal") || Has(material, "alum")) {
        thickness = 0.003; // A sheet of 1.5 mm on each side
    } else {
        thickness = 0.040;
    }
    return SolidVolume(element) * (depth > thickness ? thickness / depth : 1.0);
}

/// Railings of metal are made of tubes with 2 mm.
double RailingVolume(const IfcElement& element) {
    const std::string material = Lower(element.materialName);
    const bool isMetal = Has(material, "steel") || Has(material, "alum") || Has(material, "brass");
    const double solid = SolidVolume(element);
    return isMetal ? std::min(SurfaceOf(ShapeOf(element)) * 0.002, solid) : solid;
}

/// The frames as profiles with 2 mm, and the panes. Nothing for glass walls from other programs.
std::optional<std::pair<double, double>> GlassWallVolumes(const IfcElement& element) {
    if (element.type != IfcElementType::CurtainWall || !element.form) {
        return std::nullopt;
    }
    const GlassWall wall = GlassWallOf(*element.form);
    IfcElement panes;
    SetShape(panes, wall.panes);
    return std::pair{SurfaceOf(wall.frames) * 0.002, SolidVolume(panes)};
}

double SteelMemberVolume(const IfcElement& element) {
    if (element.form && !element.form->section.IsEmpty()) {
        return SolidVolume(element);
    }
    const bool upright = element.type == IfcElementType::Column;
    const PlanSize plan = PlanSizeOf(element);
    const double width = plan.width;
    const double depth = upright ? plan.length : element.bounds.SizeZ();
    const double box = width * depth;
    return box > 0.0 ? SolidVolume(element) * SteelSectionArea(width, depth) / box : 0.0;
}

bool IsSteelMember(const IfcElement& element) {
    if (element.type != IfcElementType::Beam && element.type != IfcElementType::Column) {
        return false;
    }
    if (!Has(Lower(element.materialName), "steel")) {
        return false;
    }
    // A shape with a real section has more corners in it than a box.
    return IsPlainBox(element) || element.shape->points.size() <= 8;
}

double Overlap(const Aabb3& a, const Aabb3& b) {
    const Aabb3 both{{std::max(a.min.x, b.min.x), std::max(a.min.y, b.min.y), std::max(a.min.z, b.min.z)},
                     {std::min(a.max.x, b.max.x), std::min(a.max.y, b.max.y), std::min(a.max.z, b.max.z)}};
    return both.Volume();
}

} // namespace

PartAmounts::PartAmounts(const IfcDocument& document) {
    for (const auto& type : document.FamilyTypes()) {
        if (!type.layers.empty()) {
            layers_.emplace(type.typeId, type.layers);
        }
    }
    for (const auto& each : document.Elements()) {
        if (!each.hostGlobalId.empty() && (each.type == IfcElementType::Door || each.type == IfcElementType::Window)) {
            openings_[each.hostGlobalId].push_back(each.bounds);
        }
    }
}

double PartAmounts::VolumeOf(const IfcElement& element) const {
    switch (element.type) {
    case IfcElementType::Duct:
        return DuctVolume(element);
    case IfcElementType::Pipe:
        return PipeVolume(element);
    case IfcElementType::Rebar:
        if (const auto bar = BarOf(element)) {
            return bar->area * bar->length;
        }
        break;
    case IfcElementType::Window:
    case IfcElementType::Door:
        return FillingVolume(element);
    case IfcElementType::Railing:
        return RailingVolume(element);
    case IfcElementType::CurtainWall:
        if (const auto parts = GlassWallVolumes(element)) {
            return parts->first + parts->second;
        }
        return FillingVolume(element);
    default:
        break;
    }
    if (IsSteelMember(element)) {
        return SteelMemberVolume(element);
    }
    double volume = SolidVolume(element);
    if (const auto holes = openings_.find(element.globalId); holes != openings_.end() && IsPlainBox(element)) {
        for (const auto& hole : holes->second) {
            volume -= Overlap(element.bounds, hole);
        }
    }
    return std::max(volume, 0.0);
}

std::vector<PartAmounts::Share> PartAmounts::SharesOf(const IfcElement& element) const {
    if (const auto parts = GlassWallVolumes(element)) {
        return {{element.materialName, parts->first}, {"Glass", parts->second}};
    }
    const double volume = VolumeOf(element);
    const auto found = layers_.find(element.familyTypeId);
    if (found == layers_.end() || !HasLayers(element.type)) {
        return {{element.materialName, volume}};
    }
    const double whole = ThicknessOf(found->second);
    std::vector<Share> out;
    for (const auto& layer : found->second) {
        out.push_back({layer.material, whole > 0.0 ? volume * layer.thickness / whole : 0.0, layer.thickness});
    }
    return out;
}

double PartAmounts::MassOf(const IfcElement& element) const {
    if (element.type == IfcElementType::Space) {
        return 0.0;
    }
    double sum = 0.0;
    for (const auto& share : SharesOf(element)) {
        sum += share.volume * FactorsOf(share.material).densityKgM3;
    }
    return sum;
}

double FootprintArea(const IfcElement& element) {
    if (IsPlainBox(element)) {
        return std::max(0.0, element.bounds.SizeX()) * std::max(0.0, element.bounds.SizeY());
    }
    return AreaOf(SeenFrom(ShapeOf(element), 2, true));
}

PlanSize PlanSizeOf(const IfcElement& element) {
    const double sizeX = std::max(0.0, element.bounds.SizeX());
    const double sizeY = std::max(0.0, element.bounds.SizeY());
    PlanSize best{std::max(sizeX, sizeY), std::min(sizeX, sizeY)};
    if (IsPlainBox(element)) {
        return best;
    }
    // The smallest rectangle around the outline lies along one of its lines.
    double least = sizeX * sizeY;
    const auto loops = SeenFrom(ShapeOf(element), 2, true);
    for (const auto& loop : loops) {
        for (std::size_t i = 0; i < loop.size() && loop.size() <= 64; ++i) {
            const Point2& a = loop[i];
            const Point2& b = loop[(i + 1) % loop.size()];
            const double size = std::hypot(b.x - a.x, b.y - a.y);
            if (size < 1e-6) {
                continue;
            }
            const Point2 along{(b.x - a.x) / size, (b.y - a.y) / size};
            std::pair u{1e300, -1e300};
            std::pair v{1e300, -1e300};
            for (const auto& each : loops) {
                for (const auto& p : each) {
                    const double pu = p.x * along.x + p.y * along.y;
                    const double pv = p.y * along.x - p.x * along.y;
                    u = {std::min(u.first, pu), std::max(u.second, pu)};
                    v = {std::min(v.first, pv), std::max(v.second, pv)};
                }
            }
            const double w = u.second - u.first;
            const double h = v.second - v.first;
            if (w * h < least * (1.0 - 1e-9)) {
                least = w * h;
                best = {std::max(w, h), std::min(w, h)};
            }
        }
    }
    return best;
}

namespace {

MaterialFactors FactorsByWord(std::string_view materialName) {
    const std::string name = Lower(materialName);
    if (Has(name, "steel")) return {7850.0, 1.55};
    if (Has(name, "concrete")) return {2400.0, 0.13};
    if (Has(name, "cmu")) return {1900.0, 0.18};
    if (Has(name, "brick")) return {1800.0, 0.24};
    if (Has(name, "aluminum")) return {2700.0, 6.67};
    if (Has(name, "copper")) return {8960.0, 3.81};
    if (Has(name, "glass") || Has(name, "glazing")) return {2500.0, 1.44};
    if (Has(name, "wood")) return {600.0, 0.46};
    if (Has(name, "air")) return {0.0, 0.0};
    return {1000.0, 0.50};
}

} // namespace

MaterialFactors FactorsOf(std::string_view materialName) {
    MaterialFactors factors = FactorsByWord(materialName);
    if (const auto* known = materials::Find(materialName); known && known->density > 0.0) {
        factors.densityKgM3 = known->density;
    }
    return factors;
}

double DuctSheetThickness(double longestSideM) {
    // Usual sheets of rectangular ducts for low pressure
    return longestSideM <= 0.5 ? 0.0006 : longestSideM <= 1.0 ? 0.0008 : longestSideM <= 2.0 ? 0.0010 : 0.0012;
}

double PipeWallThickness(double outerDiameterM, std::string_view materialName) {
    const std::string name = Lower(materialName);
    if (Has(name, "copper")) {
        return outerDiameterM <= 0.03 ? 0.001 : outerDiameterM <= 0.06 ? 0.0015 : outerDiameterM <= 0.11 ? 0.0025 : 0.0035;
    }
    if (Has(name, "steel")) {
        return outerDiameterM <= 0.03 ? 0.0026 : outerDiameterM <= 0.06 ? 0.0032 : outerDiameterM <= 0.12 ? 0.004 : 0.005;
    }
    return std::max(0.002, outerDiameterM * 0.04); // Plastic
}

double SteelSectionArea(double widthM, double depthM) {
    const double narrow = std::min(widthM, depthM);
    const double deep = std::max(widthM, depthM);
    if (narrow <= 0.0) {
        return 0.0;
    }
    // From narrow beams (half as wide as deep) to square columns
    const double square = std::clamp((narrow / deep - 0.5) / 0.5, 0.0, 1.0);
    const double slim = std::min(std::pow(deep / 0.3, 0.4), 1.15); // Small beams have thicker walls for their size
    const double flange = deep / (28.0 * slim * (1.0 - square) + 18.0 * square);
    const double web = deep / (42.0 * slim * (1.0 - square) + 29.0 * square);
    return 2.0 * narrow * flange + (deep - 2.0 * flange) * web;
}

} // namespace spark3d::bim
