#include "mesh_cut.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <memory>
#include <tuple>
#include <utility>
#include <vector>

namespace spark3d::bim {

namespace {

constexpr double kFlat = 1.0e-6;          // Meters. Points this close to a plane lie on it.
constexpr std::size_t kMostTriangles = 3000; // Of each shape. The time grows with their square.
constexpr double kFarthest = 1.0e8;       // Meters. Farther out, points can't be told apart well enough.
constexpr std::size_t kMostPieces = 200'000;

Vec3 Minus(const Vec3& a, const Vec3& b) {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

struct Plane {
    Vec3 normal;
    double offset = 0.0;

    [[nodiscard]] double Above(const Vec3& p) const { return Dot(normal, p) - offset; }
};

/// A flat piece with straight edges and no dents
struct Piece {
    std::vector<Vec3> corners;
    Plane plane;
    std::size_t from = 0; // The triangle that it is a part of
};

std::vector<Piece> PiecesOf(const ElementMesh& mesh) {
    std::vector<Piece> pieces;
    for (std::size_t i = 0; i < mesh.triangles.size(); ++i) {
        const auto& t = mesh.triangles[i];
        const Vec3& a = mesh.points[t[0]];
        const Vec3& b = mesh.points[t[1]];
        const Vec3& c = mesh.points[t[2]];
        const Vec3 normal = Cross(Minus(b, a), Minus(c, a));
        const double length = std::sqrt(Dot(normal, normal));
        if (length > kFlat * kFlat) {
            const Vec3 unit{normal.x / length, normal.y / length, normal.z / length};
            pieces.push_back({{a, b, c}, {unit, Dot(unit, a)}, i});
        }
    }
    return pieces;
}

struct Split {
    std::vector<Vec3> above;
    std::vector<Vec3> below;
    bool isAbove = false;
    bool isBelow = false;
};

Split SplitBy(const Plane& plane, const std::vector<Vec3>& corners) {
    Split split;
    std::vector<double> heights;
    for (const auto& p : corners) {
        heights.push_back(plane.Above(p));
        split.isAbove = split.isAbove || heights.back() > kFlat;
        split.isBelow = split.isBelow || heights.back() < -kFlat;
    }
    if (!split.isAbove || !split.isBelow) {
        return split;
    }
    for (std::size_t i = 0; i < corners.size(); ++i) {
        const std::size_t next = (i + 1) % corners.size();
        const double here = heights[i];
        const double there = heights[next];
        if (here >= -kFlat) {
            split.above.push_back(corners[i]);
        }
        if (here <= kFlat) {
            split.below.push_back(corners[i]);
        }
        if ((here > kFlat && there < -kFlat) || (here < -kFlat && there > kFlat)) {
            const double t = here / (here - there);
            const Vec3 way = Minus(corners[next], corners[i]);
            const Vec3 cut{corners[i].x + way.x * t, corners[i].y + way.y * t, corners[i].z + way.z * t};
            split.above.push_back(cut);
            split.below.push_back(cut);
        }
    }
    return split;
}

/// The space in a closed shape, divided by the planes of its faces
class Space {
public:
    explicit Space(const std::vector<Piece>& faces) {
        for (const auto& face : faces) {
            Add(face);
        }
    }

    [[nodiscard]] bool IsTooLarge() const { return tooLarge_; }

    /// The parts of the pieces that lie inside, or those outside. A piece on a face of the shape counts as outside,
    /// except that `skinIsInside` counts it as inside where both look the same way.
    [[nodiscard]] std::vector<Piece> PartsOf(std::vector<Piece> pieces, bool inside, bool skinIsInside) const {
        std::vector<Piece> found;
        std::vector<std::pair<int, Piece>> open;
        for (auto& piece : pieces) {
            open.emplace_back(0, std::move(piece));
        }
        while (!open.empty() && found.size() < kMostPieces) {
            auto [at, piece] = std::move(open.back());
            open.pop_back();
            if (at < 0) {
                if ((at == kInside) == inside && piece.corners.size() >= 3) {
                    found.push_back(std::move(piece));
                }
                continue;
            }
            const Node& node = nodes_[static_cast<std::size_t>(at)];
            Split split = SplitBy(node.plane, piece.corners);
            if (split.isAbove && split.isBelow) {
                open.emplace_back(node.above, Piece{std::move(split.above), piece.plane, piece.from});
                open.emplace_back(node.below, Piece{std::move(split.below), piece.plane, piece.from});
                continue;
            }
            bool above = split.isAbove;
            if (!split.isAbove && !split.isBelow) {
                above = !(skinIsInside && Dot(node.plane.normal, piece.plane.normal) > 0.0);
            }
            open.emplace_back(above ? node.above : node.below, std::move(piece));
        }
        return found;
    }

private:
    static constexpr int kOutside = -1;
    static constexpr int kInside = -2;

    struct Node {
        Plane plane;
        int above = kOutside;
        int below = kInside;
    };

    void Add(const Piece& face) {
        std::vector<std::pair<int, std::vector<Vec3>>> open;
        if (nodes_.empty()) {
            nodes_.push_back({face.plane});
            return;
        }
        open.emplace_back(0, face.corners);
        while (!open.empty()) {
            if (nodes_.size() > kMostPieces) {
                tooLarge_ = true;
                return;
            }
            const auto [at, corners] = std::move(open.back());
            open.pop_back();
            const Plane plane = nodes_[static_cast<std::size_t>(at)].plane;
            Split split = SplitBy(plane, corners);
            const bool both = split.isAbove && split.isBelow;
            if (split.isAbove) {
                Follow(at, true, both ? std::move(split.above) : corners, face.plane, open);
            }
            if (split.isBelow) {
                Follow(at, false, both ? std::move(split.below) : corners, face.plane, open);
            }
        }
    }

    void Follow(int at, bool above, std::vector<Vec3> corners, const Plane& plane, std::vector<std::pair<int, std::vector<Vec3>>>& open) {
        const auto index = static_cast<std::size_t>(at);
        const int next = above ? nodes_[index].above : nodes_[index].below;
        if (next >= 0) {
            open.emplace_back(next, std::move(corners));
            return;
        }
        (above ? nodes_[index].above : nodes_[index].below) = static_cast<int>(nodes_.size());
        nodes_.push_back({plane});
    }

    std::vector<Node> nodes_;
    bool tooLarge_ = false;
};

double VolumeOf(const ElementMesh& mesh) {
    double sum = 0.0;
    for (const auto& t : mesh.triangles) {
        const Vec3& start = mesh.points.front();
        sum += Dot(Minus(mesh.points[t[0]], start), Cross(Minus(mesh.points[t[1]], start), Minus(mesh.points[t[2]], start))) / 6.0;
    }
    return sum;
}

Aabb3 BoxAround(const std::vector<Vec3>& points) {
    Aabb3 box{points.front(), points.front()};
    for (const auto& p : points) {
        box.min = {std::min(box.min.x, p.x), std::min(box.min.y, p.y), std::min(box.min.z, p.z)};
        box.max = {std::max(box.max.x, p.x), std::max(box.max.y, p.y), std::max(box.max.z, p.z)};
    }
    return box;
}

bool IsUsable(const std::vector<Vec3>& points) {
    return std::all_of(points.begin(), points.end(), [](const Vec3& p) {
        return std::abs(p.x) <= kFarthest && std::abs(p.y) <= kFarthest && std::abs(p.z) <= kFarthest;
    });
}

bool Touch(const Aabb3& a, const Aabb3& b) {
    return a.min.x <= b.max.x + kFlat && b.min.x <= a.max.x + kFlat && a.min.y <= b.max.y + kFlat && b.min.y <= a.max.y + kFlat &&
           a.min.z <= b.max.z + kFlat && b.min.z <= a.max.z + kFlat;
}

/// Puts pieces together to a mesh again, with the colors of the triangles that they come from.
class Joiner {
public:
    explicit Joiner(const ElementMesh& colors) : colors_(colors) {}

    void Add(const Piece& piece, bool turned) {
        for (std::size_t i = 2; i < piece.corners.size(); ++i) {
            const auto a = IndexOf(piece.corners[0]);
            const auto b = IndexOf(piece.corners[turned ? i : i - 1]);
            const auto c = IndexOf(piece.corners[turned ? i - 1 : i]);
            if (a != b && b != c && a != c) {
                SetColor(piece.from);
                mesh_.triangles.push_back({a, b, c});
            }
        }
    }

    [[nodiscard]] ElementMesh Take() { return std::move(mesh_); }

private:
    std::uint32_t IndexOf(const Vec3& p) {
        const auto key = std::tuple(std::llround(p.x / kFlat), std::llround(p.y / kFlat), std::llround(p.z / kFlat));
        const auto [found, isNew] = indices_.try_emplace(key, static_cast<std::uint32_t>(mesh_.points.size()));
        if (isNew) {
            mesh_.points.push_back(p);
        }
        return found->second;
    }

    void SetColor(std::size_t triangle) {
        const auto after = std::upper_bound(colors_.colors.begin(), colors_.colors.end(), triangle,
                                            [](std::size_t value, const ColorRun& run) { return value < run.first; });
        if (after == colors_.colors.begin()) {
            return;
        }
        const auto run = static_cast<std::size_t>(after - colors_.colors.begin()) - 1;
        if (run != last_) {
            mesh_.colors.push_back({static_cast<std::uint32_t>(mesh_.triangles.size()), colors_.colors[run].color});
            last_ = run;
        }
    }

    const ElementMesh& colors_;
    ElementMesh mesh_;
    std::map<std::tuple<long long, long long, long long>, std::uint32_t> indices_;
    std::size_t last_ = std::numeric_limits<std::size_t>::max();
};

} // namespace

bool CutHole(ElementMesh& mesh, const ElementMesh& hole) {
    if (mesh.triangles.empty() || hole.triangles.empty()) {
        return true;
    }
    if (!IsUsable(hole.points) || !IsUsable(mesh.points)) {
        return false;
    }
    const Aabb3 around = BoxAround(hole.points);
    if (!Touch(BoxAround(mesh.points), around)) {
        return true;
    }
    if (mesh.triangles.size() > kMostTriangles || hole.triangles.size() > kMostTriangles) {
        return false;
    }
    std::vector<Piece> near;
    std::vector<Piece> far;
    const auto all = PiecesOf(mesh);
    for (const auto& piece : all) {
        (Touch(BoxAround(piece.corners), around) ? near : far).push_back(piece);
    }
    auto sides = PiecesOf(hole);
    // A hole that is inside out takes away the same space.
    if (VolumeOf(hole) < 0.0) {
        for (auto& side : sides) {
            std::reverse(side.corners.begin(), side.corners.end());
            side.plane = {{-side.plane.normal.x, -side.plane.normal.y, -side.plane.normal.z}, -side.plane.offset};
        }
    }
    const Space inHole(sides);
    const Space inShape(all);
    if (inHole.IsTooLarge() || inShape.IsTooLarge()) {
        return false;
    }
    Joiner joiner(mesh);
    for (const auto& piece : far) {
        joiner.Add(piece, false);
    }
    for (const auto& piece : inHole.PartsOf(near, false, true)) {
        joiner.Add(piece, false);
    }
    for (auto& side : sides) {
        side.from = 0;
    }
    for (const auto& piece : inShape.PartsOf(sides, true, false)) {
        joiner.Add(piece, true);
    }
    ElementMesh cut = joiner.Take();
    const double before = std::abs(VolumeOf(mesh));
    const double after = cut.triangles.empty() ? 0.0 : std::abs(VolumeOf(cut));
    // Shapes that aren't closed can give nonsense, and a hole that is there already changes nothing.
    if (after > 0.0 && after < before - 1.0e-9) {
        mesh = std::move(cut);
    }
    return true;
}

} // namespace spark3d::bim
