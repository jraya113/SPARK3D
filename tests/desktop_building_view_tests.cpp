// Drawing and changing a building in the 3D view: clicks, dragging, several parts at once, and the plan.
#include "building_controller.hpp"
#include "desktop_test_fixture.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/part_details.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QAction>
#include <QMouseEvent>
#include <QLabel>
#include <QTabWidget>
#include <QTreeWidget>

#include <vtkRenderWindow.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <iterator>

namespace {

using spark3d::bim::IfcDocument;
using spark3d::bim::IfcElement;
using spark3d::bim::IfcElementType;
using spark3d::ui::desktop::BuildingController;
using spark3d::viewport::ViewportWidget;

/// The view looks at the plan from above and never draws, so that the tests need no graphics driver.
class BuildingViewTest : public DesktopWorkspaceTest {
protected:
    BuildingViewTest() {
        view = new ViewportWidget;
        workspace.AttachViewport(view);
        view->hide();
        view->renderWindow()->SetSize(800, 600);
        view->resize(800, 600);
        QObject::connect(view, &ViewportWidget::ColoredPartsShown, view, [this](const auto& parts) { shown = parts; });
        ClickAndAccept(QStringLiteral("newBuildingButton"), {{"start", 0}, {"levels", 2}});
        Click(QStringLiteral("orthographicButton")); // With perspective a top is not over its foot.
        LookDown();
    }
    ~BuildingViewTest() override {
        workspace.ReleaseViewport();
        delete view;
    }
    /// 20 mm for a pixel, with x = 5 m and y = 4 m in the middle
    void LookDown() {
        spark3d::viewport::CameraState camera;
        camera.position = {5000, 4000, 50000};
        camera.focalPoint = {5000, 4000, 0};
        camera.viewUp = {0, 1, 0};
        camera.parallelProjection = true;
        camera.parallelScale = 6000;
        view->RestoreCameraState(camera);
    }
    QPointF Pixel(double x, double y, double z = 0.0) const { return view->PixelOf({x * 1000.0, y * 1000.0, z * 1000.0}).value_or(QPointF()); }
    void ClickAt(double x, double y) {
        const auto at = Pixel(x, y);
        emit view->PlaceClicked(at.x(), at.y());
        QCoreApplication::processEvents();
    }
    void Mouse(QEvent::Type type, const QPointF& at, Qt::KeyboardModifiers keys = Qt::NoModifier) {
        const auto button = type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton;
        QMouseEvent event(type, at, at, button, type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, keys);
        QCoreApplication::sendEvent(view, &event);
    }
    void Drag(const QPointF& from, const QPointF& to, Qt::KeyboardModifiers keys = Qt::NoModifier) {
        Mouse(QEvent::MouseButtonPress, from, keys);
        Mouse(QEvent::MouseMove, (from + to) / 2.0, keys);
        Mouse(QEvent::MouseMove, to, keys);
        Mouse(QEvent::MouseButtonRelease, to, keys);
    }
    void Press(int key) {
        QKeyEvent event(QEvent::KeyPress, key, Qt::NoModifier);
        QCoreApplication::sendEvent(view, &event);
        QCoreApplication::processEvents();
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
    std::vector<IfcElement> All(IfcElementType type) const {
        const auto building = Building();
        std::vector<IfcElement> found;
        std::copy_if(building.Elements().begin(), building.Elements().end(), std::back_inserter(found), [&](const auto& part) { return part.type == type; });
        return found;
    }
    /// Four walls around 8 x 6 m, by clicks that miss the corners by a few centimeters
    void DrawRoom() {
        ClickAndUse(QStringLiteral("buildingWallButton"), [&](QDialog& panel) {
            ClickAt(1.02, 0.97);
            ClickAt(9.03, 1.04);
            ClickAt(8.98, 7.02);
            EXPECT_EQ(shown.parts ? shown.parts->size() : 0U, 2U) << "they appear at once";
            ClickAt(1.05, 7.03);
            ClickAt(1.03, 1.04);
            Accept(panel);
        });
        ASSERT_EQ(refusal, "");
    }
    BuildingController& Controller() { return *BuildingController::Of(workspace); }

    ViewportWidget* view = nullptr;
    spark3d::viewport::ColoredParts shown;
};

TEST_F(BuildingViewTest, AnEmptyBuildingShowsRoomForAHouse) {
    auto camera = view->CaptureCameraState();
    camera.position = {180, -180, 140}; // Of a small part
    camera.focalPoint = {0, 0, 0};
    camera.viewUp = {0, 0, 1};
    camera.parallelScale = 100;
    view->RestoreCameraState(camera);
    Answer(QMessageBox::Yes);
    ClickAndAccept(QStringLiteral("newBuildingButton"), {{"start", 0}, {"levels", 2}});
    const auto now = view->CaptureCameraState();
    EXPECT_GT(now.parallelScale, 5000.0);
    EXPECT_GT(std::hypot(now.position[0], now.position[1], now.position[2]), 20000.0);
    EXPECT_NEAR(now.position[0] / now.position[2], 180.0 / 140.0, 1e-3) << "from the same side";
}

TEST_F(BuildingViewTest, AHouseIsDrawnByClicks) {
    const auto before = session.Record(spark3d::bim::kBuildingRecord);
    DrawRoom();
    const auto walls = All(IfcElementType::Wall);
    ASSERT_EQ(walls.size(), 4U);
    EXPECT_NEAR(walls[0].form->line[0].x, 1.0, 1e-9);
    EXPECT_NEAR(walls[0].form->line[1].x, 9.0, 1e-9);
    EXPECT_NEAR(walls[2].form->line[0].y, 7.0, 1e-9);
    EXPECT_NEAR(walls[3].form->line[1].y, 1.0, 1e-9);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(session.Record(spark3d::bim::kBuildingRecord), before) << "one step";
    ASSERT_TRUE(session.Redo().ok);
    workspace.RefreshFromDocument();

    ClickAndUse(QStringLiteral("openingButton"), [&](QDialog& panel) {
        ClickAt(3.0, 1.0);
        ClickAt(5.03, 1.0); // The middle of the wall
        Accept(panel);
    });
    ASSERT_EQ(refusal, "");
    ASSERT_EQ(All(IfcElementType::Door).size(), 2U);
    EXPECT_NEAR(All(IfcElementType::Door)[0].bounds.Center().x, 3.0, 1e-6);
    EXPECT_NEAR(All(IfcElementType::Door)[1].bounds.Center().x, 5.0, 1e-6);

    ClickAndUse(QStringLiteral("floorButton"), [&](QDialog& panel) {
        ClickAt(1.0, 1.0);
        ClickAt(9.0, 7.0);
        Accept(panel);
    });
    ASSERT_EQ(refusal, "");
    EXPECT_NEAR(spark3d::bim::SolidVolume(All(IfcElementType::Slab).at(0)), 8.0 * 6.0 * 0.25, 1e-6);
    ClickAndUse(QStringLiteral("columnButton"), [&](QDialog& panel) {
        ClickAt(3.0, 4.0);
        ClickAt(7.0, 4.0);
        Accept(panel);
    });
    EXPECT_EQ(All(IfcElementType::Column).size(), 2U) << refusal;
    ClickAndUse(QStringLiteral("ductButton"), [&](QDialog& panel) {
        ClickAt(2.0, 2.0);
        ClickAt(2.0, 5.0);
        ClickAt(6.0, 5.0);
        Press(Qt::Key_Escape);
        EXPECT_TRUE(panel.isVisibleTo(&workspace)) << "Esc only ended the line";
        ClickAt(2.0, 6.0);
        ClickAt(6.0, 6.0);
        Accept(panel);
    });
    const auto ducts = All(IfcElementType::Duct);
    EXPECT_EQ(std::count_if(ducts.begin(), ducts.end(), [](const auto& part) { return !IsDetail(part); }), 3) << refusal;
    EXPECT_EQ(ducts.size(), 4U) << "and the bend between the first two";
}

TEST_F(BuildingViewTest, ClicksCanBeTakenBackAndCanceled) {
    const auto before = session.Record(spark3d::bim::kBuildingRecord);
    ClickAndUse(QStringLiteral("buildingWallButton"), [&](QDialog& panel) {
        Accept(panel);
        EXPECT_NE(refusal.find("Click in the view"), std::string::npos) << refusal;
    });
    ClickAndUse(QStringLiteral("buildingWallButton"), [&](QDialog& panel) {
        panel.findChild<QDoubleSpinBox*>(QStringLiteral("nextLength"))->setValue(3333);
        ClickAt(1.0, 1.0);
        ClickAt(5.0, 1.0);
        ASSERT_TRUE(shown.parts);
        ASSERT_EQ(shown.parts->size(), 1U);
        float right = 0.0F;
        for (const auto& point : shown.parts->front()->points) {
            right = std::max(right, point[0]);
        }
        EXPECT_NEAR(right, 4333.0F, 0.5F) << "the typed length";
        Press(Qt::Key_Backspace);
        EXPECT_TRUE(!shown.parts || shown.parts->empty());
        ClickAt(1.0, 4.0);
        EXPECT_EQ(shown.parts->size(), 1U);
        panel.reject();
    });
    EXPECT_EQ(session.Record(spark3d::bim::kBuildingRecord), before);
    EXPECT_TRUE(!shown.parts || shown.parts->empty()) << "nothing is left in the picture";
}

TEST_F(BuildingViewTest, WallsAreDraggedAndStayJoined) {
    DrawRoom();
    const auto top = All(IfcElementType::Wall).at(2).globalId;
    Drag(Pixel(4.0, 7.0), Pixel(4.0, 8.0));
    EXPECT_NEAR(Building().FindElement(top)->bounds.Center().y, 7.0, 1e-9) << "only selected parts are dragged";
    Controller().Select(top);
    Drag(Pixel(4.0, 7.0, 2.8), Pixel(4.02, 8.03, 2.8));
    EXPECT_NEAR(Building().FindElement(top)->bounds.Center().y, 8.0, 1e-9) << status;
    EXPECT_NEAR(All(IfcElementType::Wall).at(1).form->line[1].y, 8.0, 1e-9);
    Drag(Pixel(9.0, 8.0), Pixel(8.03, 9.02));
    const auto slanted = All(IfcElementType::Wall).at(2).form->line;
    EXPECT_NEAR(slanted[0].x, 8.03, 0.03) << status;
    EXPECT_NEAR(slanted[0].y, 9.02, 0.03);
    const double length = std::hypot(slanted[0].x - slanted[1].x, slanted[0].y - slanted[1].y);
    EXPECT_NEAR(length * 20.0, std::round(length * 20.0), 1e-6) << "a round length";
    const auto joined = All(IfcElementType::Wall).at(1).form->line[1];
    EXPECT_NEAR(joined.x, slanted[0].x, 1e-9) << "the end of the other wall went along";
    EXPECT_NEAR(joined.y, slanted[0].y, 1e-9);

    Mouse(QEvent::MouseButtonPress, Pixel(8.0, 9.0));
    Mouse(QEvent::MouseMove, Pixel(6.0, 9.0));
    Press(Qt::Key_Escape);
    Mouse(QEvent::MouseButtonRelease, Pixel(6.0, 9.0));
    EXPECT_NEAR(All(IfcElementType::Wall).at(2).form->line[0].x, slanted[0].x, 1e-9);
}

TEST_F(BuildingViewTest, SeveralPartsAreSelectedChangedAndCopied) {
    DrawRoom();
    emit view->ColoredPartClicked(Id("Wall 1"), false);
    emit view->ColoredPartClicked(Id("Wall 3"), true);
    EXPECT_EQ(Controller().SelectedParts(), (std::vector<std::string>{Id("Wall 1"), Id("Wall 3")}));
    EXPECT_EQ(shown.selected.size(), 2U);
    EXPECT_EQ(workspace.findChild<QTreeWidget*>(QStringLiteral("buildingTree"))->selectedItems().size(), 2);
    emit view->ColoredPartClicked(Id("Wall 1"), true);
    EXPECT_EQ(Controller().SelectedParts(), std::vector<std::string>{Id("Wall 3")});
    Controller().Select({});
    Drag(Pixel(0.0, 0.2), Pixel(9.8, 1.6));
    EXPECT_EQ(Controller().SelectedParts(), std::vector<std::string>{Id("Wall 1")}) << "wholly inside";
    Drag(Pixel(9.8, 1.6), Pixel(0.0, 0.2), Qt::ControlModifier);
    EXPECT_EQ(Controller().SelectedParts().size(), 3U) << "to the left it also takes those that it touches";

    Controller().SelectAll({Id("Wall 1"), Id("Wall 3")});
    ClickAndAccept(QStringLiteral("editBuildingPartButton"), {{"width", 300}, {"phase", 3}});
    ASSERT_EQ(refusal, "");
    EXPECT_NEAR(Building().FindElement(Id("Wall 3"))->form->width, 0.3, 1e-9);
    EXPECT_EQ(Building().FindElement(Id("Wall 1"))->phase, spark3d::bim::BimPhase::Demolished);
    ClickAndAccept(QStringLiteral("moveBuildingPartButton"), {{"byX", 500}, {"joined", 0}});
    ASSERT_EQ(refusal, "");
    EXPECT_NEAR(Building().FindElement(Id("Wall 1"))->form->line[0].x, 1.5, 1e-9);
    EXPECT_NEAR(Building().FindElement(Id("Wall 2"))->form->line[0].x, 9.0, 1e-9);
    ClickAndAccept(QStringLiteral("moveBuildingPartButton"), {{"way", 1}, {"angle", 90}});
    ASSERT_EQ(refusal, "");
    EXPECT_NEAR(Building().FindElement(Id("Wall 1"))->bounds.SizeY(), 8.0, 0.4);
    ClickAndAccept(QStringLiteral("copyBuildingPartButton"), {{"byX", 12000}, {"copies", 2}, {"rows", 2}, {"rowY", 10000}});
    ASSERT_EQ(refusal, "");
    EXPECT_EQ(Building().Elements().size(), 4U + 5U * 2U);
    EXPECT_EQ(Controller().SelectedParts().size(), 10U) << "the copies";
    Click(QStringLiteral("deleteBuildingPartButton"));
    EXPECT_EQ(Building().Elements().size(), 4U);
}

TEST_F(BuildingViewTest, AWallReachesUpToALevel) {
    ClickAndAccept(QStringLiteral("buildingWallButton"), {{"way", 1}, {"upTo", 2}, {"gap", 200}});
    ASSERT_EQ(refusal, "");
    EXPECT_NEAR(All(IfcElementType::Wall).at(0).bounds.max.z, 2.8, 1e-9);
    Controller().Select(Building().Levels()[1].globalId);
    ClickAndAccept(QStringLiteral("editBuildingPartButton"), {{"elevation", 3500}});
    EXPECT_NEAR(All(IfcElementType::Wall).at(0).bounds.max.z, 3.3, 1e-9) << "it follows";
    Controller().Select(Id("Wall 1"));
    ClickAndAccept(QStringLiteral("editBuildingPartButton"), {{"upTo", 0}, {"height", 2500}});
    ASSERT_EQ(refusal, "");
    EXPECT_EQ(spark3d::bim::TopLevelOf(All(IfcElementType::Wall).at(0)), "");
    EXPECT_NEAR(All(IfcElementType::Wall).at(0).bounds.max.z, 2.5, 1e-9);
}

TEST_F(BuildingViewTest, TheDeleteKeyTakesTheSelectedPart) {
    DrawRoom();
    Controller().Select(Id("Wall 1"));
    workspace.findChild<QAction*>(QStringLiteral("model.delete_heal"))->trigger();
    QCoreApplication::processEvents();
    EXPECT_EQ(refusal, "");
    EXPECT_EQ(Building().Elements().size(), 3U);
    // With nothing selected it asks for a part of the building and not for a body.
    workspace.findChild<QTabWidget*>(QStringLiteral("InventorRibbon"))->setCurrentIndex(Controller().Index());
    Controller().Select({});
    workspace.findChild<QAction*>(QStringLiteral("model.delete_heal"))->trigger();
    QCoreApplication::processEvents();
    const auto told = workspace.findChild<QLabel*>(QStringLiteral("errorLabel"))->text();
    EXPECT_TRUE(told.contains(QStringLiteral("part of the building"))) << told.toStdString();
}

TEST_F(BuildingViewTest, AHiddenWallHasNoGrips) {
    DrawRoom();
    std::size_t grips = 0;
    QObject::connect(view, &ViewportWidget::GuidesShown, view, [&](const auto& guides) { grips = guides.points.size(); });
    Controller().Select(Id("Wall 1"));
    EXPECT_EQ(grips, 2U);
    auto* tree = workspace.findChild<QTreeWidget*>(QStringLiteral("buildingTree"));
    ASSERT_NE(tree, nullptr);
    tree->topLevelItem(0)->setCheckState(0, Qt::Unchecked);
    EXPECT_EQ(grips, 0U);
    tree->topLevelItem(0)->setCheckState(0, Qt::Checked);
    EXPECT_EQ(grips, 2U);
}

TEST_F(BuildingViewTest, AnotherBuildingIsShownWhole) {
    DrawRoom();
    ClickAndAccept(QStringLiteral("newBuildingButton"), {{"start", 1}});
    ASSERT_EQ(refusal, "");
    const auto box = view->VisibleBox();
    ASSERT_TRUE(box);
    for (const auto& corner : {box->min, box->max}) {
        const auto at = view->PixelOf(corner);
        ASSERT_TRUE(at);
        EXPECT_TRUE(QRectF(view->rect()).contains(*at));
    }
}

TEST_F(BuildingViewTest, ThePlanOfAnEmptyBuildingHasRoomForTheFirstWalls) {
    ASSERT_FALSE(view->VisibleBox());
    const double before = view->CaptureCameraState().parallelScale;
    Click(QStringLiteral("buildingPlanButton"));
    ASSERT_TRUE(view->Section());
    const auto camera = view->CaptureCameraState();
    EXPECT_TRUE(camera.parallelProjection);
    EXPECT_GT(camera.parallelScale, 5000.0) << "mm from the middle to the edge, " << before << " before";
    EXPECT_LT(camera.parallelScale, 50000.0);
}

TEST_F(BuildingViewTest, ThePlanIsCutOpenAndGoesBack) {
    DrawRoom();
    view->SetStandardView(spark3d::viewport::StandardView::Isometric);
    const auto before = view->CaptureCameraState();
    Click(QStringLiteral("buildingPlanButton"));
    ASSERT_TRUE(view->Section());
    EXPECT_NEAR(view->Section()->origin.z, 1200.0, 1e-9);
    const auto camera = view->CaptureCameraState();
    EXPECT_TRUE(camera.parallelProjection);
    EXPECT_NEAR(camera.position[0], camera.focalPoint[0], 1e-6);
    Controller().Select(Building().Levels()[1].globalId);
    Click(QStringLiteral("buildingPlanButton"));
    EXPECT_NEAR(view->Section()->origin.z, 4200.0, 1e-9) << "another level";
    Click(QStringLiteral("buildingPlanButton"));
    EXPECT_FALSE(view->Section());
    EXPECT_NEAR(view->CaptureCameraState().position[2], before.position[2], 1e-6);
}

} // namespace
