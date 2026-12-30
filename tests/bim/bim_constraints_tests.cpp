#include "spark3d/bim/bim_constraints.hpp"
#include "spark3d/bim/scene_model.hpp"

#include <gtest/gtest.h>

namespace spark3d::bim {
namespace {

TEST(BimConstraintsTest, SnapsPointsToStructuralGrids) {
    const IfcDocument doc = BimViewerSession::BuildDemoOfficeBuilding();
    const Vec3 snapped = BimConstraints::SnapPointToGrid(doc, {6.18, 0.12, 0.0}, 0.35);
    EXPECT_DOUBLE_EQ(snapped.x, 6.0);
    EXPECT_DOUBLE_EQ(snapped.y, 0.0);
}

TEST(BimConstraintsTest, AdjustLevelCascadesAndStretchesConstrainedStair) {
    IfcDocument doc = BimViewerSession::BuildDemoOfficeBuilding();
    const double oldBeam2Z = doc.FindElement("BEAM_2")->bounds.min.z;
    const double oldStairTopZ = doc.FindElement("STAIR_1")->bounds.max.z;

    const int changed = BimConstraints::AdjustLevelElevation(doc, "LVL_2", 4.2);
    EXPECT_GT(changed, 0);
    EXPECT_DOUBLE_EQ(doc.FindLevel("LVL_2")->elevationMeters, 4.2);
    EXPECT_NEAR(doc.FindElement("BEAM_2")->bounds.min.z, oldBeam2Z + 0.6, 1e-6);
    EXPECT_NEAR(doc.FindElement("STAIR_1")->bounds.max.z, oldStairTopZ + 0.6, 1e-6);
}

TEST(BimConstraintsTest, AlignArrayLinearAndMirrorWorkCleanly) {
    IfcDocument doc = BimViewerSession::BuildDemoOfficeBuilding();
    EXPECT_TRUE(BimConstraints::AlignElements(doc, "DUCT_1", "PIPE_1", AlignFace::MinX));
    EXPECT_NEAR(doc.FindElement("DUCT_1")->bounds.min.x, doc.FindElement("PIPE_1")->bounds.min.x, 1e-6);

    const auto arr = BimConstraints::CopyArrayLinear(doc, "PIPE_1", 3, 1.0, 0.0, 0.0);
    ASSERT_EQ(arr.size(), 3u);
    EXPECT_NEAR(doc.FindElement(arr[2])->bounds.min.x, doc.FindElement("PIPE_1")->bounds.min.x + 3.0, 1e-6);

    const std::string mirId = BimConstraints::MirrorElement(doc, "DOOR_1", 'X', 6.0);
    ASSERT_FALSE(mirId.empty());
    EXPECT_NEAR(doc.FindElement(mirId)->bounds.max.x, 12.0 - doc.FindElement("DOOR_1")->bounds.min.x, 1e-6);
}

TEST(BimConstraintsTest, ComputesMaterialEmbodiedCarbonTakeoff) {
    const IfcDocument doc = BimViewerSession::BuildDemoOfficeBuilding();
    const auto rows = BimConstraints::ComputeMaterialCarbonTakeoff(doc);
    ASSERT_GE(rows.size(), 4u);
    double totalCarbon = 0.0;
    for (const auto& r : rows) totalCarbon += r.embodiedCarbonKgCO2e;
    EXPECT_GT(totalCarbon, 50000.0); // Concrete + steel office > 50 tCO2e

    const std::string csv = BimConstraints::ExportMaterialCarbonCsv(doc);
    EXPECT_NE(csv.find("EmbodiedCarbon_kgCO2e"), std::string::npos);
    EXPECT_NE(csv.find("Steel A992"), std::string::npos);
}

} // namespace
} // namespace spark3d::bim
