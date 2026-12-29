// Placing and moving parts of an assembly with the mouse in the 3D view.
#include "desktop_test_fixture.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QDialogButtonBox>
#include <QMenu>
#include <QMouseEvent>
#include <QTreeWidget>

#include <cmath>
#include <memory>

namespace {

class DesktopPartToolsTest : public DesktopWorkspaceTest {
protected:
    void SetUp() override {
        DocumentSession part;
        FeatureNode f;
        f.type = FeatureType::Box;
        f.parameters = {{"dx", 40}, {"dy", 30}, {"dz", 10}};
        ASSERT_TRUE(part.AddFeature(f).ok);
        file = folder.filePath(QStringLiteral("block.SPARK"));
        ASSERT_TRUE(spark3d::document::SaveDocument(part.ExportState(), file.toStdString()).ok);

        view = std::make_unique<spark3d::viewport::ViewportWidget>();
        workspace.AttachViewport(view.get());
        workspace.resize(1200, 800);
        workspace.show();
        ASSERT_TRUE(QTest::qWaitForWindowExposed(&workspace));
        QObject::connect(&workspace, &DesktopWorkspace::DocumentMutated, view.get(), [this]() { view->SyncDocument(session); });
        view->SetStandardView(spark3d::viewport::StandardView::Top);
        QTest::qWait(50);
    }
    void TearDown() override {
        workspace.AttachViewport(nullptr);
        view.reset();
    }

    void StartPlacing() {
        QTimer::singleShot(0, [this]() {
            auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            ASSERT_NE(dialog, nullptr) << status;
            NameFile(*dialog, file);
            static_cast<QDialog*>(dialog)->accept();
        });
        Click(QStringLiteral("placeButton"));
        EXPECT_NE(status.find("Click to place"), std::string::npos) << status;
    }
    static void Move(QWidget* on, const QPointF& to, Qt::MouseButtons held = {}) {
        QMouseEvent move(QEvent::MouseMove, to, on->mapToGlobal(to), Qt::NoButton, held, {});
        QApplication::sendEvent(on, &move);
    }
    void Tap(const QPoint& at) {
        Move(view.get(), at);
        QTest::mouseClick(view.get(), Qt::LeftButton, {}, at);
    }
    static void Drag(QWidget* on, const QPoint& from, const QPoint& by) {
        QTest::mousePress(on, Qt::LeftButton, {}, from);
        for (int i = 1; i <= 4; ++i) {
            Move(on, from + by * i / 4, Qt::LeftButton);
        }
        QTest::mouseRelease(on, Qt::LeftButton, {}, from + by);
    }
    QPoint Find(const std::string& body) {
        for (int y = 5; y < view->height(); y += 10) {
            for (int x = 5; x < view->width(); x += 10) {
                if (view->ItemAt(x, y, spark3d::viewport::SelectionFilter::Bodies).bodyId == body) {
                    return {x + 5, y + 5};
                }
            }
        }
        ADD_FAILURE() << body << " is not in view";
        return {};
    }
    QPoint Middle() const { return {view->width() / 2, view->height() / 2}; }
    std::vector<FeatureNode> Parts() {
        auto features = session.ListFeatures();
        std::erase_if(features, [](const auto& f) { return f.type != FeatureType::Component; });
        return features;
    }
    /// Two blocks beside each other, the first one grounded and the second held flush with it.
    void PlaceHeldPair() {
        const auto part = spark3d::document::ComponentLibrary().Load(file.toStdString());
        for (int i = 0; i < 2; ++i) {
            FeatureNode f;
            f.type = FeatureType::Component;
            f.componentFile = file.toStdString();
            f.component = part;
            f.plane.origin = {60.0 * i, 0.0, 0.0};
            f.parameters = {{"grounded", i == 0 ? 1.0 : 0.0}};
            ASSERT_TRUE(session.AddFeature(f).ok);
        }
        FeatureNode flush;
        flush.type = FeatureType::Constraint;
        flush.name = "Flush1";
        flush.parameters = {{"kind", static_cast<double>(spark3d::document::ConstraintKind::Flush)}};
        flush.targetBodyId = "body_1";
        flush.targetFaceId = Top("body_1");
        flush.toolBodyId = "body_2";
        flush.toolFaceId = Top("body_2");
        const auto added = session.AddFeature(flush);
        ASSERT_TRUE(added.ok) << added.error;
        workspace.RefreshFromDocument();
        view->SyncDocument(session);
        view->FitAll();
        QTest::qWait(50);
    }
    std::string Top(const std::string& body) {
        for (const auto& face : session.ListFaces(body)) {
            if (face.info.normal.z > 0.99) {
                return face.id;
            }
        }
        return {};
    }

    QString file;
    std::unique_ptr<spark3d::viewport::ViewportWidget> view;
};

TEST(ViewportPointTest, APixelHasItsPointBeforeTheViewIsDrawn) {
    spark3d::viewport::ViewportWidget view; // Never shown, so nothing has set the size of the picture yet
    view.resize(800, 600);
    view.SetStandardView(spark3d::viewport::StandardView::Top);
    const auto left = view.PointAtDepthOf({300.0, 300.0}, {});
    const auto right = view.PointAtDepthOf({500.0, 300.0}, {});
    EXPECT_GT(right.x, left.x + 0.01);
    EXPECT_NEAR(right.y, left.y, 1.0e-6);
}

TEST_F(DesktopPartToolsTest, EachClickPlacesOneMorePart) {
    StartPlacing();
    Tap(Middle());
    Tap(Middle() + QPoint(150, 0));
    ASSERT_EQ(Parts().size(), 2U) << status;
    EXPECT_GT(Parts()[1].plane.origin.x, Parts()[0].plane.origin.x + 1.0);
    EXPECT_NEAR(Parts()[1].plane.origin.y, Parts()[0].plane.origin.y, 1.0);
    EXPECT_EQ(Parts()[1].parameters.at("grounded"), 0.0);
    QTest::keyClick(view.get(), Qt::Key_Escape);
    Tap(Middle() + QPoint(0, 150));
    EXPECT_EQ(Parts().size(), 2U);
    Run("edit.undo"); // Each part is one step.
    EXPECT_EQ(Parts().size(), 1U);
}

TEST_F(DesktopPartToolsTest, TheHangingPartIsTurnedAndGroundedFromItsMenu) {
    StartPlacing();
    const auto choose = [&](const QString& text) {
        QTest::mouseClick(view.get(), Qt::RightButton, {}, Middle());
        auto* menu = view->findChild<QMenu*>(QStringLiteral("placeMenu"));
        ASSERT_NE(menu, nullptr);
        for (auto* action : menu->actions()) {
            if (action->text() == text) {
                action->trigger();
            }
        }
        menu->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    };
    choose(QStringLiteral("Rotate Z 90°"));
    Tap(Middle());
    ASSERT_EQ(Parts().size(), 1U) << status;
    EXPECT_NEAR(Parts()[0].plane.xDir.y, 1.0, 1e-9);
    choose(QStringLiteral("Place Grounded at Origin"));
    ASSERT_EQ(Parts().size(), 2U) << status;
    EXPECT_EQ(Parts()[1].parameters.at("grounded"), 1.0);
    EXPECT_NEAR(Parts()[1].plane.origin.x, 0.0, 1e-9);
    choose(QStringLiteral("OK"));
    Tap(Middle());
    EXPECT_EQ(Parts().size(), 2U);
}

TEST_F(DesktopPartToolsTest, AHeldPartIsMovedAwayUntilTheNextUpdate) {
    PlaceHeldPair();
    const auto before = session.ContentId();
    Click(QStringLiteral("freeMoveButton"));
    const QPoint from = Find("body_2");
    Drag(view.get(), from, {0, 200});
    EXPECT_EQ(session.ContentId(), before); // It is only drawn there.
    EXPECT_EQ(view->ItemAt(from.x(), from.y() + 200, spark3d::viewport::SelectionFilter::Bodies).bodyId, "body_2");
    QTest::keyClick(view.get(), Qt::Key_Escape);
    Run("asm.update");
    EXPECT_NE(view->ItemAt(from.x(), from.y() + 200, spark3d::viewport::SelectionFilter::Bodies).bodyId, "body_2");
    EXPECT_EQ(view->ItemAt(from.x(), from.y(), spark3d::viewport::SelectionFilter::Bodies).bodyId, "body_2");
}

TEST_F(DesktopPartToolsTest, AnOptionKeepsPartsFromBeingDragged) {
    PlaceHeldPair();
    const auto choose = [this](bool drag) {
        QTimer::singleShot(0, [drag]() {
            auto* window = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            ASSERT_NE(window, nullptr);
            window->findChild<QCheckBox*>(QStringLiteral("dragParts"))->setChecked(drag);
            window->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        });
        Click(QStringLiteral("optionsButton"));
    };
    EXPECT_TRUE(view->BodiesDraggable());
    choose(false);
    EXPECT_FALSE(view->BodiesDraggable());
    // Free Move drags them all the same, while it runs.
    Click(QStringLiteral("freeMoveButton"));
    EXPECT_TRUE(view->BodiesDraggable());
    QTest::keyClick(view.get(), Qt::Key_Escape);
    EXPECT_FALSE(view->BodiesDraggable());
    choose(true);
    EXPECT_TRUE(view->BodiesDraggable());
}

TEST_F(DesktopPartToolsTest, AFreePartStaysWhereItIsTurned) {
    PlaceHeldPair();
    ASSERT_TRUE(session.RemoveFeature(session.ListFeatures().back().id).ok);
    workspace.RefreshFromDocument();
    view->SyncDocument(session);
    Click(QStringLiteral("freeRotateButton"));
    Tap(Find("body_2"));
    auto* ring = view->findChild<QWidget*>(QStringLiteral("turnRing"));
    ASSERT_NE(ring, nullptr);
    // On the ring, the part turns in the plane of the screen.
    const QPoint middle(ring->width() / 2, ring->height() / 2);
    const int radius = ring->width() / 2 - 16;
    Drag(ring, middle + QPoint(radius * 7 / 10, radius * 7 / 10), {0, -radius * 14 / 10});
    const auto turned = Parts()[1].plane;
    EXPECT_NEAR(turned.normal.z, 1.0, 1e-6) << status;
    EXPECT_NEAR(turned.xDir.y, 1.0, 0.05);
    QTest::keyClick(view.get(), Qt::Key_Escape);
    EXPECT_FALSE(ring->isVisible());
}

/// Assemble, and a click near the middle of the top of each block
TEST_F(DesktopPartToolsTest, AssembleHoldsTwoPartsWithTwoClicks) {
    PlaceHeldPair();
    ASSERT_TRUE(session.RemoveFeature(session.ListFeatures().back().id).ok);
    workspace.RefreshFromDocument();
    view->SyncDocument(session);
    const QPoint one = Find("body_1") + QPoint(15, 15);
    const QPoint two = Find("body_2") + QPoint(15, 15);
    Click(QStringLiteral("assembleButton"));
    auto* box = workspace.findChild<QWidget*>(QStringLiteral("assembleBox"));
    ASSERT_NE(box, nullptr);
    EXPECT_FALSE(box->isVisible());
    Tap(two);
    Tap(one);
    EXPECT_TRUE(box->isVisible());
    ASSERT_EQ(session.ListFeatures().size(), 3U) << status;
    EXPECT_EQ(session.ListFeatures().back().name, "Flush1");
    EXPECT_NEAR(session.ListBodies()[1].bounds.max.z, 10.0, 1e-3);

    box->findChild<QDoubleSpinBox*>(QStringLiteral("assembleOffset"))->setValue(5.0);
    ASSERT_EQ(session.ListFeatures().size(), 3U) << status; // It is changed, not added again.
    EXPECT_NEAR(std::abs(session.ListBodies()[1].bounds.max.z - 10.0), 5.0, 1e-3);

    auto* type = box->findChild<QComboBox*>(QStringLiteral("assembleType"));
    type->setCurrentIndex(type->findData(static_cast<int>(spark3d::document::ConstraintKind::Mate)));
    emit type->activated(type->currentIndex());
    ASSERT_EQ(session.ListFeatures().size(), 3U) << status;
    EXPECT_EQ(session.ListFeatures().back().name, "Mate1");

    QTest::keyClick(view.get(), Qt::Key_Escape); // Takes the open pair back.
    EXPECT_EQ(session.ListFeatures().size(), 2U);
    EXPECT_FALSE(box->isVisible());

    Click(QStringLiteral("assembleButton"));
    Tap(Find("body_2") + QPoint(15, 15));
    Tap(Find("body_1") + QPoint(15, 15));
    QTest::keyClick(view.get(), Qt::Key_Return); // Keeps it.
    EXPECT_EQ(session.ListFeatures().size(), 3U) << status;
    EXPECT_FALSE(box->isVisible());
}

TEST_F(DesktopPartToolsTest, AJointTakesTheCornerNearestToTheClick) {
    PlaceHeldPair();
    const QPoint corner = Find("body_1") + QPoint(8, 8); // Of the top left
    ClickAndUse(QStringLiteral("jointButton"), [&](QDialog& panel) {
        panel.findChild<QToolButton*>(QStringLiteral("first"))->click();
        Move(view.get(), corner);
        QWidget* mark = nullptr; // A busy computer takes its time.
        EXPECT_TRUE(QTest::qWaitFor([&]() {
            mark = workspace.findChild<QWidget*>(QStringLiteral("snapMark"));
            return mark && mark->isVisible();
        }, 10000));
        if (!mark) {
            return panel.reject();
        }
        Tap(corner);
        const auto* pick = panel.findChild<QToolButton*>(QStringLiteral("first"));
        EXPECT_TRUE(pick->text().contains(QStringLiteral("Corner"))) << pick->text().toStdString();
        Move(view.get(), QPoint(2, 2));
        EXPECT_TRUE(QTest::qWaitFor([&]() { return !mark->isVisible(); }, 10000));
        panel.reject();
    });
}

TEST_F(DesktopPartToolsTest, SymmetryTakesAPlaneOfTheBrowser) {
    PlaceHeldPair();
    ASSERT_TRUE(session.RemoveFeature(session.ListFeatures().back().id).ok);
    workspace.RefreshFromDocument();
    view->SyncDocument(session);
    const auto side = [&](const std::string& body, double x) {
        for (const auto& face : session.ListFaces(body)) {
            if (face.info.normal.x * x > 0.99) {
                return face.id;
            }
        }
        return std::string();
    };
    auto* tree = workspace.findChild<QTreeWidget*>(QStringLiteral("modelBrowser"));
    ASSERT_NE(tree, nullptr);
    const auto row = [&](const QString& name, int which) {
        const auto found = tree->findItems(name, Qt::MatchExactly | Qt::MatchRecursive);
        return found.size() > which ? found[which] : nullptr;
    };
    ClickAndUse(QStringLiteral("constrainButton"), [&](QDialog& panel) {
        auto* type = panel.findChild<QComboBox*>(QStringLiteral("type"));
        auto* middle = panel.findChild<QToolButton*>(QStringLiteral("middle"));
        ASSERT_NE(middle, nullptr);
        EXPECT_TRUE(middle->isHidden());
        type->setCurrentIndex(type->findData(static_cast<int>(spark3d::document::ConstraintKind::Symmetry)));
        EXPECT_FALSE(middle->isHidden());
        panel.findChild<QToolButton*>(QStringLiteral("first"))->click();
        Select(side("body_1", 1.0));
        panel.findChild<QToolButton*>(QStringLiteral("second"))->click();
        Select(side("body_2", -1.0));
        middle->click();
        ASSERT_NE(row(QStringLiteral("YZ Plane"), 0), nullptr);
        emit tree->itemClicked(row(QStringLiteral("YZ Plane"), 0), 0);
        EXPECT_TRUE(middle->text().contains(QStringLiteral("YZ Plane"))) << middle->text().toStdString();
        Accept(panel);
    });
    EXPECT_EQ(Error(), "");
    ASSERT_EQ(session.ListFeatures().size(), 3U);
    // The right side of the first block is at x = 40, so the left side of the second one is at -40.
    EXPECT_NEAR(session.ListBodies()[1].bounds.min.x, -40.0, 1e-3);
}

TEST_F(DesktopPartToolsTest, DriveRunsThroughTheValuesAndKeepsTheLastOne) {
    PlaceHeldPair();
    const QString flush = QString::fromStdString(session.ListFeatures().back().id);
    auto* tree = workspace.findChild<QTreeWidget*>(QStringLiteral("modelBrowser"));
    const auto drive = [&](const std::function<void(QDialog&)>& use) {
        const auto rows = tree->findItems(QStringLiteral("Flush"), Qt::MatchStartsWith | Qt::MatchRecursive);
        ASSERT_FALSE(rows.isEmpty());
        for (auto* above = rows[0]->parent(); above; above = above->parent()) {
            above->setExpanded(true);
        }
        tree->scrollToItem(rows[0]);
        bool found = false;
        QTimer::singleShot(0, [&]() {
            auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
            ASSERT_NE(menu, nullptr);
            for (auto* action : menu->actions()) {
                if (action->text() == QStringLiteral("Drive...")) {
                    found = true;
                    QTimer::singleShot(0, [&]() {
                        auto* panel = OpenDialog();
                        ASSERT_NE(panel, nullptr);
                        use(*panel);
                    });
                    menu->close();
                    action->trigger();
                    return;
                }
            }
            menu->close();
        });
        emit tree->customContextMenuRequested(tree->visualItemRect(rows[0]).center());
        EXPECT_TRUE(found);
    };
    const auto offset = [&]() { return session.GetFeature(flush.toStdString())->parameters["offset"]; };
    const auto run = [&](QDialog& panel) {
        panel.findChild<QDoubleSpinBox*>(QStringLiteral("end"))->setValue(4.0);
        panel.findChild<QDoubleSpinBox*>(QStringLiteral("step"))->setValue(1.0);
        panel.findChild<QToolButton*>(QStringLiteral("drivePlay"))->click();
        auto* now = panel.findChild<QDoubleSpinBox*>(QStringLiteral("now"));
        EXPECT_TRUE(QTest::qWaitFor([&]() { return std::abs(now->value() - 4.0) < 1e-6; }, 5000)) << now->value();
        panel.findChild<QToolButton*>(QStringLiteral("driveStepBack"))->click();
        EXPECT_NEAR(now->value(), 3.0, 1e-6);
    };
    const auto before = session.ContentId();
    drive([&](QDialog& panel) {
        run(panel);
        panel.reject();
    });
    EXPECT_EQ(session.ContentId(), before);
    drive([&](QDialog& panel) {
        run(panel);
        panel.accept();
    });
    EXPECT_NEAR(offset(), 3.0, 1e-6) << status;
}

TEST_F(DesktopPartToolsTest, SignsShowWhatHoldsTheParts) {
    PlaceHeldPair();
    const auto marks = [&]() {
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        return workspace.findChildren<QToolButton*>(QStringLiteral("relationMark"));
    };
    EXPECT_TRUE(marks().isEmpty());
    Click(QStringLiteral("showRelationsButton"));
    ASSERT_EQ(marks().size(), 1);
    EXPECT_TRUE(marks()[0]->isVisible());
    EXPECT_TRUE(marks()[0]->toolTip().startsWith(QStringLiteral("Flush1"))) << marks()[0]->toolTip().toStdString();
    QTest::mouseClick(marks()[0], Qt::LeftButton);
    EXPECT_EQ(view->SelectedItems().size(), 2U);

    Click(QStringLiteral("showSickButton"));
    EXPECT_TRUE(marks().isEmpty());
    EXPECT_NE(status.find("No constraint"), std::string::npos) << status;
    Click(QStringLiteral("showRelationsButton")); // Of the selected parts
    EXPECT_EQ(marks().size(), 1);
    ASSERT_TRUE(session.RemoveFeature(session.ListFeatures().back().id).ok);
    workspace.RefreshFromDocument();
    EXPECT_TRUE(marks().isEmpty());
    Click(QStringLiteral("hideRelationsButton"));
}

TEST_F(DesktopPartToolsTest, ArrowsShowTheDegreesOfFreedom) {
    PlaceHeldPair();
    EXPECT_EQ(workspace.findChild<QWidget*>(QStringLiteral("freedomArrows")), nullptr);
    Click(QStringLiteral("freedomButton"));
    auto* arrows = workspace.findChild<QWidget*>(QStringLiteral("freedomArrows"));
    ASSERT_NE(arrows, nullptr) << status;
    EXPECT_TRUE(arrows->isVisible());
    Click(QStringLiteral("freedomButton"));
    EXPECT_FALSE(arrows->isVisible());
}

TEST_F(DesktopPartToolsTest, GridSnapMovesInSteps) {
    PlaceHeldPair();
    view->SetSelection({SelectionKind::Body, "body_2", {}, -1, "body_2"});
    ClickAndUse(QStringLiteral("gridSnapButton"), [&](QDialog& panel) {
        auto* step = panel.findChild<QDoubleSpinBox*>(QStringLiteral("lengthStep"));
        ASSERT_NE(step, nullptr);
        EXPECT_GT(step->value(), 0.0);
        panel.reject();
    });
}

} // namespace
