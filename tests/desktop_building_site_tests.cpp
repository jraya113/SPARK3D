// Terrain and property line in the Building tab
#include "building_controller.hpp"
#include "desktop_test_fixture.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/bim/picture_places.hpp"
#include "spark3d/bim/schedules.hpp"
#include "spark3d/bim/site_parts.hpp"

#include <QComboBox>
#include <QLabel>
#include <QPlainTextEdit>

#include <algorithm>

namespace {

using spark3d::bim::IfcDocument;
using spark3d::ui::desktop::BuildingController;

class BuildingSitePanelTest : public DesktopWorkspaceTest {
protected:
    BuildingSitePanelTest() { ClickAndAccept(QStringLiteral("newBuildingButton"), {{"start", 2}}); }

    IfcDocument Building() const {
        const auto read = IfcDocument::ParseIfc4(session.Record(spark3d::bim::kBuildingRecord));
        EXPECT_TRUE(read) << read.error;
        return read.value;
    }
    std::string SitePart(const char* kind) const {
        const auto building = Building();
        for (const auto& part : building.Elements()) {
            if (IsSitePart(part) && part.properties.contains(kind)) {
                return part.globalId;
            }
        }
        return {};
    }
};

TEST_F(BuildingSitePanelTest, TheGroundSlopes) {
    ClickAndAccept(QStringLiteral("terrainButton"), {{"ground", 0}, {"around", 8000}, {"frontLeft", -500}, {"frontRight", -500}, {"backRight", 1000}, {"backLeft", 1000}});
    ASSERT_EQ(refusal, "");
    const auto terrain = TerrainOf(Building());
    ASSERT_TRUE(terrain);
    ASSERT_EQ(terrain->points.size(), 4U);
    EXPECT_NEAR(terrain->points.front().z, -0.5, 1e-6);
    EXPECT_NEAR(terrain->points.back().z, 1.0, 1e-6);
    const std::size_t parts = Building().Elements().size();
    // Edit Part shows the points, and typed ones take their place.
    BuildingController::Of(workspace)->Select(SitePart(spark3d::bim::kTerrain));
    ClickAndUse(QStringLiteral("editBuildingPartButton"), [&](QDialog& panel) {
        auto* points = panel.findChild<QPlainTextEdit*>(QStringLiteral("points"));
        ASSERT_NE(points, nullptr);
        EXPECT_EQ(points->toPlainText().count(QLatin1Char('\n')), 3);
        points->setPlainText(QStringLiteral("-20 -20 0\n30 -20 0\n30 30 2\n-20 30 2\n5 40 3"));
        Accept(panel, {});
    });
    ASSERT_EQ(refusal, "");
    EXPECT_EQ(TerrainOf(Building())->points.size(), 5U);
    EXPECT_EQ(Building().Elements().size(), parts);
    Click("undoButton");
    EXPECT_EQ(TerrainOf(Building())->points.size(), 4U);
}

TEST_F(BuildingSitePanelTest, ThePropertyLineHasARule) {
    ClickAndUse(QStringLiteral("propertyLineButton"), [&](QDialog& panel) {
        const auto labels = panel.findChildren<QLabel*>();
        const auto heading = std::find_if(labels.begin(), labels.end(), [](const auto* label) { return label->text().startsWith(QStringLiteral("X and Y of each corner")); });
        ASSERT_NE(heading, labels.end());
        EXPECT_EQ((*heading)->isHidden(), panel.findChild<QPlainTextEdit*>(QStringLiteral("corners"))->isHidden());
        panel.findChild<QPlainTextEdit*>(QStringLiteral("corners"))->setPlainText(QStringLiteral("-2 -2\n40 -2\n40 40\n-2 40"));
        Accept(panel, {{"setback", 3000}});
    });
    ASSERT_EQ(refusal, "");
    const auto line = PropertyLineOf(Building());
    ASSERT_TRUE(line);
    EXPECT_NEAR(AreaOf(*line), 42.0 * 42.0, 1e-6);
    EXPECT_FALSE(SiteFaultsOf(Building()).empty()); // The house begins near 0.
}

} // namespace
