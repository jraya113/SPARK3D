#include "shape_distance.hpp"

#include "spark3d/bim/element_shape.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <vector>

namespace spark3d::bim {

namespace {

using Triangle = std::array<Vec3, 3>;
using Nearest = std::pair<Vec3, Vec3>; // A point on each side

Vec3 Plus(const Vec3& a, const Vec3& b, double times) {
    return {a.x + b.x * times, a.y + b.y * times, a.z + b.z * times};
}
Vec3 Minus(const Vec3& a, const Vec3& b) {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}
double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
double Between(const Nearest& points) {
    const Vec3 way = Minus(points.first, points.second);
    return std::sqrt(Dot(way, way));
}

/// Of two lines that end
Nearest OfLines(const Vec3& a, const Vec3& aEnd, const Vec3& b, const Vec3& bEnd) {
    const Vec3 u = Minus(aEnd, a);
    const Vec3 v = Minus(bEnd, b);
    const Vec3 w = Minus(a, b);
    const double uu = Dot(u, u);
    const double uv = Dot(u, v);
    const double vv = Dot(v, v);
    const double uw = Dot(u, w);
    const double vw = Dot(v, w);
    const double turn = uu * vv - uv * uv;
    const auto within = [](double value) { return std::clamp(value, 0.0, 1.0); };
    double s = turn > 1e-12 * uu * vv ? within((uv * vw - vv * uw) / turn) : 0.0;
    const double t = vv > 0.0 ? within((uv * s + vw) / vv) : 0.0;
    s = uu > 0.0 ? within((uv * t - uw) / uu) : 0.0;
    return {Plus(a, u, s), Plus(b, v, t)};
}

/// The point below `p` when it lies in the triangle. Its edges are checked on their own.
std::optional<Vec3> Below(const Vec3& p, const Triangle& t) {
    const Vec3 normal = Cross(Minus(t[1], t[0]), Minus(t[2], t[0]));
    const double size = Dot(normal, normal);
    if (!(size > 0.0)) {
        return std::nullopt;
    }
    const Vec3 at = Plus(p, normal, -Dot(Minus(p, t[0]), normal) / size);
    for (std::size_t i = 0; i < 3; ++i) {
        if (Dot(Cross(Minus(t[(i + 1) % 3], t[i]), Minus(at, t[i])), normal) < 0.0) {
            return std::nullopt;
        }
    }
    return at;
}

struct Face {
    Aabb3 box;
    Triangle corners;
};

/// The triangles that reach into `box`, sorted along x
std::vector<Face> FacesNear(const IfcElement& part, const Aabb3& box) {
    const ElementMesh mesh = ShapeOf(part);
    std::vector<Face> faces;
    for (const auto& t : mesh.triangles) {
        const Triangle corners{mesh.points[t[0]], mesh.points[t[1]], mesh.points[t[2]]};
        Aabb3 own{corners[0], corners[0]};
        for (const auto& p : corners) {
            own.min = {std::min(own.min.x, p.x), std::min(own.min.y, p.y), std::min(own.min.z, p.z)};
            own.max = {std::max(own.max.x, p.x), std::max(own.max.y, p.y), std::max(own.max.z, p.z)};
        }
        if (own.Intersects(box, 1e-9)) {
            faces.push_back({own, corners});
        }
    }
    std::sort(faces.begin(), faces.end(), [](const Face& a, const Face& b) { return a.box.min.x < b.box.min.x; });
    return faces;
}

Aabb3 Wider(const Aabb3& box, double by) {
    return {{box.min.x - by, box.min.y - by, box.min.z - by}, {box.max.x + by, box.max.y + by, box.max.z + by}};
}

} // namespace

std::optional<Gap> GapBetween(const IfcElement& a, const IfcElement& b, double limit) {
    const auto facesA = FacesNear(a, Wider(b.bounds, limit));
    const auto facesB = FacesNear(b, Wider(a.bounds, limit));
    std::optional<Gap> best;
    double least = limit;
    const auto take = [&](const Nearest& points) {
        if (const double distance = Between(points); distance < least) {
            least = distance;
            best = Gap{distance, Plus(points.first, Minus(points.second, points.first), 0.5)};
        }
    };
    for (const auto& from : facesA) {
        for (const auto& to : facesB) {
            if (to.box.min.x > from.box.max.x + least) {
                break;
            }
            if (!from.box.Intersects(to.box, least)) {
                continue;
            }
            for (std::size_t i = 0; i < 3; ++i) {
                for (std::size_t k = 0; k < 3; ++k) {
                    take(OfLines(from.corners[i], from.corners[(i + 1) % 3], to.corners[k], to.corners[(k + 1) % 3]));
                }
                if (const auto at = Below(from.corners[i], to.corners)) {
                    take({from.corners[i], *at});
                }
                if (const auto at = Below(to.corners[i], from.corners)) {
                    take({*at, to.corners[i]});
                }
            }
        }
    }
    return best;
}

} // namespace spark3d::bim
