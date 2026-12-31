// Ducts, pipes, devices and circuits in the Building tab
#include "building_controller.hpp"
#include "desktop_test_fixture.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/circuits.hpp"
#include "spark3d/bim/equipment.hpp"
#include "spark3d/bim/part_details.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QTreeWidget>

#include <algorithm>
#include <iterator>

namespace {

using spark3d::bim::EquipmentKinds;
using spark3d::bim::IfcDocument;
using spark3d::bim::IfcElement;
using spark3d::bim::IfcElementType;
using spark3d::ui::desktop::BuildingController;

class BuildingServicePanelTest : public DesktopWorkspaceTest {
protected:
    BuildingServicePanelTest() { ClickAndAccept(QStringLiteral("newBuildingButton"), {{"start", 0}, {"levels", 1}}); }

    void Put(const char* kind, std::map<QString, double> values) {
        const auto& kinds = EquipmentKinds();
        const auto at = std::find_if(kinds.begin(), kinds.end(), [&](const auto& each) { return std::string(each.name) == kind; });
        ClickAndUse(QStringLiteral("equipmentButton"), [&](QDialog& panel) {
            panel.findChild<QComboBox*>(QStringLiteral("kind"))->setCurrentIndex(static_cast<int>(at - kinds.begin()));
            Accept(panel, values);
        });
        EXPECT_EQ(refusal, "") << kind;
    }
    IfcDocument Building() const {
        const auto read = IfcDocument::ParseIfc4(session.Record(spark3d::bim::kBuildingRecord));
        EXPECT_TRUE(read) << read.error;
        return read.value;
    }
    std::vector<IfcElement> All(const std::string& start) const {
        const auto building = Building();
        std::vector<IfcElement> out;
        std::copy_if(building.Elements().begin(), building.Elements().end(), std::back_inserter(out), [&](const auto& part) { return part.name.starts_with(start) && !IsDetail(part); });
        return out;
    }
};

TEST_F(BuildingServicePanelTest, DuctsAreSizedForTheirOutlets) {
    workspace.resize(1400, 900);
    workspace.show();
    Put("Air Handling Unit", {{"above", 2200}});
    ClickAndAccept(QStringLiteral("ductButton"), {{"round", 1}, {"width", 500}, {"above", 2700}, {"toX", 8000}});
    ASSERT_EQ(refusal, "");
    ASSERT_EQ(All("Duct").size(), 1U);
    EXPECT_TRUE(All("Duct").front().form->isRound);
    Put("Supply Diffuser", {{"atX", 4000}, {"atY", 2000}, {"flow", 60}, {"connects", 1}});
    Put("Supply Diffuser", {{"atX", 7000}, {"atY", 2000}, {"flow", 60}, {"connects", 1}});
    EXPECT_EQ(All("Duct").size(), 5U); // Two more to each outlet
    ClickAndUse(QStringLiteral("runSizesButton"), [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QTreeWidget*>(QStringLiteral("sizes"))->topLevelItemCount(), 5);
        if (const auto pictures = qEnvironmentVariable("SPARK3D_SCREENSHOTS"); !pictures.isEmpty()) {
            panel.grab().save(pictures + QStringLiteral("/building-sizes.png"));
        }
        panel.accept();
    });
    EXPECT_NEAR(All("Duct").front().form->width, 0.2, 1e-6); // 120 l/s with 3.8 m/s

    // The outlet changes, and later all of it moves with the main duct.
    BuildingController::Of(workspace)->Select(All("Supply Diffuser").front().globalId);
    ClickAndAccept(QStringLiteral("editBuildingPartButton"), {{"flow", 20}});
    EXPECT_NEAR(spark3d::bim::FlowOf(All("Supply Diffuser").front()), 20.0, 1e-9);
}

TEST_F(BuildingServicePanelTest, APipeCanFall) {
    ClickAndAccept(QStringLiteral("ductButton"), {{"kind", 1}, {"width", 110}, {"above", 500}, {"slope", 2}, {"toX", 5000}});
    ASSERT_EQ(refusal, "");
    const auto pipe = All("Pipe").front();
    EXPECT_NEAR(pipe.form->line[0].z - pipe.form->line[1].z, 0.1, 1e-9);
}

TEST_F(BuildingServicePanelTest, CircuitsArePlanned) {
    workspace.resize(1400, 900);
    workspace.show();
    Click(QStringLiteral("circuitsButton"));
    EXPECT_EQ(OpenDialog(), nullptr) << "There is no board yet.";
    Put("Distribution Board", {});
    Put("Socket", {{"atX", 3000}});
    Put("Ceiling Light", {{"atX", 2000}});
    Put("Cooker", {{"atX", 5000}});
    ClickAndUse(QStringLiteral("circuitsButton"), [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QTreeWidget*>(QStringLiteral("circuits"))->topLevelItemCount(), 3);
        if (const auto pictures = qEnvironmentVariable("SPARK3D_SCREENSHOTS"); !pictures.isEmpty()) {
            panel.grab().save(pictures + QStringLiteral("/building-circuits.png"));
        }
        panel.accept();
    });
    EXPECT_EQ(CircuitsOf(Building()).size(), 3U);
}

} // namespace
