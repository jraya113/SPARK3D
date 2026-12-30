#include "spark3d/bim/authoring.hpp"
#include "spark3d/bim/engineering_checks.hpp"
#include "spark3d/bim/scene_model.hpp"

#include <gtest/gtest.h>

#include <cmath>

using namespace spark3d::bim;

TEST(BimEngineeringTest, ExportsAllFourScheduleCsvFormats) {
    const auto doc = BimViewerSession::BuildDemoOfficeBuilding();

    const auto qto = BimEngineeringTools::ExportQtoScheduleCsv(doc);
    EXPECT_NE(qto.find("Entity,Level,Material,Count"), std::string::npos);
    EXPECT_NE(qto.find("IFCSLAB"), std::string::npos);

    const auto dw = BimEngineeringTools::ExportDoorWindowScheduleCsv(doc);
    EXPECT_NE(dw.find("DOOR_1"), std::string::npos);
    EXPECT_NE(dw.find("WIN_1"), std::string::npos);

    const auto rooms = BimEngineeringTools::ExportRoomAreaScheduleCsv(doc);
    EXPECT_NE(rooms.find("SPACE_1"), std::string::npos);
    EXPECT_NE(rooms.find("Main Lobby"), std::string::npos);

    const auto structCsv = BimEngineeringTools::ExportStructuralMemberScheduleCsv(doc);
    EXPECT_NE(structCsv.find("BEAM_1"), std::string::npos);
    EXPECT_NE(structCsv.find("COL_0_0"), std::string::npos);
}

TEST(BimEngineeringTest, BeamCheckMatchesEulerBernoulliUniformLoadFormula) {
    const auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    const double w = 4000.0;
    const double E = 200.0e9;
    const double I = 8.3e-5;
    const double S = 4.75e-4;
    const auto checks = BimEngineeringTools::CheckBeams(doc, w, E, I, S, 345.0);
    ASSERT_EQ(checks.size(), 2u);

    const double L = 11.3;
    const double expectedDelta = (5.0 * w * std::pow(L, 4)) / (384.0 * E * I);
    const double expectedStressMPa = (w * L * L / 8.0 / S) * 1.0e-6;
    EXPECT_NEAR(checks[0].spanMeters, L, 1e-4);
    EXPECT_NEAR(checks[0].maxDeflectionMeters, expectedDelta, 1e-6);
    EXPECT_NEAR(checks[0].maxBendingStressMPa, expectedStressMPa, 1e-3);
    // 11.7m W14x22 girder under 4 kN/m exceeds L/360 deflection limit
    EXPECT_FALSE(checks[0].deflectionPass);
}

TEST(BimEngineeringTest, DuctVelocitySizingComputesCfmOverSquareFeet) {
    const auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    const auto ducts = BimEngineeringTools::CheckDuctVelocities(doc);
    ASSERT_EQ(ducts.size(), 1u);
    EXPECT_EQ(ducts[0].globalId, "DUCT_1");
    EXPECT_NEAR(ducts[0].crossSectionAreaM2, 0.12, 1e-4); // 0.4 * 0.3 m
    EXPECT_NEAR(ducts[0].airflowCfm, 1800.0, 1e-3);
    EXPECT_GT(ducts[0].velocityFpm, 1300.0);
    EXPECT_GT(ducts[0].hydraulicDiameterM, 0.30);
    EXPECT_GT(ducts[0].frictionLossPaPerM, 0.1);
    EXPECT_GT(ducts[0].totalPressureDropPa, 1.0);
    EXPECT_TRUE(ducts[0].velocityPass); // ~1393 FPM <= 1500 FPM
}

TEST(BimEngineeringTest, DetectsMepElbow90FittingAtPerpendicularJunction) {
    IfcDocument doc("MEP Fitting Test");
    doc.AddLevel({"L1", "Level 1", 0.0});
    ASSERT_TRUE(BimAuthoring::AddMepRun(doc, "DT", "L1", IfcElementType::Duct,
                                        {{0.0, 0.0, 3.0}, {4.0, 0.0, 3.0}, {4.0, 5.0, 3.0}}, 0.4, 0.3).ok);
    const auto fittings = BimEngineeringTools::DetectMepFittings(doc, 0.35);
    ASSERT_EQ(fittings.size(), 1u);
    EXPECT_EQ(fittings[0].fittingType, "Elbow 90");
}
