#include "desktop_test_fixture.hpp"

#include "drawing_canvas.hpp"
#include "spark3d/drawing/drawing_file.hpp"

#include <QLineEdit>
#include <QPlainTextEdit>
#include <QTabBar>
#include <QTabWidget>

namespace {

using spark3d::drawing::DimensionKind;
using spark3d::drawing::FindView;
using spark3d::drawing::FromSheet;
using spark3d::drawing::Projection;
using spark3d::drawing::Sheet;
using spark3d::drawing::ToSheet;
using spark3d::drawing::View;
using spark3d::drawing::ViewKind;
using spark3d::kernel::Vec2;
using spark3d::ui::desktop::DrawingCanvas;

class DesktopDrawingTest : public DesktopWorkspaceTest {
protected:
    DesktopDrawingTest() {
        workspace.resize(1400, 900);
        AddBox(60, 40, 20);
        OpenTab(QStringLiteral("Drawing"));
    }

    void OpenTab(const QString& name) {
        auto* ribbon = workspace.findChild<QTabWidget*>(QStringLiteral("InventorRibbon"));
        for (int i = 0; i < ribbon->count(); ++i) {
            if (ribbon->tabText(i) == name) {
                ribbon->setCurrentIndex(i);
                return;
            }
        }
        FAIL() << name.toStdString();
    }

    DrawingCanvas& Canvas() { return *workspace.findChild<DrawingCanvas*>(QStringLiteral("drawingCanvas")); }
    const Sheet& TheSheet() { return Canvas().CurrentSheet(); }

    /// A place in the coordinates of a view, on the sheet.
    Vec2 At(int view, double u, double v) { return ToSheet(*FindView(TheSheet(), view), {u, v}); }

    void Move(const Vec2& at) {
        QMouseEvent move(QEvent::MouseMove, Canvas().ToScreen(at), Canvas().mapToGlobal(Canvas().ToScreen(at)), Qt::NoButton,
                         Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(&Canvas(), &move);
    }
    void Mouse(QEvent::Type type, const Vec2& at) {
        const QPointF place = Canvas().ToScreen(at);
        QMouseEvent event(type, place, Canvas().mapToGlobal(place), type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                          type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&Canvas(), &event);
    }
    void ClickAt(const Vec2& at) {
        Move(at);
        Mouse(QEvent::MouseButtonPress, at);
        Mouse(QEvent::MouseButtonRelease, at);
    }
    void Drag(const Vec2& from, const Vec2& to) {
        Move(from);
        Mouse(QEvent::MouseButtonPress, from);
        Mouse(QEvent::MouseMove, {0.5 * (from.u + to.u), 0.5 * (from.v + to.v)});
        Mouse(QEvent::MouseMove, to);
        Mouse(QEvent::MouseButtonRelease, to);
    }
    /// Runs `open`, which shows a panel, and hands the panel to `use`.
    void WithPanel(const std::function<void()>& open, const std::function<void(QDialog&)>& use) {
        bool seen = false;
        QTimer::singleShot(0, [&]() {
            if (auto* panel = OpenDialog()) {
                seen = true;
                use(*panel);
            }
        });
        open();
        EXPECT_TRUE(seen) << status;
    }
    void Edit(int id, const std::map<QString, double>& values) {
        WithPanel([&]() { emit Canvas().EditRequested(id); }, [&](QDialog& panel) { Accept(panel, values); });
    }

    /// One view from above at 1:1.
    int AddTopView() {
        ClickAndAccept(QStringLiteral("baseViewsButton"), {{"orientation", 4}, {"otherViews", 0}, {"scale", 6}});
        EXPECT_EQ(TheSheet().views.size(), 1U) << refusal;
        EXPECT_DOUBLE_EQ(TheSheet().views.back().scale, 1.0);
        return TheSheet().views.back().id;
    }
};

TEST_F(DesktopDrawingTest, BaseViewAddsTheStandardViews) {
    ClickAndAccept(QStringLiteral("baseViewsButton"));
    ASSERT_EQ(TheSheet().views.size(), 4U) << refusal;
    EXPECT_TRUE(TheSheet().views.back().pictorial);
    EXPECT_TRUE(workspace.IsModified());
    // The next one stands alone, at the same scale.
    const double scale = TheSheet().views.front().scale;
    ClickAndAccept(QStringLiteral("baseViewsButton"));
    ASSERT_EQ(TheSheet().views.size(), 5U);
    EXPECT_DOUBLE_EQ(TheSheet().views.back().scale, scale);
}

TEST_F(DesktopDrawingTest, CancellingBaseViewLeavesTheSheetEmpty) {
    ClickAndUse(QStringLiteral("baseViewsButton"), [&](QDialog& panel) {
        EXPECT_FALSE(Canvas().Graphics().strokes.empty());
        panel.reject();
    });
    EXPECT_TRUE(TheSheet().views.empty());
}

TEST_F(DesktopDrawingTest, WrongScaleIsRefused) {
    ClickAndUse(QStringLiteral("baseViewsButton"), [&](QDialog& panel) {
        panel.findChild<QComboBox*>(QStringLiteral("scale"))->setCurrentText(QStringLiteral("half"));
        Accept(panel);
    });
    EXPECT_NE(refusal.find("1:2"), std::string::npos) << refusal;
    EXPECT_TRUE(TheSheet().views.empty());
}

TEST_F(DesktopDrawingTest, ProjectedViewsAreClickedIntoPlace) {
    const int top = AddTopView();
    Click(QStringLiteral("projectedViewButton"));
    ClickAt(At(top, 30, 20));
    ClickAt(At(top, 32, -60));
    ClickAt(At(top, 130, 90));
    QTest::keyClick(&Canvas(), Qt::Key_Escape);
    ASSERT_EQ(TheSheet().views.size(), 3U) << status;
    const View& front = TheSheet().views[1];
    EXPECT_NEAR(front.at.u, FindView(TheSheet(), top)->at.u, 1.0e-9);
    EXPECT_NEAR(front.frame.up.z, 1.0, 1.0e-9);
    EXPECT_TRUE(TheSheet().views[2].pictorial);
}

TEST_F(DesktopDrawingTest, SectionAndDetailAreClickedIntoPlace) {
    const int top = AddTopView();
    Click(QStringLiteral("drawingSectionButton"));
    ClickAt(At(top, 30, 20));
    ClickAt(At(top, -10, 20));
    ClickAt(At(top, 70, 20.5)); // Nearly level, so it becomes level
    ClickAt(At(top, 30, -60));
    ASSERT_EQ(TheSheet().views.size(), 2U) << status;
    const View& section = TheSheet().views.back();
    EXPECT_EQ(section.kind, ViewKind::Section);
    EXPECT_DOUBLE_EQ(section.cutFrom.v, section.cutTo.v);
    EXPECT_FALSE(Canvas().CurrentModel().Geometry(TheSheet(), section)->cuts.empty());

    Click(QStringLiteral("detailViewButton"));
    ClickAt(At(top, 60, 40));
    ClickAt(At(top, 70, 40));
    ClickAt(At(top, 120, 60));
    ASSERT_EQ(TheSheet().views.size(), 3U) << status;
    EXPECT_NEAR(TheSheet().views.back().detailRadius, 10.0, 0.5);
    EXPECT_DOUBLE_EQ(TheSheet().views.back().scale, 2.0);
    EXPECT_EQ(TheSheet().views.back().name, "B");
}

TEST_F(DesktopDrawingTest, AuxiliaryViewLooksAtTheEdge) {
    const int top = AddTopView();
    Click(QStringLiteral("auxiliaryViewButton"));
    ClickAt(At(top, 60, 25));
    ClickAt(At(top, 120, 20));
    ASSERT_EQ(TheSheet().views.size(), 2U) << status;
    EXPECT_NEAR(TheSheet().views.back().direction.u, 1.0, 1.0e-9);
}

TEST_F(DesktopDrawingTest, DimensionFollowsTheModel) {
    const int top = AddTopView();
    Click(QStringLiteral("drawingDimensionButton"));
    ClickAt(At(top, 30, 0));
    ClickAt(At(top, 30, -14));
    ASSERT_EQ(TheSheet().dimensions.size(), 1U) << status;
    const int id = TheSheet().dimensions[0].id;
    EXPECT_EQ(TheSheet().dimensions[0].kind, DimensionKind::Horizontal);
    const auto shows = [&](const std::string& text) {
        const auto& labels = Canvas().Graphics().labels;
        return std::any_of(labels.begin(), labels.end(), [&](const auto& l) { return l.owner == id && l.text == text; });
    };
    EXPECT_TRUE(shows("60"));

    auto box = *session.GetFeature(session.ListFeatures()[0].id);
    box.parameters["dx"] = 75;
    ASSERT_TRUE(session.UpdateFeature(box).ok);
    workspace.RefreshFromDocument();
    EXPECT_TRUE(shows("75"));

    Edit(id, {{"tolerance", 1}, {"upper", 0.2}});
    EXPECT_TRUE(shows("75 ±0.2"));
    Edit(id, {{"tolerance", 2}, {"upper", -1}, {"lower", 1}});
    EXPECT_NE(refusal.find("upper"), std::string::npos) << refusal;
}

TEST_F(DesktopDrawingTest, DraggingMovesAndUndoBringsBack) {
    const int top = AddTopView();
    const Vec2 before = FindView(TheSheet(), top)->at;
    Drag(At(top, 30, 20), At(top, 60, 45));
    const Vec2 after = FindView(TheSheet(), top)->at;
    EXPECT_NEAR(after.u - before.u, 30.0, 0.5);
    EXPECT_NEAR(after.v - before.v, 25.0, 0.5);
    Run("edit.undo");
    EXPECT_DOUBLE_EQ(FindView(TheSheet(), top)->at.u, before.u);
    EXPECT_EQ(session.ListFeatures().size(), 1U) << "Undo works on the drawing, not on the model";
    Run("edit.redo");
    EXPECT_DOUBLE_EQ(FindView(TheSheet(), top)->at.u, after.u);
    ClickAt(At(top, 30, 20));
    QTest::keyClick(&Canvas(), Qt::Key_Delete);
    EXPECT_TRUE(TheSheet().views.empty());
}

TEST_F(DesktopDrawingTest, NotesAreWritten) {
    const int top = AddTopView();
    Click(QStringLiteral("leaderTextButton"));
    ClickAt(At(top, 60, 40));
    WithPanel([&]() { ClickAt(At(top, 80, 60)); }, [&](QDialog& panel) {
        panel.findChild<QPlainTextEdit*>(QStringLiteral("text"))->setPlainText(QStringLiteral("Sharp\nedge"));
        Accept(panel); });
    ASSERT_EQ(TheSheet().notes.size(), 1U) << refusal;
    EXPECT_EQ(TheSheet().notes[0].text, "Sharp\nedge");
    ASSERT_TRUE(TheSheet().notes[0].tip.has_value());
    EXPECT_NEAR(TheSheet().notes[0].tip->u, 60.0, 1.0e-6) << "The tip snaps to the corner";

    Click(QStringLiteral("drawingTextButton"));
    WithPanel([&]() { ClickAt({50, 80}); }, [&](QDialog& panel) { Accept(panel); });
    EXPECT_FALSE(refusal.empty()) << "An empty text is refused";
    EXPECT_EQ(TheSheet().notes.size(), 1U);
}

TEST_F(DesktopDrawingTest, SheetSetupChangesPaperProjectionAndTitleBlock) {
    AddTopView();
    ClickAndUse(QStringLiteral("sheetSetupButton"), [&](QDialog& panel) {
        EXPECT_TRUE(panel.findChild<QLineEdit*>(QStringLiteral("author"))->text().isEmpty());
        EXPECT_TRUE(panel.findChild<QLineEdit*>(QStringLiteral("author"))->placeholderText().isEmpty());
        panel.findChild<QLineEdit*>(QStringLiteral("title"))->setText(QStringLiteral("Cover plate"));
        Accept(panel, {{"sheetSize", 0}, {"projection", 1}});
    });
    EXPECT_DOUBLE_EQ(TheSheet().width, 297.0);
    const auto& labels = Canvas().Graphics().labels;
    EXPECT_TRUE(std::any_of(labels.begin(), labels.end(), [](const auto& l) { return l.text == "Cover plate"; }));
    Click(QStringLiteral("newSheetButton"));
    auto* tabs = workspace.findChild<QTabBar*>(QStringLiteral("sheetTabs"));
    EXPECT_EQ(tabs->count(), 2);
    EXPECT_EQ(tabs->currentIndex(), 1);
    EXPECT_TRUE(TheSheet().views.empty());
    tabs->setCurrentIndex(0);
    EXPECT_EQ(TheSheet().views.size(), 1U);
}

TEST_F(DesktopDrawingTest, ModelCommandsBringTheModelBack) {
    EXPECT_TRUE(Canvas().isVisibleTo(&workspace));
    QTimer::singleShot(0, [&]() {
        if (auto* panel = OpenDialog()) {
            panel->reject();
        }
    });
    Run("model.hole");
    EXPECT_FALSE(Canvas().isVisibleTo(&workspace));
    OpenTab(QStringLiteral("Drawing"));
    EXPECT_TRUE(Canvas().isVisibleTo(&workspace));
    OpenTab(QStringLiteral("View"));
    EXPECT_FALSE(Canvas().isVisibleTo(&workspace));
}

TEST_F(DesktopDrawingTest, DrawingIsSavedInTheDocument) {
    const int top = AddTopView();
    PickFile(folder.filePath(QStringLiteral("plate.spark3d")));
    Run("file.save");
    EXPECT_FALSE(workspace.IsModified()) << status;
    Drag(At(top, 30, 20), At(top, 50, 20));
    EXPECT_TRUE(workspace.IsModified());
    EXPECT_EQ(title, "plate *");
    Answer(QMessageBox::Discard);
    Run("file.new");
    OpenTab(QStringLiteral("Drawing"));
    EXPECT_TRUE(TheSheet().views.empty());
    EXPECT_FALSE(workspace.IsModified());
    ASSERT_TRUE(workspace.OpenFile(folder.filePath(QStringLiteral("plate.spark3d")))) << status;
    ASSERT_EQ(TheSheet().views.size(), 1U);
    EXPECT_FALSE(workspace.IsModified());
}

TEST_F(DesktopDrawingTest, ExportsTheSheets) {
    AddTopView();
    Click(QStringLiteral("newSheetButton"));
    const QByteArray pdf = Export(QStringLiteral("exportDrawingButton"), QStringLiteral("two.pdf"));
    EXPECT_TRUE(pdf.startsWith("%PDF"));
    EXPECT_TRUE(pdf.contains("/Count 2")) << "One page for each sheet";
    // The page has the size of the paper: A3 is 420 x 297 mm, or 1190.6 x 841.9 points.
    const auto box = pdf.mid(pdf.indexOf("/MediaBox"), 60).replace('[', ' ').replace(']', ' ').simplified().split(' ');
    ASSERT_GE(box.size(), 5);
    EXPECT_NEAR(box[3].toDouble(), 1190.6, 1.0);
    EXPECT_NEAR(box[4].toDouble(), 841.9, 1.0);
    EXPECT_TRUE(!pdf.contains("/Author") || pdf.contains("/Author ()")) << "No name goes into the file by itself";
    workspace.findChild<QTabBar*>(QStringLiteral("sheetTabs"))->setCurrentIndex(0);
    const QByteArray dxf = Export(QStringLiteral("exportDrawingDxfButton"), QStringLiteral("one.dxf"));
    EXPECT_TRUE(dxf.contains("AC1009"));
    EXPECT_TRUE(dxf.contains("VISIBLE"));
}

} // namespace
