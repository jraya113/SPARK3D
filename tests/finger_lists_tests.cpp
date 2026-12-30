#include "finger_lists.hpp"

#include <gtest/gtest.h>

#include <QHeaderView>
#include <QPointingDevice>
#include <QScrollBar>
#include <QTableWidget>
#include <QTest>

#include <memory>

using spark3d::ui::desktop::UseByFinger;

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

TEST_F(FingerListsTest, AListForAMouseSelectsAtThePressAgain) {
    Show(4);
    UseByFinger(table, false);
    QTest::mousePress(table.viewport(), Qt::LeftButton, {}, table.visualItemRect(table.item(0, 0)).center());
    EXPECT_EQ(Marked(), 1);
    QTest::mouseRelease(table.viewport(), Qt::LeftButton, {}, table.visualItemRect(table.item(0, 0)).center());
}
