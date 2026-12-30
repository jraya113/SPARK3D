// Press Pull
#include "desktop_test_fixture.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <vtkRenderWindow.h>

namespace {

using spark3d::viewport::ViewportWidget;
namespace param = spark3d::document::param;

class DesktopPressPullTest : public DesktopWorkspaceTest {
protected:
    static QString Facts(const QDialog& panel) { return panel.findChild<QLabel*>(QStringLiteral("facts"))->text(); }
    static QDoubleSpinBox* Box(const QDialog& panel, const char* name) { return panel.findChild<QDoubleSpinBox*>(QString::fromLatin1(name)); }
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
    double Volume(const std::string& body) const { return session.GetBodyVolume(body).value; }
};

TEST_F(DesktopPressPullTest, PullChangesTheSizeOfTheFeature) {
    const auto body = AddBox(60, 40, 20);
    auto* view = AttachView();
    Select(Face(body, {0, 0, 1}));
    ClickAndUse(QStringLiteral("pressPullButton"), [&](QDialog& panel) {
        EXPECT_NEAR(Box(panel, "newValue")->value(), 20.0, 1e-9);
        QTest::qWait(250); // The preview comes first.
        ASSERT_EQ(view->Handles().size(), 1U);
        EXPECT_NEAR(view->Handles()[0].origin.z, 20.0, 1e-6);
        emit view->HandleDragged("offset", 5.02, 0.1, true);
        EXPECT_NEAR(Box(panel, "newValue")->value(), 25.0, 1e-9) << "a round number";
        EXPECT_TRUE(Facts(panel).contains(QStringLiteral("size along Z"))) << Facts(panel).toStdString();
        Box(panel, "newValue")->setValue(28.0);
        EXPECT_NEAR(Box(panel, "offset")->value(), 8.0, 1e-9);
        Accept(panel);
    });
    EXPECT_EQ(session.ListFeatures().size(), 1U);
    EXPECT_NEAR(Volume(body), 60 * 40 * 28, 1e-3);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_NEAR(Volume(body), 60 * 40 * 20, 1e-3);
}

TEST_F(DesktopPressPullTest, PullCanBeANewStep) {
    const auto body = AddBox(60, 40, 20);
    Select(Face(body, {1, 0, 0}));
    ClickAndUse(QStringLiteral("pressPullButton"), [&](QDialog& panel) {
        panel.findChild<QComboBox*>(QStringLiteral("pullWay"))->setCurrentIndex(1);
        EXPECT_TRUE(Box(panel, "newValue")->isHidden());
        Accept(panel, {{"offset", -10}});
    });
    ExpectAdded(FeatureType::EditFaces, 2);
    EXPECT_NEAR(Volume(body), 50 * 40 * 20, 1e-3);
}

TEST_F(DesktopPressPullTest, NothingPulledIsNotAccepted) {
    const auto body = AddBox(60, 40, 20);
    auto* view = AttachView();
    Select(Face(body, {0, 0, 1}));
    ClickAndUse(QStringLiteral("pressPullButton"), [&](QDialog& panel) {
        panel.accept();
        EXPECT_FALSE(panel.isHidden());
        Box(panel, "offset")->setValue(-20.0);
        panel.accept();
        EXPECT_FALSE(panel.isHidden()) << "nothing would be left";
        panel.reject();
    });
    EXPECT_NEAR(Volume(body), 60 * 40 * 20, 1e-3);
    EXPECT_TRUE(view->Handles().empty()) << "the arrow is gone";
}

TEST_F(DesktopPressPullTest, EdgeIsRounded) {
    const auto body = AddBox(60, 40, 20);
    const auto edge = session.ListEdges(body).front();
    Select(edge.id);
    ClickAndUse(QStringLiteral("pressPullButton"), [&](QDialog& panel) { Accept(panel, {{"radius", 3}}); });
    ExpectAdded(FeatureType::Fillet, 2);
}

} // namespace
