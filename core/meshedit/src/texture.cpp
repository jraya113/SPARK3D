#include "topology.hpp"
#include "vectors.hpp"

#include "spark3d/meshedit/distance_field.hpp"
#include "spark3d/meshedit/mesh_edit.hpp"

#include <algorithm>
#include <functional>
#include <limits>
#include <numbers>
#include <queue>
#include <unordered_map>

namespace spark3d::meshedit {
namespace {

using Out = Result<Triangles>;
using Index = std::uint32_t;
constexpr double kFar = std::numeric_limits<double>::max();

double Smooth(double t) {
    t = std::clamp(t, 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

/// The height of the texture at a place, from 0 to 1. `u` and `v` start in the middle.
double HeightAt(const Texture& texture, double u, double v) {
    if (std::abs(u) > texture.width / 2 || std::abs(v) > texture.height / 2) {
        return 0.0;
    }
    if (texture.pattern == TexturePattern::Picture) {
        const auto& picture = texture.picture;
        const double x = (u / texture.width + 0.5) * picture.width - 0.5;
        const double y = (0.5 - v / texture.height) * picture.height - 0.5;
        const auto level = [&](double column, double row) {
            const auto i = static_cast<std::size_t>(std::clamp(column, 0.0, picture.width - 1.0));
            const auto j = static_cast<std::size_t>(std::clamp(row, 0.0, picture.height - 1.0));
            return static_cast<unsigned char>(picture.levels[j * static_cast<std::size_t>(picture.width) + i]) / 255.0;
        };
        const double left = std::floor(x), top = std::floor(y), a = x - left, b = y - top;
        return (level(left, top) * (1 - a) + level(left + 1, top) * a) * (1 - b) +
               (level(left, top + 1) * (1 - a) + level(left + 1, top + 1) * a) * b;
    }
    const double s = texture.spacing;
    const double size = texture.size + (texture.endSize - texture.size) * (u / texture.width + 0.5);
    switch (texture.pattern) {
    case TexturePattern::Ribs: return Smooth((std::cos(2.0 * std::numbers::pi * u / s) + 2.0 * size - 1.0) * 2.0);
    case TexturePattern::Waves:
        return 0.5 + 0.5 * std::cos(2.0 * std::numbers::pi * (v / s + 0.25 * std::sin(std::numbers::pi * u / s)));
    case TexturePattern::Knurl: {
        // Two sets of slanted grooves leave pyramids.
        const auto ridge = [&](double t) { return 1.0 - 2.0 * std::abs(t - std::floor(t) - 0.5); };
        return std::min(ridge((u + v) / (s * std::numbers::sqrt2)), ridge((u - v) / (s * std::numbers::sqrt2)));
    }
    case TexturePattern::Bumps:
    case TexturePattern::Hexagons: {
        // The nearest point of a grid of equal triangles.
        const double rise = s * std::numbers::sqrt3 / 2.0;
        double best = 0.0, least = kFar;
        const double nearest = std::round(v / rise);
        for (double row = nearest - 1; row <= nearest + 1; ++row) {
            const double shift = std::fmod(std::abs(row), 2.0) != 0.0 ? 0.5 : 0.0;
            const double column = std::round(u / s - shift) + shift;
            const double du = std::abs(u - column * s), dv = std::abs(v - row * rise);
            const double center = std::hypot(du, dv);
            if (center >= least) {
                continue;
            }
            least = center;
            // How far out, where 1 is the edge of a bump that fills the whole spacing.
            const double out = (texture.pattern == TexturePattern::Hexagons ? std::max(du, du / 2 + dv * std::numbers::sqrt3 / 2) : center) / (s / 2);
            best = size <= 0.0 ? 0.0
                   : texture.pattern == TexturePattern::Hexagons ? Smooth((size - out) / 0.15)
                                                                 : std::sqrt(std::max(0.0, 1.0 - (out / size) * (out / size)));
        }
        return best;
    }
    case TexturePattern::Picture: break;
    }
    return 0.0;
}

/// Where the points lie around a place when the surface is rolled out from there. Follows Schmidt et al.,
/// "Interactive Decal Compositing with Discrete Exponential Maps": each point takes over the directions of
/// the one before it on the way.
struct Unrolled {
    std::vector<double> distance; // Along the surface; kFar where it was not reached
    std::vector<Vec2> at;
    std::vector<Vec3> normal;
};

Unrolled Unroll(const Triangles& mesh, const Vec3& place, const Vec3& across, const Vec3& facing, Index start, double reach) {
    const std::size_t n = mesh.points.size();
    Unrolled out{std::vector<double>(n, kFar), std::vector<Vec2>(n), std::vector<Vec3>(n)};
    const auto sharp = SharpEdges(mesh, true);
    std::vector<bool> stops(n, false);
    for (const auto key : sharp) {
        stops[key >> 32] = stops[key & 0xffffffffu] = true;
    }
    std::vector<std::vector<Index>> next(n);
    for (const auto& c : mesh.corners) {
        const Vec3 area = AreaVector(mesh.points[c[0]], mesh.points[c[1]], mesh.points[c[2]]);
        for (std::size_t i = 0; i < 3; ++i) {
            out.normal[c[i]] = out.normal[c[i]] + area;
            next[c[i]].push_back(c[(i + 1) % 3]);
            next[c[(i + 1) % 3]].push_back(c[i]);
        }
    }
    for (auto& normal : out.normal) {
        normal = Unit(normal);
    }
    std::vector<Vec3> along(n);
    // Turns a direction in one tangent plane into the other, the shortest way.
    const auto carry = [](const Vec3& direction, const Vec3& from, const Vec3& to) {
        const Vec3 axis = Cross(from, to);
        const double cosine = Dot(from, to);
        const Vec3 turned = cosine > -0.99 ? direction + Cross(axis, direction) + Cross(axis, Cross(axis, direction)) * (1.0 / (1.0 + cosine))
                                           : direction;
        return Unit(turned - to * Dot(turned, to));
    };
    using Entry = std::pair<double, Index>;
    std::priority_queue<Entry, std::vector<Entry>, std::greater<>> open;
    const auto visit = [&](Index p, const Vec3& from, const Vec3& normal, const Vec3& direction, const Vec2& at, double before) {
        const Vec3 step = mesh.points[p] - from;
        const double length = Length(step);
        const double distance = before + length;
        if (distance >= out.distance[p] || distance > reach) {
            return;
        }
        const double u = Dot(step, direction), v = Dot(step, Cross(normal, direction)), flat = std::hypot(u, v);
        const double grow = flat > 0.0 ? length / flat : 0.0; // The way over the surface is as long as the edge.
        out.distance[p] = distance;
        out.at[p] = {at.u + u * grow, at.v + v * grow};
        along[p] = carry(direction, normal, out.normal[p]);
        open.emplace(distance, p);
    };
    for (const auto corner : mesh.corners[start]) {
        visit(corner, place, facing, across, {}, 0.0);
    }
    std::vector<bool> done(n, false);
    while (!open.empty()) {
        const auto [distance, p] = open.top();
        open.pop();
        if (done[p]) {
            continue;
        }
        done[p] = true;
        if (stops[p]) {
            continue;
        }
        for (const auto q : next[p]) {
            if (!done[q]) {
                visit(q, mesh.points[p], out.normal[p], along[p], out.at[p], distance);
            }
        }
    }
    // A sharp edge belongs to two sides, so it stays where it is.
    for (std::size_t p = 0; p < n; ++p) {
        if (stops[p]) {
            out.normal[p] = {};
        }
    }
    return out;
}

/// Halves the sides that are longer than `length`, where `wanted` says so. Neighbors stay joined.
template <typename Wanted>
void Refine(Triangles& mesh, double length, const Wanted& wanted) {
    for (int round = 0; round < 40; ++round) {
        std::unordered_map<std::uint64_t, Index> middles;
        for (const auto& c : mesh.corners) {
            for (std::size_t i = 0; i < 3; ++i) {
                const auto a = c[i], b = c[(i + 1) % 3];
                if (Distance(mesh.points[a], mesh.points[b]) > length && wanted(mesh.points[a], mesh.points[b])) {
                    middles.emplace(EdgeKey(a, b), 0);
                }
            }
        }
        if (middles.empty() || mesh.corners.size() > kMaxTriangles) {
            return;
        }
        for (auto& [key, middle] : middles) {
            middle = static_cast<Index>(mesh.points.size());
            mesh.points.push_back((mesh.points[key >> 32] + mesh.points[key & 0xffffffffu]) * 0.5);
        }
        std::vector<std::array<Index, 3>> corners;
        corners.reserve(mesh.corners.size() * 2);
        for (auto c : mesh.corners) {
            const auto half = [&](std::size_t i) {
                const auto found = middles.find(EdgeKey(c[i], c[(i + 1) % 3]));
                return found == middles.end() ? std::numeric_limits<Index>::max() : found->second;
            };
            constexpr auto kNone = std::numeric_limits<Index>::max();
            const std::array<bool, 3> cut{half(0) != kNone, half(1) != kNone, half(2) != kNone};
            const int count = cut[0] + cut[1] + cut[2];
            if (count == 0) {
                corners.push_back(c);
                continue;
            }
            if (count == 3) {
                const auto ab = half(0), bc = half(1), ca = half(2);
                corners.insert(corners.end(), {{c[0], ab, ca}, {ab, c[1], bc}, {ca, bc, c[2]}, {ab, bc, ca}});
                continue;
            }
            // Turned so that the first side is cut, and with two cuts the second one too.
            while (!(count == 1 ? half(0) != kNone : half(0) != kNone && half(1) != kNone)) {
                std::rotate(c.begin(), c.begin() + 1, c.end());
            }
            const auto ab = half(0), bc = half(1);
            if (count == 1) {
                corners.insert(corners.end(), {{c[0], ab, c[2]}, {ab, c[1], c[2]}});
            } else if (Distance(mesh.points[c[0]], mesh.points[bc]) < Distance(mesh.points[ab], mesh.points[c[2]])) {
                corners.insert(corners.end(), {{ab, c[1], bc}, {c[0], ab, bc}, {c[0], bc, c[2]}});
            } else {
                corners.insert(corners.end(), {{ab, c[1], bc}, {c[0], ab, c[2]}, {ab, bc, c[2]}});
            }
        }
        mesh.corners = std::move(corners);
    }
}

} // namespace

Out AddTexture(const Triangles& mesh, const Texture& given) {
    auto ready = Ready(mesh);
    if (!ready) {
        return ready;
    }
    auto& out = ready.value;
    Texture texture = given;
    const double size = SizeOf(out);
    if (texture.pattern == TexturePattern::Picture) {
        if (!texture.picture.IsValid()) {
            return Out::Failure("Choose a picture");
        }
        texture.height = texture.width * texture.picture.height / texture.picture.width;
    }
    if (!(texture.width > 0.0) || !(texture.height > 0.0) || texture.width > 10.0 * size || texture.height > 10.0 * size) {
        return Out::Failure("Enter a width and height that fit the mesh");
    }
    if (texture.depth == 0.0 || !(std::abs(texture.depth) < size)) {
        return Out::Failure("Enter a depth that fits the mesh");
    }
    if (texture.pattern != TexturePattern::Picture && !(texture.spacing > 0.0)) {
        return Out::Failure("Enter a spacing");
    }
    const double detail = texture.detail > 0.0 ? texture.detail
                          : texture.pattern == TexturePattern::Picture
                              ? std::max(texture.width / 150.0, texture.width / texture.picture.width)
                              : texture.spacing / 10.0;
    if (2.5 * texture.width * texture.height / (detail * detail) > static_cast<double>(kMaxTriangles) / 2.0) {
        return Out::Failure("The texture needs too many triangles. Enter a larger spacing, or larger triangles");
    }
    const double reach = 0.5 * std::hypot(texture.width, texture.height) + 2.0 * detail;
    // The way over a curved surface is longer than the straight one, never shorter.
    Refine(out, detail, [&](const Vec3& a, const Vec3& b) {
        const Vec3 along = b - a;
        const double t = std::clamp(Dot(texture.place - a, along) / std::max(Dot(along, along), 1.0e-300), 0.0, 1.0);
        return Distance(a + along * t, texture.place) < reach;
    });
    if (out.corners.size() > kMaxTriangles) {
        return Out::Failure("The result would have too many triangles");
    }
    const DistanceField field(out);
    const auto start = field.NearestTo(texture.place);
    const auto& c = out.corners[start.triangle];
    const Vec3 facing = Unit(AreaVector(out.points[c[0]], out.points[c[1]], out.points[c[2]]));
    // Up in the picture is up in the model, or along Y on a level surface.
    const Vec3 up = std::abs(facing.z) < 0.95 ? Vec3{0, 0, 1} : Vec3{0, 1, 0};
    const Vec3 across = Unit(Cross(up, facing)), upwards = Cross(facing, across);
    const double angle = texture.angleDeg * std::numbers::pi / 180.0;
    const auto flat = Unroll(out, start.point, across * std::cos(angle) + upwards * std::sin(angle), facing,
                             static_cast<Index>(start.triangle), reach);
    bool any = false;
    for (std::size_t p = 0; p < out.points.size(); ++p) {
        if (flat.distance[p] == kFar) {
            continue;
        }
        const double height = HeightAt(texture, flat.at[p].u, flat.at[p].v);
        any = any || height > 0.0;
        out.points[p] = out.points[p] + flat.normal[p] * (height * texture.depth);
    }
    if (!any) {
        return Out::Failure("The texture has no height here");
    }
    return ready;
}

} // namespace spark3d::meshedit
