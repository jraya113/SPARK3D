#include "spark3d/bim/solid_primitives.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::bim {

namespace {

constexpr double kDegToRad = std::numbers::pi / 180.0;

Vec3 Norm(const Vec3& v) {
    const double len = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    if (len <= 1e-9) return {0.0, 0.0, 1.0};
    return {v.x / len, v.y / len, v.z / len};
}

Vec3 Cross3(const Vec3& a, const Vec3& b) {
    return {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x,
    };
}

void PushQuad(
    RenderMeshNode& node,
    const Vec3& a,
    const Vec3& b,
    const Vec3& c,
    const Vec3& d,
    const Vec3& n) {
    const auto base = static_cast<std::uint32_t>(node.vertices.size());
    node.vertices.push_back({a, n});
    node.vertices.push_back({b, n});
    node.vertices.push_back({c, n});
    node.vertices.push_back({d, n});
    node.indices.push_back(base + 0);
    node.indices.push_back(base + 1);
    node.indices.push_back(base + 2);
    node.indices.push_back(base + 0);
    node.indices.push_back(base + 2);
    node.indices.push_back(base + 3);
}

} // namespace

RenderMeshNode SolidPrimitiveBuilder::ExtrudePolygon2D(
    const std::string& globalId,
    const std::string& name,
    const std::vector<std::array<double, 2>>& profileXY,
    double heightM,
    double baseZ) {
    RenderMeshNode node;
    node.globalId = globalId;
    node.name = name;
    node.type = IfcElementType::Generic;
    node.discipline = IfcDiscipline::Architecture;
    node.color = {0.75f, 0.78f, 0.82f, 1.0f};
    if (profileXY.size() < 3) return node;

    const std::size_t n = profileXY.size();
    const double z0 = baseZ;
    const double z1 = baseZ + std::max(0.01, heightM);

    // Side faces
    for (std::size_t i = 0; i < n; ++i) {
        const auto& p0 = profileXY[i];
        const auto& p1 = profileXY[(i + 1) % n];
        const Vec3 normal = Norm({p1[1] - p0[1], -(p1[0] - p0[0]), 0.0});
        PushQuad(
            node,
            {p0[0], p0[1], z0},
            {p1[0], p1[1], z0},
            {p1[0], p1[1], z1},
            {p0[0], p0[1], z1},
            normal);
    }

    // Fan caps for top & bottom
    const auto botBase = static_cast<std::uint32_t>(node.vertices.size());
    for (const auto& p : profileXY) {
        node.vertices.push_back({{p[0], p[1], z0}, {0.0, 0.0, -1.0}});
    }
    const auto topBase = static_cast<std::uint32_t>(node.vertices.size());
    for (const auto& p : profileXY) {
        node.vertices.push_back({{p[0], p[1], z1}, {0.0, 0.0, 1.0}});
    }
    for (std::size_t i = 1; i + 1 < n; ++i) {
        node.indices.push_back(botBase);
        node.indices.push_back(botBase + static_cast<std::uint32_t>(i + 1));
        node.indices.push_back(botBase + static_cast<std::uint32_t>(i));

        node.indices.push_back(topBase);
        node.indices.push_back(topBase + static_cast<std::uint32_t>(i));
        node.indices.push_back(topBase + static_cast<std::uint32_t>(i + 1));
    }
    return node;
}

RenderMeshNode SolidPrimitiveBuilder::RevolveProfile(
    const std::string& globalId,
    const std::string& name,
    const std::vector<std::array<double, 2>>& profileRZ,
    int segments,
    double angleDeg) {
    RenderMeshNode node;
    node.globalId = globalId;
    node.name = name;
    node.type = IfcElementType::Generic;
    node.discipline = IfcDiscipline::Architecture;
    node.color = {0.72f, 0.75f, 0.80f, 1.0f};
    if (profileRZ.size() < 2) return node;

    const int segs = std::max(4, segments);
    const double totalRad = std::clamp(angleDeg, 5.0, 360.0) * kDegToRad;

    for (int s = 0; s < segs; ++s) {
        const double a0 = totalRad * (static_cast<double>(s) / static_cast<double>(segs));
        const double a1 = totalRad * (static_cast<double>(s + 1) / static_cast<double>(segs));
        const double c0 = std::cos(a0), s0 = std::sin(a0);
        const double c1 = std::cos(a1), s1 = std::sin(a1);
        const double cm = std::cos(0.5 * (a0 + a1));
        const double sm = std::sin(0.5 * (a0 + a1));

        for (std::size_t i = 0; i + 1 < profileRZ.size(); ++i) {
            const double r0 = std::max(0.0, profileRZ[i][0]);
            const double z0 = profileRZ[i][1];
            const double r1 = std::max(0.0, profileRZ[i + 1][0]);
            const double z1 = profileRZ[i + 1][1];
            PushQuad(
                node,
                {r0 * c0, r0 * s0, z0},
                {r0 * c1, r0 * s1, z0},
                {r1 * c1, r1 * s1, z1},
                {r1 * c0, r1 * s0, z1},
                {cm, sm, 0.0});
        }
    }
    return node;
}

RenderMeshNode SolidPrimitiveBuilder::SweepCircleAlongPath(
    const std::string& globalId,
    const std::string& name,
    const std::vector<Vec3>& path,
    double radiusM,
    int radialSegments) {
    RenderMeshNode node;
    node.globalId = globalId;
    node.name = name;
    node.type = IfcElementType::Generic;
    node.discipline = IfcDiscipline::MEP;
    node.color = {0.58f, 0.68f, 0.78f, 1.0f};
    if (path.size() < 2) return node;

    const int segs = std::max(6, radialSegments);
    const double r = std::max(0.005, radiusM);

    std::vector<std::vector<Vec3>> rings;
    rings.reserve(path.size());
    for (std::size_t i = 0; i < path.size(); ++i) {
        Vec3 tangent{};
        if (i == 0) {
            tangent = {path[1].x - path[0].x, path[1].y - path[0].y, path[1].z - path[0].z};
        } else if (i + 1 == path.size()) {
            tangent = {path[i].x - path[i - 1].x, path[i].y - path[i - 1].y, path[i].z - path[i - 1].z};
        } else {
            tangent = {path[i + 1].x - path[i - 1].x, path[i + 1].y - path[i - 1].y, path[i + 1].z - path[i - 1].z};
        }
        tangent = Norm(tangent);
        const Vec3 refUp = (std::abs(tangent.z) < 0.9) ? Vec3{0.0, 0.0, 1.0} : Vec3{1.0, 0.0, 0.0};
        const Vec3 right = Norm(Cross3(tangent, refUp));
        const Vec3 up = Norm(Cross3(right, tangent));

        std::vector<Vec3> ring;
        ring.reserve(static_cast<std::size_t>(segs));
        for (int k = 0; k < segs; ++k) {
            const double ang = (2.0 * std::numbers::pi * static_cast<double>(k)) / static_cast<double>(segs);
            const double ca = std::cos(ang), sa = std::sin(ang);
            ring.push_back({
                path[i].x + r * (right.x * ca + up.x * sa),
                path[i].y + r * (right.y * ca + up.y * sa),
                path[i].z + r * (right.z * ca + up.z * sa),
            });
        }
        rings.push_back(std::move(ring));
    }

    for (std::size_t i = 0; i + 1 < rings.size(); ++i) {
        for (int k = 0; k < segs; ++k) {
            const int kn = (k + 1) % segs;
            const auto& a = rings[i][static_cast<std::size_t>(k)];
            const auto& b = rings[i][static_cast<std::size_t>(kn)];
            const auto& c = rings[i + 1][static_cast<std::size_t>(kn)];
            const auto& d = rings[i + 1][static_cast<std::size_t>(k)];
            const Vec3 n = Norm({a.x - path[i].x, a.y - path[i].y, a.z - path[i].z});
            PushQuad(node, a, b, c, d, n);
        }
    }
    return node;
}

} // namespace spark3d::bim
