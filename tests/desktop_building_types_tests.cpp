// Types of building parts with their layers, and rooms between walls, in the Building tab
#include "building_controller.hpp"
#include "desktop_test_fixture.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/building_types.hpp"
#include "spark3d/bim/part_amounts.hpp"

#include <QLabel>
#include <QLineEdit>
#include <QTableWidget>
#include <QToolButton>
#include <QTreeWidget>

#include <algorithm>

namespace {

using spark3d::bim::IfcDocument;
using spark3d::bim::IfcElement;
using spark3d::bim::IfcElementType;
using spark3d::ui::desktop::BuildingController;

class BuildingTypesPanelTest : public DesktopWorkspaceTest {
protected:
    BuildingTypesPanelTest() {
        ClickAndAccept(QStringLiteral("newBuildingButton"), {{"start", 0}, {"levels", 2}});
        AddWall(0, 0, 6000, 0);
        AddWall(6000, 0, 6000, 4000);
        AddWall(6000, 4000, 0, 4000);
        AddWall(0, 4000, 0, 0);
    }
    void AddWall(double x1, double y1, double x2, double y2) {
        ClickAndAccept(QStringLiteral("buildingWallButton"), {{"fromX", x1}, {"fromY", y1}, {"toX", x2}, {"toY", y2}});
        ASSERT_EQ(refusal, "");
    }
    IfcDocument Building() const {
        const auto read = IfcDocument::ParseIfc4(session.Record(spark3d::bim::kBuildingRecord));
        EXPECT_TRUE(read) << read.error;
        return read.value;
    }
    /// The IDs of new parts end with random signs.
    std::string Id(const char* name) const {
        const auto building = Building();
        const auto part = std::find_if(building.Elements().begin(), building.Elements().end(), [name](const auto& each) { return each.name == name; });
        EXPECT_NE(part, building.Elements().end()) << name;
        return part == building.Elements().end() ? std::string() : part->globalId;
    }
    IfcElement Part(const std::string& id) const { return Building().FindElement(id).value_or(IfcElement{}); }
    static void Press(QDialog& panel, const char* name) { panel.findChild<QToolButton*>(QString::fromLatin1(name))->click(); }
    static void Type(QDialog& panel, const char* name, const char* text) { panel.findChild<QLineEdit*>(QString::fromLatin1(name))->setText(QString::fromLatin1(text)); }
    /// A wall of 100 mm brick, 120 mm wool and 100 mm brick
    std::string AddCavityWall() {
        refusal.clear();
        ClickAndUse(QStringLiteral("buildingTypesButton"), [&](QDialog& panel) {
            panel.findChild<QComboBox*>(QStringLiteral("type"))->setCurrentIndex(0); // A new one, not that of the last wall
            auto* table = panel.findChild<QTableWidget*>(QStringLiteral("layers"));
            Type(panel, "typeName", "Cavity");
            while (table->rowCount() > 1) {
                Press(panel, "removeLayer");
            }
            Type(panel, "layerMaterial", "Brick, Fired Clay");
            panel.findChild<QDoubleSpinBox*>(QStringLiteral("layerThickness"))->setValue(100);
            Press(panel, "addLayer");
            Press(panel, "addLayer");
            table->setCurrentCell(1, 0);
            Type(panel, "layerMaterial", "Mineral Wool");
            panel.findChild<QDoubleSpinBox*>(QStringLiteral("layerThickness"))->setValue(120);
            EXPECT_TRUE(panel.findChild<QLabel*>(QStringLiteral("panelMessage"))->text().contains(QStringLiteral("320"))) << "of all layers";
            EXPECT_EQ(table->rowCount(), 3);
            EXPECT_EQ(table->item(1, 0)->text(), QStringLiteral("Mineral Wool"));
            Accept(panel);
        });
        EXPECT_EQ(refusal, "");
        const auto building = Building();
        for (const auto& type : building.FamilyTypes()) {
            if (type.typeName == "Cavity") {
                return type.typeId;
            }
        }
        return {};
    }
    static void Choose(QDialog& panel, const std::string& type) {
        auto* box = panel.findChild<QComboBox*>(QStringLiteral("type"));
        const int at = box->findData(QString::fromStdString(type));
        ASSERT_GE(at, 0) << type;
        box->setCurrentIndex(at);
    }
};

TEST_F(BuildingTypesPanelTest, ATypeWithLayersIsMadeUsedAndChanged) {
    const auto type = AddCavityWall();
    ASSERT_FALSE(type.empty());
    EXPECT_EQ(Building().FindFamilyType(type)->layers.size(), 3U);

    BuildingController::Of(workspace)->Select(Id("Wall 1"));
    ClickAndUse(QStringLiteral("editBuildingPartButton"), [&](QDialog& panel) {
        Choose(panel, type);
        Accept(panel);
    });
    ASSERT_EQ(refusal, "");
    EXPECT_NEAR(Part(Id("Wall 1")).form->width, 0.32, 1e-9);
    ClickAndUse(QStringLiteral("buildingWallButton"), [&](QDialog& panel) {
        Choose(panel, type);
        Accept(panel, {{"fromY", 9000}, {"toX", 5000}, {"toY", 9000}});
    });
    ASSERT_EQ(refusal, "");
    EXPECT_NEAR(Part(Id("Wall 5")).form->width, 0.32, 1e-9);

    const auto before = Building();
    ClickAndUse(QStringLiteral("buildingTypesButton"), [&](QDialog& panel) { // Starts with the type of the selected wall
        EXPECT_EQ(panel.findChild<QLineEdit*>(QStringLiteral("typeName"))->text(), QStringLiteral("Cavity"));
        panel.findChild<QTableWidget*>(QStringLiteral("layers"))->setCurrentCell(1, 0);
        Accept(panel, {{"layerThickness", 200}});
    });
    ASSERT_EQ(refusal, "");
    EXPECT_NEAR(Part(Id("Wall 1")).form->width, 0.4, 1e-9);
    EXPECT_NEAR(Part(Id("Wall 5")).form->width, 0.4, 1e-9);
    EXPECT_NEAR(Part(Id("Wall 2")).form->width, 0.2, 1e-9);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(Building().FamilyTypes(), before.FamilyTypes()) << "one step";
}

TEST_F(BuildingTypesPanelTest, ASizeChangedByHandLeavesTheType) {
    const auto type = AddCavityWall();
    BuildingController::Of(workspace)->SelectAll({Id("Wall 1"), Id("Wall 2")});
    ClickAndUse(QStringLiteral("editBuildingPartButton"), [&](QDialog& panel) {
        Choose(panel, type);
        Accept(panel);
    });
    ASSERT_EQ(spark3d::bim::PartsOfType(Building(), type), 2);
    BuildingController::Of(workspace)->Select(Id("Wall 1"));
    ClickAndAccept(QStringLiteral("editBuildingPartButton"), {{"width", 250}});
    ASSERT_EQ(refusal, "");
    EXPECT_NEAR(Part(Id("Wall 1")).form->width, 0.25, 1e-9);
    EXPECT_EQ(spark3d::bim::PartsOfType(Building(), type), 1);
}

TEST_F(BuildingTypesPanelTest, ARoomBetweenWallsFollowsThem) {
    ClickAndAccept(QStringLiteral("floorButton"), {{"kind", 3}, {"fromX", 1000}, {"fromY", 1000}});
    ASSERT_EQ(refusal, "");
    EXPECT_NEAR(spark3d::bim::FootprintArea(Part(Id("Room 1"))), 5.8 * 3.8, 1e-6);
    BuildingController::Of(workspace)->Select(Id("Wall 2"));
    ClickAndAccept(QStringLiteral("moveBuildingPartButton"), {{"byX", 1000}});
    ASSERT_EQ(refusal, "");
    EXPECT_NEAR(spark3d::bim::FootprintArea(Part(Id("Room 1"))), 6.8 * 3.8, 1e-6);
    ClickAndAccept(QStringLiteral("floorButton"), {{"kind", 3}, {"fromX", 50000}, {"fromY", 1000}});
    EXPECT_NE(refusal.find("gap"), std::string::npos) << refusal;
}

TEST_F(BuildingTypesPanelTest, SchedulesCountTheLayers) {
    const auto type = AddCavityWall();
    BuildingController::Of(workspace)->Select(Id("Wall 1"));
    ClickAndUse(QStringLiteral("editBuildingPartButton"), [&](QDialog& panel) {
        Choose(panel, type);
        Accept(panel);
    });
    ClickAndUse(QStringLiteral("schedulesButton"), [&](QDialog& panel) {
        auto* list = panel.findChild<QComboBox*>(QStringLiteral("schedule"));
        auto* table = panel.findChild<QTreeWidget*>(QStringLiteral("schedule"));
        for (int i = 0; i < list->count(); ++i) {
            list->setCurrentIndex(i);
            EXPECT_EQ(table->columnCount(), table->headerItem()->columnCount());
        }
        list->setCurrentIndex(3);
        EXPECT_EQ(table->findItems(QStringLiteral("Mineral Wool"), Qt::MatchExactly).size(), 1);
        panel.reject();
    });
}

} // namespace
