// The Building tab: a building in the document, its panels, its picture, and its files.
#include "building_controller.hpp"
#include "building_picture.hpp"
#include "parameter_dialog.hpp"
#include "desktop_test_fixture.hpp"
#include "sketch_model_fixture.hpp"
#include "spark3d/bim/authoring.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/building_issues.hpp"
#include "spark3d/bim/building_requests.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/viewport/model_scene.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QDockWidget>
#include <QImage>
#include <QTabWidget>

#include <vtkNew.h>
#include <vtkRenderWindow.h>
#include <vtkRenderer.h>
#include <vtkUnsignedCharArray.h>

#include <chrono>
#include <functional>
#include <iostream>

namespace {

using spark3d::bim::IfcDocument;
using spark3d::bim::IfcElement;
using spark3d::bim::IfcElementType;
using spark3d::ui::desktop::BuildingController;
using spark3d::viewport::ViewportWidget;

class DesktopBuildingTest : public DesktopWorkspaceTest {
protected:
    IfcDocument Building() const {
        const auto read = IfcDocument::ParseIfc4(session.Record(spark3d::bim::kBuildingRecord));
        EXPECT_TRUE(read) << read.error;
        return read.value;
    }
    IfcElement Last(IfcElementType type) const {
        const auto building = Building();
        IfcElement found;
        for (const auto& part : building.Elements()) {
            found = part.type == type ? part : found;
        }
        EXPECT_EQ(found.type, type);
        return found;
    }
    BuildingController& Controller() { return *BuildingController::Of(workspace); }
    QTreeWidget& Tree() { return *workspace.findChild<QTreeWidget*>(QStringLiteral("buildingTree")); }
    void Start(double kind = 0) { ClickAndAccept(QStringLiteral("newBuildingButton"), {{"start", kind}, {"levels", 2}}); }
};

/// The picture of the 3D view, for people who check how a building looks
QImage Picture(const spark3d::viewport::ColoredParts& parts, int width, int height) {
    vtkNew<vtkRenderWindow> window;
    vtkNew<vtkRenderer> renderer;
    window->SetOffScreenRendering(1);
    window->SetSize(width, height);
    window->AddRenderer(renderer);
    renderer->SetBackground(0.94, 0.95, 0.97);
    spark3d::viewport::ModelScene scene(renderer);
    scene.SetColoredParts(parts);
    scene.SetStandardView(spark3d::viewport::StandardView::Isometric);
    scene.FitAll();
    window->Render();
    vtkNew<vtkUnsignedCharArray> pixels;
    window->GetPixelData(0, 0, width - 1, height - 1, 0, pixels);
    return QImage(pixels->GetPointer(0), width, height, 3 * width, QImage::Format_RGB888).flipped(Qt::Vertical);
}

TEST_F(DesktopBuildingTest, TheTabComesWithTheFirstBuilding) {
    const auto* ribbon = workspace.findChild<QTabWidget*>(QStringLiteral("InventorRibbon"));
    EXPECT_FALSE(ribbon->isTabVisible(Controller().Index()));
    Click(QStringLiteral("openBuildingTabButton"));
    EXPECT_EQ(ribbon->currentIndex(), Controller().Index());
    EXPECT_FALSE(workspace.findChild<QLabel*>(QStringLiteral("buildingEmpty"))->isHidden());
    Click(QStringLiteral("buildingWallButton"));
    EXPECT_NE(status.find("no building"), std::string::npos) << status;

    Start();
    ASSERT_EQ(Building().Levels().size(), 2U) << status;
    EXPECT_NEAR(Building().Levels()[1].elevationMeters, 3.0, 1e-9);
    ASSERT_EQ(Tree().topLevelItemCount(), 3);
    EXPECT_FALSE(Tree().topLevelItem(1)->isHidden());
    EXPECT_TRUE(Tree().topLevelItem(2)->isHidden()) << "for parts without a level";
    ASSERT_TRUE(session.Undo().ok);
    workspace.RefreshFromDocument();
    EXPECT_TRUE(session.Record(spark3d::bim::kBuildingRecord).empty()) << "one step";
}

TEST_F(DesktopBuildingTest, EveryKindOfPartIsAdded) {
    Start();
    ClickAndAccept(QStringLiteral("buildingWallButton"), {{"toX", 6000}, {"thickness", 300}});
    ASSERT_EQ(refusal, "");
    EXPECT_NEAR(Last(IfcElementType::Wall).bounds.SizeX(), 6.0, 1e-6);
    ClickAndAccept(QStringLiteral("openingButton"), {{"kind", 1}, {"offset", 2000}});
    ASSERT_EQ(refusal, "");
    EXPECT_EQ(Last(IfcElementType::Window).hostGlobalId, Last(IfcElementType::Wall).globalId);
    EXPECT_NEAR(Last(IfcElementType::Window).bounds.min.z, 0.9, 1e-6);
    ClickAndAccept(QStringLiteral("openingButton"), {{"offset", 5500}});
    EXPECT_NE(refusal.find("length"), std::string::npos) << refusal;
    ClickAndAccept(QStringLiteral("floorButton"), {});
    EXPECT_NEAR(Last(IfcElementType::Slab).bounds.Volume(), 5.0 * 4.0 * 0.25, 1e-6);
    ClickAndAccept(QStringLiteral("floorButton"), {{"kind", 2}});
    EXPECT_NEAR(Last(IfcElementType::Space).bounds.SizeZ(), 2.7, 1e-6);
    ClickAndAccept(QStringLiteral("columnButton"), {{"countX", 3}, {"countY", 2}});
    ASSERT_EQ(refusal, "");
    EXPECT_NEAR(Last(IfcElementType::Column).bounds.Center().x, 12.0, 1e-6);
    ClickAndAccept(QStringLiteral("buildingBeamButton"), {{"toX", 3000}, {"toY", 4000}});
    ASSERT_EQ(refusal, "");
    EXPECT_NEAR(spark3d::bim::SolidVolume(Last(IfcElementType::Beam)), 5.0 * 0.25 * 0.4, 1e-6);
    ClickAndAccept(QStringLiteral("stairButton"), {});
    ASSERT_EQ(refusal, "");
    EXPECT_NEAR(Last(IfcElementType::Stair).bounds.SizeZ(), 3.0, 1e-6);
    ClickAndAccept(QStringLiteral("ductButton"), {{"kind", 1}});
    ASSERT_EQ(refusal, "");
    EXPECT_NEAR(Last(IfcElementType::Pipe).bounds.SizeZ(), 0.06, 0.002); // Round, drawn with twelve sides
    EXPECT_EQ(Building().Elements().size(), 13U);
    ClickAndAccept(QStringLiteral("levelButton"), {});
    EXPECT_NEAR(Building().Levels().back().elevationMeters, 6.0, 1e-9);
}

TEST_F(DesktopBuildingTest, ASlantedWallTakesADoorThatStaysWithIt) {
    Start();
    Click(QStringLiteral("openingButton"));
    EXPECT_NE(status.find("straight wall first"), std::string::npos) << status;
    ClickAndAccept(QStringLiteral("buildingWallButton"), {{"toX", 4000}, {"toY", 3000}});
    ASSERT_FALSE(spark3d::bim::IsPlainBox(Last(IfcElementType::Wall)));
    ClickAndAccept(QStringLiteral("openingButton"), {{"offset", 2000}});
    ASSERT_EQ(refusal, "");
    EXPECT_NEAR(Last(IfcElementType::Door).bounds.Center().x, 2.45 * 0.8, 1e-6);
    EXPECT_NEAR(spark3d::bim::SolidVolume(Last(IfcElementType::Wall)), (5.0 * 2.8 - 0.9 * 2.1) * 0.2, 1e-6);

    Controller().Select(Last(IfcElementType::Wall).globalId);
    ClickAndAccept(QStringLiteral("editBuildingPartButton"), {{"toX", 0}, {"toY", 5000}, {"width", 300}});
    ASSERT_EQ(refusal, "");
    EXPECT_NEAR(Last(IfcElementType::Wall).bounds.SizeX(), 0.3, 1e-6);
    EXPECT_NEAR(Last(IfcElementType::Door).bounds.min.y, 2.0, 1e-6) << "the same distance from the start";
    Controller().Select(Last(IfcElementType::Door).globalId);
    ClickAndAccept(QStringLiteral("editBuildingPartButton"), {{"offset", 500}, {"width", 1000}});
    ASSERT_EQ(refusal, "");
    EXPECT_NEAR(Last(IfcElementType::Door).bounds.min.y, 0.5, 1e-6);
    EXPECT_NEAR(Last(IfcElementType::Door).bounds.max.y, 1.5, 1e-6);
    ClickAndAccept(QStringLiteral("editBuildingPartButton"), {{"offset", 4500}});
    EXPECT_NE(refusal, "");
    Controller().Select(Last(IfcElementType::Wall).globalId);
    ClickAndAccept(QStringLiteral("editBuildingPartButton"), {{"toY", 1200}});
    EXPECT_NE(refusal, "") << "too short for its door";
}

/// A house shaped like an L, with one slanted wall
const char* const kHouse = R"([
  {"do": "wall", "from": [0, 0], "to": [8000, 0], "name": "South"}, {"do": "wall", "from": [8000, 0], "to": [8000, 4000], "name": "East"},
  {"do": "wall", "from": [8000, 4000], "to": [5000, 7000], "name": "Slanted"}, {"do": "wall", "from": [5000, 7000], "to": [5000, 9000]},
  {"do": "wall", "from": [5000, 9000], "to": [0, 9000]}, {"do": "wall", "from": [0, 9000], "to": [0, 0]},
  {"do": "door", "wall": "South", "offset": 1500}, {"do": "window", "wall": "South", "offset": 4500, "sill": 900, "width": 1800, "height": 1200},
  {"do": "window", "wall": "Slanted", "offset": 1500, "sill": 900, "width": 1200, "height": 1200},
  {"do": "floor", "outline": [[0, 0], [8000, 0], [8000, 4000], [5000, 7000], [5000, 9000], [0, 9000]]}])";

TEST_F(DesktopBuildingTest, AHouseWithASlantedWallIsDrawnWhole) {
    auto building = spark3d::bim::EmptyBuilding("House", 1);
    ASSERT_TRUE(spark3d::bim::ChangeBuilding(building, kHouse));
    spark3d::ui::desktop::BuildingPicture picture;
    const auto parts = picture.Draw(building, {});
    ASSERT_EQ(parts->size(), 10U);
    EXPECT_EQ(picture.Draw(building, {})->front(), parts->front()) << "the same object";
    ASSERT_TRUE(spark3d::bim::ChangeBuilding(building, R"([{"do": "set", "part": "East", "height": 3000}])"));
    const auto after = picture.Draw(building, {});
    std::size_t same = 0;
    for (std::size_t i = 0; i < parts->size(); ++i) {
        same += (*parts)[i] == (*after)[i] ? 1 : 0;
    }
    EXPECT_GE(same, 7U) << "only the wall and its two neighbors are new";
    EXPECT_LT(same, 10U);
    if (const auto pictures = qEnvironmentVariable("SPARK3D_SCREENSHOTS"); !pictures.isEmpty()) {
        Picture({parts, {}}, 1600, 1000).save(pictures + QStringLiteral("/building-slanted.png"));
    }
}

TEST_F(DesktopBuildingTest, AFloorTakesTheOutlineOfASketch) {
    Start();
    spark3d::document::FeatureNode sketch;
    sketch.type = spark3d::document::FeatureType::Sketch;
    sketch.sketch = std::make_shared<const spark3d::document::SketchData>(spark3d::tests::Drawing().Rect({0, 0}, {6000, 4000}).Rect({1000, 1000}, {2000, 2000}).Data());
    sketch.parameters = {{spark3d::document::param::kPlane, static_cast<double>(spark3d::document::StandardPlane::XY)}, {spark3d::document::param::kOffset, 0.0}};
    ASSERT_TRUE(session.AddFeature(sketch).ok);
    workspace.RefreshFromDocument();
    ClickAndAccept(QStringLiteral("floorButton"), {{"way", 1}});
    ASSERT_EQ(refusal, "");
    EXPECT_NEAR(spark3d::bim::SolidVolume(Last(IfcElementType::Slab)), (24.0 - 1.0) * 0.25, 1e-6) << "with a hole";
}

TEST_F(DesktopBuildingTest, AChangeInALargeBuildingIsQuick) {
    auto building = spark3d::bim::EmptyBuilding("Large", 20);
    int number = 0;
    for (const auto& level : building.Levels()) {
        for (int i = 0; i < 1000; ++i) {
            const double x = 10.0 * (i % 25);
            const double y = 6.0 * (i / 25);
            ASSERT_TRUE(spark3d::bim::BimAuthoring::AddWallBetween(building, "P" + std::to_string(number++), "Wall", level.globalId, {x, y, 0}, {x + 5.0, y + (i % 2), 0}, 0.2, 2.8, "Brick"));
        }
    }
    ASSERT_TRUE(session.SetRecord(spark3d::bim::kBuildingRecord, building.SerializeIfc4().value).ok);
    const auto seconds = [](const std::function<void()>& work) {
        const auto start = std::chrono::steady_clock::now();
        work();
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    };
    const double read = seconds([&]() { Controller().Refresh(); });
    ASSERT_EQ(Tree().topLevelItem(3)->childCount(), 1000) << status;
    Controller().Select("P5000");
    ClickAndAccept(QStringLiteral("editBuildingPartButton"), {{"height", 2500}}); // The first change writes the whole building.
    ASSERT_EQ(refusal, "");
    const double change = seconds([&]() {
        Click(QStringLiteral("deleteBuildingPartButton"));
    });
    EXPECT_EQ(Building().Elements().size(), 19999U);
    const double undo = seconds([&]() {
        session.Undo();
        Controller().Refresh();
    });
    EXPECT_EQ(Tree().topLevelItem(5)->childCount(), 1000);
    std::cout << "[ TIME ] read " << read << " s, change " << change << " s, undo " << undo << " s\n";
    EXPECT_LT(change, 1.0) << "about 0.1 s on a quiet computer";
}

TEST_F(DesktopBuildingTest, PartsAreChangedCopiedAndDeleted) {
    Start();
    ClickAndAccept(QStringLiteral("buildingWallButton"), {});
    ClickAndAccept(QStringLiteral("openingButton"), {});
    const auto wall = Last(IfcElementType::Wall).globalId;
    Controller().Select(wall);
    ClickAndAccept(QStringLiteral("editBuildingPartButton"), {{"fromY", 2000}, {"toY", 2000}, {"height", 2500}});
    ASSERT_EQ(refusal, "");
    EXPECT_NEAR(Last(IfcElementType::Wall).bounds.SizeZ(), 2.5, 1e-6);
    EXPECT_NEAR(Last(IfcElementType::Door).bounds.min.y, 1.9, 1e-6) << "the door goes along";
    ClickAndAccept(QStringLiteral("copyBuildingPartButton"), {});
    EXPECT_NE(refusal.find("same place"), std::string::npos) << refusal;
    ClickAndAccept(QStringLiteral("copyBuildingPartButton"), {{"level", 1}});
    ASSERT_EQ(refusal, "");
    EXPECT_NEAR(Last(IfcElementType::Wall).bounds.min.z, 3.0, 1e-6);
    EXPECT_EQ(Building().Elements().size(), 4U);
    Click(QStringLiteral("deleteBuildingPartButton"));
    EXPECT_EQ(Building().Elements().size(), 2U) << "with its door";
    EXPECT_EQ(Controller().SelectedPart(), "");
    Controller().Select("LVL_1");
    Click(QStringLiteral("deleteBuildingPartButton"));
    EXPECT_NE(status.find("still has"), std::string::npos) << status;
}

TEST_F(DesktopBuildingTest, TheViewShowsAndPicksParts) {
    const auto pictures = qEnvironmentVariable("SPARK3D_SCREENSHOTS");
    auto* view = new ViewportWidget; // It never draws, so that this needs no graphics driver.
    workspace.AttachViewport(view);
    view->hide();
    view->renderWindow()->SetSize(800, 500);
    view->resize(800, 500);
    if (!pictures.isEmpty()) { // Only a window that is shown lays out its tabs.
        workspace.resize(1600, 900);
        workspace.setAttribute(Qt::WA_DontShowOnScreen);
        workspace.show();
    }
    spark3d::viewport::ColoredParts shown;
    QObject::connect(view, &ViewportWidget::ColoredPartsShown, view, [&](const auto& parts) { shown = parts; });
    Start(1);
    ASSERT_TRUE(shown.parts) << status;
    EXPECT_EQ(shown.parts->size(), Building().Elements().size());
    const auto box = view->VisibleBox();
    ASSERT_TRUE(box);
    EXPECT_GT(box->max.x - box->min.x, 8000.0) << "millimeters";
    const auto floor = Building().Levels().front().globalId;
    const auto all = shown.parts->size();
    Tree().topLevelItem(0)->setCheckState(0, Qt::Unchecked);
    EXPECT_LT(shown.parts->size(), all);
    EXPECT_EQ(Building().Elements().size(), all) << "still in the building";
    Tree().topLevelItem(0)->setCheckState(0, Qt::Checked);

    view->SetStandardView(spark3d::viewport::StandardView::Top);
    view->FitAll();
    view->PickAtPixel(400, 250);
    const auto part = Building().FindElement(Controller().SelectedPart());
    ASSERT_TRUE(part) << status;
    EXPECT_EQ(shown.selected, std::vector{part->globalId});
    EXPECT_EQ(Tree().currentItem()->text(0).toStdString(), part->name);
    if (!pictures.isEmpty()) {
        QCoreApplication::processEvents();
        workspace.grab().save(pictures + QStringLiteral("/building-tab.png"));
        Picture(shown, 1600, 1000).save(pictures + QStringLiteral("/building-view.png"));
    }
    view->PickAtPixel(2, 2);
    EXPECT_EQ(Controller().SelectedPart(), "");
    workspace.ReleaseViewport();
    delete view;
}

TEST_F(DesktopBuildingTest, ItIsSavedAndOpenedAsIfc) {
    Start(1);
    const auto count = Building().Elements().size();
    const auto text = Export(QStringLiteral("saveBuildingButton"), QStringLiteral("office.ifc"));
    EXPECT_TRUE(text.startsWith("ISO-10303-21;"));
    ASSERT_TRUE(session.Undo().ok);
    workspace.RefreshFromDocument();
    ASSERT_EQ(Controller().Building(), nullptr);
    PickFile(folder.filePath(QStringLiteral("office.ifc")));
    Click(QStringLiteral("openBuildingButton"));
    ASSERT_NE(Controller().Building(), nullptr) << status;
    EXPECT_EQ(Building().Elements().size(), count);
}

TEST_F(DesktopBuildingTest, ResultsOpenAndTheDuctIsLedBelow) {
    Start(1);
    int schedules = 0;
    ClickAndUse(QStringLiteral("schedulesButton"), [&](QDialog& panel) {
        schedules = panel.findChild<QTreeWidget*>(QStringLiteral("schedule"))->topLevelItemCount();
        panel.reject();
    });
    EXPECT_GT(schedules, 5);
    ClickAndUse(QStringLiteral("checkBuildingButton"), [](QDialog& panel) {
        EXPECT_NE(panel.findChild<QTreeWidget*>(QStringLiteral("checks")), nullptr);
        panel.reject();
    });
    const auto before = Building().DetectClashes(true, 0.0).size();
    ASSERT_EQ(before, 1U);
    ClickAndUse(QStringLiteral("collisionsButton"), [](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QTreeWidget*>(QStringLiteral("collisions"))->topLevelItemCount(), 1);
        panel.findChild<QPushButton*>(QStringLiteral("goAround"))->click();
        panel.reject();
    });
    EXPECT_EQ(Building().DetectClashes(true, 0.0).size(), 0U) << status;
}

TEST_F(DesktopBuildingTest, ACollisionBecomesAnIssueForOtherPrograms) {
    Start(1);
    ClickAndUse(QStringLiteral("collisionsButton"), [](QDialog& panel) {
        panel.findChild<QPushButton*>(QStringLiteral("collisionIssue"))->click();
        panel.reject();
    });
    const QString file = folder.filePath(QStringLiteral("issues.bcf"));
    QString shown;
    ClickAndUse(QStringLiteral("buildingIssuesButton"), [&](QDialog& panel) {
        auto* table = panel.findChild<QTreeWidget*>(QStringLiteral("issues"));
        ASSERT_EQ(table->topLevelItemCount(), 1);
        shown = table->topLevelItem(0)->text(0);
        table->setCurrentItem(table->topLevelItem(0));
        PickFile(file);
        panel.findChild<QPushButton*>(QStringLiteral("saveIssues"))->click();
        panel.findChild<QPushButton*>(QStringLiteral("deleteIssue"))->click();
        EXPECT_EQ(table->topLevelItemCount(), 0);
        PickFile(file);
        panel.findChild<QPushButton*>(QStringLiteral("openIssues"))->click();
        EXPECT_EQ(table->topLevelItemCount(), 1);
        panel.reject();
    });
    EXPECT_TRUE(shown.contains(QStringLiteral("runs through"))) << shown.toStdString();
    EXPECT_EQ(Controller().SelectedParts().size(), 2U);
    const auto issues = spark3d::bim::ReadIssues(session.Record(spark3d::bim::kIssuesRecord));
    ASSERT_EQ(issues.size(), 1U);
    EXPECT_EQ(issues[0].title, shown.toStdString());
    EXPECT_EQ(issues[0].kind, "Clash");
    EXPECT_EQ(issues[0].author, "Spark Designer"); // Nobody typed a name, and the file needs one.
}

TEST_F(DesktopBuildingTest, RequirementsNameThePartsThatDoNotFit) {
    Start(1);
    const QString path = folder.filePath(QStringLiteral("wishes.ids"));
    QFile file(path);
    ASSERT_TRUE(file.open(QIODevice::WriteOnly));
    file.write("<ids xmlns=\"http://standards.buildingsmart.org/IDS\"><specifications><specification name=\"Walls have a mark\" ifcVersion=\"IFC4\">"
               "<applicability><entity><name><simpleValue>IFCWALL</simpleValue></name></entity></applicability><requirements><property>"
               "<propertySet><simpleValue>Pset_WallCommon</simpleValue></propertySet><baseName><simpleValue>Reference</simpleValue></baseName></property>"
               "</requirements></specification></specifications></ids>");
    file.close();
    PickFile(path);
    int failures = 0;
    // The panel opens some time after the file was picked.
    QTimer waiting;
    QObject::connect(&waiting, &QTimer::timeout, &workspace, [&]() {
        auto* open = OpenPanel();
        auto* table = open ? open->findChild<QTreeWidget*>(QStringLiteral("requirements")) : nullptr;
        if (!table) {
            return;
        }
        waiting.stop();
        QDialog& panel = *open;
        ASSERT_EQ(table->topLevelItemCount(), 1);
        failures = table->topLevelItem(0)->childCount();
        table->setCurrentItem(table->topLevelItem(0));
        panel.findChild<QPushButton*>(QStringLiteral("requirementIssue"))->click();
        panel.reject();
    });
    waiting.start(10);
    Click(QStringLiteral("requirementsButton"));
    EXPECT_GT(failures, 0);
    EXPECT_EQ(Controller().SelectedParts().size(), static_cast<std::size_t>(failures));
    EXPECT_EQ(spark3d::bim::ReadIssues(session.Record(spark3d::bim::kIssuesRecord)).size(), 1U);
}

TEST_F(DesktopBuildingTest, HintsAreNotShownAsErrors) {
    Start(1);
    const auto look = [this](const QString& button, const std::function<void(QDialog&, QLabel&)>& check) {
        ClickAndUse(button, [&](QDialog& panel) {
            auto* line = panel.findChild<QLabel*>(QStringLiteral("panelMessage"));
            ASSERT_NE(line, nullptr);
            check(panel, *line);
            panel.reject();
        });
    };
    look(QStringLiteral("checkBuildingButton"), [](QDialog&, QLabel& line) {
        EXPECT_FALSE(line.text().isEmpty());
        EXPECT_TRUE(line.property("hint").toBool());
    });
    look(QStringLiteral("newBuildingButton"), [](QDialog& panel, QLabel& line) {
        const QString hint = line.text();
        EXPECT_TRUE(line.property("hint").toBool());
        auto& dialog = static_cast<spark3d::ui::desktop::ParameterDialog&>(panel);
        dialog.SetMessage(QStringLiteral("Something is wrong."));
        EXPECT_FALSE(line.property("hint").toBool());
        dialog.SetMessage({});
        EXPECT_EQ(line.text(), hint) << "it comes back";
        EXPECT_TRUE(line.property("hint").toBool());
    });
}

TEST_F(DesktopBuildingTest, AWidePanelStaysInANarrowView) {
    Start(1);
    workspace.resize(1420, 760);
    workspace.setAttribute(Qt::WA_DontShowOnScreen);
    workspace.show(); // Only a window that is shown lays out its docks.
    auto* other = new QDockWidget(&workspace);
    auto* inside = new QWidget(other);
    inside->setMinimumWidth(420);
    other->setWidget(inside);
    workspace.addDockWidget(Qt::RightDockWidgetArea, other);
    workspace.splitDockWidget(workspace.findChild<QDockWidget*>(QStringLiteral("buildingDock")), other, Qt::Horizontal);
    other->show();
    QApplication::processEvents();
    ClickAndUse(QStringLiteral("checkBuildingButton"), [&](QDialog& panel) {
        QApplication::processEvents();
        const auto* view = workspace.findChild<QWidget*>(QStringLiteral("viewArea"));
        ASSERT_NE(view, nullptr);
        const auto* line = panel.findChild<QLabel*>(QStringLiteral("panelMessage"));
        ASSERT_LT(view->width(), 560) << "narrower than the table";
        ASSERT_GT(view->width(), 340);
        EXPECT_LE(panel.width(), view->width());
        if (const auto pictures = qEnvironmentVariable("SPARK3D_SCREENSHOTS"); !pictures.isEmpty()) {
            workspace.grab().save(pictures + QStringLiteral("/building-narrow.png"));
        }
        EXPECT_GE(line->height(), line->heightForWidth(line->width()));
        EXPECT_LE(line->geometry().right(), panel.width());
        panel.reject();
    });
}

} // namespace
