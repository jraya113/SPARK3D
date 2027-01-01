// How a command goes on from step to step: the plane, the sketch, its areas, and the settings.
#include "desktop_test_fixture.hpp"
#include "sketch_canvas.hpp"
#include "sketch_model_fixture.hpp"
#include "spark3d/ui/desktop/marking_menu_widget.hpp"
#include "spark3d/viewport/model_scene.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QInputDialog>
#include <QKeyEvent>
#include <QResizeEvent>

#include <vtkGenericOpenGLRenderWindow.h>

namespace {

using spark3d::document::ExtrudeSide;
using spark3d::document::StandardPlane;
using spark3d::tests::Drawing;
using spark3d::ui::desktop::MarkingMenuWidget;
using spark3d::ui::desktop::SketchCanvas;
using spark3d::viewport::AreaItem;
using spark3d::viewport::ViewportWidget;
namespace param = spark3d::document::param;

class DesktopCommandTest : public DesktopWorkspaceTest {
protected:
    DesktopCommandTest() {
        workspace.resize(1360, 800);
        workspace.show();
        QApplication::processEvents();
    }

    std::string AddSketch(const Drawing& drawing) {
        FeatureNode f;
        f.type = FeatureType::Sketch;
        f.sketch = std::make_shared<const spark3d::document::SketchData>(drawing.Data());
        f.parameters = {{param::kPlane, static_cast<double>(StandardPlane::XY)}, {param::kOffset, 0.0}};
        const auto result = session.AddFeature(f);
        EXPECT_TRUE(result.ok) << result.error;
        workspace.RefreshFromDocument();
        return result.ok ? result.affectedFeatureIds.at(0) : std::string();
    }

    /// A view that never draws, so that these tests need no graphics driver.
    ViewportWidget* AttachView() {
        auto* view = new ViewportWidget;
        workspace.AttachViewport(view);
        view->hide();
        view->renderWindow()->SetSize(1000, 600);
        view->SyncDocument(session);
        view->FitAll();
        return view;
    }

    SketchCanvas* Canvas() { return workspace.findChild<SketchCanvas*>(QStringLiteral("sketchCanvas")); }

    void ClickRow(const std::string& name) {
        auto* row = Row(name);
        ASSERT_NE(row, nullptr) << name;
        emit row->treeWidget()->itemClicked(row, 0);
        QCoreApplication::processEvents();
    }

    void ClickAt(double u, double v) {
        QTest::mouseClick(Canvas(), Qt::LeftButton, {}, Canvas()->ToScreen({u, v}).toPoint());
    }

    /// Runs `step`, and then `use` with the panel that this opens in a moment.
    void ThenPanel(const std::function<void()>& step, const std::function<void(QDialog&)>& use) {
        bool saw = false;
        const std::function<void(int)> look = [&](int tries) {
            QTimer::singleShot(5, &workspace, [&, tries]() {
                if (auto* panel = OpenDialog()) {
                    saw = true;
                    use(*panel);
                } else if (tries > 0) {
                    look(tries - 1);
                }
            });
        };
        look(100);
        step();
        for (int i = 0; i < 100 && !saw; ++i) {
            QTest::qWait(5);
        }
        EXPECT_TRUE(saw) << status;
    }

    static double Value(const QDialog& panel, const char* name) {
        return panel.findChild<QDoubleSpinBox*>(QString::fromLatin1(name))->value();
    }
    static int Choice(const QDialog& panel, const char* name) {
        return panel.findChild<QComboBox*>(QString::fromLatin1(name))->currentIndex();
    }
    static void Press(const QDialog& panel, const char* name) {
        auto* button = panel.findChild<QToolButton*>(QString::fromLatin1(name));
        ASSERT_NE(button, nullptr) << name;
        button->click();
    }
};

TEST_F(DesktopCommandTest, ExtrudeInAnEmptyPartAsksForAPlaneAndGoesOnAfterTheSketch) {
    Run("model.extrude");
    EXPECT_NE(status.find("Extrude: click a flat face or a plane"), std::string::npos) << status;
    EXPECT_TRUE(Error().empty()) << Error();
    ClickRow("XY Plane");
    ASSERT_NE(Canvas(), nullptr);
    EXPECT_NE(status.find("Finish Sketch"), std::string::npos) << status;
    Canvas()->SetTool(SketchCanvas::Tool::Rect);
    ClickAt(0, 0);
    ClickAt(30, 20);
    ThenPanel([&]() { Click(QStringLiteral("sketch.finish")); },
              [&](QDialog& panel) {
                  EXPECT_EQ(panel.windowTitle(), QStringLiteral("Extrude"));
                  Accept(panel, {{"distance", 5}}); // The only area is taken without a click.
              });
    ExpectAdded(FeatureType::ExtrudeSketch, 2);
    EXPECT_GT(Volume(LastBody()), 100.0);
}

TEST_F(DesktopCommandTest, ASheetMetalFaceStartsWithItsSketch) {
    Click(QStringLiteral("sheetFaceButton"));
    ClickRow("XY Plane");
    ASSERT_NE(Canvas(), nullptr);
    Canvas()->SetTool(SketchCanvas::Tool::Rect);
    ClickAt(0, 0);
    ClickAt(30, 20);
    ThenPanel([&]() { Click(QStringLiteral("sketch.finish")); }, [&](QDialog& panel) { Accept(panel, {{"thickness", 1}}); });
    ExpectAdded(FeatureType::SheetMetalFace, 2);

    Click(QStringLiteral("sheetContourButton"));
    ClickRow("XY Plane");
    Canvas()->SetTool(SketchCanvas::Tool::Rect);
    ClickAt(0, 0);
    ClickAt(30, 20);
    Click(QStringLiteral("sketch.finish"));
    EXPECT_NE(Error().find("do not close"), std::string::npos) << Error();
    QTest::qWait(30);
    EXPECT_EQ(OpenDialog(), nullptr);
}

TEST_F(DesktopCommandTest, EscForgetsWhatTheSketchWasFor) {
    auto* view = AttachView();
    Click(QStringLiteral("revolveButton"));
    EXPECT_NE(status.find("Revolve"), std::string::npos) << status;
    QTest::keyClick(view, Qt::Key_Escape);
    Click(QStringLiteral("startSketchButton"));
    EXPECT_EQ(status.find("Revolve"), std::string::npos) << status;
    ClickRow("XY Plane");
    Canvas()->SetTool(SketchCanvas::Tool::Rect);
    ClickAt(5, 0);
    ClickAt(30, 20);
    Click(QStringLiteral("sketch.finish"));
    QTest::qWait(30);
    EXPECT_EQ(OpenDialog(), nullptr);
    EXPECT_EQ(session.ListFeatures().size(), 1u);
}

TEST_F(DesktopCommandTest, ABoxIsDrawnFromItsCenterAndThenGivenAHeight) {
    Click(QStringLiteral("boxButton"));
    ClickRow("XY Plane");
    ASSERT_NE(Canvas(), nullptr);
    EXPECT_EQ(Canvas()->CurrentTool(), SketchCanvas::Tool::RectCenter);
    ClickAt(0, 0);
    ThenPanel([&]() { ClickAt(20, 10); }, [&](QDialog& panel) { Accept(panel, {{"distance", 15}}); });
    ExpectAdded(FeatureType::ExtrudeSketch, 2);
    const auto bounds = session.GetBodyBoundingBox(LastBody()).value;
    EXPECT_NEAR(bounds.min.x, -bounds.max.x, 1.0e-6);
    EXPECT_NEAR(bounds.max.x, 20.0, 0.5); // As close as a pixel of the screen
    EXPECT_NEAR(bounds.max.z, 15.0, 1.0e-6);
}

TEST_F(DesktopCommandTest, ACanceledBoxLeavesNoSketch) {
    Click(QStringLiteral("boxButton"));
    ClickRow("XY Plane");
    ASSERT_NE(Canvas(), nullptr);
    ClickAt(0, 0);
    ThenPanel([&]() { ClickAt(20, 10); }, [&](QDialog& panel) { panel.reject(); });
    QTest::qWait(30);
    EXPECT_TRUE(session.ListFeatures().empty());
}

TEST_F(DesktopCommandTest, ACylinderStandsOnTheSelectedFace) {
    const auto box = AddBox(60, 60, 20);
    Select(Face(box, up));
    Click(QStringLiteral("cylinderButton"));
    ASSERT_NE(Canvas(), nullptr);
    EXPECT_EQ(Canvas()->CurrentTool(), SketchCanvas::Tool::Circle);
    ClickAt(0, 0);
    ThenPanel([&]() { ClickAt(10, 0); }, [&](QDialog& panel) {
        EXPECT_EQ(Choice(panel, "operation"), 1); // It joins the body that it stands on.
        Accept(panel, {{"distance", 10}});
    });
    ExpectAdded(FeatureType::ExtrudeSketch, 3);
    EXPECT_EQ(session.ListBodies().size(), 1u);
    EXPECT_NEAR(session.GetBodyBoundingBox(box).value.max.z, 30.0, 1.0e-6);
}

TEST_F(DesktopCommandTest, AreasAreChosenByClicking) {
    const auto sketch = AddSketch(Drawing().Rect({0, 0}, {40, 20}).Circle({10, 10}, 4).Circle({30, 10}, 4));
    const auto areas = spark3d::document::AreasOf(*session.GetFeature(sketch)->sketch, session.GetFeature(sketch)->plane);
    ASSERT_TRUE(areas);
    ASSERT_EQ(areas.value.size(), 3u);
    int plate = 0;
    for (int i = 1; i < 3; ++i) {
        if (areas.value[static_cast<std::size_t>(i)].size > areas.value[static_cast<std::size_t>(plate)].size) {
            plate = i;
        }
    }
    const double hole = 3.14159265358979 * 16.0;
    ClickAndUse(QStringLiteral("extrudeButton"), [&](QDialog& panel) {
        auto* ok = panel.findChild<QPushButton*>(QStringLiteral("okButton"));
        EXPECT_FALSE(ok->isEnabled()); // Which of the three?
        workspace.Select(AreaItem(sketch, plate), false);
        EXPECT_TRUE(ok->isEnabled());
        workspace.Select(AreaItem(sketch, plate == 0 ? 1 : 0), true);
        EXPECT_EQ(panel.findChild<QToolButton*>(QStringLiteral("profiles"))->text(), QStringLiteral("2 profiles"));
        Accept(panel, {{"distance", 10}});
    });
    ExpectAdded(FeatureType::ExtrudeSketch, 2);
    EXPECT_NEAR(Volume(LastBody()), 10.0 * (800.0 - hole), 1.0e-3);

    // The panel knows them again, and a change of the height leaves them alone.
    QTimer::singleShot(0, [&]() {
        auto* panel = OpenDialog();
        ASSERT_NE(panel, nullptr) << status;
        EXPECT_EQ(panel->findChild<QToolButton*>(QStringLiteral("profiles"))->text(), QStringLiteral("2 profiles"));
        Accept(*panel, {{"distance", 20}});
    });
    auto* row = Row(session.ListFeatures().back().name);
    ASSERT_NE(row, nullptr);
    emit row->treeWidget()->itemDoubleClicked(row, 0);
    EXPECT_NEAR(Volume(LastBody()), 20.0 * (800.0 - hole), 1.0e-3);
}

TEST_F(DesktopCommandTest, ChoicesAreIconsThatFollowTheirList) {
    AddSketch(Drawing().Rect({0, 0}, {20, 10}));
    ClickAndUse(QStringLiteral("extrudeButton"), [&](QDialog& panel) {
        EXPECT_TRUE(panel.findChild<QComboBox*>(QStringLiteral("side"))->isHidden());
        EXPECT_TRUE(panel.findChild<QToolButton*>(QStringLiteral("side.0"))->isChecked());
        EXPECT_FALSE(panel.findChild<QToolButton*>(QStringLiteral("side.3"))->toolTip().isEmpty());
        EXPECT_TRUE(panel.findChild<QDoubleSpinBox*>(QStringLiteral("distance2"))->isHidden());
        Press(panel, "side.3");
        EXPECT_EQ(Choice(panel, "side"), 3);
        EXPECT_FALSE(panel.findChild<QDoubleSpinBox*>(QStringLiteral("distance2"))->isHidden());
        Accept(panel, {{"distance", 4}, {"distance2", 6}});
    });
    ExpectAdded(FeatureType::ExtrudeSketch, 2);
    EXPECT_NEAR(Volume(LastBody()), 2000.0, 1.0e-6);
}

TEST_F(DesktopCommandTest, DraggingTheArrowSetsTheDistanceAndTurnsAJoinIntoACut) {
    const auto box = AddBox(60, 60, 20);
    auto* view = AttachView();
    Select(Face(box, up));
    Click(QStringLiteral("startSketchButton"));
    Canvas()->SetTool(SketchCanvas::Tool::Circle);
    ClickAt(0, 0);
    ClickAt(10, 0);
    Click(QStringLiteral("sketch.finish"));
    view->FinishTurn();
    ClickAndUse(QStringLiteral("extrudeButton"), [&](QDialog& panel) {
        QTest::qWait(250); // The preview comes first.
        auto* beside = workspace.findChild<QDoubleSpinBox*>(QStringLiteral("handleValue"));
        if (view->Handles().size() != 1 || !beside) {
            ADD_FAILURE() << "no arrow, " << status;
            panel.reject();
            return;
        }
        EXPECT_NEAR(view->Handles()[0].origin.z, 20.0, 1.0e-6);
        EXPECT_NEAR(view->Handles()[0].direction.z, 1.0, 1.0e-6);
        EXPECT_DOUBLE_EQ(beside->value(), Value(panel, "distance"));
        EXPECT_EQ(Choice(panel, "operation"), 1);

        emit view->HandleDragged("distance", 12.03, 0.1, false);
        EXPECT_DOUBLE_EQ(Value(panel, "distance"), 12.0);
        EXPECT_DOUBLE_EQ(beside->value(), 12.0);
        emit view->HandleDragged("distance", -7.04, 0.1, true);
        EXPECT_DOUBLE_EQ(Value(panel, "distance"), 7.0);
        EXPECT_EQ(Choice(panel, "side"), static_cast<int>(ExtrudeSide::AgainstNormal));
        EXPECT_EQ(Choice(panel, "operation"), 2);

        // Digits go to the box beside the arrow, and to the panel from there.
        beside->setValue(5.0);
        EXPECT_DOUBLE_EQ(Value(panel, "distance"), 5.0);

        // A result that the user has chosen stays.
        Press(panel, "operation.0");
        emit view->HandleDragged("distance", 8.0, 0.1, true);
        EXPECT_EQ(Choice(panel, "operation"), 0);
        Press(panel, "operation.2");
        emit view->HandleDragged("distance", -5.0, 0.1, true);
        Accept(panel);
    });
    ExpectAdded(FeatureType::ExtrudeSketch, 3);
    EXPECT_LT(Volume(box), 72000.0);
    EXPECT_TRUE(view->Handles().empty());
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    EXPECT_EQ(workspace.findChild<QDoubleSpinBox*>(QStringLiteral("handleValue")), nullptr);
}

TEST_F(DesktopCommandTest, TheValueBesideAnArrowFollowsWhenTheViewChangesItsSize) {
    AddSketch(Drawing().Rect({0, 0}, {20, 10}));
    auto* view = AttachView();
    ClickAndUse(QStringLiteral("extrudeButton"), [&](QDialog& panel) {
        QTest::qWait(250); // The preview comes first.
        const auto* beside = workspace.findChild<QDoubleSpinBox*>(QStringLiteral("handleValue"));
        if (!beside) {
            ADD_FAILURE() << "no arrow, " << status;
            panel.reject();
            return;
        }
        const auto away = [&]() { return beside->pos() - view->mapTo(beside->parentWidget(), view->HandlePoint("distance")->toPoint()); };
        const auto resize = [&](const QSize& to) {
            QResizeEvent resized(to, view->size());
            view->resize(to);
            QCoreApplication::sendEvent(view, &resized); // A hidden view hears of its size only when it is shown.
            view->renderWindow()->SetSize(to.width(), to.height()); // The view does this itself only with a graphics driver.
        };
        resize({1000, 600});
        QCoreApplication::processEvents();
        const QPoint before = away();
        resize({700, 600});
        EXPECT_NE(away(), before) << "the arrow has moved";
        QCoreApplication::processEvents();
        EXPECT_EQ(away(), before);
        panel.reject();
    });
}

TEST_F(DesktopCommandTest, TheMenuOfAPanelHasItsOptions) {
    AddSketch(Drawing().Rect({0, 0}, {20, 10}));
    ClickAndUse(QStringLiteral("extrudeButton"), [&](QDialog& panel) {
        Run("panel.choice:side:2");
        EXPECT_EQ(Choice(panel, "side"), 2);
        Run("panel.ok");
        EXPECT_EQ(panel.result(), QDialog::Accepted);
    });
    ExpectAdded(FeatureType::ExtrudeSketch, 2);
    EXPECT_NEAR(session.GetBodyBoundingBox(LastBody()).value.min.z, -5.0, 1.0e-6);
    Run("panel.ok"); // Without a panel it does nothing.
    EXPECT_EQ(session.ListFeatures().size(), 2u);
}

TEST_F(DesktopCommandTest, SettingsAreKeptAsPresets) {
    const auto box = AddBox(40, 40, 20);
    Select(Face(box, up));
    ClickAndUse(QStringLiteral("holeButton"), [&](QDialog& panel) {
        auto* list = panel.findChild<QComboBox*>(QStringLiteral("preset"));
        ASSERT_NE(list, nullptr);
        panel.findChild<QDoubleSpinBox*>(QStringLiteral("diameter"))->setValue(9.0);
        Press(panel, "type.1");
        QTimer::singleShot(0, [&]() {
            auto* ask = qobject_cast<QInputDialog*>(QApplication::activeModalWidget());
            ASSERT_NE(ask, nullptr);
            ask->setTextValue(QStringLiteral("Wide"));
            ask->accept();
        });
        Press(panel, "savePreset");
        EXPECT_EQ(list->currentText(), QStringLiteral("Wide"));
        Accept(panel, {{"diameter", 4}, {"type", 0}});
    });
    ExpectAdded(FeatureType::Hole, 2);
    ASSERT_TRUE(session.Undo().ok);
    workspace.RefreshFromDocument();
    Select(Face(box, up));
    ClickAndUse(QStringLiteral("holeButton"), [&](QDialog& panel) {
        auto* list = panel.findChild<QComboBox*>(QStringLiteral("preset"));
        const auto use = [&](const char* name) {
            list->setCurrentIndex(list->findText(QString::fromLatin1(name)));
            emit list->activated(list->currentIndex());
        };
        use("Last Used");
        EXPECT_DOUBLE_EQ(Value(panel, "diameter"), 4.0);
        EXPECT_EQ(Choice(panel, "type"), 0);
        use("Wide");
        EXPECT_DOUBLE_EQ(Value(panel, "diameter"), 9.0);
        EXPECT_EQ(Choice(panel, "type"), 1);
        Press(panel, "removePreset");
        EXPECT_EQ(list->findText(QStringLiteral("Wide")), -1);
        panel.reject();
    });
}

TEST(MarkingMenuEntriesTest, PicksAnEntryAndLeavesEmptyPlacesAlone) {
    MarkingMenuWidget menu;
    QString picked;
    QObject::connect(&menu, &MarkingMenuWidget::CommandTriggered, [&](const QString& id) { picked = id; });
    std::array<MarkingMenuWidget::Entry, 8> around;
    around[2] = {QStringLiteral("panel.ok"), QStringLiteral("OK"), QStringLiteral("ok")};
    const auto pick = [&](const QPoint& from) {
        picked.clear();
        menu.ShowEntries({400, 400}, around, {});
        QTest::mouseMove(&menu, menu.Center() + from);
        QTest::mouseClick(&menu, Qt::LeftButton, {}, menu.Center() + from);
        menu.close();
        return picked;
    };
    EXPECT_EQ(pick({70, 0}), QStringLiteral("panel.ok"));
    EXPECT_EQ(pick({-70, 0}), QString());
}

} // namespace
