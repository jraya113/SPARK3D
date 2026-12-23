// Placing and moving parts of an assembly with the mouse in the 3D view.
#include "desktop_test_fixture.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QMenu>
#include <QMouseEvent>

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
        file = folder.filePath(QStringLiteral("block.spark3d"));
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
            dialog->selectFile(file);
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
