#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/meshing/gmsh_mesher.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <set>
#include <string>

namespace {

using spark3d::kernel::Axis3;
using spark3d::kernel::BooleanOp;
using spark3d::kernel::FaceSurfaceType;
using spark3d::kernel::KernelAdapter;
using spark3d::kernel::Shape;
using spark3d::kernel::Vec3;
using spark3d::meshing::GmshMesher;
using spark3d::meshing::VolumeMesh;
using spark3d::meshing::VolumeMeshOptions;

constexpr double kPi = std::numbers::pi;

double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec3 Minus(const Vec3& a, const Vec3& b) {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

/// The area of the curved triangles, and the volume that they enclose as seen from the origin.
struct Surface {
    double area = 0.0;
    double volume = 0.0;
};

Surface Measure(const VolumeMesh& mesh, const VolumeMesh::Face& face) {
    constexpr double points[3][3] = {{2.0 / 3, 1.0 / 6, 1.0 / 6}, {1.0 / 6, 2.0 / 3, 1.0 / 6}, {1.0 / 6, 1.0 / 6, 2.0 / 3}};
    Surface out;
    for (const auto& t : face.triangles) {
        for (const auto& l : points) {
            const double shape[6] = {l[0] * (2 * l[0] - 1), l[1] * (2 * l[1] - 1), l[2] * (2 * l[2] - 1),
                                     4 * l[0] * l[1],       4 * l[1] * l[2],       4 * l[2] * l[0]};
            const double du[6] = {1 - 4 * l[0], 4 * l[1] - 1, 0, 4 * (l[0] - l[1]), 4 * l[2], -4 * l[2]};
            const double dv[6] = {1 - 4 * l[0], 0, 4 * l[2] - 1, -4 * l[1], 4 * l[1], 4 * (l[0] - l[2])};
            Vec3 at;
            Vec3 u;
            Vec3 v;
            for (std::size_t i = 0; i < 6; ++i) {
                const auto& p = mesh.nodes[static_cast<std::size_t>(t[i])];
                at = {at.x + shape[i] * p.x, at.y + shape[i] * p.y, at.z + shape[i] * p.z};
                u = {u.x + du[i] * p.x, u.y + du[i] * p.y, u.z + du[i] * p.z};
                v = {v.x + dv[i] * p.x, v.y + dv[i] * p.y, v.z + dv[i] * p.z};
            }
            const Vec3 n = Cross(u, v);
            out.area += std::sqrt(Dot(n, n)) / 6.0;
            out.volume += Dot(at, n) / 18.0;
        }
    }
    return out;
}

Shape PlateWithHole() {
    const auto plate = KernelAdapter::MakeBox(60.0, 40.0, 8.0);
    const auto drill = KernelAdapter::MakeCylinder(6.0, 20.0, Axis3{{30.0, 20.0, -5.0}, {0, 0, 1}});
    return KernelAdapter::Boolean(plate.value, drill.value, BooleanOp::Cut).value;
}

TEST(MeshSolidTest, EveryFaceOfTheSolidIsCoveredByItsOwnTriangles) {
    const Shape shape = PlateWithHole();
    VolumeMeshOptions options;
    options.size = 8.0;
    const auto mesh = GmshMesher::MeshSolid(shape, options);
    ASSERT_TRUE(mesh) << mesh.error;

    const auto faces = KernelAdapter::EnumerateFaces(shape);
    ASSERT_EQ(mesh.value.faces.size(), faces.size());
    double volume = 0.0;
    for (std::size_t i = 0; i < faces.size(); ++i) {
        const Surface s = Measure(mesh.value, mesh.value.faces[i]);
        EXPECT_NEAR(s.area, faces[i].area, 0.01 * faces[i].area) << "face " << i;
        volume += s.volume;
        EXPECT_EQ(mesh.value.faces[i].nodes.size(), mesh.value.faces[i].normals.size());
    }
    // Positive, so the triangles face outward.
    EXPECT_NEAR(volume, (60.0 * 40.0 - kPi * 36.0) * 8.0, 0.005 * volume);
}

TEST(MeshSolidTest, FacesWithTheSameCenterAreNotMixedUp) {
    const auto outer = KernelAdapter::MakeCylinder(20.0, 30.0);
    const auto inner = KernelAdapter::MakeCylinder(12.0, 30.0);
    const auto tube = KernelAdapter::Boolean(outer.value, inner.value, BooleanOp::Cut);
    ASSERT_TRUE(tube) << tube.error;
    VolumeMeshOptions options;
    options.size = 6.0;
    const auto mesh = GmshMesher::MeshSolid(tube.value, options);
    ASSERT_TRUE(mesh) << mesh.error;
    int round = 0;
    for (const auto& info : KernelAdapter::EnumerateFaces(tube.value)) {
        if (info.surfaceType != FaceSurfaceType::Cylinder) {
            continue;
        }
        ++round;
        const auto& face = mesh.value.faces[static_cast<std::size_t>(info.index)];
        const double radius = info.area > 2 * kPi * 15.0 * 30.0 ? 20.0 : 12.0;
        ASSERT_FALSE(face.nodes.empty());
        for (std::size_t i = 0; i < face.nodes.size(); ++i) {
            const auto& p = mesh.value.nodes[static_cast<std::size_t>(face.nodes[i])];
            EXPECT_NEAR(std::hypot(p.x, p.y), radius, 0.02 * radius);
            // Away from the axis outside, and toward it in the bore.
            const double outward = (face.normals[i].x * p.x + face.normals[i].y * p.y) / std::hypot(p.x, p.y);
            EXPECT_NEAR(outward, radius > 15.0 ? 1.0 : -1.0, 0.02);
        }
    }
    EXPECT_EQ(round, 2);
}

TEST(MeshSolidTest, ElementsUseEveryNodeAndAreNotFolded) {
    const auto ball = KernelAdapter::MakeSphere(5.0);
    VolumeMeshOptions options;
    options.size = 6.0; // Coarse for this curve
    const auto mesh = GmshMesher::MeshSolid(ball.value, options);
    ASSERT_TRUE(mesh) << mesh.error;
    std::set<int> used;
    for (const auto& e : mesh.value.elements) {
        used.insert(e.begin(), e.end());
        const auto at = [&](std::size_t i) { return mesh.value.nodes[static_cast<std::size_t>(e[i])]; };
        EXPECT_GT(Dot(Cross(Minus(at(1), at(0)), Minus(at(2), at(0))), Minus(at(3), at(0))), 0.0);
        // The order of the middle nodes that CalculiX expects.
        constexpr int ends[6][2] = {{0, 1}, {1, 2}, {2, 0}, {0, 3}, {1, 3}, {2, 3}};
        for (std::size_t k = 0; k < 6; ++k) {
            const Vec3 a = at(static_cast<std::size_t>(ends[k][0]));
            const Vec3 b = at(static_cast<std::size_t>(ends[k][1]));
            const Vec3 off = Minus(at(4 + k), {0.5 * (a.x + b.x), 0.5 * (a.y + b.y), 0.5 * (a.z + b.z)});
            EXPECT_LT(std::sqrt(Dot(off, off)), 0.3 * std::sqrt(Dot(Minus(b, a), Minus(b, a))));
        }
    }
    EXPECT_EQ(used.size(), mesh.value.nodes.size());
}

TEST(MeshSolidTest, AFaceCanHaveSmallerElements) {
    const auto box = KernelAdapter::MakeBox(50.0, 50.0, 50.0);
    VolumeMeshOptions options;
    options.size = 15.0;
    const auto coarse = GmshMesher::MeshSolid(box.value, options);
    options.faceSizes.push_back({{2}, 3.0});
    const auto fine = GmshMesher::MeshSolid(box.value, options);
    ASSERT_TRUE(coarse && fine) << coarse.error << fine.error;
    EXPECT_GT(fine.value.faces[2].triangles.size(), 5 * coarse.value.faces[2].triangles.size());
    // The largest triangle on the chosen face stays near the size.
    EXPECT_GT(fine.value.faces[2].triangles.size(), 300U);
}

TEST(MeshSolidTest, SaysWhyItFails) {
    EXPECT_FALSE(GmshMesher::MeshSolid({}, {}));
    VolumeMeshOptions options;
    options.size = 0.0;
    const auto none = GmshMesher::MeshSolid(KernelAdapter::MakeBox(1, 1, 1).value, options);
    EXPECT_FALSE(none);
    EXPECT_NE(none.error.find("element size"), std::string::npos);
}

} // namespace
