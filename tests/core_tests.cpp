#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#ifdef SPARK3D_HAS_SKETCH
#include "spark3d/sketch/parametric_sketch.hpp"
#include "spark3d/sketch/sketch_solver.hpp"
#endif

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <numbers>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using spark3d::document::CommandResult;
using spark3d::document::DocumentSession;
using spark3d::document::FeatureNode;
using spark3d::document::FeatureType;
using spark3d::document::ICommandSession;
using spark3d::kernel::BooleanOp;
using spark3d::kernel::EdgeInfo;
using spark3d::kernel::FaceInfo;
using spark3d::kernel::FaceSurfaceType;
using spark3d::kernel::KernelAdapter;
using spark3d::kernel::Plane3;
using spark3d::kernel::Vec2;
using spark3d::kernel::Vec3;

constexpr double kVolTol = 1.0e-3;
constexpr double kLenTol = 1.0e-4;

std::string FindTopFaceId(const ICommandSession& session, const std::string& bodyId) {
    const auto faces = session.ListFaces(bodyId);
    std::string bestId;
    double bestNormalZ = -2.0;
    for (const auto& f : faces) {
        if (f.info.surfaceType == FaceSurfaceType::Plane && f.info.normal.z > bestNormalZ) {
            bestNormalZ = f.info.normal.z;
            bestId = f.id;
        }
    }
    return bestId;
}

std::string FindFirstEdgeId(const ICommandSession& session, const std::string& bodyId) {
    const auto edges = session.ListEdges(bodyId);
    return edges.empty() ? std::string{} : edges.front().id;
}

// =============================================================================
// /core/kernel tests
// =============================================================================

TEST(KernelTest, PrimitivesAreValidWithExpectedVolume) {
    const auto box = KernelAdapter::MakeBox(10.0, 20.0, 30.0);
    ASSERT_TRUE(box.ok) << box.error;
    EXPECT_TRUE(KernelAdapter::Validate(box.value).isValid);
    EXPECT_NEAR(KernelAdapter::ComputeVolume(box.value).value, 6000.0, kVolTol);

    const auto cyl = KernelAdapter::MakeCylinder(5.0, 10.0);
    ASSERT_TRUE(cyl.ok) << cyl.error;
    EXPECT_TRUE(KernelAdapter::Validate(cyl.value).isValid);
    EXPECT_NEAR(
        KernelAdapter::ComputeVolume(cyl.value).value,
        std::numbers::pi * 25.0 * 10.0,
        1.0e-2);

    const auto sphere = KernelAdapter::MakeSphere(4.0);
    ASSERT_TRUE(sphere.ok) << sphere.error;
    EXPECT_TRUE(KernelAdapter::Validate(sphere.value).isValid);
    EXPECT_NEAR(
        KernelAdapter::ComputeVolume(sphere.value).value,
        (4.0 / 3.0) * std::numbers::pi * 64.0,
        1.0e-2);

    const auto cone = KernelAdapter::MakeCone(5.0, 0.0, 12.0);
    ASSERT_TRUE(cone.ok) << cone.error;
    EXPECT_TRUE(KernelAdapter::Validate(cone.value).isValid);
    EXPECT_NEAR(
        KernelAdapter::ComputeVolume(cone.value).value,
        (1.0 / 3.0) * std::numbers::pi * 25.0 * 12.0,
        1.0e-2);

    const auto torus = KernelAdapter::MakeTorus(10.0, 2.0);
    ASSERT_TRUE(torus.ok) << torus.error;
    EXPECT_TRUE(KernelAdapter::Validate(torus.value).isValid);
    EXPECT_NEAR(
        KernelAdapter::ComputeVolume(torus.value).value,
        2.0 * std::numbers::pi * std::numbers::pi * 10.0 * 4.0,
        1.0e-1);
}

TEST(KernelTest, PlacesOnAFaceAreInsideItAndPointOutOfTheBody) {
    const auto box = KernelAdapter::MakeBox(10.0, 20.0, 30.0).value;
    const auto hole = KernelAdapter::MakeCylinder(4.0, 30.0, {{5.0, 10.0, 0.0}, {0.0, 0.0, 1.0}}).value;
    const auto part = KernelAdapter::Boolean(box, hole, BooleanOp::Cut).value;
    int walls = 0;
    int ends = 0;
    for (const auto& face : KernelAdapter::EnumerateFaces(part)) {
        const auto places = KernelAdapter::SampleFace(part, face.index, 3);
        ASSERT_FALSE(places.empty()) << face.index;
        for (const auto& p : places) {
            const Vec3 out{p.at.x - 5.0, p.at.y - 10.0, 0.0};
            if (face.surfaceType == FaceSurfaceType::Cylinder) {
                ++walls; // Out of the body is into the hole.
                EXPECT_NEAR(std::hypot(out.x, out.y), 4.0, 1.0e-6);
                EXPECT_NEAR(p.normal.x * out.x + p.normal.y * out.y, -4.0, 1.0e-6);
            } else {
                EXPECT_NEAR(p.normal.x * face.normal.x + p.normal.y * face.normal.y + p.normal.z * face.normal.z, 1.0, 1.0e-9);
                if (std::abs(face.normal.z) > 0.9) {
                    ++ends;
                    EXPECT_GT(std::hypot(out.x, out.y), 4.0) << "in the hole";
                }
            }
        }
    }
    EXPECT_EQ(walls, 9);
    EXPECT_GT(ends, 0);
    EXPECT_TRUE(KernelAdapter::SampleFace(part, 99, 3).empty());
}

TEST(KernelTest, ExtrudeRevolveLoftSweepProduceValidSolids) {
    // Extrude
    const auto rect = KernelAdapter::MakeRectangleFace(10.0, 5.0);
    ASSERT_TRUE(rect.ok) << rect.error;
    const auto extruded = KernelAdapter::Extrude(rect.value, {0.0, 0.0, 1.0}, 8.0);
    ASSERT_TRUE(extruded.ok) << extruded.error;
    EXPECT_TRUE(KernelAdapter::Validate(extruded.value).isValid);
    EXPECT_NEAR(KernelAdapter::ComputeVolume(extruded.value).value, 400.0, kVolTol);

    // Revolve a 2x4 rectangle offset from Z axis by 5 -> hollow cylinder
    Plane3 xzPlane{};
    xzPlane.origin = {5.0, 0.0, 0.0};
    xzPlane.normal = {0.0, 1.0, 0.0};
    xzPlane.xDir = {1.0, 0.0, 0.0};
    const auto revProf = KernelAdapter::MakeRectangleFace(2.0, 4.0, xzPlane);
    ASSERT_TRUE(revProf.ok) << revProf.error;
    const auto revolved =
        KernelAdapter::Revolve(revProf.value, {{0.0, 0.0, 0.0}, {0.0, 0.0, 1.0}}, 2.0 * std::numbers::pi);
    ASSERT_TRUE(revolved.ok) << revolved.error;
    EXPECT_TRUE(KernelAdapter::Validate(revolved.value).isValid);
    const double expectedRevolVol = std::numbers::pi * (7.0 * 7.0 - 5.0 * 5.0) * 4.0;
    EXPECT_NEAR(KernelAdapter::ComputeVolume(revolved.value).value, expectedRevolVol, 1.0e-1);

    // Loft between two concentric circles at z=0 and z=10
    Plane3 bottom{};
    Plane3 top{};
    top.origin = {0.0, 0.0, 10.0};
    const auto c0 = KernelAdapter::MakeCircleFace(5.0, bottom);
    const auto c1 = KernelAdapter::MakeCircleFace(2.5, top);
    ASSERT_TRUE(c0.ok && c1.ok);
    const auto lofted = KernelAdapter::Loft({c0.value, c1.value}, true, true);
    ASSERT_TRUE(lofted.ok) << lofted.error;
    EXPECT_TRUE(KernelAdapter::Validate(lofted.value).isValid);
    EXPECT_GT(KernelAdapter::ComputeVolume(lofted.value).value, 0.0);

    // Sweep a circle along a straight vertical spine
    const auto profile = KernelAdapter::MakeCircleFace(2.0, bottom);
    const auto spine = KernelAdapter::MakeWireFromPoints({{0.0, 0.0, 0.0}, {0.0, 0.0, 15.0}});
    ASSERT_TRUE(profile.ok && spine.ok);
    const auto swept = KernelAdapter::Sweep(profile.value, spine.value);
    ASSERT_TRUE(swept.ok) << swept.error;
    EXPECT_TRUE(KernelAdapter::Validate(swept.value).isValid);
    EXPECT_NEAR(
        KernelAdapter::ComputeVolume(swept.value).value,
        std::numbers::pi * 4.0 * 15.0,
        1.0e-1);
}

TEST(KernelTest, BooleansAndEdgeModifiersWork) {
    const auto a = KernelAdapter::MakeBox(10.0, 10.0, 10.0, {0.0, 0.0, 0.0});
    const auto b = KernelAdapter::MakeBox(10.0, 10.0, 10.0, {5.0, 0.0, 0.0});
    ASSERT_TRUE(a.ok && b.ok);

    const auto fused = KernelAdapter::Boolean(a.value, b.value, BooleanOp::Fuse);
    ASSERT_TRUE(fused.ok) << fused.error;
    EXPECT_NEAR(KernelAdapter::ComputeVolume(fused.value).value, 1500.0, kVolTol);

    const auto cut = KernelAdapter::Boolean(a.value, b.value, BooleanOp::Cut);
    ASSERT_TRUE(cut.ok) << cut.error;
    EXPECT_NEAR(KernelAdapter::ComputeVolume(cut.value).value, 500.0, kVolTol);

    const auto common = KernelAdapter::Boolean(a.value, b.value, BooleanOp::Common);
    ASSERT_TRUE(common.ok) << common.error;
    EXPECT_NEAR(KernelAdapter::ComputeVolume(common.value).value, 500.0, kVolTol);

    const auto filleted = KernelAdapter::FilletEdges(a.value, {0}, 1.0);
    ASSERT_TRUE(filleted.ok) << filleted.error;
    EXPECT_TRUE(KernelAdapter::Validate(filleted.value).isValid);
    EXPECT_LT(KernelAdapter::ComputeVolume(filleted.value).value, 1000.0);

    const auto chamfered = KernelAdapter::ChamferEdges(a.value, {0}, 1.0);
    ASSERT_TRUE(chamfered.ok) << chamfered.error;
    EXPECT_TRUE(KernelAdapter::Validate(chamfered.value).isValid);
    EXPECT_NEAR(KernelAdapter::ComputeVolume(chamfered.value).value, 995.0, 1.0e-2);
}

// =============================================================================
// /core/document tests (OCAF undo/redo, parametric rebuild, direct edit, rollback)
// =============================================================================

// Cuts run on several processors. The names of faces and edges depend on their order.
TEST(KernelTest, CutsGiveTheSameResultEveryTime) {
    const auto plate = KernelAdapter::MakeBox(110.0, 110.0, 5.0);
    ASSERT_TRUE(plate) << plate.error;
    std::vector<spark3d::kernel::Shape> holes;
    for (int i = 0; i < 100; ++i) {
        const auto hole = KernelAdapter::MakeCylinder(3.0, 9.0, {{10.0 + 10.0 * (i % 10), 10.0 + 10.0 * (i / 10), -2.0}, {0.0, 0.0, 1.0}});
        ASSERT_TRUE(hole) << hole.error;
        holes.push_back(hole.value);
    }
    const auto tool = spark3d::kernel::MakeCompound(holes);
    ASSERT_TRUE(tool) << tool.error;
    std::string first;
    for (int round = 0; round < 8; ++round) {
        const auto cut = KernelAdapter::Boolean(plate.value, tool.value, BooleanOp::Cut);
        ASSERT_TRUE(cut) << cut.error;
        const auto text = KernelAdapter::SerializeBrep(cut.value);
        ASSERT_TRUE(text) << text.error;
        if (round == 0) {
            first = text.value;
            EXPECT_EQ(KernelAdapter::EnumerateFaces(cut.value).size(), 106U);
        }
        EXPECT_EQ(text.value, first) << round;
    }
}

TEST(DocumentTest, TwoEqualBodiesAtOnePlaceCanBeUndone) {
    DocumentSession session;
    for (const char* id : {"one", "two"}) {
        FeatureNode box;
        box.id = id;
        box.type = FeatureType::Box;
        box.parameters = {{"dx", 10.0}, {"dy", 10.0}, {"dz", 10.0}};
        const auto added = session.AddFeature(box);
        ASSERT_TRUE(added.ok) << added.error;
    }
    ASSERT_TRUE(session.SetParameter("two", "dz", 20.0).ok);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_NEAR(session.GetBodyVolume(session.ListBodies().back().id).value, 1000.0, kVolTol);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(session.ListBodies().size(), 1U);
    ASSERT_TRUE(session.Redo().ok);
    ASSERT_TRUE(session.Redo().ok);
    EXPECT_NEAR(session.GetBodyVolume(session.ListBodies().back().id).value, 2000.0, kVolTol);
}

TEST(DocumentTest, ParametricRebuildAndOcafUndoRedo) {
    DocumentSession session;

    FeatureNode box;
    box.id = "base_box";
    box.name = "Base Box";
    box.type = FeatureType::Box;
    box.outputBodyId = "body_1";
    box.parameters = {{"dx", 10.0}, {"dy", 10.0}, {"dz", 10.0}};

    ASSERT_TRUE(session.AddFeature(box).ok);
    EXPECT_EQ(session.ListBodies().size(), 1U);
    EXPECT_NEAR(session.GetBodyVolume("body_1").value, 1000.0, kVolTol);
    EXPECT_GE(session.OcafUndoCount(), 1);

    // Cut a cylinder hole through the box and verify parametric rebuild when box height changes.
    FeatureNode hole;
    hole.id = "hole_cyl";
    hole.type = FeatureType::Cylinder;
    hole.outputBodyId = "tool_hole";
    hole.origin = {5.0, 5.0, -1.0};
    hole.parameters = {{"radius", 2.0}, {"height", 50.0}};
    ASSERT_TRUE(session.AddFeature(hole).ok);

    FeatureNode cut;
    cut.id = "cut_hole";
    cut.type = FeatureType::Boolean;
    cut.booleanOp = BooleanOp::Cut;
    cut.targetBodyId = "body_1";
    cut.toolBodyId = "tool_hole";
    cut.outputBodyId = "body_1";
    ASSERT_TRUE(session.AddFeature(cut).ok);

    const double holeArea = std::numbers::pi * 4.0;
    EXPECT_NEAR(session.GetBodyVolume("body_1").value, (100.0 - holeArea) * 10.0, 5.0e-2);

    // Parametric edit: double base box height -> dependent Boolean cut rebuilds automatically.
    const CommandResult setRes = session.SetParameter("base_box", "dz", 20.0);
    ASSERT_TRUE(setRes.ok) << setRes.error;
    EXPECT_NEAR(session.GetBodyVolume("body_1").value, (100.0 - holeArea) * 20.0, 1.0e-1);
    EXPECT_TRUE(session.ValidateAll());

    // Verify OCAF-backed Undo / Redo restores exact parametric state and geometry.
    ASSERT_TRUE(session.CanUndo());
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_NEAR(session.GetBodyVolume("body_1").value, (100.0 - holeArea) * 10.0, 5.0e-2);
    EXPECT_NEAR(session.GetParameter("base_box", "dz").value(), 10.0, kLenTol);

    ASSERT_TRUE(session.CanRedo());
    ASSERT_TRUE(session.Redo().ok);
    EXPECT_NEAR(session.GetBodyVolume("body_1").value, (100.0 - holeArea) * 20.0, 1.0e-1);
    EXPECT_NEAR(session.GetParameter("base_box", "dz").value(), 20.0, kLenTol);
}

TEST(DocumentTest, DirectFacePushPullMaintainsValidTopologyAndStableIds) {
    DocumentSession session;

    FeatureNode box;
    box.id = "box1";
    box.type = FeatureType::Box;
    box.outputBodyId = "body_1";
    box.parameters = {{"dx", 10.0}, {"dy", 10.0}, {"dz", 10.0}};
    ASSERT_TRUE(session.AddFeature(box).ok);

    const std::string topFaceId = FindTopFaceId(session, "body_1");
    ASSERT_FALSE(topFaceId.empty());

    // Push top (+Z) face outward by +5 mm -> height becomes 15 mm, volume becomes 1500.
    const CommandResult pushRes = session.PushPullFace("body_1", topFaceId, 5.0);
    ASSERT_TRUE(pushRes.ok) << pushRes.error;
    EXPECT_TRUE(session.ValidateBody("body_1").isValid);
    EXPECT_NEAR(session.GetBodyVolume("body_1").value, 1500.0, kVolTol);
    const auto bbAfterPush = session.GetBodyBoundingBox("body_1");
    ASSERT_TRUE(bbAfterPush.ok);
    EXPECT_NEAR(bbAfterPush.value.SizeZ(), 15.0, kLenTol);

    // Pull the same stable top face ID inward by -3 mm -> height becomes 12 mm, volume 1200.
    const std::string topFaceAfterPush = FindTopFaceId(session, "body_1");
    EXPECT_EQ(topFaceAfterPush, topFaceId);
    const CommandResult pullRes = session.PushPullFace("body_1", topFaceId, -3.0);
    ASSERT_TRUE(pullRes.ok) << pullRes.error;
    EXPECT_TRUE(session.ValidateBody("body_1").isValid);
    EXPECT_NEAR(session.GetBodyVolume("body_1").value, 1200.0, kVolTol);
    const auto bbAfterPull = session.GetBodyBoundingBox("body_1");
    ASSERT_TRUE(bbAfterPull.ok);
    EXPECT_NEAR(bbAfterPull.value.SizeZ(), 12.0, kLenTol);
}

TEST(DocumentTest, InvalidFilletRadiusAutoRollsBackWithClearError) {
    DocumentSession session;

    FeatureNode box;
    box.id = "box1";
    box.type = FeatureType::Box;
    box.outputBodyId = "body_1";
    box.parameters = {{"dx", 10.0}, {"dy", 10.0}, {"dz", 10.0}};
    ASSERT_TRUE(session.AddFeature(box).ok);

    const std::string edgeId = FindFirstEdgeId(session, "body_1");
    ASSERT_FALSE(edgeId.empty());
    const int featuresBefore = static_cast<int>(session.ListFeatures().size());
    const int facesBefore = static_cast<int>(session.ListFaces("body_1").size());
    const int edgesBefore = static_cast<int>(session.ListEdges("body_1").size());
    const int undoBefore = session.OcafUndoCount();
    const double volumeBefore = session.GetBodyVolume("body_1").value;
    const auto bbBefore = session.GetBodyBoundingBox("body_1");
    ASSERT_TRUE(bbBefore.ok);

    // Case 1: fillet radius far larger than box dimension (50 mm on 10 mm cube).
    const CommandResult badLarge = session.FilletEdges("body_1", {edgeId}, 50.0);
    EXPECT_FALSE(badLarge.ok);
    EXPECT_TRUE(badLarge.rolledBack);
    EXPECT_FALSE(badLarge.error.empty());

    // Document state must be completely unchanged after auto-rollback.
    EXPECT_EQ(static_cast<int>(session.ListFeatures().size()), featuresBefore);
    EXPECT_EQ(static_cast<int>(session.ListFaces("body_1").size()), facesBefore);
    EXPECT_EQ(static_cast<int>(session.ListEdges("body_1").size()), edgesBefore);
    EXPECT_EQ(session.OcafUndoCount(), undoBefore);
    EXPECT_NEAR(session.GetBodyVolume("body_1").value, volumeBefore, kVolTol);
    EXPECT_TRUE(session.ValidateBody("body_1").isValid);
    const auto bbAfterBadLarge = session.GetBodyBoundingBox("body_1");
    ASSERT_TRUE(bbAfterBadLarge.ok);
    EXPECT_NEAR(bbAfterBadLarge.value.SizeX(), bbBefore.value.SizeX(), kLenTol);
    EXPECT_NEAR(bbAfterBadLarge.value.SizeY(), bbBefore.value.SizeY(), kLenTol);
    EXPECT_NEAR(bbAfterBadLarge.value.SizeZ(), bbBefore.value.SizeZ(), kLenTol);

    // Case 2: negative fillet radius must also fail and auto-rollback cleanly.
    const CommandResult badNeg = session.FilletEdges("body_1", {edgeId}, -2.0);
    EXPECT_FALSE(badNeg.ok);
    EXPECT_TRUE(badNeg.rolledBack);
    EXPECT_FALSE(badNeg.error.empty());
    EXPECT_EQ(static_cast<int>(session.ListFeatures().size()), featuresBefore);
    EXPECT_EQ(static_cast<int>(session.ListFaces("body_1").size()), facesBefore);
    EXPECT_EQ(static_cast<int>(session.ListEdges("body_1").size()), edgesBefore);
    EXPECT_EQ(session.OcafUndoCount(), undoBefore);
    EXPECT_NEAR(session.GetBodyVolume("body_1").value, volumeBefore, kVolTol);
    EXPECT_TRUE(session.ValidateBody("body_1").isValid);
    const auto bbAfterBadNeg = session.GetBodyBoundingBox("body_1");
    ASSERT_TRUE(bbAfterBadNeg.ok);
    EXPECT_NEAR(bbAfterBadNeg.value.SizeX(), bbBefore.value.SizeX(), kLenTol);
    EXPECT_NEAR(bbAfterBadNeg.value.SizeY(), bbBefore.value.SizeY(), kLenTol);
    EXPECT_NEAR(bbAfterBadNeg.value.SizeZ(), bbBefore.value.SizeZ(), kLenTol);

    // Valid fillet afterward should still succeed cleanly.
    const CommandResult goodFillet = session.FilletEdges("body_1", {edgeId}, 1.0);
    ASSERT_TRUE(goodFillet.ok) << goodFillet.error;
    EXPECT_FALSE(goodFillet.rolledBack);
    EXPECT_TRUE(session.ValidateBody("body_1").isValid);
    EXPECT_LT(session.GetBodyVolume("body_1").value, volumeBefore);
}

TEST(KernelTest, OperationsLeaveTheirInputsUnchanged) {
    // The document shares shapes between its undo steps, so no operation may alter its input.
    const auto plate = KernelAdapter::MakeBox(40.0, 40.0, 10.0);
    const auto tool = KernelAdapter::MakeCylinder(5.0, 30.0, {{20.0, 20.0, -10.0}, {0.0, 0.0, 1.0}});
    const auto part = KernelAdapter::Boolean(plate.value, tool.value, BooleanOp::Cut);
    ASSERT_TRUE(part.ok) << part.error;
    const auto& shape = part.value;
    int top = -1;
    int hole = -1;
    for (const auto& f : KernelAdapter::EnumerateFaces(shape)) {
        if (f.surfaceType == FaceSurfaceType::Cylinder) {
            hole = f.index;
        } else if (f.normal.z > 0.9) {
            top = f.index;
        }
    }
    spark3d::kernel::HoleSpec spec;
    spec.axis = {{8.0, 8.0, 10.0}, {0.0, 0.0, -1.0}};
    spark3d::kernel::RibSpec rib;
    rib.start = {2.0, 5.0, 10.0};
    rib.end = {38.0, 5.0, 10.0};
    spark3d::kernel::DraftSpec draft;
    for (const auto& f : KernelAdapter::EnumerateFaces(shape)) {
        if (f.normal.x > 0.9 && f.surfaceType == FaceSurfaceType::Plane) {
            draft.faceIndices = {f.index};
        }
    }
    const std::vector<std::pair<const char*, std::function<bool()>>> operations = {
        {"cut", [&] { return KernelAdapter::Boolean(shape, tool.value, BooleanOp::Cut).ok; }},
        {"fuse", [&] { return KernelAdapter::Boolean(shape, tool.value, BooleanOp::Fuse).ok; }},
        {"fillet", [&] { return KernelAdapter::FilletEdges(shape, {0}, 1.0).ok; }},
        {"chamfer", [&] { return KernelAdapter::ChamferEdges(shape, {0}, 1.0).ok; }},
        {"push", [&] { return KernelAdapter::PushPullFace(shape, top, 2.0).ok; }},
        {"pull", [&] { return KernelAdapter::PushPullFace(shape, top, -2.0).ok; }},
        {"offset", [&] { return KernelAdapter::OffsetFace(shape, hole, 1.0).ok; }},
        {"shell", [&] { return KernelAdapter::MakeShell(shape, {top}, -1.0).ok; }},
        {"rib", [&] { return KernelAdapter::MakeRib(shape, rib).ok; }},
        {"draft", [&] { return KernelAdapter::ApplyDraft(shape, draft).ok; }},
        {"hole", [&] { return KernelAdapter::MakeHole(shape, spec).ok; }},
        {"defeature", [&] { return KernelAdapter::DeleteFaceAndHeal(shape, {hole}).ok; }},
    };
    for (const auto& [name, run] : operations) {
        const std::string before = KernelAdapter::SerializeBrep(shape).value;
        const std::string toolBefore = KernelAdapter::SerializeBrep(tool.value).value;
        EXPECT_TRUE(run()) << name;
        // Compared as booleans, because printing two whole B-Rep files helps nobody.
        EXPECT_TRUE(KernelAdapter::SerializeBrep(shape).value == before) << name;
        EXPECT_TRUE(KernelAdapter::SerializeBrep(tool.value).value == toolBefore) << name;
    }
}

FeatureNode MakeBoxFeature(double dx, double dy, double dz) {
    FeatureNode box;
    box.id = "box1";
    box.type = FeatureType::Box;
    box.outputBodyId = "body_1";
    box.parameters = {{"dx", dx}, {"dy", dy}, {"dz", dz}};
    return box;
}

TEST(DocumentTest, UndoAndRedoRestoreGlobalParametersAndBindings) {
    DocumentSession session;
    ASSERT_TRUE(session.AddFeature(MakeBoxFeature(10.0, 10.0, 10.0)).ok);
    ASSERT_TRUE(session.SetGlobalParameter("W", "10").ok);
    ASSERT_TRUE(session.BindFeatureParameter("box1", "dx", "W").ok);
    ASSERT_TRUE(session.SetGlobalParameter("W", "50").ok);
    EXPECT_NEAR(session.GetBodyVolume("body_1").value, 5000.0, kVolTol);

    ASSERT_TRUE(session.Undo().ok);
    EXPECT_NEAR(session.GetGlobalParameterValue("W").value(), 10.0, kLenTol);
    EXPECT_NEAR(session.GetBodyVolume("body_1").value, 1000.0, kVolTol);

    // An unrelated edit must rebuild from the restored value.
    ASSERT_TRUE(session.SetGlobalParameter("Other", "1").ok);
    EXPECT_NEAR(session.GetBodyVolume("body_1").value, 1000.0, kVolTol);
    ASSERT_TRUE(session.Undo().ok);
    ASSERT_TRUE(session.Redo().ok);
    EXPECT_TRUE(session.GetGlobalParameterValue("Other").has_value());

    // Undo back past the binding: W no longer drives the box.
    ASSERT_TRUE(session.Undo().ok); // Other
    ASSERT_TRUE(session.Undo().ok); // binding
    ASSERT_TRUE(session.SetGlobalParameter("W", "70").ok);
    EXPECT_NEAR(session.GetBodyVolume("body_1").value, 1000.0, kVolTol);
}

TEST(DocumentTest, GlobalParameterEditCanBeUndoneOnItsOwn) {
    DocumentSession session;
    ASSERT_TRUE(session.SetGlobalParameter("W", "10").ok);
    ASSERT_TRUE(session.SetGlobalParameter("W", "20").ok);
    ASSERT_TRUE(session.CanUndo());
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_NEAR(session.GetGlobalParameterValue("W").value(), 10.0, kLenTol);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_FALSE(session.GetGlobalParameterValue("W").has_value());
    EXPECT_FALSE(session.CanUndo());
    ASSERT_TRUE(session.Redo().ok);
    ASSERT_TRUE(session.Redo().ok);
    EXPECT_NEAR(session.GetGlobalParameterValue("W").value(), 20.0, kLenTol);
}

TEST(DocumentTest, RejectedExpressionLeavesParametersUsable) {
    DocumentSession session;
    ASSERT_TRUE(session.SetGlobalParameter("A", "5").ok);
    ASSERT_TRUE(session.SetGlobalParameter("B", "A + 1").ok);

    for (const char* bad : {"3 +* 2", "Missing * 2", "1 / 0", "A := 9", "while (true) { 1; }"}) {
        const auto res = session.SetGlobalParameter("B", bad);
        EXPECT_FALSE(res.ok) << bad;
        EXPECT_FALSE(res.error.empty()) << bad;
        EXPECT_NEAR(session.GetGlobalParameterValue("A").value(), 5.0, kLenTol) << bad;
        EXPECT_NEAR(session.GetGlobalParameterValue("B").value(), 6.0, kLenTol) << bad;
    }
    EXPECT_FALSE(session.SetGlobalParameter("C", "3 +* 2").ok);
    EXPECT_EQ(session.ListGlobalParameters().size(), 2U);

    ASSERT_TRUE(session.SetGlobalParameter("A", "6").ok);
    EXPECT_NEAR(session.GetGlobalParameterValue("B").value(), 7.0, kLenTol);
}

TEST(DocumentTest, CircularParametersAreRejected) {
    DocumentSession session;
    ASSERT_TRUE(session.SetGlobalParameter("A", "1").ok);
    EXPECT_FALSE(session.SetGlobalParameter("A", "A + 1").ok);
    ASSERT_TRUE(session.SetGlobalParameter("B", "A + 1").ok);
    ASSERT_TRUE(session.SetGlobalParameter("C", "B + 1").ok);
    const auto res = session.SetGlobalParameter("A", "C + 1");
    EXPECT_FALSE(res.ok);
    EXPECT_NE(res.error.find("Circular reference"), std::string::npos) << res.error;
    EXPECT_NEAR(session.GetGlobalParameterValue("C").value(), 3.0, kLenTol);
}

TEST(DocumentTest, ParametersEvaluateInDependencyOrder) {
    DocumentSession session;
    // Alphabetical order is the reverse of dependency order here.
    ASSERT_TRUE(session.SetGlobalParameter("Z", "2").ok);
    ASSERT_TRUE(session.SetGlobalParameter("M", "z * pi").ok);
    ASSERT_TRUE(session.SetGlobalParameter("A", "if (M > 5, M, 0)").ok);
    ASSERT_TRUE(session.SetGlobalParameter("Z", "3").ok);
    EXPECT_NEAR(session.GetGlobalParameterValue("A").value(), 3.0 * std::numbers::pi, 1.0e-9);

    EXPECT_FALSE(session.SetGlobalParameter("a", "1").ok); // clashes with A
    EXPECT_FALSE(session.SetGlobalParameter("pi", "3").ok);
    EXPECT_FALSE(session.SetGlobalParameter("two words", "3").ok);
}

TEST(DocumentTest, DocumentStaysUsableAfterCommandThrows) {
    DocumentSession session;
    ASSERT_TRUE(session.AddFeature(MakeBoxFeature(10.0, 10.0, 10.0)).ok);
    const int undoBefore = session.OcafUndoCount();
    const auto thrown = session.ExecuteTransaction("Boom", []() -> CommandResult {
        throw std::runtime_error("boom");
    });
    EXPECT_FALSE(thrown.ok);
    EXPECT_TRUE(thrown.rolledBack);
    EXPECT_EQ(session.OcafUndoCount(), undoBefore);

    // A nested command is refused, and must not end the outer transaction's lock early.
    const auto nested = session.ExecuteTransaction("Outer", [&]() -> CommandResult {
        EXPECT_FALSE(session.Rebuild().ok);
        EXPECT_FALSE(session.Rebuild().ok);
        return CommandResult::Success("Outer");
    });
    EXPECT_TRUE(nested.ok) << nested.error;
    EXPECT_TRUE(session.SetParameter("box1", "dx", 20.0).ok);
}

TEST(DocumentTest, UndoStepsShareUnchangedShapes) {
    DocumentSession session;
    ASSERT_TRUE(session.AddFeature(MakeBoxFeature(10.0, 10.0, 10.0)).ok);
    const auto original = session.GetBodyShape("body_1").value.Impl();

    FeatureNode other = MakeBoxFeature(5.0, 5.0, 5.0);
    other.id = "box2";
    other.outputBodyId = "body_2";
    ASSERT_TRUE(session.AddFeature(other).ok);
    EXPECT_EQ(session.GetBodyShape("body_1").value.Impl(), original);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(session.GetBodyShape("body_1").value.Impl(), original);
    ASSERT_TRUE(session.Redo().ok);
    EXPECT_EQ(session.GetBodyShape("body_1").value.Impl(), original);
}

// =============================================================================
// /core/sketch tests (libslvs 2D/3D parametric constraints)
// =============================================================================

#ifdef SPARK3D_HAS_SKETCH
TEST(SketchTest, Solves2DConstraintsCoincidentParallelPerpAngleDistance) {
    spark3d::sketch::SketchSolver solver;
    const auto wp = solver.AddWorkplane({0.0, 0.0, 0.0}, {1.0, 0.0, 0.0}, {0.0, 1.0, 0.0});

    // Build a rectangle using coincident, parallel, perpendicular, distance constraints.
    const auto p0 = solver.AddPoint2D(wp, 0.0, 0.0);
    const auto p1 = solver.AddPoint2D(wp, 9.0, 1.0);
    const auto p2 = solver.AddPoint2D(wp, 10.0, 6.0);
    const auto p3 = solver.AddPoint2D(wp, -1.0, 5.0);
    const auto p0b = solver.AddPoint2D(wp, 0.5, -0.5);

    const auto l0 = solver.AddLine2D(wp, p0, p1);
    const auto l1 = solver.AddLine2D(wp, p1, p2);
    const auto l2 = solver.AddLine2D(wp, p2, p3);
    const auto l3 = solver.AddLine2D(wp, p3, p0b);

    solver.AddFixedPoint(p0, wp);
    solver.AddCoincident(p0, p0b, wp);
    solver.AddHorizontal(l0, wp);
    solver.AddPerpendicular(l0, l1, wp);
    solver.AddParallel(l0, l2, wp);
    solver.AddPerpendicular(l2, l3, wp);
    solver.AddDistance(p0, p1, 10.0, wp);
    solver.AddDistance(p1, p2, 5.0, wp);

    const auto res = solver.Solve();
    ASSERT_TRUE(res.Ok()) << res.message;

    const Vec2 s0 = solver.GetPoint2D(p0);
    const Vec2 s1 = solver.GetPoint2D(p1);
    const Vec2 s2 = solver.GetPoint2D(p2);
    const Vec2 s3 = solver.GetPoint2D(p3);
    const Vec2 s0b = solver.GetPoint2D(p0b);

    EXPECT_NEAR(s0b.u, s0.u, kLenTol);
    EXPECT_NEAR(s0b.v, s0.v, kLenTol);
    EXPECT_NEAR(s1.u - s0.u, 10.0, kLenTol);
    EXPECT_NEAR(s1.v, s0.v, kLenTol);
    EXPECT_NEAR(std::abs(s2.v - s1.v), 5.0, kLenTol);
    EXPECT_NEAR(s3.u, s0.u, kLenTol);

    // Angle constraint between two lines from origin.
    solver.Clear();
    const auto wp2 = solver.AddWorkplane({0.0, 0.0, 0.0}, {1.0, 0.0, 0.0}, {0.0, 1.0, 0.0});
    const auto a0 = solver.AddPoint2D(wp2, 0.0, 0.0);
    const auto a1 = solver.AddPoint2D(wp2, 10.0, 0.0);
    const auto a2 = solver.AddPoint2D(wp2, 7.0, 7.0);
    const auto la = solver.AddLine2D(wp2, a0, a1);
    const auto lb = solver.AddLine2D(wp2, a0, a2);
    solver.AddFixedPoint(a0, wp2);
    solver.AddHorizontal(la, wp2);
    solver.AddDistance(a0, a1, 10.0, wp2);
    solver.AddDistance(a0, a2, 10.0, wp2);
    solver.AddAngle(la, lb, 60.0, wp2);

    const auto angRes = solver.Solve();
    ASSERT_TRUE(angRes.Ok()) << angRes.message;
    const Vec2 endB = solver.GetPoint2D(a2);
    EXPECT_NEAR(endB.u, 5.0, kLenTol);
    EXPECT_NEAR(std::abs(endB.v), 10.0 * std::sin(std::numbers::pi / 3.0), kLenTol);
}

TEST(SketchTest, SolvesTangentAnd3DDistanceConstraints) {
    spark3d::sketch::SketchSolver solver;
    const auto wp = solver.AddWorkplane({0.0, 0.0, 0.0}, {1.0, 0.0, 0.0}, {0.0, 1.0, 0.0});

    // Horizontal line at y=0 tangent to circle of radius 5 centered at (5, 8).
    const auto lp0 = solver.AddPoint2D(wp, 0.0, 0.0);
    const auto lp1 = solver.AddPoint2D(wp, 10.0, 0.0);
    const auto line = solver.AddLine2D(wp, lp0, lp1);
    const auto center = solver.AddPoint2D(wp, 5.0, 8.0);
    const auto circle = solver.AddCircle2D(wp, center, 5.0);

    solver.AddFixedPoint(lp0, wp);
    solver.AddHorizontal(line, wp);
    solver.AddDiameter(circle, 10.0, wp);
    solver.AddTangent(line, circle, wp);

    const auto tanRes = solver.Solve();
    ASSERT_TRUE(tanRes.Ok()) << tanRes.message;
    const Vec2 c = solver.GetPoint2D(center);
    EXPECT_NEAR(std::abs(c.v), 5.0, kLenTol);

    // Native libslvs arc-line tangent constraint (shared tangent point at origin).
    solver.Clear();
    const auto wpArc = solver.AddWorkplane({0.0, 0.0, 0.0}, {1.0, 0.0, 0.0}, {0.0, 1.0, 0.0});
    const auto aStart = solver.AddPoint2D(wpArc, 0.0, 0.0);
    const auto aEnd = solver.AddPoint2D(wpArc, 5.0, 5.0);
    const auto aCenter = solver.AddPoint2D(wpArc, 1.0, 5.0);
    const auto lEnd = solver.AddPoint2D(wpArc, -10.0, 0.0);
    const auto arc = solver.AddArc2D(wpArc, aCenter, aStart, aEnd);
    const auto tanLine = solver.AddLine2D(wpArc, aStart, lEnd);
    solver.AddFixedPoint(aStart, wpArc);
    solver.AddHorizontal(tanLine, wpArc);
    solver.AddTangent(arc, tanLine, wpArc);

    const auto arcTanRes = solver.Solve();
    ASSERT_TRUE(arcTanRes.Ok()) << arcTanRes.message;
    // Tangent at (0,0) to a horizontal line means the arc center lies directly above/below x=0.
    const Vec2 solvedCenter = solver.GetPoint2D(aCenter);
    EXPECT_NEAR(solvedCenter.u, 0.0, kLenTol);

    // 3D point-to-point distance constraint.
    solver.Clear();
    const auto q0 = solver.AddPoint3D(0.0, 0.0, 0.0);
    const auto q1 = solver.AddPoint3D(1.0, 2.0, 2.0);
    solver.AddFixedPoint(q0);
    solver.AddDistance(q0, q1, 9.0);
    const auto res3d = solver.Solve();
    ASSERT_TRUE(res3d.Ok()) << res3d.message;
    const Vec3 p = solver.GetPoint3D(q1);
    const double dist = std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z);
    EXPECT_NEAR(dist, 9.0, kLenTol);
}

TEST(V020SketchAndTNamingTest, FaceSketchUpdatesWhenParentFaceMovesAndProjectedEdgesStayAssociative) {
    DocumentSession session;
    FeatureNode box;
    box.id = "base_box";
    box.type = FeatureType::Box;
    box.outputBodyId = "body_1";
    box.parameters = {{"dx", 20.0}, {"dy", 10.0}, {"dz", 10.0}};
    ASSERT_TRUE(session.AddFeature(box).ok);

    const std::string topFaceId = FindTopFaceId(session, "body_1");
    ASSERT_FALSE(topFaceId.empty());

    // Anchor a FaceSketch to the top planar face via TNaming.
    spark3d::sketch::FaceSketch sketch;
    std::string err;
    ASSERT_TRUE(sketch.AnchorToFace(session, "body_1", topFaceId, &err)) << err;
    EXPECT_TRUE(sketch.IsAnchored());
    EXPECT_NEAR(sketch.Plane().origin.z, 10.0, kLenTol);

    // Project all boundary edges of the top face as associative construction geometry.
    const int projectedCount = sketch.ProjectFaceBoundary(session, "body_1", topFaceId);
    EXPECT_EQ(projectedCount, 4);
    for (const auto& pe : sketch.ProjectedEdges()) {
        EXPECT_TRUE(pe.valid);
        EXPECT_TRUE(pe.isConstruction);
    }

    // Move the parent face upward via parametric SetParameter (dz: 10 -> 25).
    ASSERT_TRUE(session.SetParameter("base_box", "dz", 25.0).ok);
    ASSERT_TRUE(sketch.UpdateFromSession(session, &err)) << err;
    EXPECT_NEAR(sketch.Plane().origin.z, 25.0, kLenTol);
    for (const auto& pe : sketch.ProjectedEdges()) {
        EXPECT_TRUE(pe.valid);
        const auto worldStart = sketch.PlaneToWorld(pe.start);
        EXPECT_NEAR(worldStart.z, 25.0, kLenTol);
    }

    // Also verify PushPullFace moves the anchored sketch plane consistently.
    ASSERT_TRUE(sketch.AnchorToFace(session, "body_1", FindTopFaceId(session, "body_1"), &err)) << err;
    ASSERT_TRUE(session.PushPullFace("body_1", topFaceId, 5.0).ok);
    ASSERT_TRUE(sketch.UpdateFromSession(session, &err)) << err;
    EXPECT_NEAR(sketch.Plane().origin.z, 30.0, kLenTol);
}

const spark3d::sketch::ProjectedEdge2D* ProjectOnTop(
    DocumentSession& session,
    spark3d::sketch::FaceSketch& sketch,
    const std::function<bool(const spark3d::document::EdgeRef&)>& wanted) {
    for (const auto& e : session.ListEdges("body_1")) {
        if (wanted(e) && sketch.ProjectEdge(session, "body_1", e.id)) {
            return &sketch.ProjectedEdges().back();
        }
    }
    return nullptr;
}

TEST(V020SketchAndTNamingTest, ProjectedLinesKeepTheirRealEndPoints) {
    // A triangular prism whose sloped edge runs from (10,0) to (0,10).
    DocumentSession session;
    FeatureNode prism;
    prism.type = FeatureType::ExtrudePolygon;
    prism.outputBodyId = "body_1";
    prism.polygon = {{0.0, 0.0}, {10.0, 0.0}, {0.0, 10.0}};
    prism.parameters = {{"distance", 5.0}};
    ASSERT_TRUE(session.AddFeature(prism).ok);
    spark3d::sketch::FaceSketch sketch;
    ASSERT_TRUE(sketch.AnchorToFace(session, "body_1", FindTopFaceId(session, "body_1")));

    const auto* sloped = ProjectOnTop(session, sketch, [](const auto& e) {
        return e.info.length > 14.0 && e.info.midpoint.z > 4.0;
    });
    ASSERT_NE(sloped, nullptr);
    EXPECT_EQ(sloped->kind, spark3d::sketch::ProjectedCurveKind::Line);
    for (const auto& p : {sloped->start, sloped->end}) {
        const Vec3 world = sketch.PlaneToWorld(p);
        EXPECT_NEAR(world.x + world.y, 10.0, kLenTol);
        EXPECT_NEAR(world.x * world.y, 0.0, kLenTol);
    }

    const auto* vertical = ProjectOnTop(session, sketch, [](const auto& e) {
        return e.info.bounds.SizeZ() > 4.0;
    });
    ASSERT_NE(vertical, nullptr);
    EXPECT_EQ(vertical->kind, spark3d::sketch::ProjectedCurveKind::Point);
    EXPECT_TRUE(sketch.Solve().Ok());
}

TEST(V020SketchAndTNamingTest, ProjectedCirclesAndArcsKeepTheirShape) {
    using spark3d::sketch::ProjectedCurveKind;
    DocumentSession session;
    FeatureNode cylinder;
    cylinder.type = FeatureType::Cylinder;
    cylinder.outputBodyId = "body_1";
    cylinder.origin = {3.0, 4.0, 0.0};
    cylinder.parameters = {{"radius", 5.0}, {"height", 10.0}};
    ASSERT_TRUE(session.AddFeature(cylinder).ok);
    spark3d::sketch::FaceSketch sketch;
    ASSERT_TRUE(sketch.AnchorToFace(session, "body_1", FindTopFaceId(session, "body_1")));
    const auto* circle = ProjectOnTop(session, sketch, [](const auto& e) { return e.info.closed; });
    ASSERT_NE(circle, nullptr);
    EXPECT_EQ(circle->kind, ProjectedCurveKind::Circle);
    EXPECT_NEAR(circle->radius, 5.0, kLenTol);
    const Vec3 center = sketch.PlaneToWorld(circle->center);
    EXPECT_NEAR(center.x, 3.0, kLenTol);
    EXPECT_NEAR(center.y, 4.0, kLenTol);
    const auto solved = sketch.Solve();
    EXPECT_TRUE(solved.Ok()) << solved.message;
    EXPECT_EQ(solved.dof, 0);

    // Rounding a vertical edge of a box leaves quarter arcs, one on top and one below.
    DocumentSession rounded;
    ASSERT_TRUE(rounded.AddFeature([] {
        FeatureNode box;
        box.type = FeatureType::Box;
        box.outputBodyId = "body_1";
        box.parameters = {{"dx", 20.0}, {"dy", 20.0}, {"dz", 10.0}};
        return box;
    }()).ok);
    for (const auto& e : rounded.ListEdges("body_1")) {
        if (e.info.midpoint.x > 19.0 && e.info.midpoint.y > 19.0) {
            ASSERT_TRUE(rounded.FilletEdges("body_1", {e.id}, 4.0).ok);
            break;
        }
    }
    int arcs = 0;
    for (const auto& e : rounded.ListEdges("body_1")) {
        if (e.info.curveType != spark3d::kernel::EdgeCurveType::Circle) {
            continue;
        }
        spark3d::sketch::FaceSketch top;
        ASSERT_TRUE(top.AnchorToFace(rounded, "body_1", FindTopFaceId(rounded, "body_1")));
        ASSERT_TRUE(top.ProjectEdge(rounded, "body_1", e.id));
        const auto& arc = top.ProjectedEdges().front();
        EXPECT_EQ(arc.kind, ProjectedCurveKind::Arc);
        EXPECT_NEAR(arc.radius, 4.0, kLenTol);
        // Counter-clockwise by a quarter turn, whichever way the edge itself runs.
        const double ax = arc.start.u - arc.center.u;
        const double ay = arc.start.v - arc.center.v;
        const double bx = arc.end.u - arc.center.u;
        const double by = arc.end.v - arc.center.v;
        EXPECT_NEAR(ax * by - ay * bx, 16.0, 1.0e-3);
        EXPECT_TRUE(top.Solve().Ok());
        ++arcs;
    }
    EXPECT_EQ(arcs, 2);
}

TEST(V020SketchAndTNamingTest, CircleSeenAtAnAngleBecomesPolyline) {
    DocumentSession session;
    FeatureNode cylinder;
    cylinder.type = FeatureType::Cylinder;
    cylinder.outputBodyId = "body_1";
    cylinder.direction = {0.0, 1.0, 1.0};
    cylinder.parameters = {{"radius", 5.0}, {"height", 10.0}};
    ASSERT_TRUE(session.AddFeature(cylinder).ok);
    FeatureNode box;
    box.type = FeatureType::Box;
    box.outputBodyId = "plate";
    ASSERT_TRUE(session.AddFeature(box).ok);
    spark3d::sketch::FaceSketch sketch;
    ASSERT_TRUE(sketch.AnchorToFace(session, "plate", FindTopFaceId(session, "plate")));
    const auto* tilted = ProjectOnTop(session, sketch, [](const auto& e) { return e.info.closed; });
    ASSERT_NE(tilted, nullptr);
    EXPECT_EQ(tilted->kind, spark3d::sketch::ProjectedCurveKind::Polyline);
    ASSERT_GT(tilted->points.size(), 8U);
    double minY = 1.0e9;
    double maxY = -1.0e9;
    for (const auto& p : tilted->points) {
        const double y = sketch.PlaneToWorld(p).y;
        minY = std::min(minY, y);
        maxY = std::max(maxY, y);
    }
    EXPECT_NEAR(maxY - minY, 10.0 / std::numbers::sqrt2, 0.05); // foreshortened
    EXPECT_TRUE(sketch.Solve().Ok());
}

TEST(V020SketchAndTNamingTest, DownstreamFilletsAndBoundaryGroupsSurviveUpstreamDimensionChange) {
    DocumentSession session;
    FeatureNode box;
    box.id = "base_box";
    box.type = FeatureType::Box;
    box.outputBodyId = "body_1";
    box.parameters = {{"dx", 20.0}, {"dy", 15.0}, {"dz", 10.0}};
    ASSERT_TRUE(session.AddFeature(box).ok);

    const std::string topFaceId = FindTopFaceId(session, "body_1");
    ASSERT_FALSE(topFaceId.empty());
    ASSERT_TRUE(session.AssignBoundaryGroup("TOP_LOAD", "body_1", {topFaceId}));

    // Pick a vertical edge (length 10 mm) and apply a downstream 1.5 mm fillet.
    std::string edgeId;
    for (const auto& e : session.ListEdges("body_1")) {
        if (e.info.bounds.SizeZ() > 9.0) {
            edgeId = e.id;
            break;
        }
    }
    ASSERT_FALSE(edgeId.empty());
    ASSERT_TRUE(session.FilletEdges("body_1", {edgeId}, 1.5).ok);
    ASSERT_TRUE(session.ValidateBody("body_1").isValid);
    const double volBefore = session.GetBodyVolume("body_1").value;
    EXPECT_LT(volBefore, 20.0 * 15.0 * 10.0);

    // Upstream dimension change: double box height (dz: 10 -> 20).
    // Both the downstream fillet and the Gmsh boundary group must survive via TNaming.
    const CommandResult rebuild = session.SetParameter("base_box", "dz", 20.0);
    ASSERT_TRUE(rebuild.ok) << rebuild.error;
    EXPECT_TRUE(session.ValidateBody("body_1").isValid);

    const double volAfter = session.GetBodyVolume("body_1").value;
    const double unfilletedAfter = 20.0 * 15.0 * 20.0;
    EXPECT_LT(volAfter, unfilletedAfter); // fillet survived rebuild
    EXPECT_GT(volAfter, volBefore);

    const auto bcIndices = session.ResolveBoundaryFaceIndices("TOP_LOAD");
    ASSERT_EQ(bcIndices.size(), 1U);
    const auto topPlane = session.GetFacePlane("body_1", topFaceId);
    ASSERT_TRUE(topPlane.ok) << topPlane.error;
    EXPECT_NEAR(topPlane.value.origin.z, 20.0, kLenTol);
}

TEST(V020SketchAndTNamingTest, ConstructionPatternsDofStatusAndAutoConstraintInference) {
    using spark3d::sketch::DofStatus;
    using spark3d::sketch::InferredConstraintKind;

    spark3d::sketch::SketchSolver solver;
    const auto wp = solver.AddWorkplane({0.0, 0.0, 0.0}, {1.0, 0.0, 0.0}, {0.0, 1.0, 0.0});
    const auto p0 = solver.AddPoint2D(wp, 0.0, 0.0);
    const auto p1 = solver.AddPoint2D(wp, 10.0, 0.0);
    const auto ln = solver.AddLine2D(wp, p0, p1, /*isConstruction=*/true);
    EXPECT_TRUE(solver.IsEntityConstruction(ln));
    solver.SetEntityConstruction(ln, false);
    EXPECT_FALSE(solver.IsEntityConstruction(ln));
    solver.SetEntityConstruction(ln, true);
    EXPECT_TRUE(solver.IsEntityConstruction(ln));

    // Under-constrained before fixing / dimensioning.
    const auto under = solver.Solve();
    EXPECT_TRUE(under.Ok());
    EXPECT_EQ(under.dofStatus, DofStatus::UnderConstrained);
    EXPECT_GT(under.dof, 0);

    // Fully constrained after fixing p0, horizontal, and length = 10.
    solver.AddFixedPoint(p0, wp);
    solver.AddHorizontal(ln, wp);
    solver.AddDistance(p0, p1, 10.0, wp);
    const auto full = solver.Solve();
    EXPECT_TRUE(full.Ok());
    EXPECT_EQ(full.dofStatus, DofStatus::FullyConstrained);
    EXPECT_EQ(full.dof, 0);

    // Over-constrained after adding a conflicting length = 25.
    solver.AddDistance(p0, p1, 25.0, wp);
    const auto over = solver.Solve();
    EXPECT_EQ(over.dofStatus, DofStatus::OverConstrained);

    // Rectangular (3x2 = 5 new copies) and circular (4 instances) patterns.
    solver.Clear();
    const auto wp2 = solver.AddWorkplane({0.0, 0.0, 0.0}, {1.0, 0.0, 0.0}, {0.0, 1.0, 0.0});
    const auto s0 = solver.AddPoint2D(wp2, 0.0, 0.0);
    const auto s1 = solver.AddPoint2D(wp2, 5.0, 0.0);
    const auto rectPat = solver.AddRectangularPattern2D(wp2, s0, s1, 3, 2, 10.0, 8.0, true);
    EXPECT_EQ(rectPat.lines.size(), 5U);
    EXPECT_TRUE(solver.IsEntityConstruction(rectPat.lines.front()));
    const auto circPat = solver.AddCircularPattern2D(wp2, {0.0, 0.0}, {10.0, 0.0}, {12.0, 0.0}, 4);
    EXPECT_EQ(circPat.lines.size(), 4U);

    // Auto-constraint inference (Horizontal, Vertical, Tangent, Concentric).
    spark3d::sketch::FaceSketch fs;
    fs.AddCircle({20.0, 20.0}, 5.0);
    EXPECT_EQ(fs.InferAutoConstraints({0.0, 0.0}, {10.0, 0.2}, 0.5).kind,
              InferredConstraintKind::Horizontal);
    EXPECT_EQ(fs.InferAutoConstraints({0.0, 0.0}, {0.1, 10.0}, 0.5).kind,
              InferredConstraintKind::Vertical);
    EXPECT_EQ(fs.InferAutoConstraints({20.2, 19.9}, {30.0, 25.0}, 0.5).kind,
              InferredConstraintKind::Concentric);
    EXPECT_EQ(fs.InferAutoConstraints({10.0, 25.1}, {30.0, 25.1}, 0.5).kind,
              InferredConstraintKind::Tangent);
}
#endif

TEST(FeatureParamsTest, KnowsWhichNamesEachFeatureReads) {
    using spark3d::document::AllowedParameters;
    using spark3d::document::IsKnownParameter;

    EXPECT_TRUE(IsKnownParameter(FeatureType::RevolveRect, "angleRadians"));
    EXPECT_FALSE(IsKnownParameter(FeatureType::RevolveRect, "angle"));
    EXPECT_TRUE(IsKnownParameter(FeatureType::LoftCircles, "radiusBottom"));
    EXPECT_FALSE(IsKnownParameter(FeatureType::LoftCircles, "r1"));
    EXPECT_FALSE(IsKnownParameter(FeatureType::Box, "heigth"));
    EXPECT_TRUE(AllowedParameters(FeatureType::Boolean).empty());
}

// --- Face and edge IDs ---

/// The only face for which `test` holds.
template <typename Test>
spark3d::document::FaceRef TheFace(const DocumentSession& doc, const Test& test) {
    std::vector<spark3d::document::FaceRef> found;
    for (const auto& face : doc.ListFaces("body_1")) {
        if (test(face.info)) {
            found.push_back(face);
        }
    }
    EXPECT_EQ(found.size(), 1U);
    return found.empty() ? spark3d::document::FaceRef{} : found.front();
}

/// The only horizontal face that points up at this height.
spark3d::document::FaceRef TopFaceAt(const DocumentSession& doc, double z) {
    return TheFace(doc, [z](const FaceInfo& f) {
        return f.normal.z > 0.99 && std::abs(f.centroid.z - z) < 1.0e-6;
    });
}

std::optional<FaceInfo> FaceById(const DocumentSession& doc, const std::string& id) {
    for (const auto& face : doc.ListFaces("body_1")) {
        if (face.id == id) {
            return face.info;
        }
    }
    return std::nullopt;
}

/// Combines "body_1" with a box or, if `radius` is set, with an upright cylinder.
void Combine(DocumentSession& doc, const std::string& id, BooleanOp op, const Vec3& origin,
             const Vec3& size, double radius = 0.0) {
    FeatureNode tool;
    tool.id = id + "_tool";
    tool.type = radius > 0.0 ? FeatureType::Cylinder : FeatureType::Box;
    tool.outputBodyId = id + "_body";
    tool.origin = origin;
    if (radius > 0.0) {
        tool.parameters = {{"radius", radius}, {"height", size.z}};
    } else {
        tool.parameters = {{"dx", size.x}, {"dy", size.y}, {"dz", size.z}};
    }
    ASSERT_TRUE(doc.AddFeature(tool).ok);
    FeatureNode combine;
    combine.id = id;
    combine.type = FeatureType::Boolean;
    combine.booleanOp = op;
    combine.targetBodyId = "body_1";
    combine.toolBodyId = tool.outputBodyId;
    const auto res = doc.AddFeature(combine);
    ASSERT_TRUE(res.ok) << res.error;
}

void ExpectUniqueIds(const DocumentSession& doc) {
    std::set<std::string> ids;
    for (const auto& face : doc.ListFaces("body_1")) {
        EXPECT_TRUE(ids.insert(face.id).second) << face.id;
    }
    for (const auto& edge : doc.ListEdges("body_1")) {
        EXPECT_TRUE(ids.insert(edge.id).second) << edge.id;
    }
}

TEST(TopologyIdTest, PushedFaceKeepsItsIdPastAnotherFace) {
    // A step: one half is 10 high, the other 20. The lower face moves past the upper one.
    DocumentSession doc;
    ASSERT_TRUE(doc.AddFeature(MakeBoxFeature(40.0, 20.0, 10.0)).ok);
    ASSERT_NO_FATAL_FAILURE(
        Combine(doc, "step", BooleanOp::Fuse, {20.0, 0.0, 0.0}, {20.0, 20.0, 20.0}));
    const auto low = TopFaceAt(doc, 10.0);
    const auto high = TopFaceAt(doc, 20.0);
    ASSERT_TRUE(doc.PushPullFace("body_1", low.id, 25.0).ok);
    EXPECT_EQ(TopFaceAt(doc, 35.0).id, low.id);
    EXPECT_EQ(TopFaceAt(doc, 20.0).id, high.id);
    ExpectUniqueIds(doc);
}

TEST(TopologyIdTest, RemovedFaceIsReportedAndItsIdIsNotReused) {
    DocumentSession doc;
    ASSERT_TRUE(doc.AddFeature(MakeBoxFeature(40.0, 20.0, 10.0)).ok);
    ASSERT_NO_FATAL_FAILURE(
        Combine(doc, "boss", BooleanOp::Fuse, {5.0, 5.0, 0.0}, {10.0, 10.0, 30.0}));
    const auto bossTop = TopFaceAt(doc, 30.0);
    const auto plate = TopFaceAt(doc, 10.0);
    ASSERT_TRUE(doc.AssignBoundaryGroup("load", "body_1", {bossTop.id, plate.id}));

    // Cut the end off the boss. Its new top is another face, just below the old one.
    FeatureNode tool;
    tool.id = "cut_tool";
    tool.type = FeatureType::Box;
    tool.outputBodyId = "cut_body";
    tool.origin = {0.0, 0.0, 25.0};
    tool.parameters = {{"dx", 40.0}, {"dy", 40.0}, {"dz", 40.0}};
    ASSERT_TRUE(doc.AddFeature(tool).ok);
    FeatureNode cut;
    cut.type = FeatureType::Boolean;
    cut.booleanOp = BooleanOp::Cut;
    cut.targetBodyId = "body_1";
    cut.toolBodyId = "cut_body";
    const auto res = doc.AddFeature(cut);
    ASSERT_TRUE(res.ok) << res.error;
    EXPECT_EQ(res.lostReferences, std::vector<std::string>{"load: " + bossTop.id});
    EXPECT_NE(TopFaceAt(doc, 25.0).id, bossTop.id);
    EXPECT_EQ(doc.ResolveBoundaryFaceIndices("load").size(), 1U);

    ASSERT_TRUE(doc.Undo().ok);
    EXPECT_EQ(doc.ResolveBoundaryFaceIndices("load").size(), 2U);
}

TEST(TopologyIdTest, FilletKeepsAllOtherFacesAndEdges) {
    DocumentSession doc;
    ASSERT_TRUE(doc.AddFeature(MakeBoxFeature(40.0, 20.0, 10.0)).ok);
    const auto facesBefore = doc.ListFaces("body_1");
    const auto edgesBefore = doc.ListEdges("body_1");
    const std::string rounded = edgesBefore.front().id;
    ASSERT_TRUE(doc.FilletEdges("body_1", {rounded}, 2.0).ok);

    for (const auto& old : facesBefore) {
        const auto now = FaceById(doc, old.id);
        ASSERT_TRUE(now.has_value()) << old.id;
        EXPECT_NEAR(now->normal.x, old.info.normal.x, 1.0e-6);
        EXPECT_NEAR(now->normal.y, old.info.normal.y, 1.0e-6);
        EXPECT_NEAR(now->normal.z, old.info.normal.z, 1.0e-6);
    }
    std::map<std::string, EdgeInfo> edgesAfter;
    for (const auto& edge : doc.ListEdges("body_1")) {
        edgesAfter[edge.id] = edge.info;
    }
    EXPECT_FALSE(edgesAfter.contains(rounded));
    for (const auto& old : edgesBefore) {
        if (old.id != rounded) {
            ASSERT_TRUE(edgesAfter.contains(old.id)) << old.id;
            const auto& now = edgesAfter[old.id].midpoint;
            // An edge next to the fillet gets up to 2 mm shorter.
            EXPECT_LE(std::hypot(now.x - old.info.midpoint.x, now.y - old.info.midpoint.y,
                                 now.z - old.info.midpoint.z), 1.0 + 1.0e-6);
        }
    }
    ExpectUniqueIds(doc);
}

TEST(TopologyIdTest, ResizedHoleKeepsItsWallAndRims) {
    DocumentSession doc;
    ASSERT_TRUE(doc.AddFeature(MakeBoxFeature(40.0, 40.0, 10.0)).ok);
    ASSERT_NO_FATAL_FAILURE(
        Combine(doc, "hole", BooleanOp::Cut, {20.0, 20.0, -5.0}, {0.0, 0.0, 30.0}, 5.0));
    const auto isWall = [](const FaceInfo& f) { return f.surfaceType == FaceSurfaceType::Cylinder; };
    const auto wall = TheFace(doc, isWall);
    const auto edgesBefore = doc.ListEdges("body_1");
    for (const double change : {3.0, -4.0}) {
        ASSERT_TRUE(doc.OffsetFace("body_1", wall.id, change).ok);
        EXPECT_EQ(TheFace(doc, isWall).id, wall.id);
        EXPECT_EQ(doc.ListFaces("body_1").size(), 7U);
        for (const auto& old : edgesBefore) {
            const auto index = doc.ResolveEdgeIndex("body_1", old.id);
            ASSERT_TRUE(index.has_value()) << old.id;
            const auto now = doc.ListEdges("body_1")[static_cast<std::size_t>(*index)];
            EXPECT_NEAR(now.info.midpoint.z, old.info.midpoint.z, 1.0e-6) << old.id;
        }
    }
    // Later commands can still use the wall by its first ID, here to remove the hole.
    ASSERT_TRUE(doc.DeleteFacesAndHeal("body_1", {wall.id}).ok);
    EXPECT_FALSE(FaceById(doc, wall.id).has_value());
    EXPECT_EQ(doc.ListFaces("body_1").size(), 6U);
}

TEST(TopologyIdTest, SplitFaceGivesEachPieceItsOwnId) {
    DocumentSession doc;
    ASSERT_TRUE(doc.AddFeature(MakeBoxFeature(60.0, 20.0, 10.0)).ok);
    const std::string top = TopFaceAt(doc, 10.0).id;
    ASSERT_NO_FATAL_FAILURE(
        Combine(doc, "slot_a", BooleanOp::Cut, {10.0, -5.0, 5.0}, {5.0, 40.0, 40.0}));
    ASSERT_NO_FATAL_FAILURE(
        Combine(doc, "slot_b", BooleanOp::Cut, {45.0, -5.0, 5.0}, {5.0, 40.0, 40.0}));
    // The middle piece is the nearest to the center of the old face.
    EXPECT_NEAR(FaceById(doc, top).value().centroid.x, 30.0, 1.0e-6);
    EXPECT_TRUE(FaceById(doc, top + ".s0").has_value());
    EXPECT_TRUE(FaceById(doc, top + ".s1").has_value());
    ExpectUniqueIds(doc);
}

TEST(TopologyIdTest, ShellKeepsOuterFacesAndRefusesUnknownFaces) {
    DocumentSession doc;
    ASSERT_TRUE(doc.AddFeature(MakeBoxFeature(40.0, 20.0, 10.0)).ok);
    const auto before = doc.ListFaces("body_1");
    const auto missing = doc.ShellBody("body_1", {"body_1/face/99"}, -1.0);
    EXPECT_FALSE(missing.ok);
    EXPECT_NE(missing.error.find("body_1/face/99"), std::string::npos) << missing.error;

    const auto top = TopFaceAt(doc, 10.0);
    ASSERT_TRUE(doc.ShellBody("body_1", {top.id}, -1.0).ok);
    for (const auto& old : before) {
        if (old.id != top.id) {
            const auto now = FaceById(doc, old.id);
            ASSERT_TRUE(now.has_value()) << old.id;
            EXPECT_NEAR(now->centroid.x, old.info.centroid.x, 1.0e-6) << old.id;
            EXPECT_NEAR(now->centroid.y, old.info.centroid.y, 1.0e-6) << old.id;
            EXPECT_NEAR(now->area, old.info.area, 1.0e-6) << old.id;
        }
    }
    ExpectUniqueIds(doc);
}

TEST(TopologyIdTest, IdsStayTheSameWhenAnEarlierFeatureChanges) {
    DocumentSession doc;
    ASSERT_TRUE(doc.AddFeature(MakeBoxFeature(60.0, 20.0, 10.0)).ok);
    ASSERT_NO_FATAL_FAILURE(
        Combine(doc, "slot", BooleanOp::Cut, {10.0, -5.0, 5.0}, {5.0, 40.0, 40.0}));
    ASSERT_NO_FATAL_FAILURE(
        Combine(doc, "boss", BooleanOp::Fuse, {30.0, 5.0, 0.0}, {10.0, 10.0, 30.0}));
    const std::string bossTop = TopFaceAt(doc, 30.0).id;
    ASSERT_TRUE(doc.PushPullFace("body_1", bossTop, 5.0).ok);

    ASSERT_TRUE(doc.Rebuild().ok);
    EXPECT_EQ(TopFaceAt(doc, 35.0).id, bossTop);
    // Moving the slot off the part removes the faces it made, but not the boss.
    ASSERT_TRUE(doc.SetParameter("slot_tool", "dx", 25.0).ok);
    EXPECT_EQ(TopFaceAt(doc, 35.0).id, bossTop);
    ASSERT_TRUE(doc.SetParameter("slot_tool", "dy", 1.0).ok);
    EXPECT_EQ(TopFaceAt(doc, 35.0).id, bossTop);
}

TEST(TopologyIdTest, KernelReportsWhereFacesWent) {
    const auto box = KernelAdapter::MakeBox(20.0, 20.0, 20.0).value;
    const auto sum = [](const spark3d::kernel::TopologyHistory& h) {
        std::size_t kept = 0;
        for (const auto& images : h.faces) {
            kept += images.empty() ? 0U : 1U;
        }
        return kept;
    };
    spark3d::kernel::TopologyHistory history;
    spark3d::kernel::HoleSpec hole;
    hole.axis = {{10.0, 10.0, 20.0}, {0.0, 0.0, -1.0}};
    hole.diameter = 5.0;
    hole.throughAll = true;
    ASSERT_TRUE(KernelAdapter::MakeHole(box, hole, &history).ok);
    EXPECT_EQ(sum(history), 6U);

    spark3d::kernel::DraftSpec draft;
    for (const auto& face : KernelAdapter::EnumerateFaces(box)) {
        if (face.normal.x > 0.99) {
            draft.faceIndices = {face.index};
        }
    }
    draft.angleDegrees = 10.0;
    draft.pullDirection = {0.0, 0.0, 1.0};
    draft.neutralPlane = {{0.0, 0.0, 0.0}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}};
    ASSERT_TRUE(KernelAdapter::ApplyDraft(box, draft, &history).ok);
    EXPECT_EQ(sum(history), 6U);

    // A failed operation leaves no history that could be mistaken for a result.
    EXPECT_FALSE(KernelAdapter::FilletEdges(box, {0}, 500.0, &history).ok);
}

TEST(DocumentTest, RejectsParameterNamesThatTheFeatureDoesNotRead) {
    DocumentSession doc;
    FeatureNode typo = MakeBoxFeature(10.0, 10.0, 10.0);
    typo.parameters["heigth"] = 5.0;
    const auto added = doc.AddFeature(typo);
    EXPECT_FALSE(added.ok);
    EXPECT_NE(added.error.find("'heigth'"), std::string::npos) << added.error;
    EXPECT_NE(added.error.find("dx, dy, dz"), std::string::npos) << added.error;
    EXPECT_TRUE(doc.ListFeatures().empty());

    ASSERT_TRUE(doc.AddFeature(MakeBoxFeature(10.0, 10.0, 10.0)).ok);
    ASSERT_TRUE(doc.SetGlobalParameter("len", "25").ok);
    EXPECT_FALSE(doc.SetParameter("box1", "width", 30.0).ok);
    EXPECT_FALSE(doc.BindFeatureParameter("box1", "length", "len").ok);
    EXPECT_FALSE(doc.GetParameter("box1", "width").has_value());

    ASSERT_TRUE(doc.BindFeatureParameter("box1", "dx", "len").ok);
    EXPECT_NEAR(doc.GetBodyVolume(doc.ListBodies().front().id).value, 2500.0, 1.0e-6);
}

TEST(FeatureParamsTest, EveryAllowedSizeChangesTheSolid) {
    using spark3d::document::AllowedParameters;

    for (const FeatureType type :
         {FeatureType::Box, FeatureType::Cylinder, FeatureType::Sphere, FeatureType::Cone,
          FeatureType::Torus, FeatureType::ExtrudeRect, FeatureType::ExtrudeCircle,
          FeatureType::RevolveRect, FeatureType::LoftCircles}) {
        for (const auto name : AllowedParameters(type)) {
            double volumes[2]{};
            for (int i = 0; i < 2; ++i) {
                DocumentSession session;
                FeatureNode f;
                f.type = type;
                f.outputBodyId = "body";
                f.plane = {{1.0, 0.0, 0.0}, {0.0, -1.0, 0.0}, {1.0, 0.0, 0.0}};
                if (type == FeatureType::ExtrudeRect || type == FeatureType::ExtrudeCircle ||
                    type == FeatureType::LoftCircles) {
                    f.plane = {};
                }
                // A torus needs a major radius above its default minor radius of 2.
                const double base = name == spark3d::document::param::kMajorRadius ? 4.0 : 1.0;
                f.parameters[std::string(name)] = i == 0 ? base : base * 1.5;
                const auto res = session.AddFeature(f);
                ASSERT_TRUE(res.ok) << name << ": " << res.error;
                volumes[i] = session.GetBodyVolume("body").value;
            }
            EXPECT_GT(std::abs(volumes[1] - volumes[0]), 1.0e-3)
                << "feature type " << static_cast<int>(type) << " ignores " << name;
        }
    }
}

} // namespace
