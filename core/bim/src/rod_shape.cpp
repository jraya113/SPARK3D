#include "special_shapes.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::bim {

namespace {

Vec3 Plus(const Vec3& a, const Vec3& b, double times = 1.0) {
    return {a.x + b.x * times, a.y + b.y * times, a.z + b.z * times};
}
double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
double Length(const Vec3& a) {
    return std::sqrt(Dot(a, a));
}

/// Triangles between two rings of the same size
void Join(ElementMesh& mesh, std::uint32_t from, std::uint32_t to, std::uint32_t sides, bool isInside) {
    for (std::uint32_t i = 0; i < sides; ++i) {
        const std::uint32_t next = (i + 1) % sides;
        std::array<std::uint32_t, 3> a{from + i, from + next, to + next};
        std::array<std::uint32_t, 3> b{from + i, to + next, to + i};
        if (isInside) {
            std::swap(a[1], a[2]);
            std::swap(b[1], b[2]);
        }
        mesh.triangles.push_back(a);
        mesh.triangles.push_back(b);
    }
}

} // namespace

ElementMesh RodShape(const std::vector<Vec3>& line, double radius, double innerRadius, int sides) {
    std::vector<Vec3> points;
    std::vector<Vec3> ways;
    for (const auto& p : line) {
        if (points.empty()) {
            points.push_back(p);
        } else if (const Vec3 step = Plus(p, points.back(), -1.0); Length(step) > 1e-9) {
            ways.push_back(Plus({}, step, 1.0 / Length(step)));
            points.push_back(p);
        }
    }
    if (ways.empty() || !(radius > 0.0) || !std::isfinite(radius)) {
        return {};
    }
    const Vec3 other = std::abs(ways[0].z) < 0.9 ? Vec3{0.0, 0.0, 1.0} : Vec3{1.0, 0.0, 0.0};
    Vec3 u = Cross(other, ways[0]);
    u = Plus({}, u, 1.0 / Length(u));
    const Vec3 v = Cross(ways[0], u);
    std::vector<Vec3> spokes; // Around the piece that is worked on, one long
    for (int i = 0; i < sides; ++i) {
        const double angle = 2.0 * std::numbers::pi * i / sides;
        spokes.push_back(Plus(Plus({}, u, std::cos(angle)), v, std::sin(angle)));
    }
    const double corner = 2.0 * std::numbers::pi / sides;
    const double asLarge = std::sqrt(corner / std::sin(corner)); // With the area of the circle, so that the weight is right
    const bool isTube = innerRadius > 0.0 && innerRadius < radius;
    const auto count = static_cast<std::uint32_t>(sides);
    const std::uint32_t ring = count * (isTube ? 2 : 1);
    ElementMesh mesh;
    for (std::size_t i = 0; i < points.size(); ++i) {
        auto here = spokes;
        if (i > 0 && i < ways.size()) { // Both pieces end in the plane halfway between them.
            const Vec3& before = ways[i - 1];
            const Vec3& after = ways[i];
            const Vec3 middle = Plus(before, after);
            const double along = Dot(before, middle);
            for (auto& spoke : here) {
                if (along > 0.05) { // Or it turns back on itself.
                    spoke = Plus(spoke, before, -Dot(spoke, middle) / along);
                }
            }
            for (std::size_t k = 0; k < spokes.size(); ++k) {
                Vec3 next = Plus(here[k], after, -Dot(here[k], after));
                const double length = Length(next);
                spokes[k] = length > 1e-9 ? Plus({}, next, 1.0 / length) : spokes[k];
            }
        }
        for (const double size : isTube ? std::vector{radius, innerRadius} : std::vector{radius}) {
            for (const auto& spoke : here) {
                mesh.points.push_back(Plus(points[i], spoke, size * asLarge));
            }
        }
    }
    const auto last = static_cast<std::uint32_t>(points.size() - 1) * ring;
    for (std::uint32_t at = 0; at < last; at += ring) {
        Join(mesh, at, at + ring, count, false);
        if (isTube) {
            Join(mesh, at + count, at + ring + count, count, true);
        }
    }
    if (isTube) { // The ends are rings.
        Join(mesh, 0, count, count, true);
        Join(mesh, last, last + count, count, false);
        return mesh;
    }
    for (std::uint32_t i = 1; i + 1 < count; ++i) {
        mesh.triangles.push_back({0, i + 1, i});
        mesh.triangles.push_back({last, last + i, last + i + 1});
    }
    return mesh;
}

} // namespace spark3d::bim
