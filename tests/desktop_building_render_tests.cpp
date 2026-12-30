// Buildings in the Render tab: their looks, the sun over their place, trees, and places to look from
#include "building_controller.hpp"
#include "desktop_test_fixture.hpp"
#include "render_building.hpp"
#include "render_canvas.hpp"
#include "render_page.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/building_requests.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/bim/site_parts.hpp"
#include "spark3d/render/building_looks.hpp"

#include <QElapsedTimer>
#include <QSlider>
#include <QTabWidget>
#include <QTreeWidget>

#include <algorithm>
#include <cmath>
#include <functional>
#include <set>

namespace {

using namespace spark3d;
using namespace spark3d::ui::desktop;
using bim::IfcDocument;

constexpr const char* kHouse = R"([
    {"do": "wall", "name": "South", "from": [0, 0], "to": [6000, 0], "thickness": 200, "material": "Brick, Fired Clay"},
    {"do": "wall", "name": "East", "from": [6000, 0], "to": [6000, 4000], "thickness": 200, "material": "Brick, Fired Clay"},
    {"do": "wall", "name": "North", "from": [6000, 4000], "to": [0, 4000], "thickness": 200, "material": "Brick, Fired Clay"},
    {"do": "wall", "name": "West", "from": [0, 4000], "to": [0, 0], "thickness": 200, "material": "Brick, Fired Clay"},
    {"do": "window", "name": "View", "wall": "South", "offset": 3500, "width": 1500, "height": 1200, "sill": 900},
    {"do": "room", "name": "Living", "from": [100, 100], "to": [5900, 3900]}])";

IfcDocument House() {
    auto building = bim::EmptyBuilding("House", 2);
    const auto made = bim::ChangeBuilding(building, kHouse);
    EXPECT_TRUE(made) << made.error;
    bim::UpdateShapes(building);
    return building;
}

std::set<std::string> LooksOf(const RenderBuilding& building, const std::string& name) {
    std::set<std::string> looks;
    for (const auto& part : building.parts) {
        for (int face = part.name.toStdString() == name ? part.firstFace : part.endFace; face < part.endFace; ++face) {
            looks.insert(building.looks[static_cast<std::size_t>(building.lookOf[static_cast<std::size_t>(face)])].id);
        }
    }
    return looks;
}

TEST(RenderBuildingTest, PartsLookLikeTheirMaterials) {
    const auto house = House();
    const auto made = MakeRenderBuilding(house, {});
    ASSERT_TRUE(made);
    EXPECT_EQ(LooksOf(*made, "South"), std::set<std::string>{"brick_wall"});
    EXPECT_TRUE(LooksOf(*made, "View").contains("glass"));
    EXPECT_GE(LooksOf(*made, "View").size(), 2U) << "the frame, too";
    EXPECT_TRUE(LooksOf(*made, "Living").empty()) << "a room is air";
    EXPECT_NEAR(made->bounds.max.x, 6100.0, 1.0);
    ASSERT_EQ(made->mesh->positions.size(), made->mesh->normals.size());
    EXPECT_EQ(made->faces.size(), made->lookOf.size());
    // The levels hold the parts on them.
    ASSERT_FALSE(made->parts.empty());
    EXPECT_EQ(made->parts.front().depth, 0);
    EXPECT_EQ(made->parts.front().endFace, static_cast<int>(made->faces.size()));
}

TEST(RenderBuildingTest, HiddenAndDemolishedPartsAreMissing) {
    auto house = House();
    EXPECT_FALSE(MakeRenderBuilding(house, {{house.Levels().front().globalId}, {}}));
    for (auto& part : house.EditElements()) {
        part.phase = part.name == "East" ? bim::BimPhase::Demolished : part.phase;
    }
    const auto made = MakeRenderBuilding(house, {});
    ASSERT_TRUE(made);
    EXPECT_TRUE(LooksOf(*made, "East").empty());
    EXPECT_FALSE(LooksOf(*made, "West").empty());
}

TEST(RenderBuildingTest, TheSunStandsWhereItDoesAtThePlace) {
    auto house = House();
    auto settings = BuildingRenderSettings();
    settings.sun = {true, 6, 21, 12.0, 0.0};
    render::Scene scene;
    PlaceSurroundings(*MakeRenderBuilding(house, {}), settings, scene);
    EXPECT_FLOAT_EQ(scene.sunHeight, render::Scene{}.sunHeight) << "The place is not known.";
    const auto trees = scene.objects.size();
    EXPECT_EQ(trees, 2U * static_cast<std::size_t>(settings.trees)) << "wood and leaves";

    house.SetSite(bim::SitePlace{50.0, 0.0, 0.0});
    scene = {};
    PlaceSurroundings(*MakeRenderBuilding(house, {}), settings, scene);
    EXPECT_NEAR(scene.sunHeight, 63.4F, 0.3F); // 90 - 50 + 23.44 degrees
    // From the south: along -Y, which is 220 degrees and the turn
    EXPECT_NEAR(std::remainder(scene.lightTurn + 220.0F - 270.0F, 360.0F), 0.0F, 2.0F);

    settings.sun.hour = 0.0;
    PlaceSurroundings(*MakeRenderBuilding(house, {}), settings, scene);
    EXPECT_GT(scene.sunHeight, 0.0F) << "On the horizon at night";
}

/// Rises from the street to the back
IfcDocument OnASlope() {
    auto house = House();
    EXPECT_TRUE(bim::SetTerrain(house, {{{-15, -15, -0.6}, {20, -15, -0.6}, {20, 20, 2.4}, {-15, 20, 2.4}}, 1.0}));
    EXPECT_TRUE(bim::SetPropertyLine(house, {{{-10, -10, 0}, {15, -10, 0}, {15, 15, 0}, {-10, 15, 0}}, 3.0}));
    bim::UpdateShapes(house);
    return house;
}

TEST(RenderBuildingTest, TheHouseStandsOnItsGround) {
    const auto house = OnASlope();
    const auto made = MakeRenderBuilding(house, {});
    ASSERT_TRUE(made);
    EXPECT_EQ(LooksOf(*made, bim::TerrainOf(house) ? "Terrain" : ""), std::set<std::string>{"grass"});
    EXPECT_TRUE(LooksOf(*made, "Property Line").empty());
    EXPECT_NEAR(made->bounds.max.x, 6100.0, 1.0) << "The camera looks at the house.";
    render::Scene scene;
    auto settings = BuildingRenderSettings();
    PlaceSurroundings(*made, settings, scene);
    EXPECT_LT(scene.groundHeight, -600.0F) << "The flat ground around lies lower.";
}

TEST(RenderBuildingTest, SettingsAreKept) {
    const QString file = QStringLiteral("/models/house.SPARK");
    auto settings = BuildingRenderSettings();
    settings.sun = {true, 12, 3, 9.25, -5.0};
    const auto back = FromText(ToText(settings, file), file);
    ASSERT_TRUE(back);
    EXPECT_EQ(*back, settings);
    const auto odd = FromText(R"({"sun":{"month":99,"day":-4,"hour":1e9,"zone":77},"trees":1e9})", file);
    ASSERT_TRUE(odd);
    EXPECT_EQ(odd->sun.month, 12);
    EXPECT_EQ(odd->sun.day, 1);
    EXPECT_EQ(odd->sun.hour, 24.0);
    EXPECT_EQ(odd->sun.zone, 14.0);
    EXPECT_LE(odd->trees, 100);
}

class DesktopBuildingRenderTest : public DesktopWorkspaceTest {
protected:
    DesktopBuildingRenderTest() {
        workspace.resize(1200, 800);
        workspace.show();
        EXPECT_TRUE(session.SetRecord(bim::kBuildingRecord, House().SerializeIfc4().value).ok);
        workspace.RefreshFromDocument();
    }
    void OpenRender() {
        auto* ribbon = workspace.findChild<QTabWidget*>(QStringLiteral("InventorRibbon"));
        for (int i = 0; i < ribbon->count(); ++i) {
            if (ribbon->tabText(i) == QStringLiteral("Render")) {
                ribbon->setCurrentIndex(i);
            }
        }
    }
    RenderPage& Page() { return *workspace.findChild<RenderPage*>(QStringLiteral("renderPage")); }
    template <typename Input>
    Input& In(const char* name) { return *Page().findChild<Input*>(QString::fromLatin1(name)); }
    static bool WaitUntil(const std::function<bool()>& done) {
        QElapsedTimer timer;
        timer.start();
        while (!done() && timer.elapsed() < 60000) {
            QTest::qWait(5);
        }
        return done();
    }
};

TEST_F(DesktopBuildingRenderTest, ABuildingStandsInDaylightAndItsPartsTakeMaterials) {
    OpenRender();
    EXPECT_EQ(Page().Settings(), BuildingRenderSettings());
    ASSERT_TRUE(WaitUntil([&]() { return Page().PassesShown() > 0; }));
    auto& list = In<QTreeWidget>("renderParts");
    const auto walls = list.findItems(QStringLiteral("South"), Qt::MatchExactly | Qt::MatchRecursive);
    ASSERT_EQ(walls.size(), 1);
    walls.front()->setSelected(true);
    ASSERT_EQ(Page().Selected().size(), 1U);
    Page().SelectCopies();
    EXPECT_EQ(Page().Selected().size(), 4U) << "the walls of the same type and material";
    Page().ApplyMaterial("stone_wall");
    EXPECT_EQ(Page().Settings().partMaterials.size(), 4U);
    Page().ApplyMaterial({});
    EXPECT_TRUE(Page().Settings().partMaterials.empty());
}

TEST_F(DesktopBuildingRenderTest, TheGroundIsInThePicture) {
    ASSERT_TRUE(session.SetRecord(bim::kBuildingRecord, OnASlope().SerializeIfc4().value).ok);
    workspace.RefreshFromDocument();
    OpenRender();
    ASSERT_TRUE(WaitUntil([&]() { return Page().PassesShown() > 0; }));
    if (const auto pictures = qEnvironmentVariable("SPARK3D_SCREENSHOTS"); !pictures.isEmpty()) {
        auto& places = In<QComboBox>("renderPlaces");
        places.setCurrentIndex(1);
        emit places.activated(1);
        QTest::qWait(8000);
        workspace.grab().save(pictures + QStringLiteral("/building-slope.png"));
    }
}

TEST_F(DesktopBuildingRenderTest, TheSunFollowsTheClockAndTheCameraGoesIntoARoom) {
    OpenRender();
    EXPECT_FALSE(In<QCheckBox>("renderSunByPlace").isEnabled()) << "Nobody has said where the house is.";
    ClickAndAccept(QStringLiteral("locationButton"), {{"latitude", 50.0}, {"longitude", 8.0}, {"north", -30.0}});
    ASSERT_EQ(refusal, "");
    const auto site = IfcDocument::ParseIfc4(session.Record(bim::kBuildingRecord)).value.Site();
    ASSERT_TRUE(site);
    EXPECT_NEAR(site->latitude, 50.0, 1e-5);
    EXPECT_NEAR(site->north, -30.0, 1e-6);
    OpenRender();
    ASSERT_TRUE(In<QCheckBox>("renderSunByPlace").isEnabled());
    In<QCheckBox>("renderSunByPlace").setChecked(true);
    EXPECT_FALSE(In<QSlider>("renderSunHeight").isEnabled());
    In<QSlider>("renderSunTime").setValue(4 * 2);
    EXPECT_TRUE(In<QLabel>("renderSunText").text().contains(QStringLiteral("has set")));
    In<QSlider>("renderSunTime").setValue(4 * 12);
    EXPECT_TRUE(In<QLabel>("renderSunText").text().contains(QStringLiteral("south"))) << In<QLabel>("renderSunText").text().toStdString();
    auto& places = In<QComboBox>("renderPlaces");
    const int room = places.findText(QStringLiteral("Living"), Qt::MatchContains);
    ASSERT_GT(room, 0);
    places.setCurrentIndex(room);
    emit places.activated(room);
    const auto camera = Page().Canvas().Camera();
    EXPECT_GT(camera.position[0], 0.0);
    EXPECT_LT(camera.position[0], 6000.0);
    EXPECT_NEAR(camera.position[2], 1600.0, 1.0);
    ASSERT_TRUE(WaitUntil([&]() { return Page().PassesShown() > 4; }));
    if (const auto pictures = qEnvironmentVariable("SPARK3D_SCREENSHOTS"); !pictures.isEmpty()) {
        workspace.grab().save(pictures + QStringLiteral("/building-room.png"));
        Page().ShowPanel(RenderPage::Panel::Lighting);
        places.setCurrentIndex(1);
        emit places.activated(1);
        QTest::qWait(8000);
        workspace.grab().save(pictures + QStringLiteral("/building-render.png"));
    }
}

} // namespace
