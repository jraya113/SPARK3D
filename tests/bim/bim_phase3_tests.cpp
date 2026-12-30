#include <gtest/gtest.h>

#include "spark3d/bim/authoring.hpp"
#include "spark3d/bim/drawing_2d.hpp"
#include "spark3d/bim/ifc_document.hpp"
#include "spark3d/bim/model_diff.hpp"
#include "spark3d/bim/scene_model.hpp"

#include <cmath>
#include <vector>

using namespace spark3d::bim;

namespace {

IfcDocument BuildPhase3Office() {
    auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    // Add two gridlines in each direction so chain bay dimensions trigger
    doc.AddGridLine({"1", {0.0, -1.0, 0.0}, {0.0, 10.0, 0.0}});
    doc.AddGridLine({"2", {6.0, -1.0, 0.0}, {6.0, 10.0, 0.0}});
    doc.AddGridLine({"3", {12.0, -1.0, 0.0}, {12.0, 10.0, 0.0}});
    doc.AddGridLine({"A", {-1.0, 0.0, 0.0}, {13.0, 0.0, 0.0}});
    doc.AddGridLine({"B", {-1.0, 8.0, 0.0}, {13.0, 8.0, 0.0}});
    return doc;
}

} // namespace

TEST(Phase3Tests, FormatLengthMetricAndImperialFtIn) {
    EXPECT_EQ(Drawing2DGenerator::FormatLength(4.5, DrawingUnitSystem::Metric), "4.50 m");
    EXPECT_EQ(Drawing2DGenerator::FormatLength(0.0, DrawingUnitSystem::Imperial), "0'-0\"");
    EXPECT_EQ(Drawing2DGenerator::FormatLength(0.3048, DrawingUnitSystem::Imperial), "1'-0\"");
    // 4.5 m = 177.165 in = 14 ft 9 1/8 in (nearest 1/8")
    EXPECT_EQ(Drawing2DGenerator::FormatLength(4.5, DrawingUnitSystem::Imperial), "14'-9 1/8\"");
    EXPECT_EQ(Drawing2DGenerator::FormatArea(10.0, DrawingUnitSystem::Imperial), "107.6 sq ft");
    EXPECT_EQ(Drawing2DGenerator::FormatArea(10.0, DrawingUnitSystem::Metric), "10.00 m&#178;");
}

TEST(Phase3Tests, ResolveTagCollisionsSeparatesOverlappingBoxes) {
    std::vector<TagBox> tags = {
        {"D1", 100.0, 100.0, 20.0, 20.0, 100.0, 116.0},
        {"D2", 102.0, 100.0, 20.0, 20.0, 102.0, 116.0},
        {"W1", 100.0, 102.0, 24.0, 22.0, 100.0, 116.0},
    };
    const int moves = Drawing2DGenerator::ResolveTagCollisions(tags, 32, 4.0);
    EXPECT_GT(moves, 0);

    for (std::size_t i = 0; i < tags.size(); ++i) {
        for (std::size_t j = i + 1; j < tags.size(); ++j) {
            const double minW = 0.5 * (tags[i].width + tags[j].width) + 3.5;
            const double minH = 0.5 * (tags[i].height + tags[j].height) + 3.5;
            const bool separated =
                (std::abs(tags[j].x - tags[i].x) >= minW) ||
                (std::abs(tags[j].y - tags[i].y) >= minH);
            EXPECT_TRUE(separated) << "Tags " << tags[i].id << " and " << tags[j].id << " still overlap";
        }
    }
}

TEST(Phase3Tests, SectionSvgIncludesMaterialHatchPatterns) {
    const auto doc = BuildPhase3Office();
    Drawing2DOptions opt;
    opt.showMaterialHatching = true;
    const auto svg = Drawing2DGenerator::GenerateSectionSvg(doc, 'Y', 4.0, opt);
    ASSERT_TRUE(svg.ok) << svg.error;
    EXPECT_NE(svg.value.find("<defs>"), std::string::npos);
    EXPECT_NE(svg.value.find("id=\"hatch-concrete\""), std::string::npos);
    EXPECT_NE(svg.value.find("id=\"hatch-steel\""), std::string::npos);
    EXPECT_NE(svg.value.find("id=\"hatch-masonry\""), std::string::npos);
    EXPECT_NE(svg.value.find("id=\"hatch-insulation\""), std::string::npos);
    EXPECT_NE(svg.value.find("fill=\"url(#hatch-"), std::string::npos);
}

TEST(Phase3Tests, FloorPlanImperialUnitsAndChainDimensions) {
    const auto doc = BuildPhase3Office();
    Drawing2DOptions opt;
    opt.units = DrawingUnitSystem::Imperial;
    opt.showChainDimensions = true;
    opt.showDimensions = true;
    const auto svg = Drawing2DGenerator::GenerateFloorPlanSvg(doc, "LVL_1", opt);
    ASSERT_TRUE(svg.ok) << svg.error;
    EXPECT_NE(svg.value.find("sq ft"), std::string::npos);
    EXPECT_NE(svg.value.find("19&apos;-8 1/4&quot;"), std::string::npos); // 6.0 m bay (XML-escaped)
    EXPECT_NE(svg.value.find("id=\"dimensions\""), std::string::npos);
    EXPECT_NE(svg.value.find("id=\"annotation-tags\""), std::string::npos);
}

TEST(Phase3Tests, AutomatedRevisionCloudsFromModelDiff) {
    const auto baseline = BuildPhase3Office();
    auto revised = baseline;
    const auto addRes = BimAuthoring::AddWallBetween(
        revised, "WALL_REV_NEW", "Added Partition", "LVL_1",
        {2.0, 2.0, 0.0}, {6.0, 2.0, 0.0}, 0.2, 3.0, "Concrete");
    ASSERT_TRUE(addRes.ok) << addRes.error;

    const auto diff = BimModelDiff::Compare(baseline, revised);
    ASSERT_TRUE(diff.HasChanges());

    Drawing2DOptions opt;
    opt.revisionDiff = &diff;
    opt.revisionLabel = "REV 2";
    const auto svg = Drawing2DGenerator::GenerateFloorPlanSvg(revised, "LVL_1", opt);
    ASSERT_TRUE(svg.ok) << svg.error;
    EXPECT_NE(svg.value.find("id=\"revision-clouds\""), std::string::npos);
    EXPECT_NE(svg.value.find("REV 2"), std::string::npos);
    EXPECT_NE(svg.value.find(" A "), std::string::npos); // scalloped SVG arc commands
}
