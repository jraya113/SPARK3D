// Draft and overlay views, bends in cutting lines, rectangular details, automatic center lines and the menus, with
// real clicks.

#include "desktop_drawing_fixture.hpp"

#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/drawing/dimensions.hpp"

#include <QCheckBox>
#include <QDialog>
#include <QMenu>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>

namespace {

using spark3d::document::FeatureNode;
using spark3d::document::FeatureType;
using spark3d::drawing::LineClass;
using spark3d::drawing::Overlay;
using Tool = DrawingCanvas::Tool;

class DrawingViewKindsTest : public DesktopDrawingTest {
protected:
    DrawingViewKindsTest() { Canvas().resize(1200, 850); }

    void Key(int key) {
        QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier);
        QApplication::sendEvent(&Canvas(), &press);
    }
    const auto& Lines(int view) {
        lines_ = Canvas().CurrentModel().Geometry(TheSheet(), *FindView(TheSheet(), view));
        return *lines_;
    }
    Vec2 Middle(int view) { return Lines(view).Center(); }

    bool HasOverlay(int view) {
        const auto& curves = Lines(view).curves;
        return std::any_of(curves.begin(), curves.end(), [](const auto& curve) { return curve.line == LineClass::Overlay; });
    }

private:
    std::shared_ptr<const spark3d::drawing::ViewGeometry> lines_;
};

TEST_F(DrawingViewKindsTest, ClicksOnTheViewBendTheCuttingLine) {
    const int top = AddTopView();
    const Vec2 middle = Middle(top);
    const Vec2 high = Lines(top).high;
    Canvas().SelectItem(top); // Or else the first click chooses the view.
    Click(QStringLiteral("drawingSectionButton"));
    ClickAt(At(top, middle.u - 40, middle.v - 10));
    ClickAt(At(top, middle.u + 7, middle.v - 10));
    ClickAt(At(top, middle.u + 7, middle.v + 8));
    ClickAt(At(top, middle.u + 40, middle.v + 8)); // Still on the view
    EXPECT_EQ(TheSheet().views.size(), 1U);
    ClickAt(At(top, middle.u, high.v + 60));
    ASSERT_EQ(TheSheet().views.size(), 2U) << status;
    const auto section = TheSheet().views.back();
    EXPECT_EQ(section.kind, ViewKind::Section);
    ASSERT_EQ(section.cutBends.size(), 2U);
    EXPECT_NEAR(section.cutBends[0].v, middle.v - 10, 0.5);
    EXPECT_NEAR(section.cutBends[1].v, middle.v + 8, 0.5);
    EXPECT_EQ(Lines(section.id).error, "");
    EXPECT_FALSE(Lines(section.id).cuts.empty());
}

TEST_F(DrawingViewKindsTest, HalfSectionEndsInTheMiddle) {
    const int top = AddTopView();
    const Vec2 middle = Middle(top);
    Canvas().SelectItem(top); // Or else the first click chooses the view.
    Click(QStringLiteral("drawingSectionButton"));
    ClickAt(At(top, middle.u + 40, middle.v));
    ClickAt(At(top, middle.u, middle.v));
    ClickAt(At(top, middle.u, middle.v + 28));
    Key(Qt::Key_Escape); // Takes the last bend back.
    ClickAt(At(top, middle.u, middle.v + 28));
    // After Continue a click places the view even close to its parent.
    RightClick(At(top, middle.u + 10, middle.v + 10), QStringLiteral("Continue"));
    EXPECT_EQ(offered.join(u'|').toStdString(), "Continue|Back|Cancel");
    EXPECT_FALSE(Canvas().CanFinishCuttingLine());
    ClickAt(At(top, middle.u, middle.v - 26));
    ASSERT_EQ(TheSheet().views.size(), 2U) << status;
    const auto section = TheSheet().views.back();
    ASSERT_EQ(section.cutBends.size(), 1U);
    EXPECT_NEAR(section.cutBends[0].u, middle.u, 0.5);
    EXPECT_EQ(Lines(section.id).error, "");
}

TEST_F(DrawingViewKindsTest, CuttingLineDoesNotTurnBack) {
    const int top = AddTopView();
    const Vec2 middle = Middle(top);
    Canvas().SelectItem(top); // Or else the first click chooses the view.
    Click(QStringLiteral("drawingSectionButton"));
    ClickAt(At(top, middle.u - 35, middle.v));
    ClickAt(At(top, middle.u + 10, middle.v));
    ClickAt(At(top, middle.u - 20, middle.v + 1));
    EXPECT_NE(status.find("cannot turn back"), std::string::npos) << status;
    RightClick(At(top, middle.u, middle.v), QStringLiteral("Cancel"));
    EXPECT_EQ(Canvas().CurrentTool(), Tool::Select);
    EXPECT_EQ(TheSheet().views.size(), 1U);
}

TEST_F(DrawingViewKindsTest, DetailsCanHaveARectangle) {
    const int top = AddTopView();
    const Vec2 high = Lines(top).high;
    Click(QStringLiteral("detailViewButton"));
    RightClick(At(top, high.u, high.v), QStringLiteral("Rectangle"));
    EXPECT_EQ(Canvas().CurrentTool(), Tool::Detail);
    ClickAt(At(top, high.u - 5, high.v - 5));
    ClickAt(At(top, high.u + 7, high.v - 5)); // Has no height.
    ClickAt(At(top, high.u + 7, high.v + 3));
    ClickAt(At(top, high.u + 70, high.v + 50));
    ASSERT_EQ(TheSheet().views.size(), 2U) << status;
    const int detail = TheSheet().views.back().id;
    ASSERT_TRUE(FindView(TheSheet(), detail)->detailHalf);
    EXPECT_NEAR(FindView(TheSheet(), detail)->detailHalf->u, 12.0, 0.5);
    EXPECT_NEAR(FindView(TheSheet(), detail)->detailHalf->v, 8.0, 0.5);
    Edit(detail, {{"fence", 0}});
    EXPECT_FALSE(FindView(TheSheet(), detail)->detailHalf);
    Edit(detail, {{"fence", 1}});
    EXPECT_TRUE(FindView(TheSheet(), detail)->detailHalf);
}

TEST_F(DrawingViewKindsTest, DraftViewsAreDrawnIn) {
    ClickAndUse(QStringLiteral("draftViewButton"), [&](QDialog& panel) {
        panel.findChild<QComboBox*>(QStringLiteral("scale"))->setEditText(QStringLiteral("1:2"));
        panel.findChild<QLineEdit*>(QStringLiteral("name"))->setText(QStringLiteral("CLIP"));
        Accept(panel, {{"label", 1}});
    });
    ASSERT_EQ(TheSheet().views.size(), 1U) << refusal;
    const int draft = TheSheet().views[0].id;
    EXPECT_EQ(TheSheet().views[0].kind, ViewKind::Draft);
    EXPECT_EQ(TheSheet().views[0].scale, 0.5);
    EXPECT_TRUE(TheSheet().views[0].showLabel);
    EXPECT_FALSE(Canvas().grab().isNull()); // With the hint
    const Vec2 middle = Middle(draft);
    Click(QStringLiteral("sheetRectangleButton"));
    ClickAt(At(draft, middle.u - 30, middle.v - 20));
    ClickAt(At(draft, middle.u + 30, middle.v + 20));
    Key(Qt::Key_Escape);
    Key(Qt::Key_Escape);
    EXPECT_EQ(Lines(draft).edges.size(), 4U);

    // A dimension measures it at the scale of the view.
    Click(QStringLiteral("drawingDimensionButton"));
    ClickAt(At(draft, middle.u, middle.v + 20));
    ClickAt(At(draft, middle.u, middle.v + 50));
    ASSERT_EQ(TheSheet().dimensions.size(), 1U) << status;
    const auto value = spark3d::drawing::Measure(Lines(draft), TheSheet().dimensions[0]);
    ASSERT_TRUE(value);
    EXPECT_NEAR(*value, 60.0, 0.5);

    Key(Qt::Key_Escape);
    Key(Qt::Key_Escape);
    for (const char* button : {"projectedViewButton", "drawingSectionButton", "detailViewButton", "overlayViewButton", "cropViewButton"}) {
        status.clear();
        Click(QString::fromLatin1(button));
        ClickAt(At(draft, middle.u - 30, middle.v));
        EXPECT_NE(status.find("shows no model"), std::string::npos) << button << ": " << status;
        Canvas().SetTool(Tool::Select);
    }
    Edit(draft, {{"label", 0}});
    EXPECT_FALSE(FindView(TheSheet(), draft)->showLabel);
    EXPECT_EQ(FindView(TheSheet(), draft)->kind, ViewKind::Draft);
}

TEST_F(DrawingViewKindsTest, OverlayShowsAnotherValueOfAParameter) {
    ASSERT_TRUE(session.SetGlobalParameter("reach", "20").ok);
    FeatureNode arm;
    arm.type = FeatureType::Box;
    arm.origin = {0.0, 60.0, 0.0};
    arm.parameters = {{"dx", 20.0}, {"dy", 10.0}, {"dz", 10.0}};
    arm.formulas = {{"dx", "reach"}};
    ASSERT_TRUE(session.AddFeature(arm).ok);
    workspace.RefreshFromDocument();
    const int top = AddTopView();
    EXPECT_FALSE(HasOverlay(top));
    Canvas().SelectItem(0);
    Click(QStringLiteral("overlayViewButton"));
    WithPanel([&]() { ClickAt(At(top, Middle(top).u, Middle(top).v)); QApplication::processEvents(); }, [&](QDialog& panel) {
        auto* what = panel.findChild<QComboBox*>(QStringLiteral("overlay"));
        what->setCurrentIndex(what->findText(QStringLiteral("Parameter reach")));
        EXPECT_NEAR(panel.findChild<QDoubleSpinBox*>(QStringLiteral("value"))->value(), 25.0, 1.0e-9);
        EXPECT_TRUE(panel.findChild<QWidget*>(QStringLiteral("angle"))->isHidden());
        Accept(panel, {{"value", 90.0}});
    });
    ASSERT_EQ(FindView(TheSheet(), top)->overlays.size(), 1U) << refusal;
    EXPECT_EQ(FindView(TheSheet(), top)->overlays[0].kind, Overlay::Kind::Parameter);
    EXPECT_EQ(Lines(top).overlayError, "");
    EXPECT_TRUE(HasOverlay(top));
    EXPECT_NEAR(Lines(top).high.u - Lines(top).low.u, 90.0, 0.1) << "The view has room for the other position";
    Edit(top, {{"overlays", 0}});
    EXPECT_FALSE(HasOverlay(top));
}

TEST_F(DrawingViewKindsTest, NothingToOverlay) {
    const int top = AddTopView();
    Canvas().SelectItem(top);
    Click(QStringLiteral("overlayViewButton"));
    QApplication::processEvents();
    EXPECT_NE(Error().find("Nothing in this model can move"), std::string::npos) << Error() << status;
}

TEST_F(DrawingViewKindsTest, OverlayTurnsAJoint) {
    // Two bars from a file, joined at a corner
    spark3d::document::DocumentSession part;
    FeatureNode bar;
    bar.type = FeatureType::Box;
    bar.parameters = {{"dx", 80}, {"dy", 10}, {"dz", 5}};
    ASSERT_TRUE(part.AddFeature(bar).ok);
    const auto file = folder.filePath(QStringLiteral("bar.spark3d"));
    ASSERT_TRUE(spark3d::document::SaveDocument(part.ExportState(), file.toStdString()).ok);
    spark3d::document::ComponentLibrary library;
    std::vector<std::string> bodies;
    for (int i = 0; i < 2; ++i) {
        FeatureNode placed;
        placed.type = FeatureType::Component;
        placed.plane.origin = {0.0, 80.0, 5.0 * i};
        placed.name = "bar:" + std::to_string(i + 1);
        placed.componentFile = spark3d::document::ComponentFileName(file.toStdString());
        placed.component = library.Load(placed.componentFile);
        placed.parameters = {{"grounded", i == 0 ? 1.0 : 0.0}};
        const auto result = session.AddFeature(placed);
        ASSERT_TRUE(result.ok) << result.error;
        bodies.push_back(result.affectedBodyIds.at(0));
    }
    workspace.RefreshFromDocument();
    OpenTab(QStringLiteral("Assemble"));
    ClickAndUse(QStringLiteral("asBuiltJointButton"), [&](QDialog& panel) {
        panel.findChild<QToolButton*>(QStringLiteral("first"))->click();
        Select(Face(bodies[0], up));
        panel.findChild<QToolButton*>(QStringLiteral("second"))->click();
        Select(bodies[1]);
        Accept(panel);
    });
    ASSERT_EQ(session.ListFeatures().back().name, "Rotational Joint1") << refusal << Error();
    OpenTab(QStringLiteral("Drawing"));
    const int top = AddTopView();
    Canvas().SelectItem(top);
    ClickAndUse(QStringLiteral("overlayViewButton"), [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("overlay"))->currentText(), QStringLiteral("Turn Rotational Joint1"));
        const auto& strokes = Canvas().Graphics().strokes;
        EXPECT_TRUE(std::any_of(strokes.begin(), strokes.end(), [](const auto& stroke) { return stroke.pen == spark3d::drawing::Pen::Phantom; })) << "The sheet shows it while the panel is open";
        Accept(panel, {{"angle", 90.0}});
    });
    ASSERT_EQ(FindView(TheSheet(), top)->overlays.size(), 1U) << refusal;
    EXPECT_EQ(Lines(top).overlayError, "");
    EXPECT_TRUE(HasOverlay(top));
    EXPECT_GT(Lines(top).high.v - Lines(top).low.v, 110.0) << "The bar stands upright";
}

TEST_F(DrawingViewKindsTest, AutomaticCenterLinesHaveChoices) {
    const int top = AddTopView();
    ClickAndAccept(QStringLiteral("autoCentersButton"), {{"arcs", 1}, {"patterns", 1}, {"smallest", 8}, {"largest", 5}});
    EXPECT_NE(refusal.find("smaller than the smallest"), std::string::npos) << refusal;
    EXPECT_FALSE(FindView(TheSheet(), top)->centers.arcs);
    ClickAndAccept(QStringLiteral("autoCentersButton"), {{"arcs", 1}, {"patterns", 1}, {"smallest", 2}, {"largest", 50}});
    EXPECT_TRUE(FindView(TheSheet(), top)->centers.arcs) << refusal;
    EXPECT_TRUE(FindView(TheSheet(), top)->centers.patterns);
    EXPECT_EQ(FindView(TheSheet(), top)->centers.largest, 50.0);
    EXPECT_TRUE(FindView(TheSheet(), top)->centerMarks);
    ClickAndAccept(QStringLiteral("autoCentersButton"), {{"marks", 0}, {"lines", 0}, {"arcs", 0}, {"patterns", 0}});
    EXPECT_FALSE(FindView(TheSheet(), top)->centerMarks);
}

TEST_F(DrawingViewKindsTest, MenuOfAViewChangesIt) {
    AddFourViews();
    const auto views = TheSheet().views;
    const int front = views[0].id;
    const auto side = std::find_if(views.begin(), views.end(), [](const View& view) { return view.direction.u > 0.9; });
    ASSERT_NE(side, views.end());
    const int right = side->id;
    const auto on = [&](int view) { return At(view, Middle(view).u, Middle(view).v); };
    const bool hidden = side->hiddenLines;
    RightClick(on(right), QStringLiteral("Hidden Lines"));
    EXPECT_EQ(FindView(TheSheet(), right)->hiddenLines, !hidden);
    RightClick(on(right), QStringLiteral("Break Alignment"));
    EXPECT_TRUE(FindView(TheSheet(), right)->isFree);
    // Now it moves away from its line, and stays there.
    const double line = on(front).v;
    Drag(on(right), {on(right).u, on(right).v + 20.0});
    EXPECT_GT(on(right).v, line + 15.0);
    RightClick(on(right), QStringLiteral("Restore Alignment"));
    EXPECT_NEAR(on(right).v, line, 1.0e-6);
    RightClick(on(front));
    EXPECT_FALSE(offered.contains(QStringLiteral("Break Alignment")));
    RightClick(on(front), QStringLiteral("Section"));
    EXPECT_EQ(Canvas().CurrentTool(), Tool::Section);
    Canvas().SetTool(Tool::Select);
    Canvas().SelectItem(0);
    RightClick({2.0, 2.0}, QStringLiteral("Dimension"));
    EXPECT_EQ(Canvas().CurrentTool(), Tool::Dimension);
    EXPECT_TRUE(offered.contains(QStringLiteral("Base View...")));
}

TEST_F(DrawingViewKindsTest, TappedHolesHaveThreadLines) {
    const auto body = session.ListBodies().front().id;
    const auto faces = session.ListFaces(body);
    const auto highest = std::max_element(faces.begin(), faces.end(), [](const auto& a, const auto& b) { return a.info.centroid.z < b.info.centroid.z; });
    FeatureNode hole;
    hole.type = FeatureType::Hole;
    hole.targetBodyId = body;
    hole.targetFaceId = highest->id;
    hole.parameters = {{"diameter", 8.0}, {"depth", 15.0}, {"tapped", 1.0}, {"pitch", 1.25}, {"threadDepth", 12.0}};
    const auto made = session.AddFeature(hole);
    ASSERT_TRUE(made.ok) << made.error;
    workspace.RefreshFromDocument();

    const int top = AddTopView();
    EXPECT_FALSE(Lines(top).threadLines.empty());
    EXPECT_TRUE(FindView(TheSheet(), top)->threads);
    const Vec2 middle = Middle(top);
    const Vec2 on = At(top, middle.u + 15.0, middle.v + 10.0);
    RightClick(on, QStringLiteral("Thread Lines"));
    EXPECT_FALSE(FindView(TheSheet(), top)->threads);
    EXPECT_FALSE(offered.contains(QStringLiteral("Slanted Parts Turned Flat"))) << "This is no section";
    WithPanel([&]() { emit Canvas().EditRequested(top); },
              [&](QDialog& panel) {
                  auto* threads = panel.findChild<QCheckBox*>(QStringLiteral("threads"));
                  ASSERT_NE(threads, nullptr);
                  EXPECT_FALSE(threads->isChecked());
                  threads->setChecked(true);
                  Accept(panel, {});
              });
    EXPECT_TRUE(FindView(TheSheet(), top)->threads);
}

TEST_F(DrawingViewKindsTest, SlantedPartOfASectionCanStayAsSeen) {
    const int top = AddTopView();
    const Vec2 middle = Middle(top);
    Canvas().SelectItem(top); // Or else the first click chooses the view.
    Click(QStringLiteral("drawingSectionButton"));
    ClickAt(At(top, middle.u - 40, middle.v));
    ClickAt(At(top, middle.u, middle.v));
    ClickAt(At(top, middle.u + 40, middle.v + 30));
    ClickAt(At(top, middle.u, middle.v + 80));
    ASSERT_EQ(TheSheet().views.size(), 2U) << status;
    const int section = TheSheet().views.back().id;
    EXPECT_TRUE(FindView(TheSheet(), section)->cutUnfolds);
    const auto width = [&]() { return Lines(section).high.u - Lines(section).low.u; };
    const double flat = width();
    Edit(section, {{"method", 1}});
    EXPECT_FALSE(FindView(TheSheet(), section)->cutUnfolds);
    EXPECT_NEAR(width(), 60.0, 0.1);
    EXPECT_GT(flat, width() + 2.0);
    RightClick(At(section, Middle(section).u, Middle(section).v), QStringLiteral("Slanted Parts Turned Flat"));
    EXPECT_TRUE(FindView(TheSheet(), section)->cutUnfolds);
    EXPECT_NEAR(width(), flat, 1.0e-6);
}

TEST_F(DrawingViewKindsTest, AutomaticFillsASheet) {
    ClickAndUse(QStringLiteral("autoDrawingButton"), [&](QDialog& panel) { Accept(panel, {}); });
    ASSERT_EQ(TheSheet().views.size(), 3U) << refusal;
    EXPECT_EQ(TheSheet().dimensions.size(), 3U);
    // A second time, the sheet stays as it is.
    ClickAndUse(QStringLiteral("autoDrawingButton"), [&](QDialog& panel) { panel.reject(); });
    EXPECT_EQ(workspace.findChild<QTabBar*>(QStringLiteral("sheetTabs"))->count(), 1);
    ClickAndUse(QStringLiteral("autoDrawingButton"), [&](QDialog& panel) { Accept(panel, {{"dimensions", 0}}); });
    EXPECT_EQ(workspace.findChild<QTabBar*>(QStringLiteral("sheetTabs"))->count(), 2);
    EXPECT_EQ(TheSheet().views.size(), 3U);
    EXPECT_TRUE(TheSheet().dimensions.empty());
}

} // namespace
