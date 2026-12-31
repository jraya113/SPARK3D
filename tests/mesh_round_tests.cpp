// Round parts of a mesh become exact faces again. Every mesh here goes through an STL file, which only
// keeps about seven digits, like the files that people import.
#include "spark3d/io/file_formats.hpp"
#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/mesh_shape.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <map>
#include <numbers>
#include <string>
#include <vector>

namespace {

using spark3d::kernel::BooleanOp;
using spark3d::kernel::FaceSurfaceType;
using spark3d::kernel::FilletSpec;
using spark3d::kernel::KernelAdapter;
using spark3d::kernel::Shape;
using spark3d::kernel::Triangles;
using spark3d::kernel::Vec2;
namespace io = spark3d::io;
namespace kernel = spark3d::kernel;

using Kinds = std::map<FaceSurfaceType, int>;
constexpr double kPi = std::numbers::pi;

class MeshRoundTest : public ::testing::Test {
protected:
    void SetUp() override {
        const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
        file = std::filesystem::temp_directory_path() / (std::string("spark3d_round_") + info->name() + ".stl");
    }
    void TearDown() override {
        std::error_code ec;
        std::filesystem::remove(file, ec);
    }

    Triangles MeshOf(const Shape& shape, double deflection = 0.05) const {
        const auto written = io::IoPipeline::ExportStl(shape, file, true, deflection);
        EXPECT_TRUE(written.ok) << written.error;
        const auto read = io::ReadMeshFile(file);
        EXPECT_TRUE(read.ok) << read.error;
        return read.ok && read.value.size() == 1 ? read.value.front().mesh : Triangles{};
    }

    /// The solid made from the mesh of a shape has the same faces and the same volume as the shape.
    Shape ExpectSameFaces(const Shape& shape, double deflection = 0.05) const {
        const Triangles mesh = MeshOf(shape, deflection);
        const auto solid = kernel::SolidFromMesh(mesh);
        EXPECT_TRUE(solid.ok) << solid.error;
        if (!solid) {
            return {};
        }
        EXPECT_TRUE(KernelAdapter::Validate(solid.value).isValid);
        EXPECT_EQ(KindsOf(solid.value), KindsOf(shape));
        const double volume = KernelAdapter::ComputeVolume(shape).value;
        EXPECT_NEAR(KernelAdapter::ComputeVolume(solid.value).value, volume, 1.0e-4 * volume);
        EXPECT_EQ(kernel::EstimateFaces(mesh), KernelAdapter::EnumerateFaces(shape).size());
        return solid.value;
    }

    /// A corner that some program put `off` beside the edge from `a` to `b`, inside the flat face with
    /// this normal. A triangle as narrow as that remains between the corner and the edge.
    static Triangles WithCornerBeside(Triangles mesh, const kernel::Vec3& a, const kernel::Vec3& b, const kernel::Vec3& inward,
                                      double off) {
        const auto isAt = [&mesh](std::uint32_t p, const kernel::Vec3& place) {
            const auto& q = mesh.points[p];
            return std::hypot(q.x - place.x, q.y - place.y, q.z - place.z) < 1.0e-3;
        };
        const auto besideAt = [&](double t) {
            return kernel::Vec3{a.x + t * (b.x - a.x) + off * inward.x, a.y + t * (b.y - a.y) + off * inward.y,
                                a.z + t * (b.z - a.z) + off * inward.z};
        };
        for (std::size_t t = 0; t < mesh.corners.size(); ++t) {
            for (std::size_t s = 0; s < 3; ++s) {
                const auto i = mesh.corners[t][s];
                const auto j = mesh.corners[t][(s + 1) % 3];
                const auto k = mesh.corners[t][(s + 2) % 3];
                if (!isAt(i, a) || !isAt(j, b)) {
                    continue;
                }
                const auto p = static_cast<std::uint32_t>(mesh.points.size());
                mesh.points.push_back(besideAt(0.12));
                mesh.corners[t] = {i, p, k};
                mesh.corners.push_back({p, j, k});
                mesh.corners.push_back({i, j, p});
                return mesh;
            }
        }
        ADD_FAILURE() << "no triangle has this side";
        return mesh;
    }

    static Kinds KindsOf(const Shape& shape) {
        Kinds kinds;
        for (const auto& face : KernelAdapter::EnumerateFaces(shape)) {
            ++kinds[face.surfaceType];
        }
        return kinds;
    }

    static Shape Cut(const Shape& a, const Shape& b) { return KernelAdapter::Boolean(a, b, BooleanOp::Cut).value; }

    std::filesystem::path file;
};

// Some programs write such corners into their files. They tilted the wall by a millionth and divided
// its edge, so that Find Features no longer saw a pocket.
TEST_F(MeshRoundTest, ACornerJustBesideAnEdgeChangesNothing) {
    const auto box = KernelAdapter::MakeBox(72.0, 52.0, 28.0, {90.0, 100.0, 2.0});
    ASSERT_TRUE(box.ok) << box.error;
    std::vector<int> corner;
    for (const auto& edge : KernelAdapter::EnumerateEdges(box.value)) {
        if (edge.midpoint.x > 161.0 && edge.midpoint.y > 151.0) {
            corner.push_back(edge.index);
        }
    }
    const auto rounded = KernelAdapter::FilletEdges(box.value, corner, 4.0);
    ASSERT_TRUE(rounded.ok) << rounded.error;
    for (const Shape& shape : {box.value, rounded.value}) {
        // Seen from below, the outline of the bottom runs against the direction of X here.
        const Triangles mesh = WithCornerBeside(MeshOf(shape), {162.0, 100.0, 2.0}, {90.0, 100.0, 2.0}, {0.0, 1.0, 0.0}, 0.0003);
        const auto solid = kernel::SolidFromMesh(mesh);
        ASSERT_TRUE(solid.ok) << solid.error;
        EXPECT_TRUE(KernelAdapter::Validate(solid.value).isValid);
        EXPECT_EQ(KindsOf(solid.value), KindsOf(shape));
        EXPECT_EQ(KernelAdapter::EnumerateEdges(solid.value).size(), KernelAdapter::EnumerateEdges(shape).size());
        for (const auto& face : KernelAdapter::EnumerateFaces(solid.value)) {
            if (face.surfaceType == FaceSurfaceType::Plane) {
                const double most = std::max({std::abs(face.normal.x), std::abs(face.normal.y), std::abs(face.normal.z)});
                EXPECT_LT(std::abs(face.normal.x) + std::abs(face.normal.y) + std::abs(face.normal.z) - most, 1.0e-8) << "a wall leans";
            }
        }
    }
}

TEST_F(MeshRoundTest, SimpleRoundBodies) {
    ExpectSameFaces(KernelAdapter::MakeCylinder(10, 30).value);
    ExpectSameFaces(KernelAdapter::MakeSphere(10).value);
    ExpectSameFaces(KernelAdapter::MakeCone(10, 5, 20).value);
    ExpectSameFaces(KernelAdapter::MakeCone(10, 0, 20).value);
    ExpectSameFaces(KernelAdapter::MakeTorus(20, 5).value);
}

TEST_F(MeshRoundTest, AHoleIsOneFaceWithItsExactSize) {
    const Shape plate = KernelAdapter::MakeBox(80, 50, 10).value;
    const Shape solid = ExpectSameFaces(Cut(plate, KernelAdapter::MakeCylinder(6, 30, {{20, 25, -5}, {0, 0, 1}}).value));
    int circles = 0;
    for (const auto& edge : KernelAdapter::EnumerateEdges(solid)) {
        if (edge.curveType == kernel::EdgeCurveType::Circle) {
            ++circles;
            EXPECT_NEAR(edge.radius, 6.0, 1.0e-6);
            EXPECT_NEAR(edge.center.x, 20.0, 1.0e-6);
            EXPECT_NEAR(edge.center.y, 25.0, 1.0e-6);
        }
    }
    EXPECT_EQ(circles, 2);
    // Later commands can use it: a wider hole at the same place takes the old one away.
    const Shape wider = Cut(solid, KernelAdapter::MakeCylinder(8, 30, {{20, 25, -5}, {0, 0, 1}}).value);
    EXPECT_NEAR(KernelAdapter::ComputeVolume(wider).value, (80 * 50 - kPi * 64) * 10, 1.0e-3);
}

TEST_F(MeshRoundTest, RoundPartsThatCrossEachOther) {
    const Shape shaft = KernelAdapter::MakeCylinder(10, 40).value;
    const Shape across = KernelAdapter::MakeCylinder(4, 60, {{-30, 0, 20}, {1, 0, 0}}).value;
    ExpectSameFaces(Cut(shaft, across));
    ExpectSameFaces(KernelAdapter::Boolean(shaft, across, BooleanOp::Fuse).value);
    const Shape ball = KernelAdapter::MakeSphere(20).value;
    const Shape once = Cut(ball, KernelAdapter::MakeCylinder(3, 60, {{0, 0, -30}, {0, 0, 1}}).value);
    ExpectSameFaces(Cut(once, KernelAdapter::MakeCylinder(2, 60, {{0, 8, -30}, {0, 0, 1}}).value));
}

TEST_F(MeshRoundTest, RoundedEdges) {
    const Shape box = KernelAdapter::MakeBox(60, 40, 20).value;
    FilletSpec all;
    all.radius = 4.0;
    for (const auto& edge : KernelAdapter::EnumerateEdges(box)) {
        all.edgeIndices.push_back(edge.index);
    }
    ExpectSameFaces(KernelAdapter::FilletEdges(box, all).value);

    FilletSpec some; // The rows of facets end at different heights here.
    some.radius = 4.0;
    some.edgeIndices = {0, 1, 4};
    ExpectSameFaces(KernelAdapter::FilletEdges(box, some).value);
}

TEST_F(MeshRoundTest, FlatsStayFlat) {
    // A shaft with a flat, whose corners all lie on the shaft
    ExpectSameFaces(Cut(KernelAdapter::MakeCylinder(10, 30).value, KernelAdapter::MakeBox(10, 40, 40, {8, -20, -5}).value));
    // The six corners of a hexagon lie on a circle, but nobody means a cylinder.
    std::vector<Vec2> corners;
    for (int i = 0; i < 6; ++i) {
        corners.push_back({10 * std::cos(i * kPi / 3), 10 * std::sin(i * kPi / 3)});
    }
    ExpectSameFaces(KernelAdapter::Extrude(KernelAdapter::MakePolygonFace(corners).value, {0, 0, 1}, 8).value);
}

TEST_F(MeshRoundTest, SurfacesWithoutASimpleShapeKeepTheirFacets) {
    // A ball that was squeezed is no ball any more.
    Triangles mesh = MeshOf(KernelAdapter::MakeSphere(10).value, 0.1);
    for (auto& p : mesh.points) {
        p.x *= 1.3;
        p.y *= 0.8;
    }
    const auto solid = kernel::SolidFromMesh(mesh);
    ASSERT_TRUE(solid.ok) << solid.error;
    EXPECT_TRUE(KernelAdapter::Validate(solid.value).isValid);
    EXPECT_GT(KindsOf(solid.value)[FaceSurfaceType::Plane], 100);
    const double volume = 4.0 / 3.0 * kPi * 1000.0 * 1.3 * 0.8;
    EXPECT_NEAR(KernelAdapter::ComputeVolume(solid.value).value, volume, 0.02 * volume);
}

TEST_F(MeshRoundTest, AMeshThatIsNotExactKeepsItsFacets) {
    // A scan of a shaft: every corner is off by up to 0.02 mm.
    Triangles mesh = kernel::JoinCorners(MeshOf(KernelAdapter::MakeCylinder(10, 30).value));
    unsigned state = 1;
    const auto noise = [&state]() {
        state = state * 1103515245U + 12345U;
        return 0.04 * ((state >> 16U) % 1000U) / 1000.0 - 0.02;
    };
    for (auto& p : mesh.points) {
        p = {p.x + noise(), p.y + noise(), p.z + noise()};
    }
    const auto solid = kernel::SolidFromMesh(mesh);
    ASSERT_TRUE(solid.ok) << solid.error;
    EXPECT_TRUE(KernelAdapter::Validate(solid.value).isValid);
    EXPECT_EQ(KindsOf(solid.value)[FaceSurfaceType::Cylinder], 0);
}

TEST_F(MeshRoundTest, AFineBallIsNotTooLarge) {
    // More triangles than a solid may have faces, but they are all one face.
    const Triangles mesh = MeshOf(KernelAdapter::MakeSphere(50).value, 0.004);
    ASSERT_GT(mesh.corners.size(), kernel::kMaxFacesOfMeshSolid);
    EXPECT_EQ(kernel::EstimateFaces(mesh), 1U);
    const auto solid = kernel::SolidFromMesh(mesh);
    ASSERT_TRUE(solid.ok) << solid.error;
    EXPECT_EQ(KernelAdapter::EnumerateFaces(solid.value).size(), 1U);
}

/// A plate that stands on an outline, which runs counter-clockwise around a middle at (0, 0).
Triangles Plate(const std::vector<Vec2>& outline, double height) {
    Triangles mesh;
    const auto n = static_cast<std::uint32_t>(outline.size());
    for (const double z : {0.0, height}) {
        for (const auto& p : outline) {
            mesh.points.push_back({p.u, p.v, z});
        }
        mesh.points.push_back({0.0, 0.0, z});
    }
    for (std::uint32_t i = 0; i < n; ++i) {
        const std::uint32_t next = (i + 1) % n;
        const std::uint32_t up = n + 1;
        mesh.corners.push_back({n, next, i});
        mesh.corners.push_back({up + n, up + i, up + next});
        mesh.corners.push_back({i, next, up + next});
        mesh.corners.push_back({i, up + next, up + i});
    }
    return mesh;
}

TEST_F(MeshRoundTest, ASideThatVanishesInTheExactFaceDoesNoHarm) {
    // The last corner of the arc is a little too far out, and a tiny side leads from there to the next
    // corner. Moving the first of them to the exact place leaves nothing of that side.
    std::vector<Vec2> outline;
    for (int i = 0; i < 18; ++i) {
        const double turn = i * kPi / 36.0;
        outline.push_back({20.0 * std::cos(turn), 20.0 * std::sin(turn)});
    }
    constexpr double kTiny = 0.0003;
    outline.push_back({kTiny * std::cos(5.0 / 6.0 * kPi), 20.0 + kTiny * std::sin(5.0 / 6.0 * kPi)});
    outline.push_back({0.0, 20.0});
    outline.push_back({-15.0, 10.0});
    outline.push_back({-15.0, -10.0});
    outline.push_back({20.0, -10.0});
    const auto solid = kernel::SolidFromMesh(Plate(outline, 10.0));
    ASSERT_TRUE(solid.ok) << solid.error;
    EXPECT_TRUE(KernelAdapter::Validate(solid.value).isValid);
    const double volume = 10.0 * (100.0 * kPi + 0.5 * 15.0 * 30.0 + 15.0 * 10.0 + 20.0 * 10.0);
    EXPECT_NEAR(KernelAdapter::ComputeVolume(solid.value).value, volume, 0.002 * volume);
}

TEST_F(MeshRoundTest, FindsTheFacesOfAnOpenMesh) {
    Triangles mesh = MeshOf(Cut(KernelAdapter::MakeBox(20, 20, 10).value, KernelAdapter::MakeCylinder(5, 10).value));
    mesh.corners.pop_back();
    const auto faces = kernel::FindMeshFaces(mesh);
    ASSERT_EQ(faces.of.size(), mesh.corners.size());
    EXPECT_EQ(faces.kinds.size(), 7U);
    EXPECT_EQ(std::count(faces.kinds.begin(), faces.kinds.end(), kernel::MeshFaces::Kind::Cylinder), 1);
    EXPECT_EQ(std::count(faces.of.begin(), faces.of.end(), -1), 0);
}

} // namespace
