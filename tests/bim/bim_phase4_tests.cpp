#include <gtest/gtest.h>

#include "spark3d/bim/scene_model.hpp"
#include "spark3d/bim/visualization.hpp"

using namespace spark3d::bim;

TEST(Phase4Tests, SolarPositionSummerSolsticeNoonAndNight) {
    // 40.7 deg N (NYC), June 21 (day 172), solar noon
    const auto noon = SolarStudyAnalyzer::ComputeSolarPosition(40.7, 172, 12.0);
    EXPECT_TRUE(noon.isDaylight);
    EXPECT_NEAR(noon.altitudeDeg, 72.7, 1.5);
    EXPECT_NEAR(noon.azimuthDeg, 180.0, 1.5);
    EXPECT_GT(noon.sunDirection.z, 0.9);

    // Midnight should be below horizon
    const auto midnight = SolarStudyAnalyzer::ComputeSolarPosition(40.7, 172, 0.0);
    EXPECT_FALSE(midnight.isDaylight);
    EXPECT_LT(midnight.altitudeDeg, 0.0);
}

TEST(Phase4Tests, GroundShadowProjectionAndDailyStudySvg) {
    const auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    const auto morning = SolarStudyAnalyzer::ComputeSolarPosition(40.7, 172, 9.0);
    ASSERT_TRUE(morning.isDaylight);

    const auto shadows = SolarStudyAnalyzer::ComputeDocumentShadows(doc, morning, 0.0);
    EXPECT_FALSE(shadows.empty());

    const auto study = SolarStudyAnalyzer::ComputeDailyStudy(doc, 40.7, 172, 7.0, 17.0, 2.0);
    ASSERT_EQ(study.size(), 6u);
    for (const auto& s : study) {
        EXPECT_TRUE(s.solar.isDaylight);
        EXPECT_GT(s.totalGroundShadowAreaM2, 0.0);
    }

    const auto svg = SolarStudyAnalyzer::GenerateShadowStudySvg(doc, morning);
    ASSERT_TRUE(svg.ok) << svg.error;
    EXPECT_NE(svg.value.find("id=\"ground-shadows\""), std::string::npos);
    EXPECT_NE(svg.value.find("id=\"solar-compass\""), std::string::npos);
    EXPECT_NE(svg.value.find("Solar Shadow Study"), std::string::npos);
}

TEST(Phase4Tests, PbrMaterialPresetLibraryMappings) {
    const auto all = MaterialPresetLibrary::AllPresets();
    EXPECT_GE(all.size(), 10u);

    const auto glass = MaterialPresetLibrary::Lookup("Low-E Tempered Glass");
    EXPECT_EQ(glass.id, "glass");
    EXPECT_LT(glass.opacity, 0.5f);
    EXPECT_LT(glass.roughness, 0.2f);

    const auto steel = MaterialPresetLibrary::Lookup("W12x40 Structural Steel");
    EXPECT_EQ(steel.id, "steel");
    EXPECT_GT(steel.metallic, 0.8f);

    const auto conc = MaterialPresetLibrary::Lookup("Cast-in-Place Concrete");
    EXPECT_EQ(conc.id, "concrete");
    EXPECT_FLOAT_EQ(conc.opacity, 1.0f);
}

TEST(Phase4Tests, SectionCapGeneratorProducesSolidClosedQuads) {
    const auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    const auto capZ = SectionCapGenerator::BuildCapMesh(doc, 'Z', 1.2, true);
    EXPECT_FALSE(capZ.quads.empty());
    EXPECT_GT(capZ.totalCutAreaM2, 0.0);
    EXPECT_EQ(capZ.cutAxis, 'Z');

    const auto node = capZ.ToRenderMeshNode();
    EXPECT_EQ(node.vertices.size(), capZ.quads.size() * 4);
    EXPECT_EQ(node.indices.size(), capZ.quads.size() * 6);

    const auto capY = SectionCapGenerator::BuildCapMesh(doc, 'Y', 4.0, false);
    EXPECT_FALSE(capY.quads.empty());
    EXPECT_FLOAT_EQ(static_cast<float>(capY.quads.front().normal.y), -1.0f);
}
