#include "roof_planes.hpp"
#include "special_shapes.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

namespace spark3d::bim {

namespace {

/// The outer edge counterclockwise, and the slopes that go with it
struct Edge {
    Loop outline;
    std::vector<double> slopes;
};

Edge EdgeOf(const PartForm& form) {
    Edge edge;
    for (const auto& p : form.outline.front()) {
        edge.outline.push_back({p.x, p.y});
    }
    edge.slopes = form.slopes;
    if (AreaOf(edge.outline) < 0.0) {
        std::reverse(edge.outline.begin(), edge.outline.end());
        std::reverse(edge.slopes.begin(), edge.slopes.end() - 1); // The last side stays between the same two points.
    }
    return edge;
}

bool IsInside(const Point2& p, const Loop& loop) {
    bool inside = false;
    for (std::size_t i = 0, j = loop.size() - 1; i < loop.size(); j = i++) {
        if ((loop[i].y > p.y) != (loop[j].y > p.y) && p.x < (loop[j].x - loop[i].x) * (p.y - loop[i].y) / (loop[j].y - loop[i].y) + loop[i].x) {
            inside = !inside;
        }
    }
    return inside;
}

/// The height of a plane of the roof over a point
double HeightAt(const RoofPlane& plane, const Loop& outline, const Point2& p) {
    const Point2& a = outline[plane.side];
    const Point2& b = outline[(plane.side + 1) % outline.size()];
    const double length = std::hypot(b.x - a.x, b.y - a.y);
    return plane.slope * ((b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x)) / length;
}

/// The lower side: points and triangles with the outline at height 0
struct Sheet {
    ElementMesh mesh;
    double surface = 0.0;
    double plan = 0.0;
    std::string problem;
};

/// The holes of the outline that lie in this loop of a plane, clockwise
std::vector<Loop> HolesIn(const PartForm& form, const Loop& loop, std::size_t& used) {
    std::vector<Loop> out;
    for (std::size_t i = 1; i < form.outline.size(); ++i) {
        Loop hole;
        for (const auto& p : form.outline[i]) {
            hole.push_back({p.x, p.y});
        }
        if (std::all_of(hole.begin(), hole.end(), [&](const Point2& p) { return IsInside(p, loop); })) {
            if (AreaOf(hole) > 0.0) {
                std::reverse(hole.begin(), hole.end());
            }
            out.push_back(std::move(hole));
            ++used;
        }
    }
    return out;
}

Sheet SheetOf(const PartForm& form) {
    Sheet sheet;
    if (form.outline.empty() || form.slopes.size() != form.outline.front().size()) {
        sheet.problem = "The roof needs a slope for each side of its outline.";
        return sheet;
    }
    constexpr std::size_t kMostCorners = 200; // The work grows with the third power of them.
    if (form.outline.front().size() < 3 || form.outline.front().size() > kMostCorners) {
        sheet.problem = "A sloped roof needs 3 to 200 corners.";
        return sheet;
    }
    const Edge edge = EdgeOf(form);
    const auto roof = RoofPlanesOf(edge.outline, edge.slopes);
    sheet.problem = roof.problem;
    std::size_t holes = 0;
    for (const auto& plane : roof.planes) {
        for (std::size_t i = 0; i < plane.loops.size(); ++i) {
            std::vector<Loop> loops{plane.loops[i]};
            for (auto& hole : HolesIn(form, plane.loops[i], holes)) {
                loops.push_back(std::move(hole));
            }
            const auto first = static_cast<std::uint32_t>(sheet.mesh.points.size());
            double area = 0.0;
            for (std::size_t l = 0; l < loops.size(); ++l) {
                area += AreaOf(loops[l]);
                for (std::size_t p = 0; p < loops[l].size(); ++p) {
                    const Point2& at = loops[l][p];
                    sheet.mesh.points.push_back({at.x, at.y, l == 0 ? plane.heights[i][p] : HeightAt(plane, edge.outline, at)});
                }
            }
            sheet.plan += area;
            sheet.surface += area * std::hypot(1.0, plane.slope);
            for (const auto& t : TrianglesOf(loops)) {
                sheet.mesh.triangles.push_back({first + t[0], first + t[1], first + t[2]});
            }
        }
    }
    if (sheet.problem.empty() && holes + 1 != form.outline.size()) {
        sheet.problem = "A hole has to lie within one side of the roof.";
    }
    return sheet;
}

/// Gives points at the same place the same number
void Merge(ElementMesh& mesh) {
    const auto rounded = [](double value) { return std::llround(value * 1e5); };
    std::map<std::pair<long long, long long>, std::uint32_t> known;
    std::vector<Vec3> points;
    std::vector<std::uint32_t> to;
    for (const auto& p : mesh.points) {
        const auto [at, isNew] = known.try_emplace({rounded(p.x), rounded(p.y)}, static_cast<std::uint32_t>(points.size()));
        if (isNew) {
            points.push_back(p);
        }
        to.push_back(at->second);
    }
    for (auto& t : mesh.triangles) {
        t = {to[t[0]], to[t[1]], to[t[2]]};
    }
    mesh.points = std::move(points);
}

} // namespace

std::string ProblemOfRoof(const PartForm& form) {
    return SheetOf(form).problem;
}

ElementMesh RoofShape(const PartForm& form) {
    Sheet sheet = SheetOf(form);
    ElementMesh& mesh = sheet.mesh;
    if (!sheet.problem.empty() || mesh.triangles.empty()) {
        return {};
    }
    Merge(mesh);
    const double bottom = form.outline.front().front().z;
    // Measured straight up, so that the roof has its thickness square to its sides
    const double thick = form.height * sheet.surface / sheet.plan;
    const auto above = static_cast<std::uint32_t>(mesh.points.size());
    ElementMesh out;
    for (const double z : {bottom, bottom + thick}) {
        for (const auto& p : mesh.points) {
            out.points.push_back({p.x, p.y, p.z + z});
        }
    }
    std::map<std::pair<std::uint32_t, std::uint32_t>, int> edges;
    for (const auto& t : mesh.triangles) {
        out.triangles.push_back({t[0], t[2], t[1]});
        out.triangles.push_back({t[0] + above, t[1] + above, t[2] + above});
        for (std::size_t i = 0; i < 3; ++i) {
            const auto a = t[i];
            const auto b = t[(i + 1) % 3];
            if (const auto back = edges.find({b, a}); back != edges.end()) {
                edges.erase(back);
            } else {
                edges.emplace(std::pair{a, b}, 1);
            }
        }
    }
    for (const auto& [edge, once] : edges) {
        const auto [a, b] = edge;
        out.triangles.push_back({a, b, b + above});
        out.triangles.push_back({a, b + above, a + above});
    }
    return out;
}

std::vector<std::array<Vec3, 3>> UndersideOf(const PartForm& roof) {
    std::vector<std::array<Vec3, 3>> out;
    if (roof.slopes.empty()) {
        return out;
    }
    const Sheet sheet = SheetOf(roof);
    if (!sheet.problem.empty()) {
        return out;
    }
    const double bottom = roof.outline.front().front().z;
    for (const auto& t : sheet.mesh.triangles) {
        auto& corners = out.emplace_back();
        for (std::size_t i = 0; i < 3; ++i) {
            corners[i] = sheet.mesh.points[t[i]];
            corners[i].z += bottom;
        }
    }
    return out;
}

} // namespace spark3d::bim
