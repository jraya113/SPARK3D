// Copies of a part know their sizes from the original. These tests measure them the slow way too.
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/kernel/shape_groups.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;
namespace param = spark3d::document::param;
using spark3d::document::DocumentSession;
using spark3d::document::FeatureNode;
using spark3d::document::FeatureType;
using spark3d::kernel::BoundingBox;
using spark3d::kernel::KernelAdapter;
using spark3d::kernel::OcctShape;
using spark3d::kernel::OriginOf;
using spark3d::kernel::PlaceCopy;
using spark3d::kernel::Plane3;
using spark3d::kernel::Shape;
using spark3d::kernel::Vec3;

void ExpectNear(const Vec3& a, const Vec3& b, double tolerance, const std::string& what) {
    EXPECT_NEAR(a.x, b.x, tolerance) << what;
    EXPECT_NEAR(a.y, b.y, tolerance) << what;
    EXPECT_NEAR(a.z, b.z, tolerance) << what;
}

void ExpectNear(const BoundingBox& a, const BoundingBox& b, const std::string& what) {
    ExpectNear(a.min, b.min, 1.0e-6, what + ", low corner");
    ExpectNear(a.max, b.max, 1.0e-6, what + ", high corner");
}

/// A plate with a round hole, a cone and a ball on it.
Shape Part() {
    DocumentSession session;
    FeatureNode box;
    box.type = FeatureType::Box;
    box.parameters = {{param::kDx, 40.0}, {param::kDy, 25.0}, {param::kDz, 8.0}};
    const auto made = session.AddFeature(box);
    EXPECT_TRUE(made.ok) << made.error;
    const std::string body = made.affectedBodyIds.at(0);
    const auto combine = [&](FeatureNode tool, spark3d::kernel::BooleanOp operation) {
        const auto added = session.AddFeature(tool);
        ASSERT_TRUE(added.ok) << added.error;
        FeatureNode join;
        join.type = FeatureType::Boolean;
        join.booleanOp = operation;
        join.targetBodyId = body;
        join.toolBodyId = added.affectedBodyIds.at(0);
        const auto joined = session.AddFeature(join);
        ASSERT_TRUE(joined.ok) << joined.error;
    };
    FeatureNode hole;
    hole.type = FeatureType::Cylinder;
    hole.origin = {10.0, 12.0, -1.0};
    hole.parameters = {{param::kRadius, 4.0}, {param::kHeight, 10.0}};
    combine(hole, spark3d::kernel::BooleanOp::Cut);
    FeatureNode ball;
    ball.type = FeatureType::Sphere;
    ball.origin = {29.0, 12.0, 9.0};
    ball.parameters = {{param::kRadius, 6.0}};
    combine(ball, spark3d::kernel::BooleanOp::Fuse);
    const auto shape = session.GetBodyShape(body);
    EXPECT_TRUE(shape) << shape.error;
    return shape.value;
}

/// Compares what a copy says about itself with the measured shape.
void ExpectMeasuresLikeItself(const Shape& copy) {
    const Shape plain = spark3d::kernel::FromOcctShape(OcctShape(copy)); // The same shape without its origin
    ASSERT_EQ(OriginOf(plain), nullptr);

    const auto faces = KernelAdapter::EnumerateFaces(copy);
    const auto facesMeasured = KernelAdapter::EnumerateFaces(plain);
    ASSERT_EQ(faces.size(), facesMeasured.size());
    for (std::size_t i = 0; i < faces.size(); ++i) {
        const std::string what = "face " + std::to_string(i);
        EXPECT_EQ(faces[i].index, facesMeasured[i].index) << what;
        EXPECT_NEAR(faces[i].area, facesMeasured[i].area, 1.0e-6 * facesMeasured[i].area) << what;
        ExpectNear(faces[i].centroid, facesMeasured[i].centroid, 1.0e-6, what + ", middle");
        ExpectNear(faces[i].center, facesMeasured[i].center, 1.0e-6, what + ", center of the border");
        ExpectNear(faces[i].normal, facesMeasured[i].normal, 1.0e-9, what + ", direction");
        ExpectNear(faces[i].bounds, facesMeasured[i].bounds, what);
    }

    const auto edges = KernelAdapter::EnumerateEdges(copy);
    const auto edgesMeasured = KernelAdapter::EnumerateEdges(plain);
    ASSERT_EQ(edges.size(), edgesMeasured.size());
    for (std::size_t i = 0; i < edges.size(); ++i) {
        const std::string what = "edge " + std::to_string(i);
        EXPECT_EQ(edges[i].index, edgesMeasured[i].index) << what;
        EXPECT_EQ(edges[i].curveType, edgesMeasured[i].curveType) << what;
        EXPECT_EQ(edges[i].closed, edgesMeasured[i].closed) << what;
        EXPECT_NEAR(edges[i].length, edgesMeasured[i].length, 1.0e-6) << what;
        EXPECT_NEAR(edges[i].radius, edgesMeasured[i].radius, 1.0e-9) << what;
        ExpectNear(edges[i].midpoint, edgesMeasured[i].midpoint, 1.0e-6, what + ", middle");
        ExpectNear(edges[i].start, edgesMeasured[i].start, 1.0e-6, what + ", start");
        ExpectNear(edges[i].end, edgesMeasured[i].end, 1.0e-6, what + ", end");
        ExpectNear(edges[i].center, edgesMeasured[i].center, 1.0e-6, what + ", center");
        ExpectNear(edges[i].axis, edgesMeasured[i].axis, 1.0e-9, what + ", axis");
        ExpectNear(edges[i].bounds, edgesMeasured[i].bounds, what);
    }

    const auto volume = KernelAdapter::ComputeVolume(copy);
    const auto volumeMeasured = KernelAdapter::ComputeVolume(plain);
    ASSERT_TRUE(volume);
    ASSERT_TRUE(volumeMeasured);
    EXPECT_NEAR(volume.value, volumeMeasured.value, 1.0e-6 * volumeMeasured.value);
    const auto box = KernelAdapter::ComputeBoundingBox(copy);
    const auto boxMeasured = KernelAdapter::ComputeBoundingBox(plain);
    ASSERT_TRUE(box);
    ASSERT_TRUE(boxMeasured);
    ExpectNear(box.value, boxMeasured.value, "whole");
}

Plane3 At(const Vec3& origin, const Vec3& angles) {
    return spark3d::document::PlaceFromAngles(origin, angles);
}

TEST(PlacedCopyTest, MeasuresLikeTheShapeItself) {
    const Shape part = Part();
    ASSERT_TRUE(part);
    for (const auto& place : {At({0, 0, 0}, {0, 0, 0}), At({120, -30, 7}, {0, 0, 90}), At({5, 6, 7}, {90, 180, 270}),
                              At({-400, 250, 90}, {13, 47, 111}), At({900, 0, 0}, {13, 47, 111})}) {
        const auto copy = PlaceCopy(part, place);
        ASSERT_TRUE(copy) << copy.error;
        ASSERT_NE(OriginOf(copy.value), nullptr);
        ExpectMeasuresLikeItself(copy.value);
    }
}

TEST(PlacedCopyTest, IsWhereAPlainPlacementWouldBe) {
    const Shape part = Part();
    const auto place = At({31, -5, 12}, {20, 30, 40});
    const auto copy = PlaceCopy(part, place);
    const auto plain = spark3d::kernel::PlaceOnFrame(part, place);
    ASSERT_TRUE(copy);
    ASSERT_TRUE(plain);
    const auto a = KernelAdapter::ComputeBoundingBox(copy.value);
    const auto b = KernelAdapter::ComputeBoundingBox(plain.value);
    ASSERT_TRUE(a);
    ASSERT_TRUE(b);
    ExpectNear(a.value, b.value, "whole");
}

TEST(PlacedCopyTest, ACopyOfACopyComesFromTheSamePart) {
    const Shape part = Part();
    const auto first = PlaceCopy(part, At({50, 0, 0}, {0, 0, 35}));
    ASSERT_TRUE(first);
    const auto second = PlaceCopy(first.value, At({0, 80, 0}, {25, 0, 0}));
    ASSERT_TRUE(second);
    EXPECT_EQ(OriginOf(second.value)->original.Impl(), part.Impl());
    ExpectMeasuresLikeItself(second.value);
}

TEST(PlacedCopyTest, AGroupOfCopiesMeasuresLikeTheShapeItself) {
    const Shape part = Part();
    std::vector<Shape> copies;
    for (const auto& place : {At({120, -30, 7}, {0, 0, 90}), At({-400, 250, 90}, {13, 47, 111}), At({900, 0, 0}, {13, 47, 111})}) {
        copies.push_back(PlaceCopy(part, place).value);
    }
    const auto group = spark3d::kernel::GroupCopies(copies);
    ASSERT_TRUE(group) << group.error;
    ExpectMeasuresLikeItself(group.value);
    const auto check = KernelAdapter::Validate(group.value);
    EXPECT_TRUE(check.isValid);
    EXPECT_EQ(check.solidCount, 3);
    const auto moved = PlaceCopy(group.value, At({5, 6, 7}, {0, 30, 0}));
    ASSERT_TRUE(moved);
    ExpectMeasuresLikeItself(moved.value);

    copies[1] = copies[0]; // The same one twice shares its faces, as in every compound.
    const auto twice = spark3d::kernel::GroupCopies(copies);
    ASSERT_TRUE(twice);
    EXPECT_EQ(KernelAdapter::EnumerateFaces(twice.value).size(), 2 * KernelAdapter::EnumerateFaces(part).size());
}

TEST(PlacedCopyTest, WorksWithMeshes) {
    const auto corner = [](double x, double y, double z) { return Vec3{x, y, z}; };
    spark3d::kernel::Triangles mesh;
    mesh.points = {corner(0, 0, 0), corner(10, 0, 0), corner(0, 10, 0), corner(0, 0, 10)};
    mesh.corners = {{0, 2, 1}, {0, 1, 3}, {1, 2, 3}, {0, 3, 2}};
    const auto shape = spark3d::kernel::MakeMeshShape(mesh);
    ASSERT_TRUE(shape) << shape.error;
    const auto copy = PlaceCopy(shape.value, At({100, 0, 0}, {0, 0, 90}));
    ASSERT_TRUE(copy) << copy.error;
    const auto box = KernelAdapter::ComputeBoundingBox(copy.value);
    ASSERT_TRUE(box) << box.error;
    ExpectNear(box.value, {{90, 0, 0}, {100, 10, 10}}, "whole");
}

TEST(PlacedCopyTest, ManyAtOnceAreTheSameAsOneByOne) {
    const Shape part = Part();
    std::vector<spark3d::kernel::CopyToPlace> wanted;
    for (int i = 0; i < 40; ++i) {
        wanted.push_back({part, At({50.0 * i, 0, 0}, {0, 0, 17.0 * (i % 5)})});
    }
    wanted.push_back({Shape(), At({0, 0, 0}, {0, 0, 0})}); // Fails, and leaves the others alone
    const auto made = spark3d::kernel::PlaceCopies(wanted);
    ASSERT_EQ(made.size(), wanted.size());
    EXPECT_FALSE(made.back());
    for (std::size_t i = 0; i + 1 < made.size(); ++i) {
        ASSERT_TRUE(made[i]) << made[i].error;
        const auto alone = PlaceCopy(part, wanted[i].place);
        const auto a = KernelAdapter::ComputeBoundingBox(made[i].value);
        const auto b = KernelAdapter::ComputeBoundingBox(alone.value);
        ASSERT_TRUE(a);
        ASSERT_TRUE(b);
        ExpectNear(a.value, b.value, "copy " + std::to_string(i));
    }
}

TEST(PlacedCopyTest, AnAssemblyOpensWithEveryPartInItsPlace) {
    const auto folder = fs::temp_directory_path() / "spark3d_placed_copy";
    fs::remove_all(folder);
    fs::create_directories(folder);
    const auto path = folder / "plate.spark3d";
    {
        DocumentSession part;
        FeatureNode box;
        box.type = FeatureType::Box;
        box.parameters = {{param::kDx, 30.0}, {param::kDy, 20.0}, {param::kDz, 10.0}};
        ASSERT_TRUE(part.AddFeature(box).ok);
        ASSERT_TRUE(spark3d::document::SaveDocument(part.ExportState(), path).ok);
    }
    spark3d::document::ComponentLibrary library;
    DocumentSession session;
    for (int i = 0; i < 30; ++i) {
        FeatureNode f;
        f.type = FeatureType::Component;
        f.componentFile = spark3d::document::ComponentFileName(path);
        f.component = library.Load(f.componentFile);
        f.plane = At({100.0 * i, 0, 0}, {0, 0, i % 2 == 0 ? 0.0 : 90.0});
        ASSERT_TRUE(session.AddFeature(f).ok);
    }
    DocumentSession opened;
    const auto loaded = opened.LoadState(session.ExportState());
    ASSERT_TRUE(loaded.ok) << loaded.error;
    const auto before = session.ListBodies();
    const auto after = opened.ListBodies();
    ASSERT_EQ(before.size(), 30U);
    ASSERT_EQ(after.size(), before.size());
    for (std::size_t i = 0; i < after.size(); ++i) {
        const double x = 100.0 * static_cast<double>(i);
        EXPECT_EQ(after[i].id, before[i].id);
        EXPECT_NEAR(after[i].volume, 6000.0, 1.0e-6);
        ExpectNear(after[i].bounds, before[i].bounds, after[i].id);
        ExpectNear(after[i].bounds, i % 2 == 0 ? BoundingBox{{x, 0, 0}, {x + 30, 20, 10}} : BoundingBox{{x - 20, 0, 0}, {x, 30, 10}}, after[i].id);
        const auto shape = opened.GetBodyShape(after[i].id);
        ASSERT_TRUE(shape);
        ASSERT_NE(OriginOf(shape.value), nullptr);
        EXPECT_EQ(OriginOf(shape.value)->original.Impl(), OriginOf(opened.GetBodyShape(after[0].id).value)->original.Impl());
    }
    fs::remove_all(folder);
}

} // namespace
