// Two people in one building, through a real vault server on this computer
#include "building_controller.hpp"
#include "building_vault.hpp"
#include "desktop_pdm_fixture.hpp"
#include "spark3d/bim/authoring.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/bim/shared_building.hpp"

#include <QComboBox>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QLabel>
#include <QPushButton>
#include <QTreeWidget>

#include <functional>

namespace {

using namespace spark3d;
using bim::IfcDocument;
using ui::desktop::BuildingController;
using ui::desktop::PdmSession;
namespace building_vault = ui::desktop::building_vault;

class DesktopBuildingTeamTest : public DesktopPdmTest {
protected:
    void SetUp() override {
        DesktopPdmTest::SetUp();
        auto building = bim::EmptyBuilding("House", 2);
        for (const int level : {1, 2}) {
            const std::string number = std::to_string(level);
            ASSERT_TRUE(bim::BimAuthoring::AddWallBetween(building, "WALL_" + number, "Wall " + number, "LVL_" + number, {0, 0, 0}, {6, 0, 0}, 0.2, 2.8, "Brick"));
        }
        bim::UpdateShapes(building);
        ASSERT_TRUE(session.SetRecord(bim::kBuildingRecord, building.SerializeIfc4().value).ok);
        Read();
        Connect();
        // The other person, on another computer
        PdmSession::Login login;
        login.address.host = QStringLiteral("127.0.0.1");
        login.address.port = server->Port();
        login.address.fingerprint = pdm::FingerprintOf(PathIn("server vault"));
        login.user = "ben";
        login.password = "battery staple";
        login.folder = PathIn("copies of ben");
        login.computer = "second computer";
        ben.Open(login);
    }
    void TearDown() override {
        ben.Close();
        DesktopPdmTest::TearDown();
    }
    void Read() {
        workspace.RefreshFromDocument();
        BuildingController::Of(workspace)->Refresh();
    }
    IfcDocument Building() const { return IfcDocument::ParseIfc4(session.Record(bim::kBuildingRecord)).value; }
    /// The vault's page comes first, when the server is asked for the list.
    void Share() {
        NextPanel([this](QDialog& panel) {
            Type(panel, "teamName", QStringLiteral("House"));
            Accept(panel, {});
        });
        NextPanel([](QDialog& panel) { panel.reject(); }); // The levels
        Click("workTogetherButton");
        Settle();
        ASSERT_TRUE(QTest::qWaitFor([this]() { return awaited.empty(); }, 20000));
    }
    void UseTeam(std::function<void(QDialog&)> use) {
        bool isDone = false;
        NextPanel([&](QDialog& panel) {
            use(panel);
            isDone = true;
            panel.reject();
        });
        Click("workTogetherButton");
        ASSERT_TRUE(QTest::qWaitFor([&]() { return isDone; }, 20000));
        Settle();
    }
    static void Press(QDialog& panel, const char* name) {
        auto* button = panel.findChild<QPushButton*>(QString::fromLatin1(name));
        ASSERT_NE(button, nullptr) << name;
        ASSERT_TRUE(button->isEnabled()) << name;
        button->click();
    }
    void Synchronize() {
        UseTeam([](QDialog& panel) { Press(panel, "synchronize"); });
    }
    /// The other person changes the newest version.
    void AsBen(const std::function<void(IfcDocument&)>& change) {
        const auto file = SharedPlaceOf(Building())->file;
        const auto newest = building_vault::Fetch(ben, file, 0);
        auto building = newest.theirs;
        change(building);
        bim::UpdateShapes(building);
        ASSERT_EQ(building_vault::Store(ben, file, newest.version, building, "By ben"), newest.version + 1);
    }
    static void SetMaterial(IfcDocument& building, const std::string& part, const std::string& material) {
        auto changed = *building.FindElement(part);
        changed.materialName = material;
        ASSERT_TRUE(building.UpdateElement(changed));
    }

    PdmSession::Access ben;
};

TEST_F(DesktopBuildingTeamTest, BothChangesArrive) {
    Share();
    const auto place = SharedPlaceOf(Building());
    ASSERT_TRUE(place);
    EXPECT_EQ(place->person, "ada");
    EXPECT_EQ(place->version, 1);

    AsBen([](IfcDocument& building) { SetMaterial(building, "WALL_2", "Timber"); });
    auto mine = Building();
    SetMaterial(mine, "WALL_1", "Concrete");
    ASSERT_TRUE(session.SetRecord(bim::kBuildingRecord, mine.SerializeIfc4().value).ok);
    Read();
    Synchronize();
    EXPECT_EQ(Building().FindElement("WALL_1")->materialName, "Concrete");
    EXPECT_EQ(Building().FindElement("WALL_2")->materialName, "Timber");
    const auto stored = building_vault::Fetch(ben, place->file, 1);
    EXPECT_EQ(stored.version, 3);
    EXPECT_EQ(stored.theirs.FindElement("WALL_1")->materialName, "Concrete");
    EXPECT_EQ(stored.theirs.FindElement("WALL_2")->materialName, "Timber");
    EXPECT_EQ(stored.base.FindElement("WALL_2")->materialName, "Brick");
    EXPECT_FALSE(SharedPlaceOf(stored.theirs));

    // Undo goes back to the version before, so that nothing of the others gets lost at the next time.
    Click("undoButton");
    EXPECT_EQ(SharedPlaceOf(Building())->version, 1);
    Synchronize();
    EXPECT_EQ(Building().FindElement("WALL_2")->materialName, "Timber");
    EXPECT_EQ(SharedPlaceOf(Building())->version, 3);
}

TEST_F(DesktopBuildingTeamTest, LevelsAreTaken) {
    Share();
    UseTeam([](QDialog& panel) {
        auto* table = panel.findChild<QTreeWidget*>(QStringLiteral("workAreas"));
        ASSERT_EQ(table->topLevelItemCount(), 2);
        table->setCurrentItem(table->topLevelItem(0));
        Press(panel, "takeArea");
        EXPECT_EQ(table->topLevelItem(0)->text(2), QStringLiteral("You"));
        EXPECT_TRUE(panel.findChild<QLabel*>(QStringLiteral("panelMessage"))->text().startsWith(QStringLiteral("The others can see this now.")));
        if (const auto pictures = qEnvironmentVariable("SPARK3D_SCREENSHOTS"); !pictures.isEmpty()) {
            QCoreApplication::processEvents(); // The panel gets room for the message.
            panel.grab().save(pictures + QStringLiteral("/building-team.png"));
        }
    });
    AsBen([](IfcDocument& building) {
        EXPECT_FALSE(TakeWorkArea(building, "LVL_1", "ben"));
        ASSERT_TRUE(TakeWorkArea(building, "LVL_2", "ben"));
    });
    Synchronize();
    BuildingController::Of(workspace)->Select("WALL_2");
    Click("deleteBuildingPartButton");
    EXPECT_NE(Error().find("ben has taken"), std::string::npos) << Error();
    EXPECT_TRUE(Building().FindElement("WALL_2"));
    BuildingController::Of(workspace)->Select("WALL_1");
    Click("deleteBuildingPartButton");
    EXPECT_FALSE(Building().FindElement("WALL_1"));
}

TEST_F(DesktopBuildingTeamTest, TheUserDecidesConflicts) {
    Share();
    AsBen([](IfcDocument& building) { SetMaterial(building, "WALL_1", "Timber"); });
    auto mine = Building();
    SetMaterial(mine, "WALL_1", "Concrete");
    ASSERT_TRUE(session.SetRecord(bim::kBuildingRecord, mine.SerializeIfc4().value).ok);
    Read();
    UseTeam([this](QDialog& panel) {
        Next<QDialog>([](QDialog& dialog) {
            ASSERT_EQ(dialog.objectName(), QStringLiteral("teamConflicts"));
            auto* table = dialog.findChild<QTreeWidget*>(QStringLiteral("conflicts"));
            ASSERT_EQ(table->topLevelItemCount(), 1);
            EXPECT_EQ(table->topLevelItem(0)->child(0)->text(3), QStringLiteral("Timber"));
            table->topLevelItem(0)->setCheckState(0, Qt::Checked);
            dialog.accept();
        });
        Press(panel, "synchronize");
    });
    EXPECT_EQ(Building().FindElement("WALL_1")->materialName, "Timber");
}

TEST_F(DesktopBuildingTeamTest, OthersJoin) {
    Share();
    AsBen([](IfcDocument& building) { SetMaterial(building, "WALL_1", "Timber"); });
    ASSERT_TRUE(session.SetRecord(bim::kBuildingRecord, {}).ok); // As in a new document
    Read();
    NextPanel([this](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("teamWay"))->currentIndex(), 1);
        EXPECT_EQ(panel.findChild<QTreeWidget*>(QStringLiteral("teamBuildings"))->topLevelItemCount(), 1);
        Accept(panel, {});
    });
    NextPanel([](QDialog& panel) { panel.reject(); });
    Click("workTogetherButton");
    ASSERT_TRUE(QTest::qWaitFor([this]() { return awaited.empty(); }, 20000));
    auto* now = workspace.findChild<BuildingController*>();
    ASSERT_NE(now->Building(), nullptr);
    EXPECT_EQ(now->Building()->FindElement("WALL_1")->materialName, "Timber");
    EXPECT_EQ(SharedPlaceOf(*now->Building())->version, 2);
}

} // namespace
