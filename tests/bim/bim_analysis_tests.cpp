#include "spark3d/bim/analysis_adapters.hpp"
#include "spark3d/bim/scene_model.hpp"

#include <gtest/gtest.h>

using namespace spark3d::bim;

TEST(BimAnalysisTest, GeneratesOpenSeesFrameTclFromDemoBuilding) {
    const auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    const auto res = BuildingAnalysisAdapters::GenerateOpenSeesTcl(doc);
    ASSERT_TRUE(res.ok);
    EXPECT_NE(res.value.find("model BasicBuilder -ndm 3 -ndf 6"), std::string::npos);
    EXPECT_NE(res.value.find("element elasticBeamColumn"), std::string::npos);
    EXPECT_NE(res.value.find("fix "), std::string::npos);
    EXPECT_NE(res.value.find("eigen 3"), std::string::npos);
    EXPECT_NE(res.value.find("SPARK3D_OPENSEES_MEMBERS=11"), std::string::npos); // 9 cols + 2 beams
}

TEST(BimAnalysisTest, GeneratesEnergyPlusIdfAndRadianceRad) {
    const auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    const auto idf = BuildingAnalysisAdapters::GenerateEnergyPlusIdf(doc, 20.5, 24.5);
    ASSERT_TRUE(idf.ok);
    EXPECT_NE(idf.value.find("Zone,"), std::string::npos);
    EXPECT_NE(idf.value.find("SPACE_1"), std::string::npos);
    EXPECT_NE(idf.value.find("20.500"), std::string::npos);

    const auto rad = BuildingAnalysisAdapters::GenerateRadianceRad(doc);
    ASSERT_TRUE(rad.ok);
    EXPECT_NE(rad.value.find("void glass mat_glazing"), std::string::npos);
    EXPECT_NE(rad.value.find("WIN_1"), std::string::npos);
    EXPECT_NE(rad.value.find("BEAM_1"), std::string::npos);
}
