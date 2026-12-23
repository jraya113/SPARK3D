#include "contact_search.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <set>
#include <unordered_map>

namespace spark3d::simulation {

namespace {

using meshing::VolumeMesh;

constexpr double kUsualGap = 0.1;     // mm, the most that is chosen without asking
constexpr double kGapOfSize = 0.002;  // The same, compared with the size of the smaller part
constexpr double kChord = 0.01;       // How far curved triangles may be from the exact surface, compared with their edges
constexpr double kFacing = -0.5;      // The normals of two surfaces that touch point against each other

struct Box {
    Vec3 low{1.0e300, 1.0e300, 1.0e300};
    Vec3 high{-1.0e300, -1.0e300, -1.0e300};

    void Take(const Vec3& p, double margin = 0.0) {
        low = {std::min(low.x, p.x - margin), std::min(low.y, p.y - margin), std::min(low.z, p.z - margin)};
        high = {std::max(high.x, p.x + margin), std::max(high.y, p.y + margin), std::max(high.z, p.z + margin)};
    }
    [[nodiscard]] bool Holds(const Vec3& p) const {
        return p.x >= low.x && p.y >= low.y && p.z >= low.z && p.x <= high.x && p.y <= high.y && p.z <= high.z;
    }
    [[nodiscard]] bool Meets(const Box& o, double margin) const {
        return low.x - margin <= o.high.x && o.low.x - margin <= high.x && low.y - margin <= o.high.y &&
               o.low.y - margin <= high.y && low.z - margin <= o.high.z && o.low.z - margin <= high.z;
    }
};

struct Place {
    std::array<double, 6> shape{};
    Vec3 normal;
    double distance = std::numeric_limits<double>::max();
};

/// The place of a curved triangle that is closest to a point.
Place ClosestIn(const VolumeMesh& mesh, const VolumeMesh::Triangle& t, const Vec3& p) {
    double u = 1.0 / 3.0;
    double v = 1.0 / 3.0;
    Place out;
    for (int round = 0; round < 12; ++round) {
        const double l = 1.0 - u - v;
        out.shape = {l * (2 * l - 1), u * (2 * u - 1), v * (2 * v - 1), 4 * l * u, 4 * u * v, 4 * v * l};
        const double du[6] = {1 - 4 * l, 4 * u - 1, 0, 4 * (l - u), 4 * v, -4 * v};
        const double dv[6] = {1 - 4 * l, 0, 4 * v - 1, -4 * u, 4 * u, 4 * (l - v)};
        Vec3 at;
        Vec3 a;
        Vec3 b;
        for (std::size_t i = 0; i < 6; ++i) {
            const Vec3& node = mesh.nodes[static_cast<std::size_t>(t[i])];
            at = Plus(at, Times(node, out.shape[i]));
            a = Plus(a, Times(node, du[i]));
            b = Plus(b, Times(node, dv[i]));
        }
        const Vec3 off = Minus(p, at);
        out.normal = Unit(Cross(a, b));
        out.distance = Length(off);
        const double aa = Dot(a, a);
        const double ab = Dot(a, b);
        const double bb = Dot(b, b);
        const double det = aa * bb - ab * ab;
        if (!(det > 0.0)) {
            break;
        }
        double nextU = u + (bb * Dot(a, off) - ab * Dot(b, off)) / det;
        double nextV = v + (aa * Dot(b, off) - ab * Dot(a, off)) / det;
        if (nextU < 0.0) { // Beside the triangle: the closest place of the edge
            nextU = 0.0;
            nextV = v + (Dot(b, off) + u * ab) / bb;
        } else if (nextV < 0.0) {
            nextV = 0.0;
            nextU = u + (Dot(a, off) + v * ab) / aa;
        } else if (nextU + nextV > 1.0) {
            const Vec3 edge = Minus(b, a);
            const double s = 0.5 * (nextV - nextU + 1.0);
            const Vec3 to = Minus(off, Plus(Times(a, 1.0 - s - u), Times(b, s - v)));
            nextV = s + Dot(edge, to) / Dot(edge, edge);
            nextU = 1.0 - nextV;
        }
        nextU = std::clamp(nextU, 0.0, 1.0);
        nextV = std::clamp(nextV, 0.0, 1.0 - nextU);
        const double change = std::abs(nextU - u) + std::abs(nextV - v);
        u = nextU;
        v = nextV;
        if (change < 1.0e-10) {
            break;
        }
    }
    return out;
}

/// The triangles on the surface of a part, sorted into boxes of the space.
class Surface {
public:
    Surface(const VolumeMesh& mesh, const MeshPart& part) : mesh_(mesh) {
        double sum = 0.0;
        std::size_t count = 0;
        for (std::size_t f = part.faces.begin; f < part.faces.end; ++f) {
            for (const auto& t : mesh.faces[f].triangles) {
                sum += Length(Minus(At(t[1]), At(t[0]))) + Length(Minus(At(t[2]), At(t[1]))) + Length(Minus(At(t[0]), At(t[2])));
                count += 3;
            }
        }
        edge = count > 0 ? sum / static_cast<double>(count) : 1.0;
        for (std::size_t n = part.nodes.begin; n < part.nodes.end; ++n) {
            box.Take(mesh.nodes[n]);
        }
    }

    /// Only the triangles that reach into this box.
    void Sort(const MeshPart& part, const Box& where, double margin) {
        cells_.clear();
        margin_ = margin;
        size_ = std::max(1.5 * edge, margin); // A wide gap must not put each triangle into countless cells.
        for (std::size_t f = part.faces.begin; f < part.faces.end; ++f) {
            for (const auto& t : mesh_.faces[f].triangles) {
                Box own;
                for (const int n : t) {
                    own.Take(At(n), margin);
                }
                if (!own.Meets(where, 0.0)) {
                    continue;
                }
                const auto low = CellOf(own.low);
                const auto high = CellOf(own.high);
                for (auto x = low[0]; x <= high[0]; ++x) {
                    for (auto y = low[1]; y <= high[1]; ++y) {
                        for (auto z = low[2]; z <= high[2]; ++z) {
                            cells_[KeyOf(x, y, z)].push_back({&t, static_cast<int>(f), own});
                        }
                    }
                }
            }
        }
    }

    struct Hit {
        Place place;
        const VolumeMesh::Triangle* triangle = nullptr;
        int face = -1;
    };
    /// The nearest place whose normal points against one of these.
    [[nodiscard]] Hit Nearest(const Vec3& p, const Vec3& normal) const {
        Hit best;
        const auto cell = CellOf(p);
        const auto it = cells_.find(KeyOf(cell[0], cell[1], cell[2]));
        if (it == cells_.end()) {
            return best;
        }
        for (const auto& entry : it->second) {
            if (!entry.box.Holds(p)) {
                continue;
            }
            const auto place = ClosestIn(mesh_, *entry.triangle, p);
            if (place.distance <= margin_ && place.distance < best.place.distance && Dot(place.normal, normal) < kFacing) {
                best = {place, entry.triangle, entry.face};
            }
        }
        return best;
    }

    double edge = 1.0;
    Box box;

private:
    struct Entry {
        const VolumeMesh::Triangle* triangle;
        int face;
        Box box;
    };
    using Cell = std::array<std::int64_t, 3>;

    [[nodiscard]] const Vec3& At(int node) const { return mesh_.nodes[static_cast<std::size_t>(node)]; }
    [[nodiscard]] Cell CellOf(const Vec3& p) const {
        return {static_cast<std::int64_t>(std::floor((p.x - box.low.x) / size_)), static_cast<std::int64_t>(std::floor((p.y - box.low.y) / size_)),
                static_cast<std::int64_t>(std::floor((p.z - box.low.z) / size_))};
    }
    static std::int64_t KeyOf(std::int64_t x, std::int64_t y, std::int64_t z) {
        constexpr std::int64_t kRange = std::int64_t{1} << 20;
        return ((x + kRange / 2) * kRange + y + kRange / 2) * kRange + z + kRange / 2;
    }

    const VolumeMesh& mesh_;
    double margin_ = 0.0;
    double size_ = 1.0; // Of a cell
    std::unordered_map<std::int64_t, std::vector<Entry>> cells_;
};

} // namespace

std::vector<TouchingParts> FindTouchingParts(const VolumeMesh& mesh, const std::vector<MeshPart>& parts, double gap) {
    std::vector<TouchingParts> out;
    std::vector<Surface> surfaces;
    std::vector<double> scores; // Large for coarse and big parts, which lead
    for (const auto& part : parts) {
        const auto& s = surfaces.emplace_back(mesh, part);
        scores.push_back(s.edge * std::cbrt(Length(Minus(s.box.high, s.box.low))));
    }
    std::vector<std::size_t> order(parts.size());
    for (std::size_t i = 0; i < order.size(); ++i) {
        order[i] = i;
    }
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return scores[a] < scores[b]; });
    for (std::size_t i = 0; i < order.size(); ++i) {
        const auto& follower = parts[order[i]];
        const auto& own = surfaces[order[i]];
        for (std::size_t k = i + 1; k < order.size(); ++k) {
            const auto& leader = parts[order[k]];
            auto& other = surfaces[order[k]];
            const double size = std::min(Length(Minus(own.box.high, own.box.low)), Length(Minus(other.box.high, other.box.low)));
            const double closeEnough = (gap > 0.0 ? gap : std::min(kUsualGap, kGapOfSize * size)) + kChord * std::max(own.edge, other.edge);
            if (!own.box.Meets(other.box, closeEnough)) {
                continue;
            }
            other.Sort(leader, own.box, closeEnough);
            TouchingParts pair;
            pair.follower = order[i];
            pair.leader = order[k];
            pair.edge = other.edge;
            std::unordered_map<int, std::pair<double, std::size_t>> found; // The best place of a node on several faces
            std::set<int> leaderFaces;
            for (std::size_t f = follower.faces.begin; f < follower.faces.end; ++f) {
                const auto& face = mesh.faces[f];
                bool touches = false;
                for (std::size_t n = 0; n < face.nodes.size(); ++n) {
                    const auto hit = other.Nearest(mesh.nodes[static_cast<std::size_t>(face.nodes[n])], face.normals[n]);
                    if (!hit.triangle) {
                        continue;
                    }
                    touches = true;
                    leaderFaces.insert(hit.face);
                    const TouchingNode entry{face.nodes[n], hit.triangle, hit.place.shape, hit.place.normal};
                    const auto [it, isNew] = found.try_emplace(face.nodes[n], hit.place.distance, pair.nodes.size());
                    if (isNew) {
                        pair.nodes.push_back(entry);
                    } else if (hit.place.distance < it->second.first) {
                        it->second.first = hit.place.distance;
                        pair.nodes[it->second.second] = entry;
                    }
                }
                if (touches) {
                    pair.followerFaces.push_back(static_cast<int>(f));
                }
            }
            if (pair.nodes.empty()) {
                continue;
            }
            pair.leaderFaces.assign(leaderFaces.begin(), leaderFaces.end());
            out.push_back(std::move(pair));
        }
    }
    return out;
}

} // namespace spark3d::simulation
