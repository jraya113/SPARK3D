#include "spark3d/simulation/print_mesh.hpp"

#include "vec.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <unordered_map>
#include <utility>

namespace spark3d::simulation {

namespace {

using meshing::VolumeMesh;

/// Finds which of many boxes are near a place.
class BoxGrid {
public:
    explicit BoxGrid(double cell) : cell_(cell) {}

    void Add(int id, const Vec3& low, const Vec3& high) {
        ForCells(low, high, [&](std::int64_t key) { cells_[key].push_back(id); });
    }

    /// Every box that may touch this one, once.
    [[nodiscard]] const std::vector<int>& Near(const Vec3& low, const Vec3& high) {
        found_.clear();
        ForCells(low, high, [&](std::int64_t key) {
            if (const auto it = cells_.find(key); it != cells_.end()) {
                found_.insert(found_.end(), it->second.begin(), it->second.end());
            }
        });
        std::sort(found_.begin(), found_.end());
        found_.erase(std::unique(found_.begin(), found_.end()), found_.end());
        return found_;
    }

private:
    template <typename Use>
    void ForCells(const Vec3& low, const Vec3& high, const Use& use) const {
        const auto at = [this](double v) { return static_cast<std::int64_t>(std::floor(v / cell_)); };
        for (auto x = at(low.x); x <= at(high.x); ++x) {
            for (auto y = at(low.y); y <= at(high.y); ++y) {
                for (auto z = at(low.z); z <= at(high.z); ++z) {
                    use(((x & 0x1FFFFF) << 42) | ((y & 0x1FFFFF) << 21) | (z & 0x1FFFFF));
                }
            }
        }
    }

    double cell_;
    std::unordered_map<std::int64_t, std::vector<int>> cells_;
    std::vector<int> found_;
};

struct Box {
    Vec3 low{std::numeric_limits<double>::max(), std::numeric_limits<double>::max(), std::numeric_limits<double>::max()};
    Vec3 high{std::numeric_limits<double>::lowest(), std::numeric_limits<double>::lowest(), std::numeric_limits<double>::lowest()};

    void Add(const Vec3& p) {
        low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
    }
};

template <typename Nodes>
Box BoxOf(const VolumeMesh& mesh, const Nodes& nodes) {
    Box box;
    for (const int n : nodes) {
        box.Add(mesh.nodes[static_cast<std::size_t>(n)]);
    }
    return box;
}

/// The shares of the four corners that lead to a place, as in a tetrahedron with straight edges.
std::optional<std::array<double, 4>> SharesAt(const std::array<Vec3, 4>& corner, const Vec3& at) {
    const Vec3 a = Minus(corner[1], corner[0]);
    const Vec3 b = Minus(corner[2], corner[0]);
    const Vec3 c = Minus(corner[3], corner[0]);
    const double all = Dot(Cross(a, b), c);
    if (all == 0.0) {
        return std::nullopt;
    }
    const Vec3 p = Minus(at, corner[0]);
    const double u = Dot(Cross(p, b), c) / all;
    const double v = Dot(Cross(a, p), c) / all;
    const double w = Dot(Cross(a, b), p) / all;
    return std::array{1.0 - u - v - w, u, v, w};
}

double LowestOf(const std::array<double, 4>& l) { return std::min({l[0], l[1], l[2], l[3]}); }

constexpr std::size_t kEnds[6][2] = {{0, 1}, {1, 2}, {2, 0}, {0, 3}, {1, 3}, {2, 3}};
constexpr double kLeast = 0.12; // Of its volume that a tetrahedron keeps when the walls push it

class Maker {
public:
    Maker(const VolumeMesh& mesh, const std::function<double(const Vec3&)>& thickness)
        : mesh_(mesh),
          thickness_(thickness),
          surface_(CellSize()) {}

    PrintMesh Make() {
        for (const auto& face : mesh_.faces) {
            for (const auto& t : face.triangles) {
                const Box box = BoxOf(mesh_, t);
                surface_.Add(static_cast<int>(triangles_.size()), box.low, box.high);
                triangles_.push_back(&t);
            }
        }
        FindDepths();
        out_.mesh = mesh_;
        if (FitPush()) {
            for (const auto* t : triangles_) {
                if (HasWall(*t)) {
                    out_.wedges.push_back(WedgeOn(*t));
                }
            }
        } else {
            out_.mesh = mesh_; // Without wedges. The tetrahedra in the walls are solid.
        }
        FindSolid();
        return std::move(out_);
    }

private:
    [[nodiscard]] double CellSize() const {
        double sum = 0.0;
        for (const auto& e : mesh_.elements) {
            sum += Length(Minus(mesh_.nodes[static_cast<std::size_t>(e[1])], mesh_.nodes[static_cast<std::size_t>(e[0])]));
        }
        return mesh_.elements.empty() ? 1.0 : 1.2 * sum / static_cast<double>(mesh_.elements.size());
    }

    /// How far the wall reaches below each node of the surface. At an edge, that is the place that
    /// is deep enough below all faces that meet there.
    void FindDepths() {
        struct Wall {
            std::vector<Vec3> directions; // At right angles to each other
            std::vector<double> distances;
            double most = 0.0;
        };
        std::map<int, Wall> walls;
        for (const auto& face : mesh_.faces) {
            for (std::size_t i = 0; i < face.nodes.size(); ++i) {
                auto& wall = walls[face.nodes[i]];
                const double thick = std::max(0.0, thickness_(face.normals[i]));
                wall.most = std::max(wall.most, thick);
                Vec3 d = face.normals[i];
                double distance = -thick;
                for (std::size_t k = 0; k < wall.directions.size(); ++k) {
                    const double shared = Dot(d, wall.directions[k]);
                    d = Minus(d, Times(wall.directions[k], shared));
                    distance -= shared * wall.distances[k];
                }
                if (const double left = Length(d); left > 0.2) { // Else the face goes on smoothly.
                    wall.directions.push_back(Times(d, 1.0 / left));
                    wall.distances.push_back(distance / left);
                }
            }
        }
        depth_.assign(mesh_.nodes.size(), Vec3{});
        for (const auto& [node, wall] : walls) {
            Vec3 down;
            for (std::size_t k = 0; k < wall.directions.size(); ++k) {
                down = Plus(down, Times(wall.directions[k], wall.distances[k]));
            }
            const double length = std::min(Length(down), 3.0 * wall.most);
            if (!(length > 0.0)) {
                continue;
            }
            down = Times(Unit(down), length);
            const double free = WayThrough(node, down, 2.0);
            depth_[static_cast<std::size_t>(node)] = Times(down, std::min(1.0, 0.5 * free));
        }
    }

    /// How often `way` fits between the node and the other side of the body, at most `most`.
    [[nodiscard]] double WayThrough(int node, const Vec3& way, double most) {
        const Vec3& from = mesh_.nodes[static_cast<std::size_t>(node)];
        Box box;
        box.Add(from);
        box.Add(Plus(from, Times(way, most)));
        double nearest = most;
        for (const int id : surface_.Near(box.low, box.high)) {
            const auto& t = *triangles_[static_cast<std::size_t>(id)];
            if (std::find(t.begin(), t.end(), node) != t.end()) {
                continue;
            }
            const Vec3& a = mesh_.nodes[static_cast<std::size_t>(t[0])];
            const Vec3 u = Minus(mesh_.nodes[static_cast<std::size_t>(t[1])], a);
            const Vec3 v = Minus(mesh_.nodes[static_cast<std::size_t>(t[2])], a);
            const Vec3 n = Cross(u, v);
            const double steep = Dot(n, way);
            if (!(steep > 0.0)) { // It must leave the body there.
                continue;
            }
            const double s = Dot(n, Minus(a, from)) / steep;
            if (s <= 1.0e-6 || s >= nearest) {
                continue;
            }
            const Vec3 hit = Minus(Plus(from, Times(way, s)), a);
            const double area = Dot(n, n);
            const double l1 = Dot(Cross(hit, v), n) / area;
            const double l2 = Dot(Cross(u, hit), n) / area;
            if (l1 >= -1.0e-6 && l2 >= -1.0e-6 && l1 + l2 <= 1.0 + 1.0e-6) {
                nearest = s;
            }
        }
        return nearest;
    }

    [[nodiscard]] bool HasWall(const VolumeMesh::Triangle& t) const {
        return std::all_of(t.begin(), t.end(), [&](int n) { return Length(depth_[static_cast<std::size_t>(n)]) > 0.0; });
    }

    /// CalculiX counts the first three corners so that the others lie on the side that they turn
    /// to. The surface turns outward, so this takes it the other way round.
    [[nodiscard]] PrintMesh::Wedge WedgeOn(const VolumeMesh::Triangle& t) const {
        const auto below = [&](int n) { return below_[static_cast<std::size_t>(n)]; };
        const auto half = [&](int n) { return halfway_[static_cast<std::size_t>(n)]; };
        return {t[0],        t[2],        t[1],        below(t[0]), below(t[2]), below(t[1]), t[5],      t[4],
                t[3],        below(t[5]), below(t[4]), below(t[3]), half(t[0]),  half(t[2]),  half(t[1])};
    }

    /// Moves the tetrahedra inward as far as they can follow without folding over. False when they
    /// cannot at all.
    bool FitPush() {
        const std::size_t size = mesh_.nodes.size();
        auto& mesh = out_.mesh;
        below_.assign(size, -1);
        halfway_.assign(size, -1);
        std::vector<bool> isCorner(size, false);
        for (const auto* t : triangles_) {
            for (std::size_t i = 0; i < 3; ++i) {
                isCorner[static_cast<std::size_t>((*t)[i])] = true;
            }
        }
        for (std::size_t n = 0; n < size; ++n) {
            if (Length(depth_[n]) > 0.0) {
                below_[n] = static_cast<int>(mesh.nodes.size());
                mesh.nodes.push_back(mesh_.nodes[n]);
                if (isCorner[n]) {
                    halfway_[n] = static_cast<int>(mesh.nodes.size());
                    mesh.nodes.push_back(mesh_.nodes[n]);
                }
            }
        }
        std::vector<std::size_t> near; // Tetrahedra with a node in the surface
        for (std::size_t e = 0; e < mesh.elements.size(); ++e) {
            bool moves = false;
            for (int& n : mesh.elements[e]) {
                if (const int inner = below_[static_cast<std::size_t>(n)]; inner >= 0) {
                    n = inner;
                    moves = true;
                }
            }
            if (moves) {
                near.push_back(e);
            }
        }
        push_.assign(size, 1.0);
        for (int round = 0; round < 40; ++round) {
            Place(near);
            std::vector<bool> tooFar(size, false);
            bool fits = true;
            for (const std::size_t e : near) {
                if (LeastVolume(mesh, mesh.elements[e]) < kLeast * LeastVolume(mesh_, mesh_.elements[e])) {
                    fits = false;
                    for (const int n : mesh_.elements[e]) {
                        tooFar[static_cast<std::size_t>(n)] = true;
                    }
                }
            }
            for (const auto* t : triangles_) {
                if (!HasWall(*t)) {
                    continue;
                }
                const auto points = PointsOf(mesh, WedgeOn(*t));
                if (std::any_of(points.begin(), points.end(), [](const WedgePoint& p) { return !(p.volume > 0.0); })) {
                    fits = false;
                    for (const int n : *t) {
                        tooFar[static_cast<std::size_t>(n)] = true;
                    }
                }
            }
            if (fits) {
                return true;
            }
            for (std::size_t n = 0; n < size; ++n) {
                push_[n] *= tooFar[n] ? 0.8 : 1.0;
            }
        }
        return false;
    }

    /// Puts the new nodes at their places, and the middles of the edges that they pull along.
    void Place(const std::vector<std::size_t>& near) {
        auto& mesh = out_.mesh;
        for (std::size_t n = 0; n < mesh_.nodes.size(); ++n) {
            if (below_[n] < 0) {
                continue;
            }
            const Vec3 way = Times(depth_[n], push_[n]);
            mesh.nodes[static_cast<std::size_t>(below_[n])] = Plus(mesh_.nodes[n], way);
            if (halfway_[n] >= 0) {
                mesh.nodes[static_cast<std::size_t>(halfway_[n])] = Plus(mesh_.nodes[n], Times(way, 0.5));
            }
        }
        for (const std::size_t e : near) {
            const auto& before = mesh_.elements[e];
            for (std::size_t i = 0; i < 6; ++i) {
                const auto middle = static_cast<std::size_t>(before[4 + i]);
                Vec3 way;
                for (const std::size_t end : kEnds[i]) {
                    const auto n = static_cast<std::size_t>(before[end]);
                    way = Plus(way, below_[n] < 0 ? Vec3{} : Times(depth_[n], 0.5 * push_[n]));
                }
                const int inner = below_[middle];
                mesh.nodes[inner < 0 ? middle : static_cast<std::size_t>(inner)] = Plus(mesh_.nodes[middle], way);
            }
        }
    }

    /// The smallest volume that a corner or the middle of a curved tetrahedron has.
    [[nodiscard]] static double LeastVolume(const VolumeMesh& mesh, const VolumeMesh::Tetrahedron& e) {
        double least = std::numeric_limits<double>::max();
        for (std::size_t p = 0; p < 5; ++p) {
            std::array<double, 4> l{0.25, 0.25, 0.25, 0.25};
            if (p < 4) {
                l = {};
                l[p] = 1.0;
            }
            double slope[10][4]{};
            for (std::size_t i = 0; i < 4; ++i) {
                slope[i][i] = 4.0 * l[i] - 1.0;
            }
            for (std::size_t i = 0; i < 6; ++i) {
                slope[4 + i][kEnds[i][0]] = 4.0 * l[kEnds[i][1]];
                slope[4 + i][kEnds[i][1]] = 4.0 * l[kEnds[i][0]];
            }
            Vec3 d[3];
            for (std::size_t n = 0; n < 10; ++n) {
                for (std::size_t k = 0; k < 3; ++k) {
                    d[k] = Plus(d[k], Times(mesh.nodes[static_cast<std::size_t>(e[n])], slope[n][k + 1] - slope[n][0]));
                }
            }
            least = std::min(least, Dot(Cross(d[0], d[1]), d[2]) / 6.0);
        }
        return least;
    }

    /// Finds how much of each tetrahedron lies in the walls, by places that are spread in it.
    void FindSolid() {
        constexpr int kParts = 5;
        const auto& mesh = out_.mesh;
        out_.solid.assign(mesh.elements.size(), 0.0);
        std::vector<std::array<double, 4>> spread;
        for (int i = 0; i < kParts; ++i) {
            for (int j = 0; i + j < kParts; ++j) {
                for (int k = 0; i + j + k < kParts; ++k) {
                    const double a = (i + 0.25) / kParts;
                    const double b = (j + 0.25) / kParts;
                    const double c = (k + 0.25) / kParts;
                    spread.push_back({a, b, c, 1.0 - a - b - c});
                }
            }
        }
        // The walls in their full depth, as three tetrahedra below each triangle
        BoxGrid grid(CellSize());
        std::vector<std::array<Vec3, 4>> walls;
        for (const auto* t : triangles_) {
            if (!HasWall(*t)) {
                continue;
            }
            std::array<Vec3, 6> corner;
            for (std::size_t i = 0; i < 3; ++i) {
                const auto n = static_cast<std::size_t>((*t)[i]);
                corner[i] = mesh_.nodes[n];
                corner[3 + i] = Plus(corner[i], depth_[n]);
            }
            constexpr std::size_t parts[3][4] = {{0, 1, 2, 3}, {1, 2, 3, 4}, {2, 3, 4, 5}};
            for (const auto& part : parts) {
                Box box;
                for (const std::size_t i : part) {
                    box.Add(corner[i]);
                }
                grid.Add(static_cast<int>(walls.size()), box.low, box.high);
                walls.push_back({corner[part[0]], corner[part[1]], corner[part[2]], corner[part[3]]});
            }
        }
        for (std::size_t e = 0; e < mesh.elements.size(); ++e) {
            const auto corner = [&](std::size_t i) { return mesh.nodes[static_cast<std::size_t>(mesh.elements[e][i])]; };
            const Box around = BoxOf(mesh, mesh.elements[e]);
            const auto near = grid.Near(around.low, around.high);
            if (near.empty()) {
                continue;
            }
            int hits = 0;
            for (const auto& l : spread) {
                Vec3 at;
                for (std::size_t i = 0; i < 4; ++i) {
                    at = Plus(at, Times(corner(i), l[i]));
                }
                hits += std::any_of(near.begin(), near.end(), [&](int id) {
                    const auto shares = SharesAt(walls[static_cast<std::size_t>(id)], at);
                    return shares && LowestOf(*shares) > -1.0e-3;
                }) ? 1 : 0;
            }
            out_.solid[e] = static_cast<double>(hits) / static_cast<double>(spread.size());
        }
    }

    const VolumeMesh& mesh_;
    const std::function<double(const Vec3&)>& thickness_;
    BoxGrid surface_;
    std::vector<const VolumeMesh::Triangle*> triangles_;
    std::vector<Vec3> depth_;   // From each node of the surface to the inner side of the wall
    std::vector<double> push_;  // The share of it that the tetrahedra can follow
    std::vector<int> below_;    // The new node below each one of the surface, or -1
    std::vector<int> halfway_;  // And the one between them, for corners
    PrintMesh out_;
};

} // namespace

PrintMesh MakePrintMesh(const VolumeMesh& body, const std::function<double(const Vec3& normal)>& thickness) {
    return Maker(body, thickness).Make();
}

Vec3 MiddleOf(const VolumeMesh& mesh, const VolumeMesh::Tetrahedron& element) {
    Vec3 middle;
    for (std::size_t i = 0; i < 4; ++i) {
        middle = Plus(middle, Times(mesh.nodes[static_cast<std::size_t>(element[i])], 0.25));
    }
    return middle;
}

WedgePoint PointAt(const VolumeMesh& mesh, const PrintMesh::Wedge& wedge, const std::array<double, 3>& l, double z) {
    constexpr double slope[3][2] = {{-1, -1}, {1, 0}, {0, 1}};
    WedgePoint point;
    std::array<std::array<double, 3>, 15> along{}; // Of each shape in the coordinates of the wedge
    Vec3 d[3];
    const auto add = [&](std::size_t i, double shape, double du, double dv, double dz) {
        const Vec3& at = mesh.nodes[static_cast<std::size_t>(wedge[i])];
        point.shape[i] = shape;
        along[i] = {du, dv, dz};
        d[0] = Plus(d[0], Times(at, du));
        d[1] = Plus(d[1], Times(at, dv));
        d[2] = Plus(d[2], Times(at, dz));
    };
    for (std::size_t side = 0; side < 2; ++side) {
        const double s = side == 0 ? -1.0 : 1.0;
        const double half = 0.5 * (1.0 + s * z);
        for (std::size_t i = 0; i < 3; ++i) {
            // A corner: L (2 L - 1) (1 + s z) / 2 - L (1 - z^2) / 2
            const double across = (4.0 * l[i] - 1.0) * half - 0.5 * (1.0 - z * z);
            add(3 * side + i, l[i] * (2.0 * l[i] - 1.0) * half - 0.5 * l[i] * (1.0 - z * z), across * slope[i][0],
                across * slope[i][1], 0.5 * s * l[i] * (2.0 * l[i] - 1.0) + l[i] * z);
            const std::size_t k = (i + 1) % 3;
            add(6 + 3 * side + i, 4.0 * l[i] * l[k] * half, 4.0 * half * (l[i] * slope[k][0] + l[k] * slope[i][0]),
                4.0 * half * (l[i] * slope[k][1] + l[k] * slope[i][1]), 2.0 * s * l[i] * l[k]);
        }
    }
    for (std::size_t i = 0; i < 3; ++i) {
        add(12 + i, l[i] * (1.0 - z * z), slope[i][0] * (1.0 - z * z), slope[i][1] * (1.0 - z * z), -2.0 * z * l[i]);
    }
    const double volume = Dot(Cross(d[0], d[1]), d[2]);
    const Vec3 back[3] = {Times(Cross(d[1], d[2]), 1.0 / volume), Times(Cross(d[2], d[0]), 1.0 / volume),
                          Times(Cross(d[0], d[1]), 1.0 / volume)};
    for (std::size_t i = 0; i < 15; ++i) {
        point.slope[i] = Plus(Plus(Times(back[0], along[i][0]), Times(back[1], along[i][1])), Times(back[2], along[i][2]));
    }
    point.volume = volume;
    return point;
}

std::array<WedgePoint, 9> PointsOf(const VolumeMesh& mesh, const PrintMesh::Wedge& wedge) {
    constexpr double heights[3] = {-0.774596669241483, 0.0, 0.774596669241483};
    constexpr double weights[3] = {5.0 / 9.0, 8.0 / 9.0, 5.0 / 9.0};
    std::array<WedgePoint, 9> out;
    for (std::size_t i = 0; i < 9; ++i) {
        std::array<double, 3> l{1.0 / 6.0, 1.0 / 6.0, 1.0 / 6.0};
        l[i % 3] = 2.0 / 3.0;
        out[i] = PointAt(mesh, wedge, l, heights[i / 3]);
        out[i].volume *= weights[i / 3] / 6.0;
    }
    return out;
}

} // namespace spark3d::simulation
