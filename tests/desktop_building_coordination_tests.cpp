// The Building tab: collisions by rules, linked buildings, design options, phases, and comparing versions
#include "building_controller.hpp"
#include "desktop_test_fixture.hpp"
#include "spark3d/bim/authoring.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/building_requests.hpp"
#include "spark3d/bim/coordination.hpp"
#include "spark3d/bim/design_options.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QElapsedTimer>
#include <QFile>

#include <algorithm>
#include <functional>

namespace {

using namespace spark3d;
using bim::IfcDocument;
using ui::desktop::BuildingController;
using viewport::ViewportWidget;

/// Two walls, and a pipe through the first one
constexpr const char* kSmallHouse = R"([
    {"do": "wall", "name": "South", "from": [0, 0], "to": [6000, 0], "thickness": 200},
    {"do": "wall", "name": "East", "from": [6000, 0], "to": [6000, 4000], "thickness": 200},
    {"do": "pipe", "name": "Water", "from": [3000, -1000, 1500], "to": [3000, 1000, 1500], "width": 100}])";

class DesktopBuildingCoordinationTest : public DesktopWorkspaceTest {
protected:
    void SetUp() override {
        DesktopWorkspaceTest::SetUp();
        view_ = new ViewportWidget; // It never draws, so that this needs no graphics driver.
        workspace.AttachViewport(view_);
        view_->hide();
        QObject::connect(view_, &ViewportWidget::ColoredPartsShown, view_, [this](const viewport::ColoredParts& parts) { shown_ = parts; });
        auto building = bim::EmptyBuilding("House", 1);
        const auto made = bim::ChangeBuilding(building, kSmallHouse);
        ASSERT_TRUE(made) << made.error;
        Put(building);
    }
    void TearDown() override {
        workspace.ReleaseViewport();
        delete view_;
        DesktopWorkspaceTest::TearDown();
    }
    void Put(const IfcDocument& building) {
        ASSERT_TRUE(session.SetRecord(bim::kBuildingRecord, building.SerializeIfc4().value).ok);
        ShowDocument();
    }
    void ShowDocument() {
        workspace.RefreshFromDocument();
        Controller().Refresh();
    }
    IfcDocument Building() const { return IfcDocument::ParseIfc4(session.Record(bim::kBuildingRecord)).value; }
    bim::Coordination Kept() const { return bim::ReadCoordination(session.Record(bim::kCoordinationRecord)); }
    BuildingController& Controller() { return *BuildingController::Of(workspace); }
    std::string IdOf(const std::string& name) const {
        const auto building = Building();
        for (const auto& part : building.Elements()) {
            if (part.name == name) {
                return part.globalId;
            }
        }
        ADD_FAILURE() << "no " << name;
        return {};
    }
    /// The parts that the 3D view shows
    viewport::ColoredPartList Shown() const { return shown_.parts ? *shown_.parts : viewport::ColoredPartList(); }
    std::size_t CountRed() const {
        const auto parts = Shown();
        return static_cast<std::size_t>(std::count_if(parts.begin(), parts.end(), [](const auto& part) { return part->color[0] > 200 && part->color[1] < 100; }));
    }
    QString Save(const IfcDocument& building, const char* name) {
        const QString file = folder.filePath(QString::fromLatin1(name));
        EXPECT_TRUE(building.ExportIfc4(file.toStdString()));
        return file;
    }
    static QTreeWidget& Table(QDialog& panel, const char* name) { return *panel.findChild<QTreeWidget*>(QString::fromLatin1(name)); }
    static void Press(QDialog& panel, const char* name) { panel.findChild<QPushButton*>(QString::fromLatin1(name))->click(); }
    void WaitUntil(const std::function<bool()>& isDone) {
        QElapsedTimer time;
        for (time.start(); !isDone() && time.elapsed() < 10000;) {
            QApplication::processEvents(QEventLoop::AllEvents, 20);
        }
        EXPECT_TRUE(isDone());
    }
    /// For a panel that opens some time after a file was picked
    void UsePanelWith(const char* table, const QString& button, const std::function<void(QDialog&)>& use) {
        QTimer waiting;
        bool isUsed = false;
        QObject::connect(&waiting, &QTimer::timeout, &workspace, [&]() {
            auto* panel = OpenPanel();
            if (panel && panel->findChild<QTreeWidget*>(QString::fromLatin1(table))) {
                waiting.stop();
                isUsed = true;
                use(*panel);
            }
        });
        waiting.start(10);
        Click(button);
        EXPECT_TRUE(isUsed) << status;
    }

    ViewportWidget* view_ = nullptr;
    viewport::ColoredParts shown_;
};

TEST_F(DesktopBuildingCoordinationTest, AnAcceptedCollisionIsNoLongerRed) {
    EXPECT_EQ(CountRed(), 2U);
    ClickAndUse(QStringLiteral("collisionsButton"), [&](QDialog& panel) {
        auto& table = Table(panel, "collisions");
        ASSERT_EQ(table.topLevelItemCount(), 1);
        table.setCurrentItem(table.topLevelItem(0));
        EXPECT_EQ(Controller().SelectedParts().size(), 2U);
        panel.findChild<QLineEdit*>(QStringLiteral("acceptNote"))->setText(QStringLiteral("Sleeve"));
        Press(panel, "acceptCollision");
        EXPECT_EQ(table.topLevelItemCount(), 0);
        panel.findChild<QCheckBox*>(QStringLiteral("acceptedToo"))->setChecked(true);
        EXPECT_EQ(table.topLevelItemCount(), 1);
        panel.reject();
    });
    ASSERT_EQ(Kept().accepted.size(), 1U);
    EXPECT_EQ(Kept().accepted[0].note, "Sleeve");
    EXPECT_EQ(CountRed(), 0U);
    ASSERT_TRUE(session.Undo().ok);
    ShowDocument();
    EXPECT_EQ(CountRed(), 2U);
}

TEST_F(DesktopBuildingCoordinationTest, ARuleForADistanceIsAdded) {
    // The list comes first, then the rules, then the list again.
    int found = 0;
    ClickAndUse(QStringLiteral("collisionsButton"), [&](QDialog& list) {
        QTimer::singleShot(0, &workspace, [&]() {
            auto* rules = OpenPanel();
            ASSERT_NE(rules, nullptr);
            Press(*rules, "addRule");
            rules->findChild<QLineEdit*>(QStringLiteral("ruleName"))->setText(QStringLiteral("Room around pipes"));
            QTimer::singleShot(0, &workspace, [&]() {
                auto* again = OpenPanel();
                ASSERT_NE(again, nullptr);
                found = Table(*again, "collisions").topLevelItemCount();
                again->reject();
            });
            Accept(*rules, {{"ruleFirst", 19}, {"ruleClearance", 5000}}); // Pipes
        });
        Press(list, "collisionRules");
    });
    ASSERT_EQ(Kept().rules.size(), 2U);
    EXPECT_EQ(Kept().rules[1].name, "Room around pipes");
    EXPECT_EQ(Kept().rules[1].first.kind, bim::IfcElementType::Pipe);
    EXPECT_NEAR(Kept().rules[1].clearance, 5.0, 1e-9);
    EXPECT_EQ(found, 2) << "both walls are closer than 5 m";
}

TEST_F(DesktopBuildingCoordinationTest, ALinkedBuildingIsShownAndCollides) {
    auto other = bim::EmptyBuilding("Structure", 2);
    ASSERT_TRUE(bim::ChangeBuilding(other, R"([{"do": "column", "name": "Post", "at": [0, 0], "size": 300}])"));
    const QString file = Save(other, "structure.ifc");
    const auto before = Shown().size();
    ClickAndUse(QStringLiteral("linkedBuildingsButton"), [&](QDialog& panel) {
        PickFile(file);
        Press(panel, "addLink");
        ASSERT_EQ(Table(panel, "linkedBuildings").topLevelItemCount(), 1);
        WaitUntil([&]() { return Shown().size() == before + 1; });
        EXPECT_EQ(Table(panel, "linkedBuildings").topLevelItem(0)->text(1), QStringLiteral("1"));
        Accept(panel, {{"linkX", 3000}});
    });
    ASSERT_EQ(Kept().links.size(), 1U);
    EXPECT_NEAR(Kept().links[0].move.x, 3.0, 1e-9);
    const QString away = file + QStringLiteral(".old");
    ASSERT_TRUE(QFile::rename(file, away));
    ClickAndUse(QStringLiteral("linkedBuildingsButton"), [&](QDialog& panel) {
        EXPECT_TRUE(Table(panel, "linkedBuildings").topLevelItem(0)->text(1).contains(QStringLiteral("not there")));
        panel.reject();
    });
    ASSERT_TRUE(QFile::rename(away, file));
    EXPECT_EQ(Building().Elements().size(), 3U) << "nothing of the other file";
    const auto parts = Shown();
    const auto post = std::find_if(parts.begin(), parts.end(), [](const auto& part) { return bim::IsLinkedPart(part->id); });
    ASSERT_NE(post, parts.end());
    EXPECT_EQ(CountRed(), 3U) << "the post, the wall and the pipe";
    emit view_->ColoredPartClicked((*post)->id, false);
    EXPECT_NE(status.find("structure.ifc"), std::string::npos) << status;
    EXPECT_TRUE(Controller().SelectedParts().empty());
    ASSERT_TRUE(session.Undo().ok);
    ShowDocument();
    EXPECT_EQ(Shown().size(), before);
}

TEST_F(DesktopBuildingCoordinationTest, AMissingLinkedFileIsNamed) {
    bim::Coordination all;
    all.rules = bim::UsualRules();
    all.links.push_back({"A", "gone.ifc"});
    ASSERT_TRUE(session.SetRecord(bim::kCoordinationRecord, bim::WriteCoordination(all)).ok);
    ShowDocument();
    ClickAndUse(QStringLiteral("linkedBuildingsButton"), [&](QDialog& panel) {
        EXPECT_TRUE(Table(panel, "linkedBuildings").topLevelItem(0)->text(1).contains(QStringLiteral("not there")));
        panel.reject();
    });
    EXPECT_EQ(Kept().links.size(), 1U) << "Cancel changes nothing";
}

TEST_F(DesktopBuildingCoordinationTest, OnlyTheChosenOptionIsShownAndCounted) {
    const auto east = IdOf("East");
    ClickAndUse(QStringLiteral("designOptionsButton"), [&](QDialog& panel) {
        auto& table = Table(panel, "designOptions");
        const auto add = [&](const char* name) {
            panel.findChild<QLineEdit*>(QStringLiteral("optionSet"))->setText(QStringLiteral("Side"));
            panel.findChild<QLineEdit*>(QStringLiteral("optionName"))->setText(QString::fromLatin1(name));
            Press(panel, "addOption");
        };
        add("Open");
        add("Closed");
        ASSERT_EQ(table.topLevelItemCount(), 2);
        Press(panel, "putIntoOption"); // Nothing is selected.
        Controller().Select(east);
        Press(panel, "putIntoOption");
        EXPECT_EQ(table.topLevelItem(1)->text(2), QStringLiteral("1"));
        EXPECT_EQ(Shown().size(), 2U) << "Open is the main one";
        Press(panel, "showOption");
        EXPECT_EQ(Shown().size(), 3U);
        panel.reject();
    });
    EXPECT_EQ(Building().Elements().size(), 3U);
    const auto text = Export(QStringLiteral("saveBuildingButton"), QStringLiteral("closed.ifc"));
    EXPECT_TRUE(text.contains("East"));
}

TEST_F(DesktopBuildingCoordinationTest, ThePhaseSaysWhichPartsAreShown) {
    auto building = Building();
    auto wall = *building.FindElement(IdOf("East"));
    wall.phase = bim::BimPhase::Demolished;
    building.UpdateElement(wall);
    Put(building);
    EXPECT_EQ(Shown().size(), 3U);
    ClickAndAccept(QStringLiteral("showBuildingButton"), {{"phase", 3}}); // When finished
    EXPECT_EQ(Shown().size(), 2U);
    ClickAndAccept(QStringLiteral("showBuildingButton"), {{"phase", 1}}); // As it was
    EXPECT_EQ(Shown().size(), 1U) << "the others are new";
    EXPECT_EQ(Building().Elements().size(), 3U);
}

TEST_F(DesktopBuildingCoordinationTest, AnOlderVersionIsCompared) {
    const QString old = Save(Building(), "old.ifc");
    auto building = Building();
    building.RemoveElement(IdOf("East"));
    ASSERT_TRUE(bim::ChangeBuilding(building, R"([{"do": "wall", "name": "West", "from": [0, 0], "to": [0, 4000], "thickness": 200}])"));
    Put(building);
    PickFile(old);
    UsePanelWith("differences", QStringLiteral("compareBuildingButton"), [&](QDialog& panel) {
        auto& table = Table(panel, "differences");
        std::map<QString, QString> found;
        for (int i = 0; i < table.topLevelItemCount(); ++i) {
            found[table.topLevelItem(i)->text(1)] = table.topLevelItem(i)->text(0);
        }
        EXPECT_EQ(found[QStringLiteral("West")], QStringLiteral("Added"));
        EXPECT_EQ(found[QStringLiteral("East")], QStringLiteral("Removed"));
        EXPECT_EQ(Shown().size(), 4U) << "with the wall that is gone";
        table.setCurrentItem(table.topLevelItem(table.topLevelItemCount() - 1));
        panel.reject();
    });
    EXPECT_EQ(Shown().size(), 3U);
    if (!Controller().SelectedPart().empty()) {
        EXPECT_TRUE(Building().FindElement(Controller().SelectedPart()));
    }
}

} // namespace
