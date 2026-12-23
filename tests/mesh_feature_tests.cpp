#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/form_from_mesh.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/meshedit/mesh_edit.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <filesystem>
#include <map>
#include <string>

namespace {

using namespace spark3d;
using document::FeatureNode;
using document::FeatureType;
using document::MeshOperation;
namespace param = document::param;

double VolumeOf(const kernel::Shape& shape) {
    double sum = 0.0;
    const auto mesh = kernel::TrianglesOf(shape);
    for (const auto& c : mesh.corners) {
        const auto &a = mesh.points[c[0]], &b = mesh.points[c[1]], &d = mesh.points[c[2]];
        sum += (a.x * (b.y * d.z - b.z * d.y) + a.y * (b.z * d.x - b.x * d.z) + a.z * (b.x * d.y - b.y * d.x)) / 6.0;
    }
    return sum;
}

class MeshFeatureTest : public ::testing::Test {
protected:
    std::string Box(const kernel::Vec3& at, double size) {
        FeatureNode f;
        f.type = FeatureType::Box;
        f.name = "Box";
        f.origin = at;
        f.parameters = {{param::kDx, size}, {param::kDy, size}, {param::kDz, size}};
        const auto made = session.AddFeature(f);
        EXPECT_TRUE(made.ok) << made.error;
        return session.ListFeatures().back().outputBodyId;
    }
    document::CommandResult Change(const std::string& body, MeshOperation kind, std::map<std::string, double> values = {},
                                   std::vector<std::string> tools = {}, std::vector<kernel::Vec3> places = {}) {
        FeatureNode f;
        f.type = FeatureType::MeshEdit;
        f.name = "Mesh";
        f.targetBodyId = body;
        f.toolBodyIds = std::move(tools);
        f.places = std::move(places);
        f.booleanOp = kernel::BooleanOp::Cut;
        f.parameters = std::move(values);
        f.parameters[param::kKind] = static_cast<double>(kind);
        return session.AddFeature(f);
    }
    double Volume(const std::string& body) { return VolumeOf(session.GetBodyShape(body).value); }

    document::DocumentSession session;
};

TEST_F(MeshFeatureTest, SolidsBecomeMeshesThatStayInTheHistory) {
    const auto body = Box({0, 0, 0}, 20);
    EXPECT_FALSE(Change(body, MeshOperation::Smooth).ok) << "a solid is no mesh";
    ASSERT_TRUE(Change(body, MeshOperation::FromSolid).ok);
    EXPECT_NEAR(Volume(body), 8000.0, 1.0e-6);
    EXPECT_FALSE(Change(body, MeshOperation::FromSolid).ok) << "already one";
    ASSERT_TRUE(Change(body, MeshOperation::Remesh, {{param::kLength, 4.0}}).ok);
    EXPECT_GT(kernel::TrianglesOf(session.GetBodyShape(body).value).corners.size(), 100u);

    // The box still drives everything after it.
    auto box = session.ListFeatures().front();
    box.parameters[param::kDz] = 10.0;
    const auto changed = session.UpdateFeature(box);
    ASSERT_TRUE(changed.ok) << changed.error;
    EXPECT_NEAR(Volume(body), 4000.0, 1.0e-6);
    EXPECT_TRUE(session.Undo().ok);
    EXPECT_NEAR(Volume(body), 8000.0, 1.0e-6);
}

TEST_F(MeshFeatureTest, CombinesAMeshWithASolid) {
    if (!meshedit::HasMeshBooleans()) {
        GTEST_SKIP() << "without Manifold";
    }
    const auto body = Box({0, 0, 0}, 20), tool = Box({10, 10, 10}, 20);
    ASSERT_TRUE(Change(body, MeshOperation::FromSolid).ok);
    EXPECT_FALSE(Change(body, MeshOperation::Combine).ok) << "no other body";
    const auto kept = Change(body, MeshOperation::Combine, {{param::kKeepTools, 1.0}}, {tool});
    ASSERT_TRUE(kept.ok) << kept.error;
    EXPECT_NEAR(Volume(body), 7000.0, 1.0e-6);
    EXPECT_EQ(session.ListBodies().size(), 2u);
    ASSERT_TRUE(session.Undo().ok);
    ASSERT_TRUE(Change(body, MeshOperation::Combine, {}, {tool}).ok);
    EXPECT_EQ(session.ListBodies().size(), 1u);
}

TEST_F(MeshFeatureTest, CutsAndKeepsTheOtherSide) {
    const auto body = Box({0, 0, 0}, 20);
    ASSERT_TRUE(Change(body, MeshOperation::FromSolid).ok);
    const bool closed = meshedit::HasMeshBooleans();
    const auto cut = Change(body, MeshOperation::Cut, {{param::kPlane, 2.0}, {param::kOffset, 5.0}, {param::kClosed, closed ? 1.0 : 0.0}});
    ASSERT_TRUE(cut.ok) << cut.error;
    if (closed) {
        EXPECT_NEAR(Volume(body), 2000.0, 1.0e-6);
        auto other = session.ListFeatures().back();
        other.parameters[param::kFlipped] = 1.0;
        ASSERT_TRUE(session.UpdateFeature(other).ok);
        EXPECT_NEAR(Volume(body), 6000.0, 1.0e-6);
    }
}

TEST_F(MeshFeatureTest, PlacesAreSavedWithTheDocument) {
    const auto body = Box({0, 0, 0}, 20);
    ASSERT_TRUE(Change(body, MeshOperation::FromSolid).ok);
    ASSERT_TRUE(Change(body, MeshOperation::Remesh, {{param::kLength, 2.0}}).ok);
    EXPECT_FALSE(Change(body, MeshOperation::EraseAndFill, {{param::kRadius, 5.0}}).ok) << "no place";
    const auto erased = Change(body, MeshOperation::EraseAndFill, {{param::kRadius, 5.0}}, {}, {{10, 10, 20}});
    ASSERT_TRUE(erased.ok) << erased.error;
    EXPECT_NEAR(Volume(body), 8000.0, 1.0) << "a flat place stays flat";
    EXPECT_FALSE(Change(body, MeshOperation::Bridge, {}, {}, {{0, 0, 0}}).ok) << "one place is not enough";

    const auto file = std::filesystem::temp_directory_path() / "spark3d_mesh_feature_test.spark3d";
    ASSERT_TRUE(document::SaveDocument(session.ExportState(), file).ok);
    document::DocumentSession other;
    const auto state = document::LoadDocument(file);
    ASSERT_TRUE(state.ok) << state.error;
    const auto opened = other.LoadState(state.value);
    std::filesystem::remove(file);
    ASSERT_TRUE(opened.ok) << opened.error;
    const auto last = other.ListFeatures().back();
    EXPECT_EQ(last.type, FeatureType::MeshEdit);
    ASSERT_EQ(last.places.size(), 1u);
    EXPECT_DOUBLE_EQ(last.places.front().z, 20.0);
    EXPECT_NEAR(VolumeOf(other.GetBodyShape(body).value), 8000.0, 1.0);
}

TEST(FormFromMeshTest, FollowsABoxAndABall) {
    const auto box = kernel::KernelAdapter::MakeBox(40, 20, 10);
    ASSERT_TRUE(box.ok);
    const auto boxForm = document::FormFromMesh(box.value, 112, true);
    ASSERT_TRUE(boxForm.ok) << boxForm.error;
    EXPECT_LT(boxForm.value.farthest, 0.01);
    const auto body = freeform::ShapeOf(boxForm.value.cage);
    ASSERT_TRUE(body.ok) << body.error;
    EXPECT_NEAR(kernel::KernelAdapter::ComputeVolume(body.value.shape).value, 8000.0, 8.0);

    const auto ball = document::FormFromMesh(kernel::KernelAdapter::MakeSphere(10).value, 150, true);
    ASSERT_TRUE(ball.ok) << ball.error;
    EXPECT_TRUE(freeform::IsClosed(ball.value.cage));
    EXPECT_LT(ball.value.farthest, 0.15);
    EXPECT_FALSE(document::FormFromMesh(box.value, 2, true).ok);
}

} // namespace
