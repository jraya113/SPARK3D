// The size of the first dimension, conflicts, the check of a profile and undo after a sketch, as the user meets them

#include "desktop_test_fixture.hpp"
#include "app_options.hpp"
#include "sketch_canvas.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QStatusBar>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace {

using spark3d::document::SketchConstraint;
using spark3d::document::SketchConstraintKind;
using spark3d::kernel::Vec2;
using spark3d::sketch::EditError;
using spark3d::ui::desktop::SketchCanvas;

class DesktopSketchRepairTest : public DesktopWorkspaceTest {
protected:
    DesktopSketchRepairTest() {
        workspace.resize(1200, 800);
        workspace.show();
    }

    SketchCanvas* Canvas() { return workspace.findChild<SketchCanvas*>(QStringLiteral("sketchCanvas")); }
    const spark3d::document::SketchData& Drawn() { return Canvas()->Editor().Data(); }
    QToolButton* ConflictButton() { return workspace.findChild<QToolButton*>(QStringLiteral("sketchConflict")); }

    void StartSketch() {
        Click(QStringLiteral("startSketchButton"));
        auto* row = Row("XY Plane");
        ASSERT_NE(row, nullptr);
        emit row->treeWidget()->itemClicked(row, 0);
        QCoreApplication::processEvents();
        ASSERT_NE(Canvas(), nullptr) << status;
    }

    void ClickAt(double u, double v) { QTest::mouseClick(Canvas(), Qt::LeftButton, {}, Canvas()->ToScreen({u, v}).toPoint()); }

    /// The sides bottom, right, top, left
    void DrawRect(double width, double height) {
        auto& editor = Canvas()->Editor();
        ASSERT_EQ(editor.Edit([&]() -> EditError {
            const int p[] = {editor.AddPoint({0, 0}), editor.AddPoint({width, 0}), editor.AddPoint({width, height}), editor.AddPoint({0, height})};
            for (int i = 0; i < 4; ++i) {
                const int side = editor.AddLine(p[i], p[(i + 1) % 4]);
                editor.TryConstrain({0, i % 2 == 0 ? SketchConstraintKind::Horizontal : SketchConstraintKind::Vertical, {}, {side}});
            }
            return {};
        }), "");
        Canvas()->AfterEdit();
        Canvas()->FitAll();
    }

    void DrawLine(Vec2 a, Vec2 b) {
        auto& editor = Canvas()->Editor();
        ASSERT_EQ(editor.Edit([&]() -> EditError {
            editor.AddLine(editor.AddPoint(a), editor.AddPoint(b));
            return {};
        }), "");
        Canvas()->AfterEdit();
    }

    double Length(std::size_t curve) {
        const auto p = spark3d::document::GeometryOf(Drawn(), Drawn().curves.at(curve)).points;
        return std::hypot(p[1].u - p[0].u, p[1].v - p[0].v);
    }

    EditError Size(std::size_t curve, double value) {
        const auto error = Canvas()->AddSize({0, SketchConstraintKind::Distance, Drawn().curves.at(curve).points, {}, value});
        Canvas()->AfterEdit();
        return error;
    }

    void SetScaling(bool on) {
        ClickAndUse(QStringLiteral("optionsButton"), [on](QDialog& window) {
            window.findChild<QCheckBox*>(QStringLiteral("scaleFirstSize"))->setChecked(on);
            window.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Apply)->click();
            window.accept();
        });
        EXPECT_EQ(spark3d::ui::desktop::LoadAppOptions().scaleFirstSize, on);
    }
};

TEST_F(DesktopSketchRepairTest, TheFirstTypedSizeScalesTheSketch) {
    StartSketch();
    DrawRect(40, 20);
    const auto steps = Canvas()->Editor().Steps().size();
    Canvas()->SetTool(SketchCanvas::Tool::Dimension);
    ClickAt(13, 0);
    ClickAt(13, -4);
    auto* box = Canvas()->findChild<QLineEdit*>(QStringLiteral("sketchSize"));
    ASSERT_NE(box, nullptr) << status;
    box->selectAll();
    QTest::keyClicks(box, QStringLiteral("400"));
    QTest::keyClick(box, Qt::Key_Return);
    EXPECT_NEAR(Length(0), 400, 1e-6) << status;
    EXPECT_NEAR(Length(1), 200, 1e-6);
    EXPECT_NE(status.find("scale"), std::string::npos) << status;
    EXPECT_TRUE(QRectF(Canvas()->rect()).contains(Canvas()->ToScreen({400, 200}))); // All of it is in view.
    EXPECT_EQ(Canvas()->Editor().Steps().size(), steps + 2); // Placing it, and its size

    // The same dimension later only changes its own length.
    ASSERT_EQ(Canvas()->SetSize(Drawn().constraints.back().id, 300, {}), "");
    EXPECT_NEAR(Length(0), 300, 1e-6);
    EXPECT_NEAR(Length(1), 200, 1e-6);
}

TEST_F(DesktopSketchRepairTest, TheFirstSizeFromThePanelScalesToo) {
    StartSketch();
    DrawRect(40, 20);
    ClickAt(13, 0);
    ClickAndAccept(QStringLiteral("sketch.dimension"), {{"value", 80}});
    EXPECT_NEAR(Length(0), 80, 1e-6);
    EXPECT_NEAR(Length(1), 40, 1e-6);
}

TEST_F(DesktopSketchRepairTest, NothingScalesWhenItIsOffOrBesideAModel) {
    SetScaling(false);
    StartSketch();
    DrawRect(40, 20);
    ASSERT_EQ(Size(0, 80), "");
    EXPECT_NEAR(Length(0), 80, 1e-6);
    EXPECT_NEAR(Length(1), 20, 1e-6);
    Click(QStringLiteral("sketch.cancel"));
    SetScaling(true);

    AddBox(10, 10, 10);
    StartSketch();
    DrawRect(40, 20);
    ASSERT_EQ(Size(0, 80), "");
    EXPECT_NEAR(Length(1), 20, 1e-6);
}

TEST_F(DesktopSketchRepairTest, AConflictShowsAButtonThatFixesIt) {
    StartSketch();
    DrawRect(40, 20);
    ASSERT_EQ(Size(0, 40), "");
    const int old = Drawn().constraints.back().id;
    EXPECT_FALSE(ConflictButton()->isVisibleTo(&workspace));
    EXPECT_NE(Size(2, 50), "");
    ASSERT_TRUE(ConflictButton()->isVisibleTo(&workspace));

    // Cancel changes nothing, and the marks go away.
    const auto before = Drawn().constraints.size();
    ClickAndUse(QStringLiteral("sketchConflict"), [&](QDialog& panel) {
        EXPECT_FALSE(Canvas()->Marks().constraints.empty());
        EXPECT_FALSE(Canvas()->grab().isNull());
        panel.reject();
    });
    EXPECT_TRUE(Canvas()->Marks().constraints.empty());
    EXPECT_EQ(Drawn().constraints.size(), before);
    EXPECT_TRUE(ConflictButton()->isVisibleTo(&workspace));

    // The old size gives way and only shows the new one.
    ClickAndUse(QStringLiteral("sketchConflict"), [&](QDialog& panel) {
        auto* which = panel.findChild<QComboBox*>(QStringLiteral("constraint"));
        EXPECT_TRUE(which->currentText().endsWith(QStringLiteral("= 50 mm"))) << which->currentText().toStdString();
        const int at = which->findText(QStringLiteral("Dimension d%1").arg(old), Qt::MatchStartsWith);
        ASSERT_GE(at, 0);
        which->setCurrentIndex(at);
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("fix"))->currentIndex(), 1);
        Accept(panel);
    });
    EXPECT_NEAR(Length(0), 50, 1e-6);
    const auto& all = Drawn().constraints;
    EXPECT_TRUE(std::find_if(all.begin(), all.end(), [&](const auto& c) { return c.id == old; })->driven);
    EXPECT_FALSE(ConflictButton()->isVisibleTo(&workspace));
}

TEST_F(DesktopSketchRepairTest, DeletingTheNewSizeLeavesTheSketchWithoutAStep) {
    StartSketch();
    DrawRect(40, 20);
    ASSERT_EQ(Size(0, 40), "");
    EXPECT_NE(Size(2, 50), "");
    const auto steps = Canvas()->Editor().Steps().size();
    ClickAndUse(QStringLiteral("sketch.fix_conflict"), [&](QDialog& panel) { Accept(panel, {{"fix", 0}}); });
    EXPECT_EQ(Canvas()->Editor().Steps().size(), steps);
    EXPECT_NEAR(Length(0), 40, 1e-6);
    EXPECT_FALSE(ConflictButton()->isVisibleTo(&workspace));

    Click(QStringLiteral("sketch.fix_conflict")); // Nothing to ask any more
    EXPECT_NE(status.find("fit together"), std::string::npos) << status;
}

TEST_F(DesktopSketchRepairTest, TheConflictButtonGoesAwayWithTheSketch) {
    StartSketch();
    DrawRect(40, 20);
    ASSERT_EQ(Size(0, 40), "");
    EXPECT_NE(Size(2, 50), "");
    ASSERT_TRUE(ConflictButton()->isVisibleTo(&workspace));
    Click(QStringLiteral("sketch.finish"));
    EXPECT_FALSE(ConflictButton()->isVisibleTo(&workspace));
}

TEST_F(DesktopSketchRepairTest, CheckProfileListsAndClosesGaps) {
    StartSketch();
    DrawLine({0, 0}, {40, 0});
    DrawLine({40.2, 0}, {40, 30});
    DrawLine({40, 30}, {0, 0});
    DrawLine({60, 0}, {80, 0});
    ClickAndUse(QStringLiteral("sketch.check_profile"), [&](QDialog& panel) {
        auto* list = panel.findChild<QListWidget*>(QStringLiteral("findings"));
        auto* close = panel.findChild<QPushButton*>(QStringLiteral("closeGaps"));
        ASSERT_EQ(list->count(), 3); // The gap, and two ends of the last line
        EXPECT_EQ(Canvas()->Marks().rings.size(), 3u);
        list->setCurrentRow(0);
        EXPECT_TRUE(Canvas()->Marks().chosen);
        EXPECT_FALSE(Canvas()->grab().isNull());
        ASSERT_TRUE(close->isEnabled());
        close->click();
        EXPECT_EQ(list->count(), 2);
        EXPECT_FALSE(close->isEnabled());
        panel.accept();
    });
    EXPECT_TRUE(Canvas()->Marks().rings.empty());
    EXPECT_EQ(spark3d::document::ProfileOf(Drawn()).empty(), false);
}

TEST_F(DesktopSketchRepairTest, UndoGoesThroughTheEditsOfAFinishedSketch) {
    StartSketch();
    DrawRect(40, 20);
    ASSERT_EQ(Size(0, 40), "");
    ASSERT_EQ(Size(1, 25), "");
    Click(QStringLiteral("sketch.finish"));
    ASSERT_EQ(session.ListFeatures().size(), 1u) << status;
    const auto id = session.ListFeatures()[0].id;
    const std::string name = session.ListFeatures()[0].name;
    const auto sizes = [&]() {
        const auto& all = session.GetFeature(id)->sketch->constraints;
        return std::count_if(all.begin(), all.end(), [](const auto& c) { return spark3d::document::IsDimension(c.kind); });
    };
    EXPECT_EQ(sizes(), 2);
    Click(QStringLiteral("undoButton"));
    EXPECT_EQ(sizes(), 1);
    EXPECT_EQ(status, "Undid: dimension added in " + name + ".");
    Click(QStringLiteral("undoButton"));
    EXPECT_EQ(sizes(), 0);
    Click(QStringLiteral("redoButton"));
    EXPECT_EQ(sizes(), 1);
    EXPECT_EQ(status, "Redid: dimension added in " + name + ".");
    Click(QStringLiteral("undoButton"));
    Click(QStringLiteral("undoButton"));
    EXPECT_TRUE(session.ListFeatures().empty());
    EXPECT_EQ(status, "Undid last operation.");
}

} // namespace
