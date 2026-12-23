#include "spark3d/meshedit/distance_field.hpp"
#include "spark3d/meshedit/mesh_edit.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <iostream>
#include <map>
#include <numbers>

namespace {

using namespace spark3d::meshedit;
using spark3d::kernel::BooleanOp;

double VolumeOf(const Triangles& mesh) {
    double sum = 0.0;
    for (const auto& c : mesh.corners) {
        const auto &a = mesh.points[c[0]], &b = mesh.points[c[1]], &d = mesh.points[c[2]];
        sum += (a.x * (b.y * d.z - b.z * d.y) + a.y * (b.z * d.x - b.x * d.z) + a.z * (b.x * d.y - b.y * d.x)) / 6.0;
    }
    return sum;
}

/// A ball of `n` by 2`n` patches.
Triangles Ball(const Vec3& center, double radius, int n = 24) {
    Triangles mesh;
    const auto at = [&](int i, int j) {
        const double up = std::numbers::pi * i / n, around = std::numbers::pi * (j % (2 * n)) / n;
        return Vec3{center.x + radius * std::sin(up) * std::cos(around), center.y + radius * std::sin(up) * std::sin(around),
                    center.z + radius * std::cos(up)};
    };
    mesh.points.push_back(at(0, 0));
    for (int i = 1; i < n; ++i) {
        for (int j = 0; j < 2 * n; ++j) {
            mesh.points.push_back(at(i, j));
        }
    }
    mesh.points.push_back(at(n, 0));
    const auto index = [&](int i, int j) {
        return static_cast<std::uint32_t>(i == 0 ? 0 : i == n ? 1 + (n - 1) * 2 * n : 1 + (i - 1) * 2 * n + j % (2 * n));
    };
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < 2 * n; ++j) {
            if (i > 0) {
                mesh.corners.push_back({index(i, j), index(i + 1, j), index(i, j + 1)});
            }
            if (i < n - 1) {
                mesh.corners.push_back({index(i, j + 1), index(i + 1, j), index(i + 1, j + 1)});
            }
        }
    }
    return mesh;
}

/// A box whose sides are divided into `n` by `n` squares.
Triangles Box(const Vec3& low, const Vec3& size, int n = 1) {
    Triangles mesh;
    const auto side = [&](const Vec3& corner, const Vec3& u, const Vec3& v) {
        const auto first = static_cast<std::uint32_t>(mesh.points.size());
        for (int i = 0; i <= n; ++i) {
            for (int j = 0; j <= n; ++j) {
                const double s = static_cast<double>(i) / n, t = static_cast<double>(j) / n;
                mesh.points.push_back({corner.x + u.x * s + v.x * t, corner.y + u.y * s + v.y * t, corner.z + u.z * s + v.z * t});
            }
        }
        const auto row = static_cast<std::uint32_t>(n + 1);
        for (std::uint32_t i = 0; i + 1 < row; ++i) {
            for (std::uint32_t j = 0; j + 1 < row; ++j) {
                const auto a = first + i * row + j;
                mesh.corners.push_back({a, a + row, a + 1});
                mesh.corners.push_back({a + 1, a + row, a + row + 1});
            }
        }
    };
    const Vec3 x{size.x, 0, 0}, y{0, size.y, 0}, z{0, 0, size.z};
    const Vec3 high{low.x + size.x, low.y + size.y, low.z + size.z};
    const Vec3 mx{-size.x, 0, 0}, my{0, -size.y, 0}, mz{0, 0, -size.z};
    side(low, y, x);
    side(low, x, z);
    side(low, z, y);
    side(high, mx, my);
    side(high, mz, mx);
    side(high, my, mz);
    return spark3d::kernel::JoinCorners(mesh);
}

double RadiusSpread(const Triangles& mesh) {
    double low = 1.0e9, high = 0.0;
    for (const auto& p : mesh.points) {
        const double r = std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z);
        low = std::min(low, r);
        high = std::max(high, r);
    }
    return high - low;
}

void RemoveNear(Triangles& mesh, const Vec3& p, double radius) {
    mesh.corners.erase(std::remove_if(mesh.corners.begin(), mesh.corners.end(),
                                      [&](const auto& c) {
                                          return std::any_of(c.begin(), c.end(), [&](std::uint32_t i) {
                                              const auto& q = mesh.points[i];
                                              return std::hypot(q.x - p.x, q.y - p.y, q.z - p.z) < radius;
                                          });
                                      }),
                       mesh.corners.end());
}

TEST(MeshEditTest, ChecksMeshes) {
    auto box = Box({0, 0, 0}, {10, 20, 30}, 3);
    EXPECT_NEAR(VolumeOf(box), 6000.0, 1.0e-6);
    EXPECT_TRUE(CheckMesh(box).Closed());
    std::swap(box.corners[0][0], box.corners[0][1]);
    EXPECT_EQ(CheckMesh(box).turnedEdges, 3);
    box.corners.erase(box.corners.begin());
    EXPECT_EQ(CheckMesh(box).openings, 1);
    EXPECT_FALSE(CheckMesh({}).Closed());
}

TEST(MeshEditTest, MeasuresDistances) {
    const auto ball = Ball({0, 0, 0}, 10, 48);
    const DistanceField field(ball);
    for (double r = 0.5; r < 30.0; r += 0.7) {
        const Vec3 p{r * 0.48, r * 0.6, r * 0.64};
        EXPECT_NEAR(field.Depth(p), 10.0 - r, 0.03) << r;
        EXPECT_NEAR(field.Winding(p), r < 10.0 ? 1.0 : 0.0, 0.05) << r;
    }
}

TEST(MeshEditTest, CombinesClosedMeshes) {
    if (!HasMeshBooleans()) {
        GTEST_SKIP() << "without Manifold";
    }
    const auto a = Box({0, 0, 0}, {10, 10, 10}), b = Box({5, 5, 5}, {10, 10, 10});
    const std::map<BooleanOp, double> volumes{{BooleanOp::Fuse, 1875.0}, {BooleanOp::Cut, 875.0}, {BooleanOp::Common, 125.0}};
    for (const auto& [op, volume] : volumes) {
        const auto made = CombineMeshes(a, b, op);
        ASSERT_TRUE(made.ok) << made.error;
        EXPECT_NEAR(VolumeOf(made.value), volume, 1.0e-6);
        EXPECT_TRUE(CheckMesh(made.value).Closed());
    }
    EXPECT_FALSE(CombineMeshes(a, Box({50, 0, 0}, {1, 1, 1}), BooleanOp::Common).ok) << "nothing shared";
    auto open = a;
    open.corners.pop_back();
    EXPECT_NE(CombineMeshes(open, b, BooleanOp::Cut).error.find("Repair"), std::string::npos);
}

TEST(MeshEditTest, CutsAtAPlane) {
    const auto box = Box({0, 0, 0}, {10, 10, 10}, 3);
    const Plane3 plane{{0, 0, 4}, {0, 0, 1}, {1, 0, 0}};
    const auto open = CutMesh(box, plane, false);
    ASSERT_TRUE(open.ok) << open.error;
    EXPECT_EQ(CheckMesh(open.value).openings, 1);
    EXPECT_TRUE(std::all_of(open.value.points.begin(), open.value.points.end(), [](const Vec3& p) { return p.z <= 4.0 + 1e-9; }));
    if (HasMeshBooleans()) {
        const auto closed = CutMesh(box, plane, true);
        ASSERT_TRUE(closed.ok) << closed.error;
        EXPECT_NEAR(VolumeOf(closed.value), 400.0, 1.0e-6);
        EXPECT_TRUE(CheckMesh(closed.value).Closed());
        const auto other = CutMesh(box, {{0, 0, 4}, {0, 0, -1}, {1, 0, 0}}, true);
        EXPECT_NEAR(VolumeOf(other.value), 600.0, 1.0e-6);
        EXPECT_FALSE(CutMesh(open.value, {{5, 0, 0}, {1, 0, 0}, {0, 1, 0}}, true).ok) << "an open mesh has no inside";
    }
    EXPECT_FALSE(CutMesh(box, {{0, 0, 40}, {0, 0, 1}, {1, 0, 0}}, false).ok) << "misses";
    EXPECT_FALSE(CutMesh(box, {{0, 0, -4}, {0, 0, 1}, {1, 0, 0}}, false).ok) << "takes all";
    EXPECT_FALSE(CutMesh(box, {{0, 0, 4}, {0, 0, 0}, {1, 0, 0}}, false).ok);
}

TEST(MeshEditTest, HollowsAMesh) {
    if (!HasMeshBooleans()) {
        GTEST_SKIP() << "without Manifold";
    }
    const auto ball = Ball({0, 0, 0}, 20, 40);
    const double third = 4.0 / 3.0 * std::numbers::pi;
    const auto inside = ShellMesh(ball, 2.0, ShellSide::Inside);
    ASSERT_TRUE(inside.ok) << inside.error;
    EXPECT_NEAR(VolumeOf(inside.value), third * (8000 - 5832), 60.0);
    const auto outside = ShellMesh(ball, 2.0, ShellSide::Outside);
    ASSERT_TRUE(outside.ok) << outside.error;
    EXPECT_NEAR(VolumeOf(outside.value), third * (10648 - 8000), 90.0);
    EXPECT_TRUE(CheckMesh(outside.value).Closed());
    EXPECT_FALSE(ShellMesh(ball, 25.0, ShellSide::Inside).ok);
    EXPECT_FALSE(ShellMesh(ball, 0.0, ShellSide::Inside).ok);
    EXPECT_FALSE(ShellMesh(ball, 2.0, ShellSide::Inside, 0.01).ok) << "far too many triangles";
}

TEST(MeshEditTest, SmoothsBumpsButKeepsTheSize) {
    auto ball = Ball({0, 0, 0}, 20, 40);
    for (std::size_t i = 0; i < ball.points.size(); ++i) {
        const double bump = 1.0 + 0.01 * (static_cast<double>(i * 7919 % 101) / 50.0 - 1.0);
        ball.points[i] = {ball.points[i].x * bump, ball.points[i].y * bump, ball.points[i].z * bump};
    }
    const auto smooth = SmoothMesh(ball, 10, false);
    ASSERT_TRUE(smooth.ok) << smooth.error;
    EXPECT_LT(RadiusSpread(smooth.value), 0.6 * RadiusSpread(ball));
    EXPECT_NEAR(VolumeOf(smooth.value), VolumeOf(ball), 0.01 * VolumeOf(ball));

    const auto box = Box({0, 0, 0}, {10, 10, 10}, 6);
    EXPECT_NEAR(VolumeOf(SmoothMesh(box, 50, true).value), 1000.0, 1.0e-6) << "sharp edges stay";
    const auto round = SmoothMesh(box, 50, false).value;
    EXPECT_NEAR(VolumeOf(round), 1000.0, 20.0);
    EXPECT_TRUE(std::none_of(round.points.begin(), round.points.end(), [](const Vec3& p) {
        return std::hypot(p.x, p.y, p.z) < 0.3;
    })) << "the corners are round now";
    EXPECT_FALSE(SmoothMesh(box, 0, true).ok);
}

TEST(MeshEditTest, MakesEvenTriangles) {
    for (const double length : {1.5, 4.0}) {
        const auto box = RemeshMesh(Box({0, 0, 0}, {10, 20, 30}), length, true);
        ASSERT_TRUE(box.ok) << box.error;
        EXPECT_NEAR(VolumeOf(box.value), 6000.0, 1.0e-6) << "the box keeps its edges";
        EXPECT_TRUE(CheckMesh(box.value).Closed());
        const double expected = 2200.0 / (0.433 * length * length);
        EXPECT_NEAR(static_cast<double>(box.value.corners.size()), expected, expected * 0.4);
    }
    const auto ball = RemeshMesh(Ball({0, 0, 0}, 20, 40), 2.0, true);
    ASSERT_TRUE(ball.ok);
    EXPECT_TRUE(CheckMesh(ball.value).Closed());
    EXPECT_LT(RadiusSpread(ball.value), 0.1);
    double longest = 0.0, shortest = 1.0e9;
    for (const auto& c : ball.value.corners) {
        const auto &a = ball.value.points[c[0]], &b = ball.value.points[c[1]];
        const double side = std::hypot(a.x - b.x, a.y - b.y, a.z - b.z);
        longest = std::max(longest, side);
        shortest = std::min(shortest, side);
    }
    EXPECT_LT(longest, 3.5);
    EXPECT_GT(shortest, 0.8);
    EXPECT_FALSE(RemeshMesh(Ball({0, 0, 0}, 20), 0.001, true).ok) << "far too many";
    EXPECT_FALSE(RemeshMesh({}, 1.0, true).ok);
}

TEST(MeshEditTest, RepairsWhatIsWrong) {
    auto ball = Ball({0, 0, 0}, 20, 30);
    const double volume = VolumeOf(ball);
    RemoveNear(ball, {20, 0, 0}, 5.0);
    RemoveNear(ball, {0, 0, 20}, 4.0);
    for (std::size_t i = 0; i < ball.corners.size(); i += 3) {
        std::swap(ball.corners[i][0], ball.corners[i][1]);
    }
    ball.corners.push_back(ball.corners[10]);
    const auto fin = static_cast<std::uint32_t>(ball.points.size());
    ball.points.push_back({0, 40, 0});
    ball.corners.push_back({ball.corners[200][0], ball.corners[200][1], fin});
    RepairReport report;
    const auto fixed = RepairMesh(ball, &report);
    ASSERT_TRUE(fixed.ok) << fixed.error;
    EXPECT_TRUE(CheckMesh(fixed.value).Closed());
    EXPECT_NEAR(VolumeOf(fixed.value), volume, volume * 0.01) << "the patches follow the ball";
    EXPECT_EQ(report.closedOpenings, 2);
    EXPECT_EQ(report.removedTriangles, 2);
    EXPECT_EQ(report.turnedPieces, 1);
    EXPECT_LT(RadiusSpread(fixed.value), 1.2);

    // A hollow space keeps facing inwards.
    auto hollow = Ball({0, 0, 0}, 20);
    const auto inner = Ball({0, 0, 0}, 10);
    const auto first = static_cast<std::uint32_t>(hollow.points.size());
    hollow.points.insert(hollow.points.end(), inner.points.begin(), inner.points.end());
    for (const auto& c : inner.corners) {
        hollow.corners.push_back({first + c[0], first + c[2], first + c[1]});
    }
    EXPECT_NEAR(VolumeOf(RepairMesh(hollow).value), VolumeOf(hollow), 1.0e-6);
    EXPECT_FALSE(RepairMesh({}).ok);
}

TEST(MeshEditTest, RebuildsAMeshWithOpenings) {
    if (!HasMeshBooleans()) {
        GTEST_SKIP() << "without Manifold";
    }
    auto ball = Ball({0, 0, 0}, 20, 30);
    const double volume = VolumeOf(ball);
    RemoveNear(ball, {20, 0, 0}, 5.0);
    const auto solid = RebuildMesh(ball);
    ASSERT_TRUE(solid.ok) << solid.error;
    EXPECT_TRUE(CheckMesh(solid.value).Closed());
    EXPECT_NEAR(VolumeOf(solid.value), volume, volume * 0.03);
}

TEST(MeshEditTest, ErasesABumpAndFillsItSmoothly) {
    auto ball = Ball({0, 0, 0}, 20, 40);
    for (auto& p : ball.points) {
        const double away = std::hypot(p.x - 20, p.y, p.z);
        const double bump = away < 3.0 ? 1.0 + 0.1 * (1.0 - away / 3.0) : 1.0;
        p = {p.x * bump, p.y * bump, p.z * bump};
    }
    ASSERT_GT(RadiusSpread(ball), 1.5);
    const auto flat = EraseAndFill(ball, {{22, 0, 0}}, 6.0);
    ASSERT_TRUE(flat.ok) << flat.error;
    EXPECT_TRUE(CheckMesh(flat.value).Closed());
    EXPECT_LT(RadiusSpread(flat.value), 0.2);

    auto open = Ball({0, 0, 0}, 20, 40);
    RemoveNear(open, {20, 0, 0}, 4.0);
    RemoveNear(open, {-20, 0, 0}, 4.0);
    const auto one = EraseAndFill(open, {{19, 0, 4}}, 0.0);
    ASSERT_TRUE(one.ok) << one.error;
    EXPECT_EQ(CheckMesh(one.value).openings, 1) << "only the opening that was clicked";
    const auto away = EraseAndFill(open, {{0, 0, 20}}, 4.0);
    ASSERT_TRUE(away.ok) << away.error;
    EXPECT_EQ(CheckMesh(away.value).openings, 2) << "older openings stay";
    EXPECT_FALSE(EraseAndFill(ball, {}, 1.0).ok);
    EXPECT_FALSE(EraseAndFill(ball, {{20, 0, 0}}, 0.0).ok) << "no opening";
}

TEST(MeshEditTest, BridgesTwoOpenings) {
    auto both = Ball({0, 0, 0}, 10, 24);
    const auto second = Ball({30, 0, 0}, 10, 18);
    const auto first = static_cast<std::uint32_t>(both.points.size());
    both.points.insert(both.points.end(), second.points.begin(), second.points.end());
    for (const auto& c : second.corners) {
        both.corners.push_back({first + c[0], first + c[1], first + c[2]});
    }
    EXPECT_FALSE(BridgeOpenings(both, {10, 0, 0}, {20, 0, 0}).ok) << "no openings yet";
    RemoveNear(both, {10, 0, 0}, 4.0);
    RemoveNear(both, {20, 0, 0}, 4.0);
    const auto joined = BridgeOpenings(both, {10, 0, 0}, {20, 0, 0});
    ASSERT_TRUE(joined.ok) << joined.error;
    const auto check = CheckMesh(joined.value);
    EXPECT_TRUE(check.Closed()) << check.openings << " " << check.badEdges << " " << check.turnedEdges;
    EXPECT_EQ(check.pieces, 1);
    EXPECT_GT(VolumeOf(joined.value), VolumeOf(both));
    EXPECT_FALSE(BridgeOpenings(both, {10, 0, 0}, {10, 1, 0}).ok) << "the same opening twice";
}

TEST(MeshEditTest, FindsLinesAndArcsInASection) {
    const auto square = SectionOf(Box({0, 0, 0}, {10, 20, 30}, 5), {{0, 0, 10}, {0, 0, 1}, {1, 0, 0}});
    ASSERT_EQ(square.size(), 1u);
    EXPECT_TRUE(square[0].closed);
    const auto sides = FitCurves(square[0], 0.01);
    ASSERT_EQ(sides.size(), 4u);
    for (const auto& side : sides) {
        EXPECT_EQ(side.kind, FittedCurve::Kind::Line);
    }
    const auto equator = SectionOf(Ball({5, 0, 0}, 10, 40), {{0, 0, 0.001}, {0, 0, 1}, {1, 0, 0}});
    ASSERT_EQ(equator.size(), 1u);
    const auto circle = FitCurves(equator[0], 0.01);
    ASSERT_EQ(circle.size(), 1u);
    EXPECT_EQ(circle[0].kind, FittedCurve::Kind::Circle);
    EXPECT_NEAR(circle[0].radius, 10.0, 0.01);
    EXPECT_NEAR(circle[0].center.u, 5.0, 0.01);

    // A slot: two lines and two half circles.
    SectionLine slot;
    slot.closed = true;
    for (int i = 0; i <= 24; ++i) {
        const double a = std::numbers::pi * (i / 24.0 - 0.5);
        slot.points.push_back({20 + 5 * std::cos(a), 5 * std::sin(a)});
    }
    for (int i = 0; i <= 24; ++i) {
        const double a = std::numbers::pi * (i / 24.0 + 0.5);
        slot.points.push_back({5 * std::cos(a), 5 * std::sin(a)});
    }
    const auto parts = FitCurves(slot, 0.01);
    int arcs = 0;
    double straight = 0.0;
    for (const auto& part : parts) {
        arcs += part.kind == FittedCurve::Kind::Arc ? 1 : 0;
        straight += part.kind == FittedCurve::Kind::Line ? std::hypot(part.end.u - part.start.u, part.end.v - part.start.v) : 0;
        if (part.kind == FittedCurve::Kind::Arc) {
            EXPECT_NEAR(part.radius, 5.0, 0.02);
        }
    }
    EXPECT_GE(arcs, 2);
    EXPECT_LE(parts.size(), 5u);
    EXPECT_NEAR(straight, 40.0, 1.5);
}

/// A pipe around the Z axis with closed ends.
Triangles Pipe(double radius, double length, int around) {
    Triangles mesh;
    for (int i = 0; i < around; ++i) {
        const double angle = 2.0 * std::numbers::pi * i / around;
        mesh.points.push_back({radius * std::cos(angle), radius * std::sin(angle), 0});
        mesh.points.push_back({radius * std::cos(angle), radius * std::sin(angle), length});
    }
    mesh.points.push_back({0, 0, 0});
    mesh.points.push_back({0, 0, length});
    const auto count = static_cast<std::uint32_t>(around);
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto a = 2 * i, b = 2 * ((i + 1) % count);
        mesh.corners.push_back({a, b, a + 1});
        mesh.corners.push_back({b, b + 1, a + 1});
        mesh.corners.push_back({2 * count, b, a});
        mesh.corners.push_back({2 * count + 1, a + 1, b + 1});
    }
    return mesh;
}

TEST(MeshEditTest, RaisesATextureOnAFlatSide) {
    const auto box = Box({0, 0, 0}, {40, 40, 10});
    Texture texture;
    texture.place = {20, 20, 10};
    texture.width = texture.height = 24;
    for (const auto pattern : {TexturePattern::Bumps, TexturePattern::Hexagons, TexturePattern::Knurl, TexturePattern::Ribs,
                               TexturePattern::Waves}) {
        texture.pattern = pattern;
        const auto made = AddTexture(box, texture);
        ASSERT_TRUE(made.ok) << made.error;
        EXPECT_TRUE(CheckMesh(made.value).Closed());
        const double added = VolumeOf(made.value) - 16000.0;
        EXPECT_GT(added, 0.2 * 24 * 24 * 0.5) << static_cast<int>(pattern);
        EXPECT_LT(added, 0.95 * 24 * 24 * 0.5) << static_cast<int>(pattern);
        for (const auto& p : made.value.points) {
            EXPECT_LE(p.z, 10.5 + 1.0e-9);
            EXPECT_TRUE(p.z <= 10.0 + 1.0e-9 || (std::abs(p.x - 20) < 12.01 && std::abs(p.y - 20) < 12.01));
        }
    }
    texture.pattern = TexturePattern::Bumps;
    texture.depth = -0.5;
    EXPECT_LT(VolumeOf(AddTexture(box, texture).value), 16000.0) << "sunk";
    // Bumps that grow from left to right
    texture.depth = 0.5;
    texture.size = 0.0;
    texture.endSize = 1.0;
    double left = 0.0, right = 0.0;
    for (const auto& p : AddTexture(box, texture).value.points) {
        (p.x < 20 ? left : right) += std::max(0.0, p.z - 10.0);
    }
    EXPECT_GT(right, 3.0 * left);
    texture.spacing = 0.001;
    EXPECT_FALSE(AddTexture(box, texture).ok) << "far too many triangles";
}

TEST(MeshEditTest, WrapsAPictureAroundAPipe) {
    Texture texture;
    texture.pattern = TexturePattern::Picture;
    EXPECT_FALSE(AddTexture(Pipe(10, 40, 96), texture).ok) << "no picture";
    // High on its left half
    texture.picture = {40, 20, {}};
    for (int i = 0; i < 40 * 20; ++i) {
        texture.picture.levels.push_back(i % 40 < 20 ? '\xff' : '\0');
    }
    texture.place = {10, 0, 20};
    texture.width = 40; // Nearly two thirds of the way around
    texture.depth = 1.0;
    const auto made = AddTexture(Pipe(10, 40, 96), texture);
    ASSERT_TRUE(made.ok) << made.error;
    EXPECT_TRUE(CheckMesh(made.value).Closed());
    EXPECT_NEAR(VolumeOf(made.value) - VolumeOf(Pipe(10, 40, 96)), 20 * 20 * 1.05, 25.0);
    double low = 7.0, high = -7.0;
    for (const auto& p : made.value.points) {
        if (std::hypot(p.x, p.y) > 10.9) {
            low = std::min(low, std::atan2(p.y, p.x) * 10.0);
            high = std::max(high, std::atan2(p.y, p.x) * 10.0);
            EXPECT_NEAR(p.z, 20.0, 10.2);
        }
    }
    // Seen from outside with Z up, left is toward -Y at this place.
    EXPECT_NEAR(low, -20.0, 0.6);
    EXPECT_NEAR(high, 0.0, 0.6);
}

struct NetNumbers {
    int faces = 0, squares = 0;
    int regular = 0;  // Points inside where four faces meet
    int euler = 0;    // Points minus edges plus faces: 2 for a ball, 0 for a ring
    bool sound = true; // Every edge between two faces, or one at a rim, that run opposite ways
};
NetNumbers NumbersOf(const spark3d::meshedit::QuadNet& net) {
    NetNumbers out;
    std::map<std::pair<int, int>, int> directed;
    std::vector<int> around(net.points.size(), 0);
    for (const auto& face : net.faces) {
        ++out.faces;
        out.squares += face.size() == 4;
        for (std::size_t i = 0; i < face.size(); ++i) {
            out.sound = out.sound && ++directed[{face[i], face[(i + 1) % face.size()]}] == 1;
            ++around[static_cast<std::size_t>(face[i])];
        }
    }
    int edges = 0;
    for (const auto& [ends, count] : directed) {
        edges += ends.first < ends.second || !directed.contains({ends.second, ends.first});
    }
    out.regular = static_cast<int>(std::count(around.begin(), around.end(), 4));
    out.euler = static_cast<int>(net.points.size()) - edges + out.faces;
    return out;
}

TEST(MeshEditTest, LaysQuadsOverABall) {
    const auto net = QuadsOver(Ball({0, 0, 0}, 10.0), 200, true);
    ASSERT_TRUE(net.ok) << net.error;
    const auto numbers = NumbersOf(net.value);
    std::cout << numbers.faces << " faces, " << numbers.squares << " quads, " << numbers.regular << " of " << net.value.points.size() << "\n";
    EXPECT_TRUE(numbers.sound);
    EXPECT_EQ(numbers.euler, 2);
    EXPECT_NEAR(numbers.faces, 200, 50);
    EXPECT_GT(numbers.squares, 0.9 * numbers.faces);
    EXPECT_GT(numbers.regular, static_cast<int>(net.value.points.size() * 3 / 4));
}

TEST(MeshEditTest, LaysQuadsAlongTheEdgesOfABox) {
    const auto net = QuadsOver(Box({0, 0, 0}, {40, 20, 10}), 112, true);
    ASSERT_TRUE(net.ok) << net.error;
    const auto numbers = NumbersOf(net.value);
    std::cout << numbers.faces << " faces, " << numbers.squares << " quads, " << numbers.regular << " of " << net.value.points.size() << "\n";
    EXPECT_TRUE(numbers.sound);
    EXPECT_EQ(numbers.euler, 2);
    EXPECT_EQ(numbers.squares, numbers.faces);
    EXPECT_NEAR(numbers.faces, 112, 20);
    EXPECT_NEAR(static_cast<double>(net.value.sharp.size()), 280.0 / 5.0, 8.0);
}

TEST(MeshEditTest, LaysQuadsOverAPipe) {
    const auto net = QuadsOver(Pipe(10, 40, 96), 300, true);
    ASSERT_TRUE(net.ok) << net.error;
    const auto numbers = NumbersOf(net.value);
    std::cout << numbers.faces << " faces, " << numbers.squares << " quads, " << numbers.regular << " of " << net.value.points.size() << "\n";
    EXPECT_TRUE(numbers.sound);
    EXPECT_EQ(numbers.euler, 2);
    EXPECT_GT(numbers.squares, 0.9 * numbers.faces);
}

} // namespace
