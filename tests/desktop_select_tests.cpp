// The rules, filters and lists for selecting, and what Measure does with it.
#include "desktop_test_fixture.hpp"
#include "value_box.hpp"
#include "spark3d/viewport/measurement.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QClipboard>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>

#include <vtkGenericOpenGLRenderWindow.h>

#include <algorithm>
#include <cmath>
#include <map>

namespace {

using spark3d::ui::desktop::ValueBox;
using spark3d::viewport::SelectionInfo;
using spark3d::viewport::SelectionKind;
using spark3d::viewport::ViewportWidget;
namespace param = spark3d::document::param;

class DesktopSelectTest : public DesktopWorkspaceTest {
protected:
    DesktopSelectTest() {
        workspace.resize(1360, 800);
        workspace.show();
        QApplication::processEvents();
        // A view that never draws, so that these tests need no graphics driver
        view = new ViewportWidget;
        workspace.AttachViewport(view);
        view->hide();
        view->renderWindow()->SetSize(1000, 600);
    }

    void ShowModel() {
        workspace.RefreshFromDocument();
        view->SyncDocument(session);
        view->FitAll();
    }

    [[nodiscard]] QMenu* MoreMenu() {
        auto* menu = workspace.findChild<QToolButton*>(QStringLiteral("selectMoreButton"))->menu();
        emit menu->aboutToShow();
        return menu;
    }
    [[nodiscard]] QAction* Rule(const char* name) {
        return MoreMenu()->findChild<QAction*>(QString::fromLatin1(name));
    }
    void RunRule(const char* name) {
        auto* action = Rule(name);
        ASSERT_NE(action, nullptr) << name;
        action->trigger();
    }
    void Filter(const char* name) {
        auto* filter = workspace.findChild<QComboBox*>(QStringLiteral("selectionFilter"));
        ASSERT_GE(filter->findText(QString::fromLatin1(name)), 0) << name;
        filter->setCurrentText(QString::fromLatin1(name));
    }
    [[nodiscard]] std::size_t Count(SelectionKind kind) const {
        std::size_t count = 0;
        for (const auto& item : view->SelectedItems()) {
            count += item.kind == kind ? 1 : 0;
        }
        return count;
    }
    void SelectBody(const std::string& id) { view->SetSelection({SelectionKind::Body, id, {}, -1, id}); }

    [[nodiscard]] SelectionInfo ItemOf(const std::string& face) const {
        for (const auto& body : session.ListBodies()) {
            for (const auto& ref : session.ListFaces(body.id)) {
                if (ref.id == face) {
                    return {SelectionKind::Face, body.id, face, ref.currentIndex, face};
                }
            }
        }
        ADD_FAILURE() << "there is no " << face;
        return {};
    }

    /// A box with rounded upright edges.
    std::string AddRoundedBox() {
        const auto body = AddBox(40, 30, 10);
        FeatureNode f;
        f.type = FeatureType::Fillet;
        f.name = "Fillet1";
        f.targetBodyId = body;
        for (const Vec3 at : {Vec3{0, 0, 5}, Vec3{40, 0, 5}, Vec3{40, 30, 5}, Vec3{0, 30, 5}}) {
            f.targetEdgeIds.push_back(EdgeAt(body, at));
        }
        f.parameters = {{param::kRadius, 4.0}};
        const auto result = session.AddFeature(f);
        EXPECT_TRUE(result.ok) << result.error;
        ShowModel();
        return body;
    }

    ViewportWidget* view = nullptr;
};

TEST_F(DesktopSelectTest, TangentEdgesAreAddedToTheSelection) {
    const auto body = AddRoundedBox();
    Select(EdgeAt(body, {20, 0, 10}));
    EXPECT_EQ(Rule("select.tangentFaces"), nullptr); // An edge is selected.
    RunRule("select.tangentEdges");
    EXPECT_EQ(Count(SelectionKind::Edge), 8U);
    EXPECT_EQ(view->CurrentSelection().subId, EdgeAt(body, {20, 0, 10})); // Still the one the rules start from
}

TEST_F(DesktopSelectTest, TheStatusCountsEachKind) {
    const auto body = AddRoundedBox();
    workspace.show();
    QString said;
    QObject::connect(&workspace, &spark3d::ui::desktop::DesktopWorkspace::StatusMessage, &workspace,
                     [&said](const QString& text) { said = text; });
    Select(EdgeAt(body, {20, 0, 10}));
    EXPECT_EQ(said, QStringLiteral("1 edge of %1").arg(QString::fromStdString(NameOf(body))));
    const auto edge = view->CurrentSelection();
    view->SetSelectedItems({ItemOf(Face(body, {0, 0, 1})), ItemOf(Face(body, {1, 0, 0})), edge});
    EXPECT_EQ(said, QStringLiteral("2 faces, 1 edge"));
}

TEST_F(DesktopSelectTest, FaceRulesFindNeighborsAndEdges) {
    const auto body = AddRoundedBox();
    Select(Face(body, {0, 0, 1}));
    EXPECT_EQ(Rule("select.region"), nullptr); // Needs a second face
    RunRule("select.neighbors");
    EXPECT_EQ(Count(SelectionKind::Face), 9U);
    Select(Face(body, {0, 0, 1}));
    RunRule("select.faceEdges");
    EXPECT_EQ(Count(SelectionKind::Edge), 8U);
    EXPECT_EQ(Count(SelectionKind::Face), 0U);
    Select(Face(body, {1, 0, 0}));
    Select(Face(body, {0, 0, 1}), true);
    RunRule("select.region"); // From the top, up to the right side and beyond the others
    EXPECT_EQ(Count(SelectionKind::Face), 10U);
}

TEST_F(DesktopSelectTest, BodiesOfTheSameShapeAreFound) {
    const auto first = AddBox(10, 20, 30);
    const auto second = AddBox(10, 20, 30, {100, 0, 0});
    AddBox(5, 5, 5, {0, 100, 0});
    ShowModel();
    SelectBody(first);
    EXPECT_EQ(Rule("select.samePart"), nullptr); // Only in an assembly
    RunRule("select.sameShape");
    EXPECT_EQ(Count(SelectionKind::Body), 2U);
    RunRule("select.all");
    EXPECT_EQ(Count(SelectionKind::Body), 3U);

    // The same with the panel, which also finds bodies by their size and distance
    SelectBody(second);
    const auto choose = [&](const std::map<QString, double>& values) {
        QTimer::singleShot(0, &workspace, [this, values]() {
            if (auto* panel = OpenDialog()) {
                Accept(*panel, values);
            }
        });
        Run("select.bodies");
        return Count(SelectionKind::Body);
    };
    EXPECT_EQ(choose({{"rule", 0}, {"longest", 6}}), 1U);
    SelectBody(second);
    EXPECT_EQ(choose({{"rule", 1}, {"distance", 90}}), 1U); // The first one is exactly 90 mm away.
    SelectBody(second);
    EXPECT_EQ(choose({{"rule", 1}, {"distance", 80}}), 0U);
    SelectBody(second);
    EXPECT_EQ(choose({{"rule", 5}}), 2U);
}

TEST_F(DesktopSelectTest, TheFeatureFilterSelectsAWholeFeature) {
    const auto body = AddRoundedBox();
    Filter("Features");
    const auto round = RoundFace(body);
    view->SetSelection(ItemOf(round));
    EXPECT_EQ(Count(SelectionKind::Face), 4U);
    ASSERT_NE(Row("Fillet1"), nullptr);
    EXPECT_EQ(Row("Fillet1")->treeWidget()->currentItem(), Row("Fillet1"));
    view->ToggleSelection(ItemOf(round)); // A second click with Ctrl
    EXPECT_TRUE(view->SelectedItems().empty());
    view->SetSelection(ItemOf(Face(body, {0, 0, 1}))); // The fillet has changed this one, but the box made it.
    EXPECT_EQ(Count(SelectionKind::Face), 6U);
    Filter("Everything");
    view->SetSelection(ItemOf(round));
    EXPECT_EQ(Count(SelectionKind::Face), 1U);
}

TEST_F(DesktopSelectTest, ADoubleClickOpensTheFeatureOrTheSketch) {
    const auto body = AddRoundedBox();
    const auto item = ItemOf(RoundFace(body));
    view->SetSelection(item);
    QString heading;
    QTimer::singleShot(50, &workspace, [&]() {
        if (auto* panel = OpenDialog()) {
            heading = panel->windowTitle();
            panel->reject();
        }
    });
    emit view->ItemActivated(item);
    QTest::qWait(200);
    EXPECT_EQ(heading, QStringLiteral("Edit Fillet1"));
}

TEST_F(DesktopSelectTest, DoubleClicksOnAnEdgeSelectItsChainAndThenItsLoops) {
    const auto box = AddBox(40, 30, 10);
    ShowModel();
    const auto edge = EdgeAt(box, {20, 0, 10});
    Select(edge);
    const auto item = view->CurrentSelection();
    emit view->ItemActivated(item);
    EXPECT_EQ(Count(SelectionKind::Edge), 1U); // Nothing goes on without a corner.
    view->SetSelection(item); // The first of two clicks
    emit view->ItemActivated(item);
    EXPECT_EQ(Count(SelectionKind::Edge), 4U);
    EXPECT_EQ(view->CurrentSelection().subId, edge);
    const auto first = view->SelectedItems();
    view->SetSelection(item);
    emit view->ItemActivated(item);
    EXPECT_EQ(Count(SelectionKind::Edge), 4U);
    EXPECT_NE(view->SelectedItems(), first) << "the face on the other side";
    view->SetSelection(item);
    emit view->ItemActivated(item);
    EXPECT_EQ(Count(SelectionKind::Edge), 1U) << "and from the start again";
}

TEST_F(DesktopSelectTest, MeasureKeepsARunningTotal) {
    const auto body = AddBox(40, 30, 10);
    ShowModel();
    Select(EdgeAt(body, {20, 0, 10}));
    ClickAndUse("measureButton", [&](QDialog& panel) {
        const auto press = [&panel](const char* name) { panel.findChild<QPushButton*>(QString::fromLatin1(name))->click(); };
        auto* total = panel.findChild<QLabel*>(QStringLiteral("total"));
        press("addToTotal");
        EXPECT_EQ(total->text(), QStringLiteral("Total of 1: 40 mm"));
        EXPECT_FALSE(panel.findChild<QPushButton*>(QStringLiteral("addToTotal"))->isEnabled()); // Nothing is selected.
        Select(EdgeAt(body, {0, 15, 10}));
        press("addToTotal");
        EXPECT_EQ(total->text(), QStringLiteral("Total of 2: 70 mm"));
        Select(Face(body, {0, 0, 1}));
        EXPECT_FALSE(panel.findChild<QPushButton*>(QStringLiteral("addToTotal"))->isEnabled()); // An area is no length.
        press("copyMeasurement");
        EXPECT_TRUE(QGuiApplication::clipboard()->text().contains(QStringLiteral("70 mm")));
        press("clearTotal");
        EXPECT_TRUE(total->text().isEmpty());
        panel.reject();
    });
}

TEST_F(DesktopSelectTest, CornerPointsAreMeasured) {
    const auto body = AddBox(40, 30, 10);
    ShowModel();
    ClickAndUse("measureButton", [&](QDialog& panel) {
        const auto corner = [&body](int index) {
            const auto id = "vertex/" + std::to_string(index);
            return SelectionInfo{SelectionKind::Vertex, body, id, index, id};
        };
        auto* note = panel.findChild<QLabel*>(QStringLiteral("measurement"));
        view->SetSelectedItems({corner(0)});
        EXPECT_TRUE(note->text().startsWith(QStringLiteral("X, Y, Z"))) << note->text().toStdString();
        double longest = 0.0;
        for (int i = 1; i < 8; ++i) {
            const auto value = spark3d::viewport::ValueOf(session, {corner(0), corner(i)}, spark3d::viewport::ValueKind::Length);
            ASSERT_TRUE(value);
            longest = std::max(longest, *value);
        }
        EXPECT_NEAR(longest, std::sqrt(40.0 * 40 + 30 * 30 + 10 * 10), 1e-6);
        panel.reject();
    });
}

TEST_F(DesktopSelectTest, ANumberOfACommandIsTakenFromTheModel) {
    const auto body = AddBox(40, 30, 10);
    ShowModel();
    Select(EdgeAt(body, {20, 0, 10}));
    ClickAndUse("filletButton", [&](QDialog& panel) {
        auto* radius = panel.findChild<ValueBox*>(QStringLiteral("radius"));
        ASSERT_NE(radius, nullptr);
        emit radius->MeasureWanted();
        Select(EdgeAt(body, {40, 0, 5})); // 10 mm long
        EXPECT_DOUBLE_EQ(radius->value(), 10.0);
        Select(EdgeAt(body, {40, 30, 5}), true); // Now the distance between the two
        EXPECT_DOUBLE_EQ(radius->value(), 30.0);
        // The panel has its own edge back.
        ASSERT_EQ(view->SelectedItems().size(), 1U);
        EXPECT_EQ(view->SelectedItems().front().subId, EdgeAt(body, {20, 0, 10}));

        emit radius->MeasureWanted();
        QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QCoreApplication::sendEvent(view, &escape);
        EXPECT_TRUE(panel.isVisible()); // Esc ends the measuring only.
        QCoreApplication::sendEvent(view, &escape);
        EXPECT_FALSE(panel.isVisible());
    });
}

TEST_F(DesktopSelectTest, ClicksAddFacesOfOtherBodies) {
    AddBox(5, 20, 20);
    const auto left = LastBody();
    AddBox(5, 20, 20, {45, 0, 0});
    const auto right = LastBody();
    ShowModel();
    ClickAndUse("connectFacesButton", [&](QDialog& panel) {
        view->ToggleSelection(ItemOf(session.ListFaces(left).front().id));
        view->ToggleSelection(ItemOf(session.ListFaces(right).front().id));
        EXPECT_EQ(view->SelectedItems().size(), 2U);
        panel.reject();
    });
}

TEST_F(DesktopSelectTest, SelectOtherListsWhatLiesUnderThePointer) {
    const auto lower = AddBox(60, 40, 5);
    const auto upper = AddBox(60, 40, 5, {0, 0, 20});
    view->resize(1000, 600);
    ShowModel();
    view->SetStandardView(spark3d::viewport::StandardView::Top);
    Filter("Faces");
    const auto rest = [&](const QPointF& at) {
        QMouseEvent move(QEvent::MouseMove, at, view->mapToGlobal(at), Qt::NoButton, Qt::NoButton, {});
        QCoreApplication::sendEvent(view, &move);
    };
    // The button is offered when the pointer rests, and not beside the model.
    rest({5, 5});
    QTest::qWait(1200);
    auto* button = workspace.findChild<QToolButton*>(QStringLiteral("selectOtherButton"));
    ASSERT_NE(button, nullptr);
    EXPECT_FALSE(button->isVisible());
    rest({500, 300});
    ASSERT_TRUE(QTest::qWaitFor([&]() { return button->isVisible(); }, 10000));
    button->click();
    EXPECT_FALSE(button->isVisible());

    auto* menu = workspace.findChild<QMenu*>(QStringLiteral("selectOtherMenu"));
    ASSERT_NE(menu, nullptr);
    ASSERT_EQ(menu->actions().size(), 4);
    emit menu->actions().at(2)->hovered();
    EXPECT_EQ(Count(SelectionKind::Face), 0U) << "only shown, not selected yet";
    menu->actions().at(2)->trigger();
    menu->close();
    EXPECT_EQ(view->CurrentSelection().subId, Face(lower, {0, 0, 1})) << "the top of the lower plate, behind the upper one";
    EXPECT_NE(view->CurrentSelection().bodyId, upper);
}

} // namespace
