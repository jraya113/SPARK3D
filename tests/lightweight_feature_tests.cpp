// Lattices, patterns over a face and shapes between faces as features of a document.
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/lightweight.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/meshedit/mesh_edit.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

namespace {

using namespace spark3d;
using document::FeatureNode;
using document::FeatureType;
namespace param = document::param;

double VolumeOf(const kernel::Shape& shape) {
    if (!kernel::IsMesh(shape)) {
        return kernel::KernelAdapter::ComputeVolume(shape).value;
    }
    double sum = 0.0;
    const auto mesh = kernel::TrianglesOf(shape);
    for (const auto& c : mesh.corners) {
        const auto &a = mesh.points[c[0]], &b = mesh.points[c[1]], &d = mesh.points[c[2]];
        sum += (a.x * (b.y * d.z - b.z * d.y) + a.y * (b.z * d.x - b.x * d.z) + a.z * (b.x * d.y - b.y * d.x)) / 6.0;
    }
    return sum;
}

class LightweightFeatureTest : public ::testing::Test {
protected:
    std::string Box(const kernel::Vec3& at, const kernel::Vec3& size) {
        FeatureNode f;
        f.type = FeatureType::Box;
        f.name = "Box";
        f.origin = at;
        f.parameters = {{param::kDx, size.x}, {param::kDy, size.y}, {param::kDz, size.z}};
        const auto made = session.AddFeature(f);
        EXPECT_TRUE(made.ok) << made.error;
        return session.ListFeatures().back().outputBodyId;
    }
    std::string FaceTowards(const std::string& body, const kernel::Vec3& way) {
        for (const auto& face : session.ListFaces(body)) {
            const auto& n = face.info.normal;
            if (n.x * way.x + n.y * way.y + n.z * way.z > 0.99) {
                return face.id;
            }
        }
        return {};
    }
    double Volume(const std::string& body) {
        const auto shape = session.GetBodyShape(body);
        EXPECT_TRUE(shape.ok) << body;
        return shape ? VolumeOf(shape.value) : 0.0;
    }
    static FeatureNode Make(FeatureType type, const std::string& body = {}) {
        FeatureNode f;
        f.type = type;
        f.name = "New";
        f.targetBodyId = body;
        return f;
    }

    document::DocumentSession session;
};

TEST_F(LightweightFeatureTest, ALatticeTakesTheShareItSays) {
    if (!meshedit::HasMeshBooleans()) {
        GTEST_SKIP() << "without Manifold";
    }
    const auto body = Box({0, 0, 0}, {20, 20, 20});
    auto f = Make(FeatureType::Lattice, body);
    f.parameters = {{param::kWidth, 10.0}, {param::kShare, 0.3}, {param::kDetail, 0.2}};
    auto made = session.AddFeature(f);
    ASSERT_TRUE(made.ok) << made.error;
    EXPECT_NEAR(Volume(body), 0.3 * 8000.0, 0.03 * 8000.0);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_NEAR(Volume(body), 8000.0, 1.0e-3);

    // The skin leaves out the open face, whose ID is the last in the list.
    f.targetFaceIds = {FaceTowards(body, {0, 0, -1}), FaceTowards(body, {0, 0, 1})};
    f.parameters[param::kSpread] = static_cast<double>(meshedit::LatticeSpread::NearFaces);
    f.parameters[param::kShare2] = 0.6;
    f.parameters[param::kThickness] = 1.0;
    f.parameters[param::kOpenFaces] = 1.0;
    made = session.AddFeature(f);
    ASSERT_TRUE(made.ok) << made.error;
    const auto mesh = kernel::TrianglesOf(session.GetBodyShape(body).value);
    const auto slice = [&](double from, double to) {
        const auto upper = meshedit::CutMesh(mesh, {{0, 0, to}, {0, 0, 1}, {1, 0, 0}}, true);
        const auto part = meshedit::CutMesh(upper.value, {{0, 0, from}, {0, 0, -1}, {1, 0, 0}}, true);
        EXPECT_TRUE(upper.ok && part.ok) << upper.error << part.error;
        return part ? VolumeOf(kernel::MakeMeshShape(part.value).value) / (400.0 * (to - from)) : 0.0;
    };
    EXPECT_GT(slice(0.1, 0.9), 0.97) << "closed at the bottom";
    EXPECT_LT(slice(19.1, 19.9), 0.7) << "open at the top";
}

TEST_F(LightweightFeatureTest, ALatticeFollowsTheSolidAndIsSaved) {
    if (!meshedit::HasMeshBooleans()) {
        GTEST_SKIP() << "without Manifold";
    }
    const auto body = Box({0, 0, 0}, {20, 20, 20});
    auto f = Make(FeatureType::Lattice, body);
    f.parameters = {{param::kKind, static_cast<double>(meshedit::LatticeCell::Cross)}, {param::kDetail, 0.0}};
    ASSERT_TRUE(session.AddFeature(f).ok);
    const double before = Volume(body);
    auto box = session.ListFeatures().front();
    box.parameters[param::kDz] = 40.0;
    const auto changed = session.UpdateFeature(box);
    ASSERT_TRUE(changed.ok) << changed.error;
    EXPECT_NEAR(Volume(body), 2.0 * before, 0.1 * before);
    // It is a mesh now, so what needs faces says so.
    auto shell = Make(FeatureType::FacePattern, body);
    shell.targetFaceId = body + "/face/1";
    EXPECT_NE(session.AddFeature(shell).error.find("mesh"), std::string::npos);

    const auto file = std::filesystem::path(::testing::TempDir()) / "lattice_feature.spark3d";
    ASSERT_TRUE(document::SaveDocument(session.ExportState(), file).ok);
    document::DocumentSession other;
    const auto state = document::LoadDocument(file);
    ASSERT_TRUE(state.ok) << state.error;
    ASSERT_TRUE(other.LoadState(state.value).ok);
    EXPECT_NEAR(VolumeOf(other.GetBodyShape(body).value), Volume(body), 1.0e-3);
    std::filesystem::remove(file);
}

TEST_F(LightweightFeatureTest, WrongLatticesAreRefused) {
    const auto body = Box({0, 0, 0}, {20, 20, 20});
    auto f = Make(FeatureType::Lattice, body);
    f.parameters = {{param::kKind, 99.0}};
    EXPECT_FALSE(session.AddFeature(f).ok);
    f.parameters = {{param::kWidth, 0.0}};
    EXPECT_FALSE(session.AddFeature(f).ok);
    f.parameters = {{param::kThickness, 1.0}, {param::kOpenFaces, 1.0}};
    f.targetFaceIds = {"nothing"};
    EXPECT_FALSE(session.AddFeature(f).ok);
    EXPECT_NEAR(Volume(body), 8000.0, 1.0e-3);
}

TEST_F(LightweightFeatureTest, APatternCutsRaisesOrStandsAlone) {
    const auto body = Box({0, 0, 0}, {30, 20, 4});
    auto f = Make(FeatureType::FacePattern, body);
    f.targetFaceId = FaceTowards(body, {0, 0, 1});
    f.parameters = {{param::kDiameter, 2.0}, {param::kDiameterEnd, 4.0}, {param::kDepth, 1.0}, {param::kMakes, 1.0}};
    ASSERT_TRUE(session.AddFeature(f).ok);
    const double cut = 2400.0 - Volume(body);
    EXPECT_GT(cut, 20.0);
    ASSERT_TRUE(session.Undo().ok);

    f.parameters[param::kMakes] = 0.0;
    ASSERT_TRUE(session.AddFeature(f).ok);
    EXPECT_NEAR(Volume(body) - 2400.0, cut, 1.0e-3 * cut) << "as much as the cut took away";
    ASSERT_TRUE(session.Undo().ok);

    f.parameters[param::kMakes] = 2.0;
    const auto made = session.AddFeature(f);
    ASSERT_TRUE(made.ok) << made.error;
    ASSERT_EQ(session.ListBodies().size(), 2U);
    EXPECT_NEAR(Volume(session.ListBodies().back().id), cut, 1.0e-3 * cut);
    EXPECT_NEAR(Volume(body), 2400.0, 1.0e-3) << "stays as it is";
    // The objects follow, and go together with the pattern.
    auto pattern = session.ListFeatures().back();
    pattern.parameters[param::kDepth] = 2.0;
    ASSERT_TRUE(session.UpdateFeature(pattern).ok);
    EXPECT_NEAR(Volume(session.ListBodies().back().id), 2.0 * cut, 1.0e-3 * cut);
    ASSERT_TRUE(session.RemoveFeature(pattern.id).ok);
    EXPECT_EQ(session.ListBodies().size(), 1U);
}

TEST_F(LightweightFeatureTest, FacesOfTwoBodiesAreJoined) {
    const auto left = Box({0, 0, 0}, {5, 20, 20});
    const auto right = Box({65, 0, 0}, {5, 20, 20});
    const auto between = Box({30, 0, 0}, {8, 20, 14});
    auto f = Make(FeatureType::ConnectFaces);
    f.targetFaceIds = {FaceTowards(left, {1, 0, 0})};
    EXPECT_FALSE(session.AddFeature(f).ok) << "one face is not enough";
    f.targetFaceIds.push_back(FaceTowards(right, {-1, 0, 0}));
    f.toolBodyIds = {right};
    EXPECT_FALSE(session.AddFeature(f).ok) << "it cannot avoid a body that it joins";
    f.toolBodyIds = {between};
    f.parameters = {{param::kClearance, 2.0}};
    const auto made = session.AddFeature(f);
    ASSERT_TRUE(made.ok) << made.error;
    ASSERT_EQ(session.ListBodies().size(), 4U);
    const auto arm = session.ListBodies().back().id;
    EXPECT_GT(Volume(arm), 100.0);
    const auto overlap = kernel::KernelAdapter::Boolean(session.GetBodyShape(arm).value, session.GetBodyShape(between).value, kernel::BooleanOp::Common);
    EXPECT_TRUE(!overlap || kernel::KernelAdapter::ComputeVolume(overlap.value).value < 1.0e-6);

    // It reaches further when a part moves away.
    const double before = Volume(arm);
    auto features = session.ListFeatures();
    features[1].origin.x = 85.0;
    const auto moved = session.UpdateFeature(features[1]);
    ASSERT_TRUE(moved.ok) << moved.error;
    EXPECT_GT(Volume(arm), before);
}

} // namespace
