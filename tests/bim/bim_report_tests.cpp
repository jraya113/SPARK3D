#include "spark3d/bim/project_report.hpp"
#include "spark3d/bim/scene_model.hpp"

#include <gtest/gtest.h>

namespace spark3d::bim {
namespace {

TEST(BimReportTest, ComputesSummaryTotalsAndSearchesElements) {
    const IfcDocument doc = BimViewerSession::BuildDemoOfficeBuilding();
    const auto sum = BimProjectReport::ComputeSummary(doc);
    EXPECT_EQ(sum.levelCount, 3u);
    EXPECT_EQ(sum.familyTypeCount, 12u);
    EXPECT_EQ(sum.elementCount, doc.Elements().size());
    EXPECT_GT(sum.grossFloorAreaM2, 200.0); // Two 12x12 slabs = 288 m2
    EXPECT_EQ(sum.totalOccupants, 45);
    EXPECT_GT(sum.totalEstimatedCost, 10000.0);
    EXPECT_EQ(sum.clashCount, 1u);
    EXPECT_EQ(sum.auditErrorCount, 0u);

    const auto steel = BimProjectReport::SearchElements(doc, "steel");
    EXPECT_GE(steel.size(), 11u); // 9 columns + 2 beams + stair/duct
    const auto existing = BimProjectReport::SearchElements(doc, "existing");
    EXPECT_GE(existing.size(), 10u); // Ground slab + 9 footings
    const auto none = BimProjectReport::SearchElements(doc, "NONEXISTENT_XYZ");
    EXPECT_TRUE(none.empty());
}

TEST(BimReportTest, GeneratesStandaloneHtmlReportWithSvgAndTables) {
    const IfcDocument doc = BimViewerSession::BuildDemoOfficeBuilding();
    const std::string html = BimProjectReport::GenerateHtmlReport(doc);
    EXPECT_NE(html.find("<!DOCTYPE html>"), std::string::npos);
    EXPECT_NE(html.find("<svg"), std::string::npos);
    EXPECT_NE(html.find("Clash Register"), std::string::npos);
    EXPECT_NE(html.find("Quantity Take-Off"), std::string::npos);
    EXPECT_NE(html.find("Model Audit Log"), std::string::npos);
    EXPECT_NE(html.find("BEAM_1"), std::string::npos);
}

} // namespace
} // namespace spark3d::bim
