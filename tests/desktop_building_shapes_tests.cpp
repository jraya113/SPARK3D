// Sloped roofs, stairs, ramps, railings, glass walls, ceilings and placed parts in the Building tab
#include "building_controller.hpp"
#include "desktop_test_fixture.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/roofs.hpp"
#include "spark3d/bim/stairs.hpp"
#include "spark3d/document/document_file.hpp"

#include <QCheckBox>

#include <algorithm>
#include <iterator>
#include <map>

namespace {

using spark3d::bim::IfcDocument;
using spark3d::bim::IfcElement;
using spark3d::bim::IfcElementType;
using spark3d::ui::desktop::BuildingController;

class BuildingShapesPanelTest : public DesktopWorkspaceTest {
protected:
    BuildingShapesPanelTest() { ClickAndAccept(QStringLiteral("newBuildingButton"), {{"start", 0}, {"levels", 2}}); }
    void Add(const char* button, const std::map<QString, double>& values) {
        ClickAndAccept(QString::fromLatin1(button), values);
        EXPECT_EQ(refusal, "") << button;
    }
    void AddWalls() {
        Add("buildingWallButton", {{"toX", 8000}, {"toY", 0}});
        Add("buildingWallButton", {{"fromX", 8000}, {"toX", 8000}, {"toY", 6000}});
        Add("buildingWallButton", {{"fromX", 8000}, {"fromY", 6000}, {"toX", 0}, {"toY", 6000}});
        Add("buildingWallButton", {{"fromY", 6000}, {"toX", 0}, {"toY", 0}});
    }
    IfcDocument Building() const {
        const auto read = IfcDocument::ParseIfc4(session.Record(spark3d::bim::kBuildingRecord));
        EXPECT_TRUE(read) << read.error;
        return read.value;
    }
    std::vector<IfcElement> All(IfcElementType type) const {
        const auto building = Building();
        std::vector<IfcElement> out;
        std::copy_if(building.Elements().begin(), building.Elements().end(), std::back_inserter(out), [&](const auto& part) { return part.type == type; });
        return out;
    }
    IfcElement Only(IfcElementType type) const {
        const auto all = All(type);
        EXPECT_EQ(all.size(), 1U);
        return all.empty() ? IfcElement{} : all.front();
    }
    void Edit(const std::string& id, const std::map<QString, double>& values) {
        BuildingController::Of(workspace)->Select(id);
        Add("editBuildingPartButton", values);
    }
};

TEST_F(BuildingShapesPanelTest, TheWallsGoUpToAGableRoof) {
    AddWalls();
    Add("slopedRoofButton", {{"kind", 1}, {"slope", 45}, {"overhang", 0}});
    const auto roof = Only(IfcElementType::Roof);
    ASSERT_TRUE(roof.form);
    EXPECT_EQ(std::count(roof.form->slopes.begin(), roof.form->slopes.end(), 90.0), 2);
    const auto walls = All(IfcElementType::Wall);
    const double highest = std::max_element(walls.begin(), walls.end(), [](const auto& a, const auto& b) { return a.bounds.max.z < b.bounds.max.z; })->bounds.max.z;
    EXPECT_NEAR(highest, 2.8 + 3.1, 0.02) << "half of 6.2 m at 45 degrees";

    Edit(roof.globalId, {{"roofKind", 1}, {"slope", 30}});
    const auto changed = Only(IfcElementType::Roof);
    EXPECT_EQ(std::count(changed.form->slopes.begin(), changed.form->slopes.end(), 90.0), 0);
    const auto wall = All(IfcElementType::Wall)[1];
    EXPECT_EQ(spark3d::bim::RoofOver(wall), roof.globalId);
    Edit(wall.globalId, {{"upTo", 0}});
    EXPECT_EQ(spark3d::bim::RoofOver(All(IfcElementType::Wall)[1]), "");
    EXPECT_NEAR(All(IfcElementType::Wall)[1].bounds.max.z, 2.8, 1e-6);
    Edit(wall.globalId, {{"upTo", 3}}); // After the two levels
    EXPECT_EQ(spark3d::bim::RoofOver(All(IfcElementType::Wall)[1]), roof.globalId);
}

TEST_F(BuildingShapesPanelTest, AStairWithALandingAndRailingsChanges) {
    refusal.clear();
    ClickAndUse(QStringLiteral("stairButton"), [&](QDialog& panel) {
        panel.findChild<QCheckBox*>(QStringLiteral("rails"))->setChecked(true);
        Accept(panel, {{"plan", 2}, {"width", 1000}});
    });
    ASSERT_EQ(refusal, "");
    const auto sizes = spark3d::bim::StairSizesOf(Only(IfcElementType::Stair));
    ASSERT_TRUE(sizes);
    EXPECT_EQ(sizes->flights, 2);
    EXPECT_EQ(sizes->landings, 1);
    ASSERT_EQ(All(IfcElementType::Railing).size(), 2U);
    const auto before = All(IfcElementType::Railing).front().form->line;

    Edit(Only(IfcElementType::Stair).globalId, {{"width", 1400}, {"steps", 18}});
    EXPECT_NEAR(spark3d::bim::StairSizesOf(Only(IfcElementType::Stair))->width, 1.4, 1e-6);
    EXPECT_NEAR(spark3d::bim::StairSizesOf(Only(IfcElementType::Stair))->riser, 3.0 / 18.0, 1e-6);
    EXPECT_NE(All(IfcElementType::Railing).front().form->line, before) << "they follow the stair";
    Edit(All(IfcElementType::Railing).front().globalId, {{"railingHeight", 1100}});
    EXPECT_EQ(All(IfcElementType::Railing).size(), 2U);
}

TEST_F(BuildingShapesPanelTest, RampsRailingsGlassWallsAndCeilings) {
    Add("rampButton", {{"toX", 6000}, {"rise", 480}});
    EXPECT_NEAR(spark3d::bim::StairSizesOf(Only(IfcElementType::Ramp))->slope, 0.08, 1e-6);
    Add("railingButton", {{"toX", 4000}});
    EXPECT_NEAR(Only(IfcElementType::Railing).bounds.SizeZ(), 0.9, 1e-6);
    Edit(Only(IfcElementType::Railing).globalId, {{"railingHeight", 1100}});
    EXPECT_NEAR(Only(IfcElementType::Railing).bounds.SizeZ(), 1.1, 1e-6);
    Add("glassWallButton", {{"toX", 5000}});
    const double before = spark3d::bim::SolidVolume(Only(IfcElementType::CurtainWall));
    Edit(Only(IfcElementType::CurtainWall).globalId, {{"toX", 10000}});
    EXPECT_NEAR(spark3d::bim::SolidVolume(Only(IfcElementType::CurtainWall)) / before, 2.0, 0.05);
    Add("floorButton", {{"kind", 4}, {"below", 2400}});
    EXPECT_NEAR(Only(IfcElementType::Ceiling).bounds.min.z, 2.4, 1e-6);
}

TEST_F(BuildingShapesPanelTest, APartFromAFileIsPutIntoTheBuilding) {
    DocumentSession part;
    FeatureNode block;
    block.type = FeatureType::Box;
    block.parameters = {{"dx", 400}, {"dy", 300}, {"dz", 1000}};
    ASSERT_TRUE(part.AddFeature(block).ok);
    const QString file = folder.filePath(QStringLiteral("cabinet.SPARK"));
    ASSERT_TRUE(spark3d::document::SaveDocument(part.ExportState(), file.toStdString()).ok);

    bool sawPanel = false;
    const auto whenOpen = [&](const auto& self, int tries) -> void { // The file is read in the background first.
        QTimer::singleShot(10, &workspace, [&, self, tries]() {
            if (auto* panel = OpenPanel()) {
                sawPanel = true;
                EXPECT_EQ(panel->findChild<QLineEdit*>(QStringLiteral("partName"))->text(), QStringLiteral("cabinet"));
                Accept(*panel, {{"kind", 2}, {"level", 1}, {"atX", 2000}, {"atY", 1000}, {"above", 100}, {"angle", 90}});
            } else if (tries > 0) {
                self(self, tries - 1);
            }
        });
    };
    PickFile(file);
    whenOpen(whenOpen, 1000);
    Click(QStringLiteral("placedPartButton"));
    ASSERT_TRUE(sawPanel) << status;
    EXPECT_EQ(refusal, "");
    const auto placed = Only(IfcElementType::Column);
    EXPECT_EQ(placed.name, "cabinet");
    const auto building = Building();
    const auto level = *std::find_if(building.Levels().begin(), building.Levels().end(), [&](const auto& each) { return each.globalId == placed.levelGlobalId; });
    EXPECT_GT(level.elevationMeters, 1.0) << "the upper level";
    EXPECT_NEAR(placed.bounds.SizeX(), 0.3, 1e-6) << "turned by 90 degrees";
    EXPECT_NEAR(placed.bounds.SizeY(), 0.4, 1e-6);
    EXPECT_NEAR(placed.bounds.Center().x, 2.0, 1e-6);
    EXPECT_NEAR(placed.bounds.Center().y, 1.0, 1e-6);
    EXPECT_NEAR(placed.bounds.min.z, level.elevationMeters + 0.1, 1e-6);
}

TEST_F(BuildingShapesPanelTest, AFileThatIsNoPartIsRefused) {
    const QString path = folder.filePath(QStringLiteral("notes.step"));
    QFile file(path);
    ASSERT_TRUE(file.open(QIODevice::WriteOnly));
    file.write("not a model");
    file.close();
    const auto before = Building().Elements().size();
    PickFile(path);
    Click(QStringLiteral("placedPartButton"));
    EXPECT_EQ(OpenPanel(), nullptr);
    EXPECT_NE(Error().find("notes.step could not be placed"), std::string::npos) << Error();
    EXPECT_EQ(Building().Elements().size(), before);
}

} // namespace
