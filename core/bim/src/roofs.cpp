#include "spark3d/bim/roofs.hpp"

#include "default_types.hpp"
#include "outline.hpp"
#include "part_shape.hpp"
#include "polygon.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/part_form.hpp"
#include "special_shapes.hpp"
#include "wall_tops.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace spark3d::bim {

namespace {

using Made = Result<std::string>;

double LengthOf(const std::vector<Vec3>& loop, std::size_t side) {
    const Vec3& a = loop[side];
    const Vec3& b = loop[(side + 1) % loop.size()];
    return std::hypot(b.x - a.x, b.y - a.y);
}

/// Without corners in the middle of a straight side, counterclockwise
std::vector<Vec3> Simple(const std::vector<Vec3>& loop) {
    std::vector<Vec3> out;
    for (std::size_t i = 0; i < loop.size(); ++i) {
        const Vec3& a = loop[(i + loop.size() - 1) % loop.size()];
        const Vec3& p = loop[i];
        const Vec3& b = loop[(i + 1) % loop.size()];
        if (std::abs((p.x - a.x) * (b.y - p.y) - (p.y - a.y) * (b.x - p.x)) > 1e-6) {
            out.push_back(p);
        }
    }
    return out;
}

double SignedArea(const std::vector<Vec3>& loop) {
    Loop flat;
    for (const auto& p : loop) {
        flat.push_back({p.x, p.y});
    }
    return AreaOf(flat);
}

/// Moves each side of a counterclockwise outline outward by its own distance
std::vector<Vec3> Widened(const std::vector<Vec3>& loop, const std::vector<double>& by) {
    const std::size_t n = loop.size();
    std::vector<Vec3> out;
    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t before = (i + n - 1) % n;
        const auto outward = [&](std::size_t side) {
            const Vec3& a = loop[side];
            const Vec3& b = loop[(side + 1) % n];
            const double length = LengthOf(loop, side);
            return Point2{(b.y - a.y) / length, -(b.x - a.x) / length};
        };
        const Point2 m = outward(before);
        const Point2 k = outward(i);
        const double d = m.x * k.y - m.y * k.x;
        if (std::abs(d) < 1e-6) {
            out.push_back({loop[i].x + k.x * by[i], loop[i].y + k.y * by[i], loop[i].z});
        } else {
            out.push_back({loop[i].x + (by[before] * k.y - by[i] * m.y) / d, loop[i].y + (by[i] * m.x - by[before] * k.x) / d, loop[i].z});
        }
    }
    return out;
}

} // namespace

std::vector<double> SlopesFor(const std::vector<Vec3>& outline, RoofKind kind, double degrees) {
    const std::size_t n = outline.size();
    std::vector<double> out(n, degrees);
    if (n < 3 || kind == RoofKind::Hip) {
        return out;
    }
    if (kind == RoofKind::Shed) {
        std::size_t longest = 0;
        for (std::size_t i = 1; i < n; ++i) {
            longest = LengthOf(outline, i) > LengthOf(outline, longest) + 1e-6 ? i : longest;
        }
        std::fill(out.begin(), out.end(), 90.0);
        out[longest] = degrees;
        return out;
    }
    const double around = SignedArea(outline) > 0.0 ? 1.0 : -1.0;
    const auto isOuter = [&](std::size_t corner) {
        const Vec3& a = outline[(corner + n - 1) % n];
        const Vec3& p = outline[corner % n];
        const Vec3& b = outline[(corner + 1) % n];
        return around * ((p.x - a.x) * (b.y - p.y) - (p.y - a.y) * (b.x - p.x)) > 0.0;
    };
    for (std::size_t i = 0; i < n; ++i) {
        const double length = LengthOf(outline, i);
        const bool isShort = length < LengthOf(outline, (i + n - 1) % n) - 1e-6 && length < LengthOf(outline, (i + 1) % n) - 1e-6;
        // On a square, two opposite sides
        const bool isSquare = n == 4 && std::abs(length - LengthOf(outline, (i + 1) % n)) < 1e-6 && i % 2 == 1;
        if (isOuter(i) && isOuter(i + 1) && (isShort || isSquare)) {
            out[i] = 90.0;
        }
    }
    return out;
}

std::vector<Vec3> OuterEdgeOf(const IfcDocument& building, const std::string& level) {
    ElementMesh all;
    double z = 0.0;
    for (const auto& each : building.Elements()) {
        if ((each.type != IfcElementType::Wall && each.type != IfcElementType::CurtainWall) || each.levelGlobalId != level || each.phase == BimPhase::Demolished) {
            continue;
        }
        IfcElement wall = each;
        if (wall.form && !wall.form->footprint.empty()) {
            wall.shape = nullptr;
            wall.form->outline = std::exchange(wall.form->footprint, {}); // Its plan without its holes
            wall.form->line.clear();
            wall.type = IfcElementType::Slab;
            wall.form->height = 1.0;
            SetForm(wall, *wall.form);
        }
        const auto mesh = ShapeOf(wall);
        const auto first = static_cast<std::uint32_t>(all.points.size());
        all.points.insert(all.points.end(), mesh.points.begin(), mesh.points.end());
        for (const auto& t : mesh.triangles) {
            all.triangles.push_back({t[0] + first, t[1] + first, t[2] + first});
        }
        z = each.bounds.min.z;
    }
    if (all.triangles.empty()) {
        return {};
    }
    std::vector<Vec3> best;
    for (const auto& loop : SeenFrom(all, 2, true)) {
        std::vector<Vec3> edge;
        for (const auto& p : loop) {
            edge.push_back({p.x, p.y, z});
        }
        if (best.empty() || SignedArea(edge) > SignedArea(best)) {
            best = std::move(edge);
        }
    }
    return Simple(best);
}

Result<std::string> AddSlopedRoof(IfcDocument& building, const std::string& id, const std::string& name, const std::string& level, const SlopedRoof& roof, const std::string& material) {
    const auto base = building.FindLevel(level);
    if (!base) {
        return Made::Failure("The level of the roof is no longer in the building.");
    }
    if (const std::string problem = ProblemOf({roof.outline}); !problem.empty()) {
        return Made::Failure(problem);
    }
    if (roof.slopes.size() != roof.outline.size() || roof.thickness <= 0.0 || roof.overhang < 0.0) {
        return Made::Failure("The roof needs a slope for each side of its outline, and a thickness.");
    }
    auto outline = roof.outline;
    auto slopes = roof.slopes;
    if (SignedArea(outline) < 0.0) {
        std::reverse(outline.begin(), outline.end());
        std::reverse(slopes.begin(), slopes.end() - 1); // The last side stays between the same two points.
    }
    // The lower edge is level all around, so steeper sides reach out less.
    double flattest = 90.0;
    for (const double slope : slopes) {
        if (!(slope >= 1.0 && slope <= 90.0)) {
            return Made::Failure("The slopes have to be between 1 and 90 degrees.");
        }
        flattest = std::min(flattest, slope);
    }
    const auto rise = [](double degrees) { return std::tan(degrees * std::numbers::pi / 180.0); };
    const double drop = flattest < 90.0 ? roof.overhang * rise(flattest) : 0.0;
    std::vector<double> out;
    for (const double slope : slopes) {
        out.push_back(slope < 90.0 ? drop / rise(slope) : roof.overhang);
    }
    auto edge = Widened(outline, out);
    for (auto& p : edge) {
        p.z = base->elevationMeters + roof.lift - drop;
    }
    if (const std::string problem = ProblemOf({edge}); !problem.empty()) {
        return Made::Failure(problem);
    }
    PartForm form = AreaForm({std::move(edge)}, roof.thickness);
    form.slopes = std::move(slopes);
    if (const std::string problem = ProblemOfSpecial(IfcElementType::Roof, form); !problem.empty()) {
        return Made::Failure(problem);
    }
    IfcElement part;
    part.globalId = id;
    part.name = name;
    part.type = IfcElementType::Roof;
    part.levelGlobalId = level;
    part.materialName = material;
    part.familyTypeId = TypeFor(building, part.type, material, roof.thickness, roof.thickness);
    part.properties["RValue"] = "R-30";
    SetForm(part, std::move(form));
    building.AddElement(part);
    return Made::Success(id);
}

double WallTopOn(const IfcDocument& building, const std::string& level) {
    const auto base = building.FindLevel(level);
    double top = 0.0;
    for (const auto& part : building.Elements()) {
        if (part.type == IfcElementType::Wall && part.levelGlobalId == level && part.form && !part.form->line.empty()) {
            top = std::max(top, part.form->line.front().z + part.form->height - (base ? base->elevationMeters : 0.0));
        }
    }
    return top;
}

Result<int> AttachWalls(IfcDocument& building, const std::string& roof, const std::vector<std::string>& walls) {
    const auto found = building.FindElement(roof);
    if (!found || found->type != IfcElementType::Roof || !found->form || found->form->slopes.empty()) {
        return Result<int>::Failure("Walls can go up to a sloped roof that was drawn in SPARK3D.");
    }
    constexpr double kHalfStory = 1.5;
    const Aabb3& box = found->bounds;
    int count = 0;
    for (auto& wall : building.EditElements()) {
        if (wall.type != IfcElementType::Wall || !wall.form) {
            continue;
        }
        const Vec3 middle = wall.bounds.Center();
        const bool isBelow = middle.x > box.min.x && middle.x < box.max.x && middle.y > box.min.y && middle.y < box.max.y && wall.bounds.min.z < box.min.z &&
                             std::abs(BottomOf(wall.type, *wall.form) + wall.form->height - box.min.z) < kHalfStory;
        if (walls.empty() ? isBelow : std::find(walls.begin(), walls.end(), wall.globalId) != walls.end()) {
            wall.properties[kTopRoof] = roof;
            ++count;
        }
    }
    UpdateShapes(building);
    return Result<int>::Success(count);
}

void DetachWalls(IfcDocument& building, const std::vector<std::string>& walls) {
    for (auto& wall : building.EditElements()) {
        if (std::find(walls.begin(), walls.end(), wall.globalId) != walls.end()) {
            wall.properties.erase(kTopRoof);
        }
    }
    UpdateShapes(building);
}

std::string RoofOver(const IfcElement& wall) {
    const auto known = wall.properties.find(kTopRoof);
    return known == wall.properties.end() ? std::string() : known->second;
}

Result<std::string> AddCeiling(IfcDocument& building, const std::string& id, const std::string& name, const std::string& level, std::vector<std::vector<Vec3>> outline, double below,
                               double thickness, const std::string& material) {
    const auto base = building.FindLevel(level);
    if (!base) {
        return Made::Failure("The level of the ceiling is no longer in the building.");
    }
    if (thickness <= 0.0) {
        return Made::Failure("The ceiling has to be thicker than 0.");
    }
    if (const std::string problem = ProblemOf(outline); !problem.empty()) {
        return Made::Failure(problem);
    }
    for (auto& loop : outline) {
        for (auto& p : loop) {
            p.z = base->elevationMeters + below;
        }
    }
    IfcElement part;
    part.globalId = id;
    part.name = name;
    part.type = IfcElementType::Ceiling;
    part.levelGlobalId = level;
    part.materialName = material;
    part.familyTypeId = TypeFor(building, part.type, material, thickness, thickness);
    SetForm(part, AreaForm(std::move(outline), thickness));
    building.AddElement(part);
    return Made::Success(id);
}

Result<std::string> AddGlassWall(IfcDocument& building, const std::string& id, const std::string& name, const std::string& level, const Vec3& from, const Vec3& to, const GlassWallSizes& sizes,
                                 const std::string& material) {
    const auto base = building.FindLevel(level);
    if (!base) {
        return Made::Failure("The level of the glass wall is no longer in the building.");
    }
    const double z = base->elevationMeters;
    PartForm form = RunForm({from.x, from.y, z}, {to.x, to.y, z}, sizes.depth, sizes.height);
    form.frame = sizes.frame;
    form.across = sizes.paneWidth;
    form.up = sizes.paneHeight;
    if (const std::string problem = ProblemOfSpecial(IfcElementType::CurtainWall, form); !problem.empty()) {
        return Made::Failure(problem);
    }
    IfcElement part;
    part.globalId = id;
    part.name = name;
    part.type = IfcElementType::CurtainWall;
    part.levelGlobalId = level;
    part.materialName = material;
    SetForm(part, std::move(form));
    building.AddElement(part);
    return Made::Success(id);
}

} // namespace spark3d::bim
