// Steel sections, the frame check, reinforcement and joints in the Building tab
#include "building_controller.hpp"
#include "desktop_test_fixture.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/part_details.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QTest>
#include <QTimer>
#include <QTreeWidget>

#include <algorithm>
#include <iterator>
#include <map>

namespace {

using spark3d::bim::IfcDocument;
using spark3d::bim::IfcElement;
using spark3d::bim::IfcElementType;
using spark3d::bim::JointPlace;
using spark3d::ui::desktop::BuildingController;

class BuildingStructurePanelTest : public DesktopWorkspaceTest {
protected:
    BuildingStructurePanelTest() {
        ClickAndAccept(QStringLiteral("newBuildingButton"), {{"start", 0}, {"levels", 2}});
        Section("columnButton", "HEB 200", {{"countX", 2}, {"spacingX", 6000}, {"sectionTurn", 90}}); // Flanges toward the beam
        Section("buildingBeamButton", "IPE 300", {{"toX", 6000}, {"below", 0}});
    }
    void Section(const char* button, const char* size, const std::map<QString, double>& values) {
        ClickAndUse(QString::fromLatin1(button), [&](QDialog& panel) {
            auto* family = panel.findChild<QComboBox*>(QStringLiteral("section"));
            auto* sizes = panel.findChild<QComboBox*>(QStringLiteral("sectionSize"));
            for (int i = 1; i < family->count() && sizes->findText(QString::fromLatin1(size)) < 0; ++i) {
                family->setCurrentIndex(i);
            }
            sizes->setCurrentIndex(sizes->findText(QString::fromLatin1(size)));
            ASSERT_EQ(sizes->currentText(), QString::fromLatin1(size));
            Accept(panel, values);
        });
        EXPECT_EQ(refusal, "") << button;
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
    void Select(const IfcElement& part) { BuildingController::Of(workspace)->Select(part.globalId); }
};

TEST_F(BuildingStructurePanelTest, SteelSectionsStayWhenAPartIsEdited) {
    ASSERT_EQ(All(IfcElementType::Column).size(), 2U);
    ASSERT_EQ(All(IfcElementType::Beam).size(), 1U);
    const auto beam = All(IfcElementType::Beam).front();
    EXPECT_EQ(beam.form->section.name, "IPE 300");
    EXPECT_EQ(beam.materialName, "Steel S235");
    EXPECT_NEAR(beam.bounds.SizeZ(), 0.3, 1e-6);
    Select(beam);
    ClickAndAccept(QStringLiteral("editBuildingPartButton"), {{"toX", 5000}});
    const auto longer = All(IfcElementType::Beam).front();
    EXPECT_EQ(longer.form->section.name, "IPE 300");
    EXPECT_NEAR(longer.bounds.max.x, 5.0, 1e-6);
    Select(longer);
    Section("editBuildingPartButton", "IPE 400", {});
    EXPECT_NEAR(All(IfcElementType::Beam).front().bounds.SizeZ(), 0.4, 1e-6);
}

TEST_F(BuildingStructurePanelTest, TheFrameIsCalculated) {
    workspace.resize(1400, 900);
    workspace.show();
    std::vector<QString> uses;
    QString notes;
    int polls = 0;
    QTimer results; // They open when the calculation has ended.
    QObject::connect(&results, &QTimer::timeout, &workspace, [&]() {
        auto* panel = OpenPanel();
        const auto* table = panel ? panel->findChild<QTreeWidget*>(QStringLiteral("members")) : nullptr;
        if (!table) {
            return;
        }
        if (++polls < 6) {
            return; // Until the panel has its size
        }
        results.stop();
        for (int i = 0; i < table->topLevelItemCount(); ++i) {
            uses.push_back(table->topLevelItem(i)->text(2));
        }
        EXPECT_EQ(panel->findChild<QTreeWidget*>(QStringLiteral("supports"))->topLevelItemCount(), 2);
        notes = panel->findChild<QLabel*>(QStringLiteral("frameNotes"))->text();
        if (const auto pictures = qEnvironmentVariable("SPARK3D_SCREENSHOTS"); !pictures.isEmpty()) {
            panel->grab().save(pictures + QStringLiteral("/building-frame-check.png"));
        }
        panel->reject();
    });
    results.start(50);
    ClickAndAccept(QStringLiteral("frameCheckButton"), {{"wind", 20}, {"feet", 1}});
    ASSERT_EQ(uses.size(), 3U) << status;
    EXPECT_TRUE(uses.front().endsWith(QLatin1Char('%')));
    EXPECT_FALSE(notes.isEmpty());
}

TEST_F(BuildingStructurePanelTest, JointsAndReinforcement) {
    workspace.resize(1400, 900);
    workspace.show();
    Select(All(IfcElementType::Beam).front());
    ClickAndUse(QStringLiteral("steelJointButton"), [&](QDialog& panel) {
        const auto* note = panel.findChild<QLabel*>(QStringLiteral("boltStrength"));
        const QString before = note->text();
        EXPECT_FALSE(before.isEmpty());
        QTest::qWait(100); // Until the panel has its size
        EXPECT_GE(note->height(), note->heightForWidth(note->width()));
        Accept(panel, {{"rows", 3}});
        EXPECT_NE(note->text(), before);
    });
    ASSERT_EQ(refusal, "");
    const auto beam = All(IfcElementType::Beam).front();
    EXPECT_NEAR(beam.bounds.min.x, 0.1 + 0.015, 1e-6);
    EXPECT_EQ(JointOf(beam, JointPlace::End)->rows, 3);
    EXPECT_EQ(All(IfcElementType::Generic).size(), 4U);

    Click(QStringLiteral("reinforcementButton"));
    EXPECT_EQ(OpenDialog(), nullptr) << "A steel section takes no bars.";
    ClickAndAccept(QStringLiteral("floorButton"), {{"toX", 4000}, {"toY", 3000}});
    const auto floors = All(IfcElementType::Slab);
    ASSERT_EQ(floors.size(), 1U) << refusal;
    Select(floors.front());
    ClickAndAccept(QStringLiteral("reinforcementButton"), {{"spacing", 200}});
    EXPECT_EQ(refusal, "");
    EXPECT_GT(All(IfcElementType::Rebar).size(), 60U);
    // They stand below their floor, which stays one line.
    auto* tree = workspace.findChild<QTreeWidget*>(QStringLiteral("buildingTree"));
    int rows = 0;
    int bars = 0;
    for (int i = 0; i < tree->topLevelItemCount(); ++i) {
        rows += tree->topLevelItem(i)->childCount();
        for (int k = 0; k < tree->topLevelItem(i)->childCount(); ++k) {
            const auto* row = tree->topLevelItem(i)->child(k);
            bars += row->text(0) == QString::fromStdString(floors.front().name) ? row->childCount() : 0;
        }
    }
    EXPECT_EQ(rows, 4) << "Two columns, a beam and a floor";
    EXPECT_EQ(bars, static_cast<int>(All(IfcElementType::Rebar).size()));
    Select(All(IfcElementType::Rebar).front());
    EXPECT_EQ(tree->selectedItems().size(), 1);
    Click("undoButton");
    EXPECT_TRUE(All(IfcElementType::Rebar).empty());
    Click("redoButton");
    Select(floors.front());
    Click("deleteBuildingPartButton");
    EXPECT_TRUE(All(IfcElementType::Rebar).empty());
    Click("undoButton");
    EXPECT_GT(All(IfcElementType::Rebar).size(), 60U);
    int lines = 0;
    ClickAndUse(QStringLiteral("schedulesButton"), [&](QDialog& panel) {
        auto* which = panel.findChild<QComboBox*>(QStringLiteral("schedule"));
        for (const int list : {5, 6, 10}) {
            which->setCurrentIndex(list);
            lines = panel.findChild<QTreeWidget*>()->topLevelItemCount();
            EXPECT_GT(lines, 0) << list;
        }
        panel.reject();
    });
}

} // namespace
