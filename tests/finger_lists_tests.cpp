#include "spark3d/ui/touch/finger_lists.hpp"

#include <gtest/gtest.h>

#include <QInputMethodEvent>
#include <QHeaderView>
#include <QPointingDevice>
#include <QScrollBar>
#include <QTableWidget>
#include <QTest>
#include <QTextBrowser>
#include <QTextCursor>

#include <cstdlib>
#include <memory>

using spark3d::ui::touch::ReadByFinger;
using spark3d::ui::touch::UseByFinger;

namespace {

class FingerListsTest : public ::testing::Test {
protected:
    void Show(int rows) {
        table.setRowCount(rows);
        for (int i = 0; i < rows; ++i) {
            table.setItem(i, 0, new QTableWidgetItem(QStringLiteral("File %1").arg(i)));
        }
        table.verticalHeader()->setDefaultSectionSize(44);
        table.setEditTriggers(QAbstractItemView::NoEditTriggers);
        table.setSelectionBehavior(QAbstractItemView::SelectRows);
        table.setSelectionMode(QAbstractItemView::MultiSelection);
        UseByFinger(table);
        table.resize(300, 260);
        table.show();
        ASSERT_TRUE(QTest::qWaitForWindowExposed(&table));
    }

    /// Moves a finger that first rests for `rest` ms.
    void Drag(QPoint from, QPoint step, int steps, int rest = 0) {
        QTest::touchEvent(&table, screen.get()).press(0, from, table.viewport());
        QTest::qWait(rest);
        for (int i = 0; i < steps; ++i) {
            QTest::qWait(16);
            from += step;
            QTest::touchEvent(&table, screen.get()).move(0, from, table.viewport());
        }
        QTest::touchEvent(&table, screen.get()).release(0, from, table.viewport());
        QTest::qWait(50);
    }
    void Tap(int row, int hold = 30) {
        const QPoint at = table.visualItemRect(table.item(row, 0)).center();
        Drag(at, {}, 0, hold);
    }
    [[nodiscard]] int Marked() const { return static_cast<int>(table.selectionModel()->selectedRows().size()); }

    QTableWidget table{0, 1};
    std::unique_ptr<QPointingDevice> screen{QTest::createTouchDevice()};
};

} // namespace

TEST_F(FingerListsTest, AFingerThatMovesMarksNothingWhereAllRowsFit) {
    Show(4);
    Tap(1);
    EXPECT_EQ(Marked(), 1);
    QTest::qWait(500); // No double click
    Drag({40, 10}, {0, 8}, 18);
    EXPECT_EQ(Marked(), 1);
    Drag({40, 10}, {0, 8}, 18); // At once again, which Qt calls a double click
    EXPECT_EQ(Marked(), 1);
    QTest::qWait(500);
    Drag({40, 160}, {0, -8}, 18, 400); // The finger rests first.
    EXPECT_EQ(Marked(), 1);
    QTest::qWait(500);
    Drag({20, 100}, {8, 0}, 18);
    EXPECT_EQ(Marked(), 1);
    QTest::qWait(500);
    Tap(1);
    EXPECT_EQ(Marked(), 0) << "a second tap takes the mark away";
    QTest::qWait(500);
    Tap(2, 400);
    EXPECT_EQ(Marked(), 1) << "a slow tap";
    EXPECT_TRUE(table.item(2, 0)->isSelected());
}

TEST_F(FingerListsTest, ALongListFollowsTheFinger) {
    Show(60);
    auto* bar = table.verticalScrollBar();
    bar->setValue(1000);
    Drag({40, 200}, {0, -8}, 18);
    EXPECT_GT(bar->value(), 1000);
    QTest::qWait(1500); // It comes to rest.
    const int before = bar->value();
    Drag({40, 40}, {0, 8}, 18, 400);
    EXPECT_LT(bar->value(), before);
    EXPECT_EQ(Marked(), 0);
    QTest::qWait(1500);
    bar->setValue(1000);
    Drag({40, 14}, {0, -2}, 4, 400); // Near the border and too short to scroll, so it counts as a tap.
    EXPECT_EQ(bar->value(), 1000);
}

// Android reports a moving finger slightly ahead of its place, so it seems to turn back when it is lifted.
TEST_F(FingerListsTest, AFlickGlidesOnTheWayOfTheFinger) {
    Show(60);
    auto* bar = table.verticalScrollBar();
    for (const int step : {-8, 8}) {
        bar->setValue(1000);
        QPoint at(40, step < 0 ? 200 : 40);
        QTest::touchEvent(&table, screen.get()).press(0, at, table.viewport());
        for (int i = 0; i < 18; ++i) {
            QTest::qWait(16);
            at.ry() += step;
            QTest::touchEvent(&table, screen.get()).move(0, at, table.viewport());
        }
        QTest::qWait(2);
        const int dragged = bar->value();
        at.ry() -= step / 4;
        QTest::touchEvent(&table, screen.get()).release(0, at, table.viewport());
        QTest::qWait(1500);
        EXPECT_GT((bar->value() - dragged) * (step < 0 ? 1 : -1), 0) << step << ": from " << dragged << " to " << bar->value();
        EXPECT_LT(std::abs(bar->value() - dragged), 400) << step;
    }
}

TEST_F(FingerListsTest, AListPulledPastItsEndSpringsBackToThatEnd) {
    Show(8);
    auto* bar = table.verticalScrollBar();
    const QPoint place = table.viewport()->pos();
    for (const bool atEnd : {true, false}) {
        const int end = atEnd ? bar->maximum() : 0;
        const int step = atEnd ? -8 : 8;
        for (const int steps : {4, 18}) {
            for (const int back : {0, 1, 2, 4}) {
                for (const int wait : {2, 30}) {
                    bar->setValue(end);
                    QPoint at(40, atEnd ? 200 : 40);
                    QTest::touchEvent(&table, screen.get()).press(0, at, &table);
                    for (int i = 0; i < steps; ++i) {
                        QTest::qWait(16);
                        at.ry() += step;
                        QTest::touchEvent(&table, screen.get()).move(0, at, &table);
                    }
                    QTest::qWait(wait);
                    at.ry() += atEnd ? back : -back;
                    QTest::touchEvent(&table, screen.get()).release(0, at, &table);
                    QTest::qWait(1300);
                    EXPECT_EQ(bar->value(), end) << steps << " steps, then " << back << " back after " << wait << " ms";
                    EXPECT_EQ(table.viewport()->pos(), place) << steps << " steps, then " << back << " back after " << wait << " ms";
                }
            }
        }
    }
}

TEST_F(FingerListsTest, AListForAMouseSelectsAtThePressAgain) {
    Show(4);
    UseByFinger(table, false);
    QTest::mousePress(table.viewport(), Qt::LeftButton, {}, table.visualItemRect(table.item(0, 0)).center());
    EXPECT_EQ(Marked(), 1);
    QTest::mouseRelease(table.viewport(), Qt::LeftButton, {}, table.visualItemRect(table.item(0, 0)).center());
}

/// Android marks the word under a resting finger by itself, with an event for text that is typed.
TEST(FingerTextTest, ARestingFingerMarksNoWord) {
    QTextBrowser text;
    text.setHtml(QStringLiteral("<p>Some words of a manual.</p>").repeated(80));
    text.resize(300, 260);
    text.show();
    ASSERT_TRUE(QTest::qWaitForWindowExposed(&text));
    const auto rest = [&text] {
        text.verticalScrollBar()->setValue(200);
        QInputMethodEvent mark(QString(), {{QInputMethodEvent::Selection, 9, -5, QVariant()}});
        QCoreApplication::sendEvent(&text, &mark);
    };
    rest();
    EXPECT_TRUE(text.textCursor().hasSelection()) << "this is how the word gets marked";
    EXPECT_NE(text.verticalScrollBar()->value(), 200) << "and why the text jumps";

    text.setTextCursor(QTextCursor(text.document()));
    ReadByFinger(text);
    rest();
    EXPECT_FALSE(text.textCursor().hasSelection());
    EXPECT_EQ(text.verticalScrollBar()->value(), 200);
}

TEST(FingerTextTest, AMovingFingerScrollsATextAndATapOpensALink) {
    QTextBrowser text;
    text.setOpenLinks(false);
    text.setHtml(QStringLiteral("<p><a href='#there'>A link that is long enough to tap</a></p>") +
                 QStringLiteral("<p>Some words of a manual.</p>").repeated(80));
    ReadByFinger(text);
    text.resize(300, 260);
    text.show();
    ASSERT_TRUE(QTest::qWaitForWindowExposed(&text));
    QString opened;
    QObject::connect(&text, &QTextBrowser::anchorClicked, &text, [&opened](const QUrl& link) { opened = link.fragment(); });
    const std::unique_ptr<QPointingDevice> screen(QTest::createTouchDevice());
    const auto drag = [&](QPoint at, int step, int steps, int rest) {
        QTest::touchEvent(&text, screen.get()).press(0, at, text.viewport());
        QTest::qWait(rest);
        for (int i = 0; i < steps; ++i) {
            QTest::qWait(16);
            at.ry() += step;
            QTest::touchEvent(&text, screen.get()).move(0, at, text.viewport());
        }
        QTest::touchEvent(&text, screen.get()).release(0, at, text.viewport());
        QTest::qWait(50);
    };
    for (const int rest : {0, 600}) {
        text.verticalScrollBar()->setValue(0);
        drag({60, 200}, -8, 18, rest);
        EXPECT_GT(text.verticalScrollBar()->value(), 50) << rest;
        EXPECT_FALSE(text.textCursor().hasSelection()) << rest;
        QTest::qWait(1000); // It comes to rest.
    }
    EXPECT_TRUE(opened.isEmpty());
    text.verticalScrollBar()->setValue(0);
    const QPoint link = text.cursorRect(QTextCursor(text.document())).center() + QPoint(30, 0);
    drag(link, 0, 0, 30);
    EXPECT_EQ(opened, QStringLiteral("there"));
}
