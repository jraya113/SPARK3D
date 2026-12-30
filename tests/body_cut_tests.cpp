#include "spark3d/meshing/gmsh_mesher.hpp"
#include "spark3d/simulation/body_cut.hpp"
#include "study_fixture.hpp"

#include <gtest/gtest.h>

#include <cmath>

namespace {

using namespace spark3d::tests;

double Area(const std::vector<Vec3>& points, const std::vector<std::array<int, 3>>& triangles) {
    double sum = 0.0;
    for (const auto& t : triangles) {
        const Vec3 a = points[static_cast<std::size_t>(t[0])];
        const Vec3 b = points[static_cast<std::size_t>(t[1])];
        const Vec3 c = points[static_cast<std::size_t>(t[2])];
        const Vec3 u{b.x - a.x, b.y - a.y, b.z - a.z};
        const Vec3 v{c.x - a.x, c.y - a.y, c.z - a.z};
        sum += 0.5 * std::hypot(u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x);
    }
    return sum;
}

StudyResult Meshed(const Shape& shape) {
    StudyResult r;
    r.study = NewStudy(StudyKind::Stress, 4.0);
    spark3d::meshing::VolumeMeshOptions options;
    options.size = 4.0;
    r.mesh = spark3d::meshing::GmshMesher::MeshSolid(shape, options).value;
    return r;
}

TEST(BodyCutTest, ABoxGetsAFlatFaceWhereItIsCut) {
    const auto r = Meshed(KernelAdapter::MakeBox(30.0, 20.0, 10.0).value);
    const auto cut = CutBodies(r, {}, {{1.0, 0.0, 0.0}, 12.5});
    const auto places = cut.Places(r.mesh.nodes);
    EXPECT_NEAR(Area(places, cut.inside), 20.0 * 10.0, 1.0e-6);
    EXPECT_NEAR(Area(places, cut.outside), 2.0 * 12.5 * (20.0 + 10.0) + 20.0 * 10.0, 1.0e-6) << "the side with small X stays";
    for (const auto& t : cut.inside) {
        for (const int p : t) {
            EXPECT_NEAR(places[static_cast<std::size_t>(p)].x, 12.5, 1.0e-9);
        }
    }
    // A value that grows evenly is exact on the cut.
    std::vector<double> x;
    for (const auto& n : r.mesh.nodes) {
        x.push_back(3.0 * n.x + n.y);
    }
    const auto values = cut.Values(x);
    for (std::size_t i = 0; i < places.size(); ++i) {
        EXPECT_NEAR(values[i], 3.0 * places[i].x + places[i].y, 1.0e-9);
    }
}

TEST(BodyCutTest, APlaneBesideTheBodyTakesAllOrNothing) {
    const auto r = Meshed(KernelAdapter::MakeBox(30.0, 20.0, 10.0).value);
    const auto all = CutBodies(r, {}, {{0.0, 0.0, 1.0}, 50.0});
    EXPECT_TRUE(all.inside.empty());
    EXPECT_NEAR(Area(all.Places(r.mesh.nodes), all.outside), 2.0 * (600.0 + 300.0 + 200.0), 1.0e-6);
    EXPECT_TRUE(CutBodies(r, {}, {{0.0, 0.0, 1.0}, -1.0}).points.empty());
}

TEST(FirstHitTest, FindsTheTriangleInFront) {
    const std::vector<Vec3> points{{0, 0, 0}, {10, 0, 0}, {0, 10, 0}, {0, 0, 5}, {10, 0, 5}, {0, 10, 5}};
    const std::vector<std::array<int, 3>> triangles{{0, 1, 2}, {3, 4, 5}};
    const auto hit = FirstHit(points, triangles, {2.0, 3.0, 20.0}, {0.0, 0.0, -1.0});
    ASSERT_TRUE(hit);
    EXPECT_EQ(hit->points[0], 3) << "the nearer one";
    EXPECT_NEAR(hit->distance, 15.0, 1.0e-12);
    EXPECT_NEAR(hit->weights[1], 0.2, 1.0e-12);
    EXPECT_NEAR(hit->weights[2], 0.3, 1.0e-12);
    EXPECT_FALSE(FirstHit(points, triangles, {9.0, 9.0, 20.0}, {0.0, 0.0, -1.0}));
    EXPECT_FALSE(FirstHit(points, triangles, {2.0, 3.0, 20.0}, {0.0, 0.0, 1.0})) << "behind";
}

} // namespace
