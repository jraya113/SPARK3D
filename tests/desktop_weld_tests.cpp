// The commands Weld and Weld All Joints.
#include "desktop_test_fixture.hpp"
#include "spark3d/document/welds.hpp"
#include "spark3d/ui/sheets/drawn_document.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QTabWidget>
#include <QTest>
#include <QTimer>
#include <QToolButton>

#include <algorithm>

namespace {

namespace param = spark3d::document::param;
using spark3d::document::WeldKind;

class DesktopWeldTest : public DesktopWorkspaceTest {
protected:
    static QString Facts(const QDialog& panel) { return panel.findChild<QLabel*>(QStringLiteral("facts"))->text(); }
};

TEST_F(DesktopWeldTest, TwoFacesBecomeAWeldWithItsFacts) {
    const auto plate = AddBox(200, 200, 10);
    const auto post = AddBox(50, 50, 80, {60, 60, 10});
    Select(Face(post, {1, 0, 0}));
    ClickAndUse(QStringLiteral("weldButton"), [&](QDialog& panel) {
        panel.findChild<QToolButton*>(QStringLiteral("otherFace"))->click();
        Select(Face(plate, {0, 0, 1}));
        EXPECT_TRUE(panel.findChild<QWidget*>(QStringLiteral("rootGap"))->isHidden());
        EXPECT_TRUE(Facts(panel).contains(QStringLiteral("50"))) << Facts(panel).toStdString();
        panel.findChild<QCheckBox*>(QStringLiteral("allAround"))->setChecked(true);
        panel.findChild<QLineEdit*>(QStringLiteral("text"))->setText(QStringLiteral("ER70S-6"));
        EXPECT_TRUE(Facts(panel).contains(QStringLiteral("200"))) << Facts(panel).toStdString();
        Accept(panel, {{"leg", 5}});
    });
    ExpectAdded(FeatureType::Weld, 3);
    const auto weld = session.ListFeatures().back();
    EXPECT_EQ(weld.text, "ER70S-6");
    EXPECT_EQ(weld.toolBodyId, plate);
    EXPECT_NEAR(Volume(weld.outputBodyId), 200.0 * 12.5 + 4.0 / 3.0 * 125.0, 1.0e-2);
}

TEST_F(DesktopWeldTest, AGrooveShowsItsOwnInputs) {
    const auto left = AddBox(60, 100, 10);
    const auto right = AddBox(60, 100, 10, {60, 0, 0});
    Select(Face(left, {0, 0, 1}));
    ClickAndUse(QStringLiteral("weldButton"), [&](QDialog& panel) {
        panel.findChild<QComboBox*>(QStringLiteral("kind"))->setCurrentIndex(static_cast<int>(WeldKind::V));
        EXPECT_FALSE(panel.findChild<QWidget*>(QStringLiteral("rootGap"))->isHidden());
        EXPECT_TRUE(panel.findChild<QWidget*>(QStringLiteral("leg"))->isHidden());
        panel.findChild<QToolButton*>(QStringLiteral("otherFace"))->click();
        Select(Face(right, {0, 0, 1}));
        Accept(panel, {{"rootFace", 2}});
    });
    ExpectAdded(FeatureType::Weld, 3);
    EXPECT_LT(Volume(left), 60000.0 - 1000.0);
}

TEST_F(DesktopWeldTest, TheSecondFaceGoesIntoTheSecondInput) {
    const auto plate = AddBox(200, 200, 10);
    const auto post = AddBox(50, 50, 80, {60, 60, 10});
    for (const bool isSelectedBefore : {true, false}) {
        workspace.Select({});
        if (isSelectedBefore) {
            Select(Face(post, {1, 0, 0}));
        }
        ClickAndUse(QStringLiteral("bodyWeldButton"), [&](QDialog& panel) {
            if (!isSelectedBefore) {
                Select(Face(post, {1, 0, 0}));
            }
            Select(Face(plate, {0, 0, 1}));
            EXPECT_TRUE(Facts(panel).contains(QStringLiteral("50"))) << isSelectedBefore << Facts(panel).toStdString();
            panel.reject();
        });
    }
}

TEST_F(DesktopWeldTest, APartCanBeWeldedToo) {
    AddBox(200, 200, 10);
    AddBox(50, 50, 80, {60, 60, 10});
    workspace.show();
    auto* button = workspace.findChild<QToolButton*>(QStringLiteral("bodyWeldAllButton"));
    ASSERT_NE(button, nullptr);
    auto* tabs = workspace.findChild<QTabWidget*>(QStringLiteral("InventorRibbon"));
    ASSERT_NE(tabs, nullptr);
    for (int i = 0; i < tabs->count(); ++i) {
        if (tabs->widget(i)->isAncestorOf(button)) {
            EXPECT_TRUE(tabs->isTabVisible(i)) << tabs->tabText(i).toStdString();
        }
    }
    // The search finds it in a part as well.
    bool opened = false;
    QTimer::singleShot(0, [&]() {
        if (auto* panel = OpenDialog()) {
            opened = panel->windowTitle().contains(QStringLiteral("Weld All Joints"));
            panel->reject();
        }
    });
    auto* search = workspace.findChild<QLineEdit*>(QStringLiteral("commandSearch"));
    search->setText(QStringLiteral("Weld All Joints"));
    QTest::keyClick(search, Qt::Key_Return);
    EXPECT_TRUE(opened) << status;
}

TEST_F(DesktopWeldTest, WeldAllJointsWeldsWhatIsChecked) {
    AddBox(400, 200, 10);
    const auto one = AddBox(50, 50, 80, {50, 60, 10});
    AddBox(50, 50, 80, {250, 60, 10});
    ClickAndUse(QStringLiteral("weldAllButton"), [&](QDialog& panel) {
        auto* list = panel.findChild<QListWidget*>(QStringLiteral("welds"));
        ASSERT_EQ(list->count(), 2);
        list->item(1)->setCheckState(Qt::Unchecked);
        panel.findChild<QLineEdit*>(QStringLiteral("text"))->setText(QStringLiteral("E7018"));
        Accept(panel, {});
    });
    ExpectAdded(FeatureType::Weld, 4);
    const auto weld = session.ListFeatures().back();
    EXPECT_TRUE(weld.targetBodyId == one || weld.toolBodyId == one);
    EXPECT_EQ(weld.text, "E7018");
    ASSERT_TRUE(session.Undo().ok) << "one step";
    EXPECT_EQ(session.ListBodies().size(), 3u);
}

TEST_F(DesktopWeldTest, AnExplodedViewLeavesTheWeldOut) {
    AddBox(200, 200, 10);
    const auto post = AddBox(50, 50, 80, {60, 60, 10});
    Select(Face(post, {1, 0, 0}));
    ClickAndUse(QStringLiteral("weldButton"), [&](QDialog& panel) {
        Select(Face(session.ListBodies().front().id, {0, 0, 1}));
        Accept(panel, {{"leg", 5}});
    });
    const auto weld = session.ListFeatures().back().outputBodyId;
    const auto model = spark3d::ui::sheets::MakeModel(session, {}, 0, {});
    const auto bodiesIn = [&](const spark3d::ui::sheets::Spread& spread) {
        std::size_t hidden = 0;
        for (const auto& shift : spark3d::ui::sheets::ShiftsOf(session, spread)) {
            hidden += shift.hidden ? 1 : 0;
            EXPECT_TRUE(!shift.hidden || shift.bodyId == weld);
        }
        return session.ListBodies().size() - hidden;
    };
    EXPECT_EQ(bodiesIn({}), 2U);
    EXPECT_EQ(bodiesIn({0.0, {}}), 3U);

    // A view of the weld alone
    spark3d::drawing::Sheet sheet;
    spark3d::drawing::View view;
    view.id = 1;
    view.frame = spark3d::drawing::FrameOf(spark3d::drawing::StandardView::Top);
    view.bodies = {weld};
    sheet.views = {view};
    EXPECT_EQ(model->Geometry(sheet, view)->error, "");
    EXPECT_FALSE(model->Geometry(sheet, view)->curves.empty());
    view.arrangement = spark3d::ui::sheets::kExplodedParts;
    sheet.views = {view};
    EXPECT_TRUE(model->Geometry(sheet, view)->curves.empty());
}

TEST_F(DesktopWeldTest, AFileGetsTheWeldsOrLeavesThemOut) {
    const auto plate = AddBox(200, 200, 10);
    const auto post = AddBox(50, 50, 80, {60, 60, 10});
    FeatureNode f;
    f.type = FeatureType::Weld;
    f.name = "Bead";
    f.targetBodyId = post;
    f.targetFaceIds = {Face(post, {1, 0, 0})};
    f.toolBodyId = plate;
    f.toolFaceId = Face(plate, {0, 0, 1});
    f.parameters = {{param::kLeg, 6}, {param::kAllAround, 1}};
    const auto made = session.AddFeature(f);
    ASSERT_TRUE(made.ok) << made.error;
    workspace.RefreshFromDocument();
    const auto bead = made.affectedBodyIds.front();
    EXPECT_TRUE(std::any_of(workspace.BodyLooks().begin(), workspace.BodyLooks().end(), [&](const auto& look) { return look.bodyId == bead && look.color; }));

    const auto solidsWith = [&](int button, const QString& name) {
        const QString path = folder.filePath(name);
        QTimer::singleShot(0, &workspace, [this, button, path]() {
            auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            ASSERT_NE(box, nullptr);
            EXPECT_EQ(box->objectName(), QStringLiteral("weldsInFile"));
            PickFile(path);
            for (auto* each : box->buttons()) {
                if (box->buttonRole(each) == button) {
                    each->click();
                }
            }
        });
        Click(QStringLiteral("exportStepButton"));
        QFile file(path);
        EXPECT_TRUE(file.open(QIODevice::ReadOnly)) << status;
        return file.readAll().count("MANIFOLD_SOLID_BREP(");
    };
    EXPECT_EQ(solidsWith(QMessageBox::AcceptRole, QStringLiteral("with.step")), 3);
    EXPECT_EQ(solidsWith(QMessageBox::ActionRole, QStringLiteral("without.step")), 2);
}

} // namespace
