#include "spark3d/document/document_session.hpp"
#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <filesystem>
#include <numbers>
#include <string>
#include <vector>

namespace {

using spark3d::document::DocumentSession;
using spark3d::document::FeatureNode;
using spark3d::document::FeatureType;
using spark3d::io::AssemblyDocument;
using spark3d::io::IoPipeline;
using spark3d::io::StepSchema;
using spark3d::kernel::BooleanOp;
using spark3d::kernel::DraftSpec;
using spark3d::kernel::FaceSurfaceType;
using spark3d::kernel::HoleSpec;
using spark3d::kernel::HoleType;
using spark3d::kernel::KernelAdapter;
using spark3d::kernel::Plane3;
using spark3d::kernel::RibSpec;

constexpr double kVolTol = 1.0e-1;

int FindTopFaceIndex(const spark3d::kernel::Shape& shape) {
    int best = -1;
    double bestZ = -2.0;
    for (const auto& f : KernelAdapter::EnumerateFaces(shape)) {
        if (f.surfaceType == FaceSurfaceType::Plane && f.normal.z > bestZ) {
            bestZ = f.normal.z;
            best = f.index;
        }
    }
    return best;
}

TEST(V030PartFeaturesTest, ShellLoftSweepHoleRibDraftAndPatterns) {
    // 1. Shell (hollow open-top box): 40x30x20 outer, 2mm inward wall thickness
    const auto box = KernelAdapter::MakeBox(40.0, 30.0, 20.0);
    ASSERT_TRUE(box.ok) << box.error;
    const int topIdx = FindTopFaceIndex(box.value);
    ASSERT_GE(topIdx, 0);

    const auto shelled = KernelAdapter::MakeShell(box.value, {topIdx}, -2.0);
    ASSERT_TRUE(shelled.ok) << shelled.error;
    EXPECT_TRUE(KernelAdapter::Validate(shelled.value).isValid);
    const double outerVol = 40.0 * 30.0 * 20.0;
    const double innerVol = 36.0 * 26.0 * 18.0;
    EXPECT_NEAR(KernelAdapter::ComputeVolume(shelled.value).value, outerVol - innerVol, 1.0);

    // 2. LoftWithGuides
    Plane3 p0{};
    Plane3 p1{};
    p1.origin = {0.0, 0.0, 15.0};
    const auto s0 = KernelAdapter::MakeCircleFace(8.0, p0);
    const auto s1 = KernelAdapter::MakeCircleFace(4.0, p1);
    ASSERT_TRUE(s0.ok && s1.ok);
    const auto lofted = KernelAdapter::LoftWithGuides({s0.value, s1.value}, {}, true);
    ASSERT_TRUE(lofted.ok) << lofted.error;
    EXPECT_TRUE(KernelAdapter::Validate(lofted.value).isValid);
    EXPECT_GT(KernelAdapter::ComputeVolume(lofted.value).value, 0.0);

    // 3. SweepAlongPath3D (circle swept along L-shaped 3D path)
    const auto prof = KernelAdapter::MakeCircleFace(2.0, p0);
    ASSERT_TRUE(prof.ok);
    const auto swept = KernelAdapter::SweepAlongPath3D(
        prof.value, {{0.0, 0.0, 0.0}, {0.0, 0.0, 10.0}, {10.0, 0.0, 10.0}});
    ASSERT_TRUE(swept.ok) << swept.error;
    EXPECT_TRUE(KernelAdapter::Validate(swept.value).isValid);
    EXPECT_GT(KernelAdapter::ComputeVolume(swept.value).value, 0.0);

    // 4. Hole Wizard (Counterbore + Countersink + Modeled thread)
    HoleSpec cbore;
    cbore.type = HoleType::Counterbore;
    cbore.axis = {{20.0, 15.0, 20.0}, {0.0, 0.0, -1.0}};
    cbore.diameter = 6.0;
    cbore.depth = 15.0;
    cbore.cboreDiameter = 12.0;
    cbore.cboreDepth = 4.0;
    const auto holed = KernelAdapter::MakeHole(box.value, cbore);
    ASSERT_TRUE(holed.ok) << holed.error;
    EXPECT_TRUE(KernelAdapter::Validate(holed.value).isValid);
    EXPECT_LT(KernelAdapter::ComputeVolume(holed.value).value, outerVol);

    HoleSpec csink;
    csink.type = HoleType::Countersink;
    csink.axis = {{10.0, 15.0, 20.0}, {0.0, 0.0, -1.0}};
    csink.diameter = 6.0;
    csink.csinkDiameter = 12.0;
    csink.csinkAngleDeg = 90.0;
    csink.throughAll = true;
    csink.threadSpec = "M6x1.0";
    csink.modelThread = true;
    const auto csinkHoled = KernelAdapter::MakeHole(box.value, csink);
    ASSERT_TRUE(csinkHoled.ok) << csinkHoled.error;
    EXPECT_TRUE(KernelAdapter::Validate(csinkHoled.value).isValid);
    EXPECT_LT(KernelAdapter::ComputeVolume(csinkHoled.value).value, outerVol);

    // 5. Rib/Web
    RibSpec rib;
    rib.start = {5.0, 15.0, 20.0};
    rib.end = {35.0, 15.0, 20.0};
    rib.extrudeDirection = {0.0, 0.0, 1.0};
    rib.thickness = 4.0;
    rib.depth = 8.0;
    const auto ribbed = KernelAdapter::MakeRib(box.value, rib);
    ASSERT_TRUE(ribbed.ok) << ribbed.error;
    EXPECT_TRUE(KernelAdapter::Validate(ribbed.value).isValid);
    EXPECT_NEAR(KernelAdapter::ComputeVolume(ribbed.value).value, outerVol + 30.0 * 4.0 * 8.0, 1.0);

    // 6. Draft angle on a side planar face
    int sideIdx = -1;
    for (const auto& f : KernelAdapter::EnumerateFaces(box.value)) {
        if (f.surfaceType == FaceSurfaceType::Plane && std::abs(f.normal.x - 1.0) < 0.01) {
            sideIdx = f.index;
            break;
        }
    }
    ASSERT_GE(sideIdx, 0);
    DraftSpec draft;
    draft.faceIndices = {sideIdx};
    draft.neutralPlane = {{0.0, 0.0, 0.0}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}};
    draft.pullDirection = {0.0, 0.0, 1.0};
    draft.angleDegrees = 5.0;
    const auto drafted = KernelAdapter::ApplyDraft(box.value, draft);
    ASSERT_TRUE(drafted.ok) << drafted.error;
    EXPECT_TRUE(KernelAdapter::Validate(drafted.value).isValid);

    // 7. Rectangular, Circular, and Mirror patterns
    const auto tiny = KernelAdapter::MakeBox(4.0, 4.0, 4.0);
    ASSERT_TRUE(tiny.ok);
    const auto rectPat = KernelAdapter::PatternRectangular(
        tiny.value, {1.0, 0.0, 0.0}, 3, 10.0, {0.0, 1.0, 0.0}, 2, 10.0);
    ASSERT_TRUE(rectPat.ok) << rectPat.error;
    EXPECT_EQ(KernelAdapter::Validate(rectPat.value).solidCount, 6);
    EXPECT_NEAR(KernelAdapter::ComputeVolume(rectPat.value).value, 6.0 * 64.0, kVolTol);

    const auto circPat = KernelAdapter::PatternCircular(
        tiny.value, {{-10.0, 0.0, 0.0}, {0.0, 0.0, 1.0}}, 4, 360.0);
    ASSERT_TRUE(circPat.ok) << circPat.error;
    EXPECT_EQ(KernelAdapter::Validate(circPat.value).solidCount, 4);

    const auto mirrored = KernelAdapter::MirrorShape(
        tiny.value, {{0.0, 0.0, 0.0}, {1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}});
    ASSERT_TRUE(mirrored.ok) << mirrored.error;
    EXPECT_NEAR(KernelAdapter::ComputeVolume(mirrored.value).value, 64.0, kVolTol);
}

TEST(V030ParametricEquationsTest, ExprTkParameterTablePropagatesAcrossFeatures) {
    DocumentSession session;

    // Define algebraic equations: Width = 100, WallThickness = Width * 0.1
    ASSERT_TRUE(session.SetGlobalParameter("Width", "100.0").ok);
    ASSERT_TRUE(session.SetGlobalParameter("WallThickness", "Width * 0.1").ok);
    ASSERT_TRUE(session.GetGlobalParameterValue("WallThickness").has_value());
    EXPECT_NEAR(*session.GetGlobalParameterValue("WallThickness"), 10.0, 1.0e-6);

    FeatureNode box;
    box.id = "plate";
    box.type = FeatureType::Box;
    box.outputBodyId = "body_1";
    box.parameters = {{"dx", 50.0}, {"dy", 20.0}, {"dz", 5.0}};
    ASSERT_TRUE(session.AddFeature(box).ok);

    // Bind plate.dx = Width and plate.dz = WallThickness
    ASSERT_TRUE(session.BindFeatureParameter("plate", "dx", "Width").ok);
    ASSERT_TRUE(session.BindFeatureParameter("plate", "dz", "WallThickness").ok);
    EXPECT_NEAR(session.GetBodyVolume("body_1").value, 100.0 * 20.0 * 10.0, 1.0);

    // Changing Width -> 200 automatically recomputes WallThickness -> 20 and rebuilds solid!
    ASSERT_TRUE(session.SetGlobalParameter("Width", "200.0").ok);
    EXPECT_NEAR(*session.GetGlobalParameterValue("WallThickness"), 20.0, 1.0e-6);
    EXPECT_NEAR(session.GetBodyVolume("body_1").value, 200.0 * 20.0 * 20.0, 1.0);
    EXPECT_TRUE(session.ValidateBody("body_1").isValid);
}

TEST(V030DirectModelingTest, DefeaturingRemovesFilletFromImportedStepSolidWithValidHealing) {
    const auto tmpPath = std::filesystem::temp_directory_path() / "spark3d_v030_defeature.step";
    std::error_code ec;
    std::filesystem::remove(tmpPath, ec);

    // 1. Create a 20x20x20 box, apply a 3 mm fillet to one edge, export to STEP.
    const auto origBox = KernelAdapter::MakeBox(20.0, 20.0, 20.0);
    ASSERT_TRUE(origBox.ok);
    const double origVol = KernelAdapter::ComputeVolume(origBox.value).value;

    const auto filleted = KernelAdapter::FilletEdges(origBox.value, {0}, 3.0);
    ASSERT_TRUE(filleted.ok) << filleted.error;
    const double filletedVol = KernelAdapter::ComputeVolume(filleted.value).value;
    EXPECT_LT(filletedVol, origVol);

    AssemblyDocument doc;
    doc.name = "FilletedStep";
    doc.roots.push_back({"Part", filleted.value, {}, false, {}, {}});
    ASSERT_TRUE(IoPipeline::ExportStep(doc, tmpPath, StepSchema::AP242).ok);

    // 2. Import STEP back cleanly.
    const auto imported = IoPipeline::ImportStep(tmpPath);
    std::filesystem::remove(tmpPath, ec);
    ASSERT_TRUE(imported.ok) << imported.error;
    ASSERT_FALSE(imported.value.roots.empty());
    const auto importedShape = imported.value.roots[0].shape;
    ASSERT_FALSE(importedShape.IsNull());

    // 3. Locate the cylindrical fillet face on the imported STEP solid and delete/heal via BRepAlgoAPI_Defeaturing.
    std::vector<int> filletFaces;
    for (const auto& f : KernelAdapter::EnumerateFaces(importedShape)) {
        if (f.surfaceType == FaceSurfaceType::Cylinder) {
            filletFaces.push_back(f.index);
        }
    }
    ASSERT_EQ(filletFaces.size(), 1U);

    const auto healed = KernelAdapter::DeleteFaceAndHeal(importedShape, filletFaces);
    ASSERT_TRUE(healed.ok) << healed.error;
    EXPECT_TRUE(KernelAdapter::Validate(healed.value).isValid);
    EXPECT_NEAR(KernelAdapter::ComputeVolume(healed.value).value, origVol, 1.0);
    EXPECT_EQ(KernelAdapter::EnumerateFaces(healed.value).size(), 6U);
}

double VolumeOf(const spark3d::kernel::Shape& shape) {
    return KernelAdapter::ComputeVolume(shape).value;
}

int FindCylinderFaceIndex(const spark3d::kernel::Shape& shape) {
    for (const auto& f : KernelAdapter::EnumerateFaces(shape)) {
        if (f.surfaceType == FaceSurfaceType::Cylinder) {
            return f.index;
        }
    }
    return -1;
}

spark3d::kernel::Shape MakePlateWithHole(double radius) {
    const auto plate = KernelAdapter::MakeBox(40.0, 40.0, 10.0);
    const auto tool = KernelAdapter::MakeCylinder(radius, 30.0, {{20.0, 20.0, -10.0}, {0.0, 0.0, 1.0}});
    return KernelAdapter::Boolean(plate.value, tool.value, BooleanOp::Cut).value;
}

TEST(V030DirectModelingTest, OffsetFaceResizesHoles) {
    const auto plate = MakePlateWithHole(5.0);
    const int wall = FindCylinderFaceIndex(plate);
    ASSERT_GE(wall, 0);
    for (const double offset : {1.0, -1.0}) {
        const auto resized = KernelAdapter::OffsetFace(plate, wall, offset);
        ASSERT_TRUE(resized.ok) << resized.error;
        const double r = 5.0 + offset;
        EXPECT_NEAR(VolumeOf(resized.value), 16000.0 - std::numbers::pi * r * r * 10.0, 1.0e-2)
            << "offset " << offset;
        EXPECT_EQ(KernelAdapter::Validate(resized.value).solidCount, 1);
        EXPECT_EQ(KernelAdapter::EnumerateFaces(resized.value).size(), 7U);
    }
    EXPECT_FALSE(KernelAdapter::OffsetFace(plate, wall, -5.0).ok);
}

TEST(V030DirectModelingTest, OffsetFaceResizesBosses) {
    const auto plate = KernelAdapter::MakeBox(40.0, 40.0, 10.0);
    const auto post = KernelAdapter::MakeCylinder(5.0, 10.0, {{20.0, 20.0, 10.0}, {0.0, 0.0, 1.0}});
    const auto boss = KernelAdapter::Boolean(plate.value, post.value, BooleanOp::Fuse);
    ASSERT_TRUE(boss.ok) << boss.error;
    for (const auto& [shape, base] : {std::pair{post.value, 0.0}, std::pair{boss.value, 16000.0}}) {
        const int wall = FindCylinderFaceIndex(shape);
        ASSERT_GE(wall, 0);
        for (const double offset : {1.0, -1.0}) {
            const auto resized = KernelAdapter::OffsetFace(shape, wall, offset);
            ASSERT_TRUE(resized.ok) << resized.error;
            const double r = 5.0 + offset;
            EXPECT_NEAR(VolumeOf(resized.value), base + std::numbers::pi * r * r * 10.0, 1.0e-2)
                << "offset " << offset;
            EXPECT_EQ(KernelAdapter::Validate(resized.value).solidCount, 1);
        }
    }
}

TEST(V030DirectModelingTest, OffsetFaceKeepsPinInsideAnnularSlot) {
    const auto plate = MakePlateWithHole(8.0);
    const auto pin = KernelAdapter::MakeCylinder(3.0, 10.0, {{20.0, 20.0, 0.0}, {0.0, 0.0, 1.0}});
    const auto both = KernelAdapter::Boolean(plate, pin.value, BooleanOp::Fuse);
    ASSERT_TRUE(both.ok) << both.error;
    int wall = -1;
    for (const auto& f : KernelAdapter::EnumerateFaces(both.value)) {
        if (f.surfaceType == FaceSurfaceType::Cylinder && f.bounds.SizeX() > 10.0) {
            wall = f.index;
        }
    }
    ASSERT_GE(wall, 0);
    const auto resized = KernelAdapter::OffsetFace(both.value, wall, 1.0);
    ASSERT_TRUE(resized.ok) << resized.error;
    EXPECT_NEAR(VolumeOf(resized.value), 16000.0 - std::numbers::pi * (81.0 - 9.0) * 10.0, 1.0e-2);
}

TEST(V030DirectModelingTest, OffsetFaceRefusesFillets) {
    const auto box = KernelAdapter::MakeBox(20.0, 20.0, 20.0);
    const auto filleted = KernelAdapter::FilletEdges(box.value, {0}, 3.0);
    ASSERT_TRUE(filleted.ok) << filleted.error;
    const auto res = KernelAdapter::OffsetFace(filleted.value, FindCylinderFaceIndex(filleted.value), 1.0);
    EXPECT_FALSE(res.ok);
    EXPECT_NE(res.error.find("complete cylinders"), std::string::npos) << res.error;
}

TEST(V030DirectModelingTest, OffsetFaceResizesHoleSplitIntoHalves) {
    // Two half plates fused without merging give the split walls that STEP files often have.
    const auto plate = MakePlateWithHole(5.0);
    const auto left = KernelAdapter::Boolean(
        plate, KernelAdapter::MakeBox(20.0, 40.0, 10.0).value, BooleanOp::Common);
    const auto right = KernelAdapter::Boolean(
        plate, KernelAdapter::MakeBox(20.0, 40.0, 10.0, {20.0, 0.0, 0.0}).value, BooleanOp::Common);
    ASSERT_TRUE(left.ok && right.ok);
    const auto joined = KernelAdapter::Boolean(left.value, right.value, BooleanOp::Fuse);
    ASSERT_TRUE(joined.ok) << joined.error;
    const int wall = FindCylinderFaceIndex(joined.value);
    ASSERT_GE(wall, 0);
    const auto resized = KernelAdapter::OffsetFace(joined.value, wall, 1.0);
    ASSERT_TRUE(resized.ok) << resized.error;
    EXPECT_NEAR(VolumeOf(resized.value), 16000.0 - std::numbers::pi * 36.0 * 10.0, 1.0e-2);
}

TEST(V030DirectModelingTest, MoveFaceAlongHoleNormalShrinksHole) {
    const auto plate = MakePlateWithHole(5.0);
    const auto faces = KernelAdapter::EnumerateFaces(plate);
    const auto& wall = faces.at(static_cast<std::size_t>(FindCylinderFaceIndex(plate)));
    const auto moved = KernelAdapter::MoveFace(plate, wall.index, wall.normal);
    ASSERT_TRUE(moved.ok) << moved.error;
    EXPECT_NEAR(VolumeOf(moved.value), 16000.0 - std::numbers::pi * 16.0 * 10.0, 1.0e-2);
}

TEST(V030PartFeaturesTest, ThroughHolePassesThroughLongBody) {
    const auto bar = KernelAdapter::MakeBox(20.0, 20.0, 1500.0);
    ASSERT_TRUE(bar.ok);
    HoleSpec hole;
    hole.axis = {{10.0, 10.0, 1500.0}, {0.0, 0.0, -1.0}};
    hole.diameter = 6.0;
    hole.throughAll = true;
    const auto drilled = KernelAdapter::MakeHole(bar.value, hole);
    ASSERT_TRUE(drilled.ok) << drilled.error;
    EXPECT_NEAR(VolumeOf(drilled.value), 600000.0 - std::numbers::pi * 9.0 * 1500.0, 1.0);
}

TEST(V030PartFeaturesTest, ThickenSurfaceBuildsOneSolid) {
    const auto rect = KernelAdapter::MakeRectangleFace(10.0, 20.0);
    ASSERT_TRUE(rect.ok);
    for (const double thickness : {2.0, -2.0}) {
        const auto thick = KernelAdapter::ThickenSurface(rect.value, thickness);
        ASSERT_TRUE(thick.ok) << thick.error;
        EXPECT_EQ(KernelAdapter::Validate(thick.value).solidCount, 1);
        EXPECT_NEAR(VolumeOf(thick.value), 400.0, kVolTol) << "thickness " << thickness;
        const auto box = KernelAdapter::ComputeBoundingBox(thick.value);
        EXPECT_NEAR(box.value.SizeZ(), 2.0, 1.0e-3);
        EXPECT_NEAR(box.value.min.z, thickness > 0.0 ? 0.0 : -2.0, 1.0e-3);
    }

    const auto cylinder = KernelAdapter::MakeCylinder(10.0, 20.0);
    const auto wall = KernelAdapter::GetFaceSubShape(cylinder.value, FindCylinderFaceIndex(cylinder.value));
    ASSERT_TRUE(wall.ok);
    const auto tube = KernelAdapter::ThickenSurface(wall.value, 1.0);
    ASSERT_TRUE(tube.ok) << tube.error;
    EXPECT_NEAR(VolumeOf(tube.value), std::numbers::pi * (121.0 - 100.0) * 20.0, 0.5);
}

} // namespace
