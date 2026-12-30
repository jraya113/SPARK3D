#include "shape_overlap.hpp"

#include "spark3d/bim/element_shape.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <utility>
#include <vector>

namespace spark3d::bim {

namespace {

constexpr double kTouching = 0.001;

Vec3 operator+(const Vec3& a, const Vec3& b) {
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}
Vec3 operator-(const Vec3& a, const Vec3& b) {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}
Vec3 operator*(const Vec3& a, double by) {
    return {a.x * by, a.y * by, a.z * by};
}
double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

Aabb3 Common(const Aabb3& a, const Aabb3& b) {
    return {{std::max(a.min.x, b.min.x), std::max(a.min.y, b.min.y), std::max(a.min.z, b.min.z)},
            {std::min(a.max.x, b.max.x), std::min(a.max.y, b.max.y), std::min(a.max.z, b.max.z)}};
}

bool IsThick(const Aabb3& box, double least) {
    return box.SizeX() > least && box.SizeY() > least && box.SizeZ() > least;
}

/// The shape with every face moved inward a little, so that parts that only touch no longer meet
ElementMesh Shrunk(const IfcElement& element) {
    ElementMesh mesh = ShapeOf(element);
    // Corners that several faces have for themselves belong together.
    using Key = std::array<long long, 3>;
    std::map<Key, std::vector<Vec3>> normals;
    const auto key = [](const Vec3& p) {
        return Key{std::llround(p.x * 1e5), std::llround(p.y * 1e5), std::llround(p.z * 1e5)};
    };
    for (const auto& t : mesh.triangles) {
        const Vec3 normal = Cross(mesh.points[t[1]] - mesh.points[t[0]], mesh.points[t[2]] - mesh.points[t[0]]);
        const double size = std::sqrt(Dot(normal, normal));
        if (size < 1e-12) {
            continue;
        }
        const Vec3 unit = normal * (1.0 / size);
        for (const auto corner : t) {
            auto& all = normals[key(mesh.points[corner])];
            if (std::none_of(all.begin(), all.end(), [&](const Vec3& each) { return Dot(each, unit) > 0.999; })) {
                all.push_back(unit);
            }
        }
    }
    for (auto& p : mesh.points) {
        const auto found = normals.find(key(p));
        if (found == normals.end()) {
            continue;
        }
        // A few rounds bring the point behind all of its faces
        Vec3 move{};
        for (int round = 0; round < 20; ++round) {
            for (const auto& normal : found->second) {
                const double missing = kTouching * 0.5 + Dot(move, normal);
                if (missing > 0.0) {
                    move = move - normal * missing;
                }
            }
        }
        const double size = std::sqrt(Dot(move, move));
        p = p + move * (size > kTouching * 5.0 ? kTouching * 5.0 / size : 1.0);
    }
    return mesh;
}

using Triangle = std::array<Vec3, 3>;

std::vector<Triangle> TrianglesNear(const ElementMesh& mesh, const Aabb3& box) {
    std::vector<Triangle> out;
    for (const auto& t : mesh.triangles) {
        const Triangle each{mesh.points[t[0]], mesh.points[t[1]], mesh.points[t[2]]};
        const auto [lowX, highX] = std::minmax({each[0].x, each[1].x, each[2].x});
        const auto [lowY, highY] = std::minmax({each[0].y, each[1].y, each[2].y});
        const auto [lowZ, highZ] = std::minmax({each[0].z, each[1].z, each[2].z});
        if (highX >= box.min.x && lowX <= box.max.x && highY >= box.min.y && lowY <= box.max.y && highZ >= box.min.z && lowZ <= box.max.z) {
            out.push_back(each);
        }
    }
    return out;
}

/// Where the line from `start` along `way` goes through the triangle, as a part of `way`
std::optional<double> Through(const Triangle& t, const Vec3& start, const Vec3& way) {
    const Vec3 u = t[1] - t[0];
    const Vec3 v = t[2] - t[0];
    const Vec3 p = Cross(way, v);
    const double det = Dot(u, p);
    if (std::abs(det) < 1e-14) {
        return std::nullopt;
    }
    const Vec3 s = start - t[0];
    const double a = Dot(s, p) / det;
    const Vec3 q = Cross(s, u);
    const double b = Dot(way, q) / det;
    if (a < 0.0 || b < 0.0 || a + b > 1.0) {
        return std::nullopt;
    }
    return Dot(v, q) / det;
}

bool IsInside(const Vec3& p, const ElementMesh& mesh) {
    // Not along an axis, because such a line would run through edges of plain boxes
    const Vec3 way{0.5773, 0.3511, 0.7369};
    int crossings = 0;
    for (const auto& t : mesh.triangles) {
        const auto at = Through({mesh.points[t[0]], mesh.points[t[1]], mesh.points[t[2]]}, p, way);
        crossings += at && *at > 0.0 ? 1 : 0;
    }
    return crossings % 2 == 1;
}

class Region {
public:
    void Add(const Vec3& p) {
        if (!box_) {
            box_ = Aabb3{p, p};
            return;
        }
        box_->min = {std::min(box_->min.x, p.x), std::min(box_->min.y, p.y), std::min(box_->min.z, p.z)};
        box_->max = {std::max(box_->max.x, p.x), std::max(box_->max.y, p.y), std::max(box_->max.z, p.z)};
    }
    [[nodiscard]] std::optional<Aabb3> Box() const { return box_; }

private:
    std::optional<Aabb3> box_;
};

Aabb3 BoundsOf(const Triangle& t) {
    return {{std::min({t[0].x, t[1].x, t[2].x}), std::min({t[0].y, t[1].y, t[2].y}), std::min({t[0].z, t[1].z, t[2].z})},
            {std::max({t[0].x, t[1].x, t[2].x}), std::max({t[0].y, t[1].y, t[2].y}), std::max({t[0].z, t[1].z, t[2].z})}};
}

void AddCrossings(const std::vector<Triangle>& edgesOf, const std::vector<Triangle>& faces, Region& region) {
    // Sorted along x, so that each triangle meets only a few faces
    std::vector<std::pair<Aabb3, const Triangle*>> sorted;
    double widest = 0.0;
    for (const auto& face : faces) {
        sorted.emplace_back(BoundsOf(face), &face);
        widest = std::max(widest, sorted.back().first.SizeX());
    }
    std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return a.first.min.x < b.first.min.x; });
    for (const auto& from : edgesOf) {
        const Aabb3 box = BoundsOf(from);
        auto face = std::lower_bound(sorted.begin(), sorted.end(), box.min.x - widest,
                                     [](const auto& each, double x) { return each.first.min.x < x; });
        for (; face != sorted.end() && face->first.min.x <= box.max.x; ++face) {
            if (!box.Intersects(face->first, 1e-9)) {
                continue;
            }
            for (std::size_t i = 0; i < 3; ++i) {
                const Vec3 way = from[(i + 1) % 3] - from[i];
                if (const auto at = Through(*face->second, from[i], way); at && *at >= 0.0 && *at <= 1.0) {
                    region.Add(from[i] + way * *at);
                }
            }
        }
    }
}

/// Of a shape with very many corners only some are tried. They show how deep it reaches well enough.
void AddCornersInside(const ElementMesh& corners, const ElementMesh& body, const Aabb3& box, Region& region) {
    std::vector<Vec3> near;
    for (const auto& p : corners.points) {
        if (p.x >= box.min.x && p.x <= box.max.x && p.y >= box.min.y && p.y <= box.max.y && p.z >= box.min.z && p.z <= box.max.z) {
            near.push_back(p);
        }
    }
    constexpr std::size_t kMost = 100;
    const std::size_t step = near.size() / kMost + 1;
    for (std::size_t i = 0; i < near.size(); i += step) {
        if (IsInside(near[i], body)) {
            region.Add(near[i]);
        }
    }
}

} // namespace

const ElementMesh& OverlapFinder::ShrunkOf(const IfcElement& element) {
    const auto found = shrunk_.find(&element);
    return found != shrunk_.end() ? found->second : shrunk_.emplace(&element, Shrunk(element)).first->second;
}

std::optional<Aabb3> OverlapFinder::Find(const IfcElement& a, const IfcElement& b) {
    const Aabb3 common = Common(a.bounds, b.bounds);
    if (!IsThick(common, kTouching)) {
        return std::nullopt;
    }
    if (IsPlainBox(a) && IsPlainBox(b)) {
        return common;
    }
    const ElementMesh& meshA = ShrunkOf(a);
    const ElementMesh& meshB = ShrunkOf(b);
    const auto nearA = TrianglesNear(meshA, common);
    const auto nearB = TrianglesNear(meshB, common);
    Region region;
    AddCrossings(nearA, nearB, region);
    AddCrossings(nearB, nearA, region);
    AddCornersInside(meshA, meshB, common, region);
    AddCornersInside(meshB, meshA, common, region);
    return region.Box();
}

} // namespace spark3d::bim
