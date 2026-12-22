#include "spark3d/simulation/flow_case.hpp"

#include "vec.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <unordered_map>
#include <utility>

namespace spark3d::simulation {

namespace {

using meshing::VolumeMesh;
using Triangle = std::array<int, 3>;
using Cell = std::vector<std::array<int, 4>>; // Faces seen from outside, with -1 behind three corners

struct Key {
    std::array<int, 4> nodes;
    friend bool operator==(const Key&, const Key&) = default;
};
struct KeyHash {
    std::size_t operator()(const Key& k) const {
        std::size_t h = 0;
        for (const int n : k.nodes) {
            h = h * 1000003U + static_cast<std::size_t>(n + 1);
        }
        return h;
    }
};
Key KeyOf(std::array<int, 4> nodes) {
    std::sort(nodes.begin(), nodes.end());
    return {nodes};
}
Key KeyOf(const Triangle& t) {
    return KeyOf({t[0], t[1], t[2], -1});
}

double Volume(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d) {
    return Dot(Cross(Minus(b, a), Minus(c, a)), Minus(d, a)) / 6.0;
}

/// How far each node on a wall moves into the fluid to make room for the prisms.
std::vector<Vec3> MoveOffWalls(
    const std::vector<Vec3>& nodes, const std::vector<std::array<int, 4>>& tets, const std::vector<Triangle>& walls,
    const std::vector<std::vector<Triangle>>& openings, double thickness) {
    const auto at = [&nodes](int n) { return nodes[static_cast<std::size_t>(n)]; };
    std::vector<Vec3> moves(nodes.size());
    std::vector<std::vector<Vec3>> normals(nodes.size()); // Of the wall triangles at each node
    std::vector<double> edges(nodes.size(), 0.0);
    for (const auto& t : walls) {
        const Vec3 normal = Unit(Cross(Minus(at(t[1]), at(t[0])), Minus(at(t[2]), at(t[0]))));
        for (std::size_t k = 0; k < 3; ++k) {
            const auto n = static_cast<std::size_t>(t[k]);
            normals[n].push_back(normal);
            edges[n] += 0.5 * (Length(Minus(at(t[(k + 1) % 3]), at(t[k]))) + Length(Minus(at(t[(k + 2) % 3]), at(t[k]))));
        }
    }
    std::vector<Vec3> flat(nodes.size()); // Normal of the opening at each node on its rim
    for (const auto& patch : openings) {
        for (const auto& t : patch) {
            const Vec3 normal = Unit(Cross(Minus(at(t[1]), at(t[0])), Minus(at(t[2]), at(t[0]))));
            for (const int n : t) {
                flat[static_cast<std::size_t>(n)] = normal;
            }
        }
    }
    for (std::size_t n = 0; n < nodes.size(); ++n) {
        if (normals[n].empty()) {
            continue;
        }
        // A direction that leads away from all the walls that meet here. Weighting by the opposite of
        // how well each is served keeps it from favoring the wall with the most triangles.
        Vec3 inward;
        for (int pass = 0; pass < 20; ++pass) {
            const Vec3* worst = nullptr;
            double least = 2.0;
            for (const auto& normal : normals[n]) {
                if (const double d = -Dot(Unit(inward), normal); d < least) {
                    least = d;
                    worst = &normal;
                }
            }
            inward = Minus(inward, Times(*worst, 1.0 / (1.0 + pass)));
        }
        inward = Minus(inward, Times(flat[n], Dot(inward, flat[n]))); // Stays in the opening
        inward = Unit(inward);
        double least = 1.0;
        for (const auto& normal : normals[n]) {
            least = std::min(least, -Dot(inward, normal));
        }
        if (least < 0.05) {
            continue; // Too sharp for prisms
        }
        const double size = edges[n] / static_cast<double>(normals[n].size());
        moves[n] = Times(inward, thickness * size / std::max(least, 0.5));
    }
    // Move less where the tetrahedra behind would get too flat.
    for (int pass = 0; pass < 30; ++pass) {
        std::vector<bool> less(nodes.size(), false);
        bool any = false;
        for (const auto& t : tets) {
            const auto p = [&](std::size_t k) { return Plus(at(t[k]), moves[static_cast<std::size_t>(t[k])]); };
            const double before = Volume(at(t[0]), at(t[1]), at(t[2]), at(t[3]));
            if (Volume(p(0), p(1), p(2), p(3)) < 0.35 * before) {
                any = true;
                for (const int n : t) {
                    less[static_cast<std::size_t>(n)] = true;
                }
            }
        }
        if (!any) {
            break;
        }
        for (std::size_t n = 0; n < nodes.size(); ++n) {
            if (less[n]) {
                moves[n] = pass < 25 ? Times(moves[n], 0.7) : Vec3{};
            }
        }
    }
    return moves;
}

/// Cuts a prism into three tetrahedra. The corner with the lowest number decides the diagonals, so
/// that neighbours cut the side they share in the same way.
void SplitPrism(const Triangle& low, const Triangle& high, std::vector<std::array<int, 4>>& out) {
    std::array<int, 6> v{low[0], low[1], low[2], high[0], high[1], high[2]};
    const auto first = static_cast<std::size_t>(std::min_element(v.begin(), v.end()) - v.begin());
    constexpr std::size_t turn[6][6] = {{0, 1, 2, 3, 4, 5}, {1, 2, 0, 4, 5, 3}, {2, 0, 1, 5, 3, 4},
                                        {3, 5, 4, 0, 2, 1}, {4, 3, 5, 1, 0, 2}, {5, 4, 3, 2, 1, 0}};
    std::array<int, 6> w{};
    for (std::size_t i = 0; i < 6; ++i) {
        w[i] = v[turn[first][i]];
    }
    out.push_back({w[0], w[3], w[4], w[5]});
    if (std::min(w[1], w[5]) < std::min(w[2], w[4])) {
        out.push_back({w[0], w[1], w[2], w[5]});
        out.push_back({w[0], w[1], w[5], w[4]});
    } else {
        out.push_back({w[0], w[1], w[2], w[4]});
        out.push_back({w[0], w[4], w[2], w[5]});
    }
}

} // namespace

kernel::Result<FlowMesh> BuildFlowMesh(const VolumeMesh& mesh, const FlowSpace& space, const FlowLayers& layers) {
    using Out = kernel::Result<FlowMesh>;
    if (mesh.faces.size() != space.faces.size()) {
        return Out::Failure("The mesh does not fit the space of the fluid");
    }
    FlowMesh out;
    // Only the corners of the tetrahedra. Those on walls come first, and keep their place there.
    std::vector<int> numbers(mesh.nodes.size(), -1);
    const auto number = [&](int n) {
        auto& at = numbers[static_cast<std::size_t>(n)];
        if (at < 0) {
            at = static_cast<int>(out.nodes.size());
            out.nodes.push_back(mesh.nodes[static_cast<std::size_t>(n)]);
        }
        return at;
    };
    std::map<std::pair<FlowBoundary, int>, std::size_t> patchOf;
    std::vector<Triangle> walls;
    for (std::size_t f = 0; f < mesh.faces.size(); ++f) {
        const auto& face = space.faces[f];
        const auto [it, isNew] = patchOf.try_emplace({face.kind, face.loadId}, out.patches.size());
        if (isNew) {
            FlowMesh::Patch patch;
            patch.kind = face.kind;
            patch.loadId = face.loadId;
            switch (face.kind) {
            case FlowBoundary::Wall: patch.name = "walls"; break;
            case FlowBoundary::Opening: patch.name = "opening" + std::to_string(face.loadId); break;
            case FlowBoundary::Upwind: patch.name = "upwind"; break;
            case FlowBoundary::Downwind: patch.name = "downwind"; break;
            case FlowBoundary::Side: patch.name = "sides"; break;
            }
            out.patches.push_back(std::move(patch));
        }
        auto& patch = out.patches[it->second];
        for (const auto& t : mesh.faces[f].triangles) {
            const Triangle corners{number(t[0]), number(t[1]), number(t[2])};
            const auto p = [&](std::size_t k) { return out.nodes[static_cast<std::size_t>(corners[k])]; };
            patch.size += 0.5 * Length(Cross(Minus(p(1), p(0)), Minus(p(2), p(0))));
            patch.triangles.push_back(corners);
        }
    }
    std::vector<std::vector<Triangle>> flats;
    for (const auto& patch : out.patches) {
        if (patch.kind == FlowBoundary::Wall) {
            walls = patch.triangles;
        } else {
            flats.push_back(patch.triangles);
        }
    }
    std::vector<std::array<int, 4>> tets;
    tets.reserve(mesh.elements.size());
    for (const auto& e : mesh.elements) {
        std::array<int, 4> t{number(e[0]), number(e[1]), number(e[2]), number(e[3])};
        const auto p = [&](std::size_t k) { return out.nodes[static_cast<std::size_t>(t[k])]; };
        if (Volume(p(0), p(1), p(2), p(3)) < 0.0) {
            std::swap(t[2], t[3]);
        }
        tets.push_back(t);
    }

    // The wall nodes stay, and copies of them farther in become the corners of the tetrahedra.
    const auto count = static_cast<std::size_t>(std::max(0, layers.count));
    out.layers = count;
    std::vector<std::vector<int>> above(count + 1); // Node over each wall node, from the wall inward
    if (count > 0) {
        const auto moves = MoveOffWalls(out.nodes, tets, walls, flats, layers.thickness);
        const std::size_t corners = out.nodes.size();
        for (auto& level : above) {
            level.resize(corners);
            for (std::size_t n = 0; n < corners; ++n) {
                level[n] = static_cast<int>(n);
            }
        }
        const double whole = (std::pow(layers.growth, static_cast<double>(count)) - 1.0) / (layers.growth - 1.0);
        for (std::size_t n = 0; n < corners; ++n) {
            if (Length(moves[n]) <= 0.0) {
                continue;
            }
            for (std::size_t level = 1; level <= count; ++level) {
                const double part = (std::pow(layers.growth, static_cast<double>(level)) - 1.0) / (layers.growth - 1.0) / whole;
                above[level][n] = static_cast<int>(out.nodes.size());
                out.nodes.push_back(Plus(out.nodes[n], Times(moves[n], part)));
            }
        }
        for (auto& t : tets) {
            for (int& n : t) {
                n = above[count][static_cast<std::size_t>(n)];
            }
        }
    }

    std::vector<Cell> cells;
    cells.reserve(tets.size() + walls.size() * count);
    for (const auto& t : tets) {
        cells.push_back({{t[0], t[2], t[1], -1}, {t[0], t[1], t[3], -1}, {t[1], t[2], t[3], -1}, {t[0], t[3], t[2], -1}});
        out.cellOf.push_back(static_cast<int>(out.tetrahedra.size()));
        out.tetrahedra.push_back(t);
    }
    // Which patch the outside faces belong to, by their corners.
    std::unordered_map<Key, std::size_t, KeyHash> outside;
    std::map<std::pair<int, int>, std::size_t> rims; // Edges of the patches that are not walls
    for (std::size_t i = 0; i < out.patches.size(); ++i) {
        for (const auto& t : out.patches[i].triangles) {
            const bool wall = out.patches[i].kind == FlowBoundary::Wall;
            const auto top = [&](int n) { return wall || count == 0 ? n : above[count][static_cast<std::size_t>(n)]; };
            outside.emplace(KeyOf(Triangle{top(t[0]), top(t[1]), top(t[2])}), i);
            for (std::size_t k = 0; k < 3 && !wall; ++k) {
                rims.emplace(std::minmax(t[k], t[(k + 1) % 3]), i);
            }
        }
    }
    for (std::size_t level = 0; level < count; ++level) {
        for (const auto& t : walls) {
            // Seen from inside the fluid, the corners of a wall run the other way.
            const Triangle wall{t[0], t[2], t[1]};
            Triangle low{};
            Triangle high{};
            int moved = 0;
            for (std::size_t k = 0; k < 3; ++k) {
                low[k] = above[level][static_cast<std::size_t>(wall[k])];
                high[k] = above[level + 1][static_cast<std::size_t>(wall[k])];
                moved += low[k] != high[k] ? 1 : 0;
            }
            if (moved == 0) {
                continue;
            }
            Cell cell{{low[0], low[2], low[1], -1}, {high[0], high[1], high[2], -1}};
            for (std::size_t k = 0; k < 3; ++k) {
                const std::size_t next = (k + 1) % 3;
                std::array<int, 4> side{low[k], low[next], high[next], high[k]};
                if (low[k] == high[k] && low[next] == high[next]) {
                    continue;
                }
                if (low[k] == high[k]) {
                    side = {low[k], low[next], high[next], -1};
                } else if (low[next] == high[next]) {
                    side = {low[k], low[next], high[k], -1};
                }
                cell.push_back(side);
                if (const auto rim = rims.find(std::minmax(wall[k], wall[next])); rim != rims.end()) {
                    outside.emplace(KeyOf(side), rim->second);
                }
            }
            const int id = static_cast<int>(cells.size());
            std::vector<std::array<int, 4>> parts;
            SplitPrism(low, high, parts);
            for (const auto& part : parts) {
                const bool flat = part[0] == part[1] || part[0] == part[2] || part[0] == part[3] || part[1] == part[2] ||
                                  part[1] == part[3] || part[2] == part[3];
                if (!flat) {
                    out.tetrahedra.push_back(part);
                    out.cellOf.push_back(id);
                }
            }
            cells.push_back(std::move(cell));
        }
    }
    out.cellCount = cells.size();

    // Join the faces that two cells share.
    std::unordered_map<Key, FlowMesh::Face, KeyHash> open;
    std::vector<FlowMesh::Face> between;
    for (std::size_t c = 0; c < cells.size(); ++c) {
        for (const auto& nodes : cells[c]) {
            const auto key = KeyOf(nodes);
            if (const auto it = open.find(key); it != open.end()) {
                it->second.neighbour = static_cast<int>(c);
                between.push_back(it->second);
                open.erase(it);
            } else {
                open.emplace(key, FlowMesh::Face{nodes, static_cast<int>(c), -1});
            }
        }
    }
    const auto byCells = [](const FlowMesh::Face& a, const FlowMesh::Face& b) {
        return std::pair(a.owner, a.neighbour) < std::pair(b.owner, b.neighbour);
    };
    std::sort(between.begin(), between.end(), byCells);
    std::vector<std::vector<FlowMesh::Face>> edge(out.patches.size());
    for (const auto& [key, face] : open) {
        const auto it = outside.find(key);
        if (it == outside.end()) {
            return Out::Failure("The mesh of the fluid has a gap. Try another element size");
        }
        edge[it->second].push_back(face);
    }
    out.faces = std::move(between);
    for (std::size_t i = 0; i < edge.size(); ++i) {
        std::sort(edge[i].begin(), edge[i].end(), [](const auto& a, const auto& b) {
            return std::pair(a.owner, a.nodes) < std::pair(b.owner, b.nodes);
        });
        out.patches[i].firstFace = out.faces.size();
        out.patches[i].faceCount = edge[i].size();
        out.faces.insert(out.faces.end(), edge[i].begin(), edge[i].end());
    }
    return Out::Success(std::move(out));
}

} // namespace spark3d::simulation
