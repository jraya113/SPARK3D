// Energy in the Building tab
#include "building_controller.hpp"
#include "desktop_test_fixture.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/room_envelope.hpp"

#include <QApplication>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QHeaderView>
#include <QLabel>
#include <QTimer>
#include <QTreeWidget>

#include <algorithm>

namespace {

using spark3d::bim::IfcDocument;
using spark3d::bim::IfcElementType;
using spark3d::ui::desktop::BuildingController;

class BuildingEnergyPanelTest : public DesktopWorkspaceTest {
protected:
    BuildingEnergyPanelTest() { ClickAndAccept(QStringLiteral("newBuildingButton"), {{"start", 1}}); }
    IfcDocument Building() const {
        const auto read = IfcDocument::ParseIfc4(session.Record(spark3d::bim::kBuildingRecord));
        EXPECT_TRUE(read) << read.error;
        return read.value;
    }
    /// The panel opens when the search in the background has ended.
    void UseEnergy(const std::function<void(QDialog&, QTreeWidget&)>& use) {
        QTimer results;
        bool isDone = false;
        QObject::connect(&results, &QTimer::timeout, &workspace, [&]() {
            auto* panel = OpenPanel();
            auto* table = panel ? panel->findChild<QTreeWidget*>(QStringLiteral("rooms")) : nullptr;
            if (table) {
                results.stop();
                use(*panel, *table);
                isDone = true;
                panel->reject();
            }
        });
        results.start(50);
        Click(QStringLiteral("energyButton"));
        EXPECT_TRUE(isDone) << status;
    }
};

TEST_F(BuildingEnergyPanelTest, RoomsHaveHeatLossDaylightAndSun) {
    workspace.resize(1400, 900);
    workspace.show();
    const auto building = Building();
    const auto rooms = std::count_if(building.Elements().begin(), building.Elements().end(), [](const auto& part) { return part.type == IfcElementType::Space; });
    ASSERT_GT(rooms, 0);
    UseEnergy([&](QDialog& panel, QTreeWidget& table) {
        ASSERT_EQ(table.topLevelItemCount(), rooms);
        EXPECT_EQ(table.columnCount(), 11);
        const auto isWide = [&table]() { // No number is cut at the edge.
            int all = 0;
            for (int i = 0; i + 1 < table.columnCount(); ++i) {
                all += table.columnWidth(i);
            }
            return all + table.header()->sectionSizeHint(table.columnCount() - 1) <= table.viewport()->width();
        };
        QApplication::processEvents();
        QApplication::processEvents();
        EXPECT_TRUE(isWide()) << table.viewport()->width();
        const double mild = table.topLevelItem(0)->text(8).toDouble();
        EXPECT_GT(mild, 0.0);
        panel.findChild<QDoubleSpinBox*>(QStringLiteral("outside"))->setValue(-30.0);
        EXPECT_GT(table.topLevelItem(0)->text(8).toDouble(), mild);
        if (const auto pictures = qEnvironmentVariable("SPARK3D_SCREENSHOTS"); !pictures.isEmpty()) {
            panel.grab().save(pictures + QStringLiteral("/building-energy.png"));
        }
        auto* what = panel.findChild<QComboBox*>(QStringLiteral("energy"));
        what->setCurrentIndex(1);
        EXPECT_EQ(table.columnCount(), 4);
        double brightest = 0.0;
        for (int i = 0; i < table.topLevelItemCount(); ++i) {
            brightest = std::max(brightest, table.topLevelItem(i)->text(1).toDouble());
        }
        EXPECT_GT(brightest, 0.0);
        what->setCurrentIndex(2);
        EXPECT_EQ(table.columnCount(), 4);
        EXPECT_EQ(table.topLevelItemCount(), building.Site() ? rooms : 0);
        table.setCurrentItem(table.topLevelItem(0));
    });
}

TEST_F(BuildingEnergyPanelTest, WindowsAndRoomsKeepTheirValues) {
    const auto building = Building();
    const auto find = [&](IfcElementType type) { return *std::find_if(building.Elements().begin(), building.Elements().end(), [&](const auto& part) { return part.type == type; }); };
    const auto window = find(IfcElementType::Window);
    BuildingController::Of(workspace)->Select(window.globalId);
    ClickAndAccept(QStringLiteral("buildingTypesButton"), {{"heatLoss", 0.8}, {"solarGain", 0.4}});
    ASSERT_EQ(refusal, "");
    const auto room = find(IfcElementType::Space);
    BuildingController::Of(workspace)->Select(room.globalId);
    ClickAndAccept(QStringLiteral("editBuildingPartButton"), {{"roomTemperature", 24}});
    ASSERT_EQ(refusal, "");
    const auto now = Building();
    EXPECT_NEAR(GlassValue(now, *now.FindElement(window.globalId), spark3d::bim::kTransmittance, 0.0), 0.8, 1e-9);
    EXPECT_NEAR(GlassValue(now, *now.FindElement(window.globalId), spark3d::bim::kSolarGain, 0.0), 0.4, 1e-9);
    UseEnergy([&](QDialog&, QTreeWidget& table) {
        bool isWarm = false;
        for (int i = 0; i < table.topLevelItemCount(); ++i) {
            isWarm = isWarm || table.topLevelItem(i)->text(2).toDouble() == 24.0;
        }
        EXPECT_TRUE(isWarm);
    });
}

} // namespace
