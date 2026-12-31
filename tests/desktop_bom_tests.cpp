#include "desktop_test_fixture.hpp"
#include "spark3d/document/bom_settings.hpp"

#include <QHeaderView>
#include <QTreeWidget>

namespace {

/// Works with real clicks and keys, because the texts got lost between them.
class DesktopBomTest : public DesktopWorkspaceTest {
protected:
    void Open(const std::vector<std::string>& columns, const std::function<void(QDialog&, QTreeWidget&)>& use) {
        spark3d::document::BomSettings settings;
        settings.columns = columns;
        ASSERT_TRUE(spark3d::document::StoreBomSettings(session, settings).ok);
        ClickAndUse(QStringLiteral("bomButton"), [&](QDialog& dialog) {
            auto* table = dialog.findChild<QTreeWidget*>(QStringLiteral("bomTable"));
            ASSERT_NE(table, nullptr);
            use(dialog, *table);
            dialog.reject();
        });
    }

    static QPoint PlaceOf(QTreeWidget& table, int row, int column) {
        table.scrollTo(table.model()->index(row, column));
        return table.visualItemRect(table.topLevelItem(row)).intersected(QRect(table.columnViewportPosition(column), 0, table.columnWidth(column), table.viewport()->height())).center();
    }

    /// Two clicks with a pause in between, in which the program does what it has put off.
    static void DoubleClick(QTreeWidget& table, int row, int column) {
        const QPoint at = PlaceOf(table, row, column);
        QTest::mousePress(table.viewport(), Qt::LeftButton, {}, at);
        QApplication::processEvents();
        QTest::mouseRelease(table.viewport(), Qt::LeftButton, {}, at);
        QTest::mouseDClick(table.viewport(), Qt::LeftButton, {}, at);
        QApplication::processEvents();
    }

    static void Type(const QString& text) {
        for (const QChar c : text) {
            auto* target = QApplication::focusWidget();
            ASSERT_NE(target, nullptr);
            QTest::keyClicks(target, QString(c));
        }
    }
};

TEST_F(DesktopBomTest, CellsAreFilledOneAfterTheOther) {
    AddBox(10, 10, 10);
    AddBox(20, 10, 10, {100, 0, 0});
    Open({"Vendor", "Cost"}, [](QDialog& dialog, QTreeWidget& table) {
        ASSERT_EQ(table.topLevelItemCount(), 2);
        constexpr int kVendor = 11;
        constexpr int kCost = 12;
        DoubleClick(table, 0, kVendor);
        Type(QStringLiteral("Acme"));
        DoubleClick(table, 0, kCost); // Without Enter before
        Type(QStringLiteral("$4.50"));
        DoubleClick(table, 1, kVendor);
        Type(QStringLiteral("Other"));
        const QPoint cost = PlaceOf(table, 1, kCost); // One click and typing does as well.
        QTest::mouseClick(table.viewport(), Qt::LeftButton, {}, cost);
        Type(QStringLiteral("$2"));
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Return);
        QApplication::processEvents();
        EXPECT_EQ(table.topLevelItem(0)->text(kVendor), QStringLiteral("Acme"));
        EXPECT_EQ(table.topLevelItem(0)->text(kCost), QStringLiteral("$4.50"));
        EXPECT_EQ(table.topLevelItem(1)->text(kVendor), QStringLiteral("Other"));
        EXPECT_EQ(table.topLevelItem(1)->text(kCost), QStringLiteral("$2"));
        EXPECT_EQ(table.headerItem()->text(kCost + 1), QStringLiteral("Total Cost"));
        EXPECT_EQ(table.topLevelItem(0)->text(kCost + 1), QStringLiteral("$4.50"));
        EXPECT_TRUE(dialog.findChild<QLabel*>(QStringLiteral("bomTotal"))->text().contains(QStringLiteral("$6.50")));
    });
    const auto settings = spark3d::document::ReadBomSettings(session);
    EXPECT_EQ(settings.parts.size(), 2U);
}

TEST_F(DesktopBomTest, ATypedMassCountsInTheTotal) {
    AddBox(10, 10, 10);
    Open({}, [this](QDialog& dialog, QTreeWidget& table) {
        const QString before = table.topLevelItem(0)->text(6);
        table.topLevelItem(0)->setText(6, QStringLiteral("heavy"));
        EXPECT_EQ(table.topLevelItem(0)->text(6), before) << "what is no mass is refused";
        EXPECT_NE(status.find("850 g"), std::string::npos) << status;
        table.topLevelItem(0)->setText(6, QStringLiteral("850 g"));
        EXPECT_EQ(table.topLevelItem(0)->text(6), QStringLiteral("0.8500"));
        EXPECT_TRUE(dialog.findChild<QLabel*>(QStringLiteral("bomTotal"))->text().contains(QStringLiteral("0.8500")));
        table.topLevelItem(0)->setText(6, QString());
        EXPECT_EQ(table.topLevelItem(0)->text(6), before);
    });
}

TEST_F(DesktopBomTest, TypingDoesNotSortTheRowsAgain) {
    AddBox(10, 10, 10);
    AddBox(20, 10, 10, {100, 0, 0});
    Open({"Vendor"}, [](QDialog&, QTreeWidget& table) {
        table.topLevelItem(0)->setText(11, QStringLiteral("B"));
        table.topLevelItem(1)->setText(11, QStringLiteral("C"));
        table.header()->setSortIndicator(11, Qt::AscendingOrder);
        table.topLevelItem(0)->setText(11, QStringLiteral("Z"));
        QApplication::processEvents();
        EXPECT_EQ(table.topLevelItem(0)->text(11), QStringLiteral("Z"));
        table.header()->setSortIndicator(11, Qt::DescendingOrder);
        table.header()->setSortIndicator(11, Qt::AscendingOrder);
        EXPECT_EQ(table.topLevelItem(0)->text(11), QStringLiteral("C"));
    });
}

} // namespace
