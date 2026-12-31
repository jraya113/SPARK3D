// Shapes in IFC files that are made by moving an area along a curve, and the colors of all shapes
#include "ifc_shapes.hpp"
#include "special_shapes.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace spark3d::bim {

namespace {

constexpr double kFullTurn = 2.0 * std::numbers::pi;
constexpr PartColor kNoColor{0, 0, 0, 0};

double NumberAt(const std::vector<StepValue>& values, std::size_t at) {
    return at < values.size() ? values[at].number : 0.0;
}

int IdAt(const std::vector<StepValue>& values, std::size_t at) {
    return at < values.size() ? values[at].id : 0;
}

/// Turned around a line by an angle (Rodrigues)
Vec3 Turned(const Vec3& p, const Vec3& on, const Vec3& way, double angle) {
    const Vec3 v{p.x - on.x, p.y - on.y, p.z - on.z};
    const Vec3 cross{way.y * v.z - way.z * v.y, way.z * v.x - way.x * v.z, way.x * v.y - way.y * v.x};
    const double along = (way.x * v.x + way.y * v.y + way.z * v.z) * (1.0 - std::cos(angle));
    const double c = std::cos(angle);
    const double s = std::sin(angle);
    return {on.x + v.x * c + cross.x * s + way.x * along, on.y + v.y * c + cross.y * s + way.y * along, on.z + v.z * c + cross.z * s + way.z * along};
}

} // namespace

/// Such as a pipe or a reinforcement bar
void IfcShapes::AddSweptDisk(int id, const Frame& frame, ElementMesh& mesh) {
    const auto values = step_.ValuesOf(id); // Directrix, Radius, InnerRadius
    Rod rod;
    for (const auto& p : CurveOf(IdAt(values, 0), 0)) {
        rod.line.push_back(frame.Point(p));
    }
    const double scale = std::sqrt(frame.x.x * frame.x.x + frame.x.y * frame.x.y + frame.x.z * frame.x.z);
    rod.radius = NumberAt(values, 1) * scale;
    const ElementMesh made = RodShape(rod.line, rod.radius, NumberAt(values, 2) * scale, rod.radius * meter_ < 0.02 ? kBarSides : 16);
    if (made.triangles.empty()) {
        LeaveOut(id);
        return;
    }
    const auto first = static_cast<std::uint32_t>(mesh.points.size());
    mesh.points.insert(mesh.points.end(), made.points.begin(), made.points.end());
    for (const auto& t : made.triangles) {
        mesh.triangles.push_back({first + t[0], first + t[1], first + t[2]});
    }
    rods_.push_back(std::move(rod));
}

/// Such as an elbow of a duct
void IfcShapes::AddRevolution(int id, const Frame& frame, ElementMesh& mesh) {
    const auto values = step_.ValuesOf(id); // SweptArea, Position, Axis, Angle
    auto loops = ProfileOf(IdAt(values, 0));
    const double angle = std::clamp(NumberAt(values, 3) * radian_, -kFullTurn, kFullTurn);
    if (loops.empty() || std::abs(angle) < 1e-6) {
        LeaveOut(id);
        return;
    }
    const Frame place = IdAt(values, 1) != 0 ? frame.Inside(AxesOf(IdAt(values, 1))) : frame;
    const auto axis = step_.ValuesOf(IdAt(values, 2)); // Location, Axis
    const Vec3 on = Numbers(IdAt(axis, 0));
    Vec3 way = IdAt(axis, 1) != 0 ? Numbers(IdAt(axis, 1)) : Vec3{0.0, 0.0, 1.0};
    const double length = std::sqrt(way.x * way.x + way.y * way.y + way.z * way.z);
    way = length > 1e-12 ? Vec3{way.x / length, way.y / length, way.z / length} : Vec3{0.0, 0.0, 1.0};
    for (std::size_t i = 0; i < loops.size(); ++i) {
        if ((AreaOf(loops[i]) > 0.0) != (i == 0)) {
            std::reverse(loops[i].begin(), loops[i].end());
        }
    }
    const bool isRound = std::abs(angle) > kFullTurn - 1e-6;
    const int pieces = std::clamp(static_cast<int>(std::ceil(std::abs(angle) / kFullTurn * 32.0)), 2, 32);
    const auto first = static_cast<std::uint32_t>(mesh.points.size());
    std::uint32_t count = 0;
    for (const auto& loop : loops) {
        count += static_cast<std::uint32_t>(loop.size());
    }
    const std::size_t before = mesh.triangles.size();
    for (int i = 0; i <= pieces; ++i) {
        for (const auto& loop : loops) {
            for (const auto& p : loop) {
                mesh.points.push_back(place.Point(Turned({p.x, p.y, 0.0}, on, way, angle * i / pieces)));
            }
        }
    }
    const auto ring = [&](int piece) { return first + count * static_cast<std::uint32_t>(isRound && piece == pieces ? 0 : piece); };
    if (!isRound) {
        for (const auto& t : TrianglesOf(loops)) {
            mesh.triangles.push_back({first + t[0], first + t[2], first + t[1]});
            mesh.triangles.push_back({ring(pieces) + t[0], ring(pieces) + t[1], ring(pieces) + t[2]});
        }
    }
    for (int i = 0; i < pieces; ++i) {
        std::uint32_t start = 0;
        for (const auto& loop : loops) {
            const auto size = static_cast<std::uint32_t>(loop.size());
            for (std::uint32_t k = 0; k < size; ++k) {
                const std::uint32_t a = start + k;
                const std::uint32_t b = start + (k + 1) % size;
                mesh.triangles.push_back({ring(i) + a, ring(i) + b, ring(i + 1) + b});
                mesh.triangles.push_back({ring(i) + a, ring(i + 1) + b, ring(i + 1) + a});
            }
            start += size;
        }
    }
    // Which way is outward depends on the side of the axis where the area lies.
    double volume = 0.0;
    const Vec3& o = mesh.points[first];
    for (std::size_t i = before; i < mesh.triangles.size(); ++i) {
        const Vec3& a = mesh.points[mesh.triangles[i][0]];
        const Vec3& b = mesh.points[mesh.triangles[i][1]];
        const Vec3& c = mesh.points[mesh.triangles[i][2]];
        volume += (a.x - o.x) * ((b.y - o.y) * (c.z - o.z) - (b.z - o.z) * (c.y - o.y)) - (a.y - o.y) * ((b.x - o.x) * (c.z - o.z) - (b.z - o.z) * (c.x - o.x)) +
                  (a.z - o.z) * ((b.x - o.x) * (c.y - o.y) - (b.y - o.y) * (c.x - o.x));
    }
    for (std::size_t i = before; volume < 0.0 && i < mesh.triangles.size(); ++i) {
        std::swap(mesh.triangles[i][1], mesh.triangles[i][2]);
    }
}

void IfcShapes::Paint(ElementMesh& mesh, const std::optional<PartColor>& color) const {
    const auto first = static_cast<std::uint32_t>(mesh.triangles.size());
    const PartColor next = color.value_or(kNoColor);
    if (!mesh.colors.empty() && mesh.colors.back().first == first) {
        mesh.colors.pop_back(); // Nothing was added since then.
    }
    if (mesh.colors.empty() ? first == 0 || color : !(mesh.colors.back().color == next)) {
        if (mesh.colors.empty() && first > 0) {
            mesh.colors.push_back({0, kNoColor});
        }
        mesh.colors.push_back({first, next});
    }
}

void FillColors(ElementMesh& mesh, const std::optional<PartColor>& color) {
    for (auto& run : mesh.colors) {
        run.color = run.color == kNoColor && color ? *color : run.color;
    }
}

std::optional<PartColor> SettleColors(ElementMesh& mesh) {
    std::map<PartColor, double> areas;
    for (std::size_t i = 0; i < mesh.colors.size(); ++i) {
        const std::size_t end = i + 1 < mesh.colors.size() ? mesh.colors[i + 1].first : mesh.triangles.size();
        double area = 0.0;
        for (std::size_t t = mesh.colors[i].first; t < end; ++t) {
            const Vec3& a = mesh.points[mesh.triangles[t][0]];
            const Vec3& b = mesh.points[mesh.triangles[t][1]];
            const Vec3& c = mesh.points[mesh.triangles[t][2]];
            const Vec3 u{b.x - a.x, b.y - a.y, b.z - a.z};
            const Vec3 v{c.x - a.x, c.y - a.y, c.z - a.z};
            area += std::hypot(u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x);
        }
        if (end > mesh.colors[i].first) {
            areas[mesh.colors[i].color] += area;
        }
    }
    std::optional<PartColor> main;
    double most = -1.0;
    for (const auto& [color, area] : areas) {
        if (color != kNoColor && area > most) {
            main = color;
            most = area;
        }
    }
    if (!main || areas.size() == 1) {
        mesh.colors.clear();
        return main;
    }
    std::vector<ColorRun> runs;
    for (auto run : mesh.colors) {
        if (run.first >= mesh.triangles.size()) {
            break;
        }
        run.color = run.color == kNoColor ? *main : run.color;
        if (runs.empty() || runs.back().color != run.color) {
            runs.push_back(run);
        }
    }
    mesh.colors = runs.size() > 1 ? std::move(runs) : std::vector<ColorRun>{};
    return main;
}

} // namespace spark3d::bim
