#include "spark3d/kernel/decal_place.hpp"

#include <cmath>
#include <cstddef>
#include <numbers>

namespace spark3d::kernel {

namespace {

constexpr double kFullTurn = 2.0 * std::numbers::pi;

double Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 Cross(const Vec3& a, const Vec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

/// A place on the unrolled surface: the way around, or along `right`, and the other one.
struct Unrolled {
    double around = 0.0; // As an angle on a round face
    double along = 0.0;
};

Vec3 AwayFromAxis(const DecalPlace& place) {
    const double sign = place.isHole ? -1.0 : 1.0;
    return {sign * place.normal.x, sign * place.normal.y, sign * place.normal.z};
}

Unrolled Unroll(const DecalPlace& place, const Vec3& point) {
    const Vec3 from{point.x - place.middle.x, point.y - place.middle.y, point.z - place.middle.z};
    if (place.radius <= 0.0) {
        return {Dot(from, place.right), Dot(from, place.up)};
    }
    const Vec3 out = AwayFromAxis(place);
    return {std::atan2(Dot(from, Cross(place.axis, out)), Dot(from, out)), Dot(from, place.axis)};
}

Vec2 OnPicture(const DecalPlace& place, const Unrolled& at) {
    double u = at.around;
    double v = at.along;
    if (place.radius > 0.0) {
        const Vec3 tangent = Cross(place.axis, AwayFromAxis(place));
        const double way = place.radius * at.around;
        u = way * Dot(tangent, place.right) + at.along * Dot(place.axis, place.right);
        v = way * Dot(tangent, place.up) + at.along * Dot(place.axis, place.up);
    }
    u = u / place.width;
    return {0.5 + (place.flipped ? -u : u), 0.5 + v / place.height};
}

double Mixed(double a, double b, double t) { return a + t * (b - a); }

/// Cuts off what lies below `limit`, or above it for a `sign` of -1.
std::vector<DecalCorner> Cut(const std::vector<DecalCorner>& outline, double Vec2::*axis, double limit, double sign) {
    std::vector<DecalCorner> left;
    for (std::size_t i = 0; i < outline.size(); ++i) {
        const auto& a = outline[i];
        const auto& b = outline[(i + 1) % outline.size()];
        const double fromA = sign * (a.onPicture.*axis - limit);
        const double fromB = sign * (b.onPicture.*axis - limit);
        if (fromA >= 0.0) {
            left.push_back(a);
        }
        if ((fromA < 0.0) != (fromB < 0.0)) {
            const double t = fromA / (fromA - fromB);
            DecalCorner middle;
            middle.onPicture = {Mixed(a.onPicture.u, b.onPicture.u, t), Mixed(a.onPicture.v, b.onPicture.v, t)};
            for (std::size_t k = 0; k < 3; ++k) {
                middle.shares[k] = Mixed(a.shares[k], b.shares[k], t);
            }
            left.push_back(middle);
        }
    }
    return left;
}

} // namespace

bool operator==(const DecalPlace& a, const DecalPlace& b) {
    const auto same = [](const Vec3& p, const Vec3& q) { return p.x == q.x && p.y == q.y && p.z == q.z; };
    return same(a.middle, b.middle) && same(a.normal, b.normal) && same(a.right, b.right) && same(a.up, b.up) && same(a.axis, b.axis) &&
           a.radius == b.radius && a.isHole == b.isHole && a.flipped == b.flipped && a.width == b.width && a.height == b.height;
}

std::optional<Vec2> OnPicture(const DecalPlace& place, const Vec3& point, const Vec3& normal) {
    constexpr double kEdgeOn = 1.0e-3;
    const auto at = Unroll(place, point);
    Vec3 out = place.normal;
    if (place.radius > 0.0) {
        const Vec3 away = AwayFromAxis(place);
        const Vec3 tangent = Cross(place.axis, away);
        const double sign = place.isHole ? -1.0 : 1.0;
        const double c = sign * std::cos(at.around);
        const double s = sign * std::sin(at.around);
        out = {c * away.x + s * tangent.x, c * away.y + s * tangent.y, c * away.z + s * tangent.z};
    }
    if (Dot(out, normal) < kEdgeOn) {
        return std::nullopt;
    }
    const Vec2 found = OnPicture(place, at);
    if (found.u < 0.0 || found.u > 1.0 || found.v < 0.0 || found.v > 1.0) {
        return std::nullopt;
    }
    return found;
}

std::vector<std::vector<DecalCorner>> CoveredParts(const DecalPlace& place, const std::array<Vec3, 3>& triangle) {
    std::array<Unrolled, 3> at{};
    for (std::size_t i = 0; i < 3; ++i) {
        at[i] = Unroll(place, triangle[i]);
        if (place.radius > 0.0 && i > 0) { // The three stay together where the angle jumps.
            at[i].around -= kFullTurn * std::round((at[i].around - at[0].around) / kFullTurn);
        }
    }
    std::vector<std::vector<DecalCorner>> parts;
    for (int turn = place.radius > 0.0 ? -1 : 0; turn <= (place.radius > 0.0 ? 1 : 0); ++turn) {
        std::vector<DecalCorner> outline(3);
        for (std::size_t i = 0; i < 3; ++i) {
            outline[i].onPicture = OnPicture(place, {at[i].around + turn * kFullTurn, at[i].along});
            outline[i].shares[i] = 1.0;
        }
        outline = Cut(outline, &Vec2::u, 0.0, 1.0);
        outline = Cut(outline, &Vec2::u, 1.0, -1.0);
        outline = Cut(outline, &Vec2::v, 0.0, 1.0);
        outline = Cut(outline, &Vec2::v, 1.0, -1.0);
        if (outline.size() >= 3) {
            parts.push_back(std::move(outline));
        }
    }
    return parts;
}

} // namespace spark3d::kernel
