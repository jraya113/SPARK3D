// Drawings and lists of a building in the window
#include "building_controller.hpp"
#include "desktop_test_fixture.hpp"
#include "drawing_canvas.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/building_types.hpp"
#include "spark3d/bim/ifc_document.hpp"
#include "spark3d/bim/part_form.hpp"

#include <QElapsedTimer>
#include <QLineEdit>
#include <QPushButton>
#include <QTreeWidget>

#include <algorithm>
#include <functional>

namespace {

using spark3d::bim::IfcDocument;
using spark3d::bim::IfcElement;
using spark3d::drawing::Sheet;
using spark3d::ui::desktop::BuildingController;
using spark3d::ui::desktop::DrawingCanvas;
using Kind = spark3d::drawing::BuildingView::Kind;

class BuildingDrawingPanelTest : public DesktopWorkspaceTest {
protected:
    BuildingDrawingPanelTest() {
        workspace.resize(1400, 900);
        workspace.show();
        QApplication::processEvents();
        ClickAndAccept(QStringLiteral("newBuildingButton"), {{"start", 0}, {"levels", 2}});
        AddWall(0, 0, 8000, 0);
        AddWall(8000, 0, 8000, 6000);
        AddWall(8000, 6000, 0, 6000);
        AddWall(0, 6000, 0, 0);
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
    IfcElement Part(const std::string& id) const { return Building().FindElement(id).value_or(IfcElement{}); }
    QString Place(const char* name) const { return folder.filePath(QString::fromLatin1(name)); }
    void SaveAs(const char* name) {
        PickFile(Place(name));
        Run("file.save_as");
        ASSERT_TRUE(QFile::exists(Place(name))) << status;
    }
    DrawingCanvas& Canvas() { return *workspace.findChild<DrawingCanvas*>(QStringLiteral("drawingCanvas")); }
    const Sheet& TheSheet() { return Canvas().CurrentSheet(); }
    static void TakePicture(QWidget& widget, const char* name) {
        if (const auto pictures = qEnvironmentVariable("SPARK3D_SCREENSHOTS"); !pictures.isEmpty()) {
            QApplication::processEvents();
            widget.grab().save(QStringLiteral("%1/%2.png").arg(pictures, QString::fromLatin1(name)));
        }
    }
    static bool WaitFor(const std::function<bool()>& done) {
        QElapsedTimer clock;
        clock.start();
        while (!done() && clock.elapsed() < 20000) {
            QApplication::processEvents(QEventLoop::WaitForMoreEvents, 50);
        }
        return done();
    }
    /// The width of a view on the paper, once it is drawn
    double WidthOf(std::size_t view) {
        const auto geometry = [&]() { return Canvas().CurrentModel().Geometry(TheSheet(), TheSheet().views.at(view)); };
        EXPECT_TRUE(WaitFor([&]() { return !geometry()->pending; }));
        EXPECT_TRUE(geometry()->error.empty()) << geometry()->error;
        return geometry()->high.u - geometry()->low.u;
    }
    void ShowOther(const char* name) {
        for (auto* tab : workspace.findChildren<QToolButton*>(QStringLiteral("otherDocumentTab"))) {
            if (tab->text().contains(QString::fromLatin1(name))) {
                tab->click();
                return;
            }
        }
        FAIL() << "no document " << name;
    }
    void MakeDrawing() {
        SaveAs("house.SPARK");
        ClickAndAccept(QStringLiteral("buildingDrawingButton"), {{"elevations", 0}, {"sections", 0}});
        ASSERT_EQ(refusal, "") << status;
        ASSERT_FALSE(TheSheet().views.empty()) << status;
    }
};

TEST_F(BuildingDrawingPanelTest, TheButtonMakesADrawingFileThatFollowsTheBuilding) {
    MakeDrawing();
    ASSERT_TRUE(TheSheet().views.front().building);
    EXPECT_EQ(TheSheet().views.front().building->kind, Kind::Plan);
    EXPECT_FALSE(TheSheet().dimensions.empty());
    TakePicture(workspace, "building-drawing");
    const double before = WidthOf(0);
    SaveAs("sheets.SPARKD");

    ShowOther("house");
    ASSERT_FALSE(session.Record(spark3d::bim::kBuildingRecord).empty());
    BuildingController::Of(workspace)->Select("WALL_2");
    ClickAndAccept(QStringLiteral("moveBuildingPartButton"), {{"byX", 2000}});
    ASSERT_EQ(refusal, "");
    Run("file.save");
    ShowOther("sheets");
    EXPECT_NEAR(WidthOf(0) - before, 2000.0, 1.0);
}

TEST_F(BuildingDrawingPanelTest, AViewIsAddedToASheetAndChanged) {
    MakeDrawing();
    const auto views = TheSheet().views.size();
    ClickAndAccept(QStringLiteral("buildingViewButton"), {{"viewKind", 3}, {"viewSide", 0}});
    ASSERT_EQ(refusal, "");
    ASSERT_EQ(TheSheet().views.size(), views + 1);
    const auto added = TheSheet().views.back();
    ASSERT_TRUE(added.building);
    EXPECT_EQ(added.building->kind, Kind::Elevation);
    EXPECT_EQ(added.name, "SOUTH ELEVATION");

    QTimer::singleShot(0, [&]() {
        auto* panel = OpenDialog();
        ASSERT_NE(panel, nullptr);
        Accept(*panel, {{"viewKind", 2}, {"cutY", 3000}});
    });
    emit Canvas().EditRequested(added.id);
    const auto* changed = spark3d::drawing::FindView(TheSheet(), added.id);
    ASSERT_NE(changed, nullptr);
    EXPECT_EQ(changed->building->kind, Kind::Section);
    EXPECT_DOUBLE_EQ(changed->building->at.y, 3000.0);
    Run("edit.undo");
    EXPECT_EQ(spark3d::drawing::FindView(TheSheet(), added.id)->building->kind, Kind::Elevation);
}

TEST_F(BuildingDrawingPanelTest, ListsAreChangedAndSaved) {
    const auto type = Part("WALL_1").familyTypeId;
    ClickAndUse(QStringLiteral("schedulesButton"), [&](QDialog& panel) {
        auto* table = panel.findChild<QTreeWidget*>(QStringLiteral("schedule"));
        ASSERT_NE(table, nullptr);
        panel.findChild<QComboBox*>(QStringLiteral("schedule"))->setCurrentIndex(4);
        QTreeWidgetItem* row = nullptr;
        int column = -1;
        for (int i = 0; i < table->columnCount(); ++i) {
            column = table->headerItem()->text(i) == QStringLiteral("Type") ? i : column;
        }
        ASSERT_GE(column, 0);
        ASSERT_GT(table->topLevelItemCount(), 0);
        row = table->topLevelItem(0);
        row->setText(column, QStringLiteral("Outer wall"));
        QApplication::processEvents();
        EXPECT_EQ(table->topLevelItem(0)->text(column), QStringLiteral("Outer wall"));
        TakePicture(panel, "building-lists");
        PickFile(Place("types.csv"));
        panel.findChild<QPushButton*>(QStringLiteral("saveSchedule"))->click();
        panel.reject();
    });
    EXPECT_EQ(Building().FindFamilyType(type)->typeName, "Outer wall");
    QFile saved(Place("types.csv"));
    ASSERT_TRUE(saved.open(QIODevice::ReadOnly));
    EXPECT_TRUE(saved.readAll().contains("Outer wall"));
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_NE(Building().FindFamilyType(type)->typeName, "Outer wall");
}

} // namespace
