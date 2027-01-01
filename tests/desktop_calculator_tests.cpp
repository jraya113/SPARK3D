#include "desktop_test_fixture.hpp"

#include <QApplication>
#include <QClipboard>
#include <QLineEdit>
#include <QListWidget>
#include <QScrollArea>
#include <QScrollBar>
#include <QTableWidget>
#include <QTest>
#include <QTextEdit>

#include <algorithm>

namespace {

class DesktopCalculatorTest : public DesktopWorkspaceTest {
protected:
    QDialog* Open(const QString& name) {
        Click("calculatorsButton");
        auto* window = workspace.findChild<QDialog*>("calculatorWindow");
        EXPECT_NE(window, nullptr);
        auto* list = window->findChild<QListWidget*>("calculatorList");
        const auto found = list->findItems(name, Qt::MatchExactly);
        EXPECT_EQ(found.size(), 1);
        list->setCurrentItem(found.value(0));
        return window;
    }
    static int RowOf(QDialog* window, const QString& label) {
        auto* table = window->findChild<QTableWidget*>("calculatorResults");
        for (int row = 0; row < table->rowCount(); ++row) {
            if (table->item(row, 0)->text() == label) {
                return row;
            }
        }
        return -1;
    }
    static QString Result(QDialog* window, const QString& label, int column = 1) {
        const int row = RowOf(window, label);
        return row < 0 ? QString() : window->findChild<QTableWidget*>("calculatorResults")->item(row, column)->text();
    }
};

TEST_F(DesktopCalculatorTest, ResultsFollowTheValuesAndCanDriveTheModel) {
    auto* window = Open("Beam");
    EXPECT_EQ(Result(window, "Largest bending moment"), "250 N m");
    window->findChild<QDoubleSpinBox*>("force")->setValue(2000);
    EXPECT_EQ(Result(window, "Largest bending moment"), "500 N m");
    EXPECT_EQ(Result(window, "Safety against yielding", 2), "OK");
    window->findChild<QDoubleSpinBox*>("height")->setValue(5);
    EXPECT_EQ(Result(window, "Safety against yielding", 2), "Not OK");

    auto* save = window->findChild<QPushButton*>("saveResult");
    EXPECT_FALSE(save->isEnabled());
    window->findChild<QTableWidget*>("calculatorResults")->setCurrentCell(0, 0);
    window->findChild<QLineEdit*>("resultName")->setText("moment");
    EXPECT_TRUE(save->isEnabled());
    save->click();
    ASSERT_EQ(session.ListGlobalParameters().size(), 1U) << Error();
    EXPECT_EQ(session.ListGlobalParameters().front().name, "moment");
    EXPECT_DOUBLE_EQ(session.ListGlobalParameters().front().value, 500.0);

    window->findChild<QPushButton*>("copyReport")->click();
    EXPECT_TRUE(QApplication::clipboard()->text().contains("Largest bending moment: 500 N m"));
}

TEST_F(DesktopCalculatorTest, TakesTheDiameterOfTheFaceAndTheMaterial) {
    ClickAndAccept("shaftButton", {{"count", 1}, {"diameter1", 42}});
    Select(RoundFace(LastBody()));
    auto* window = Open("Shaft");
    EXPECT_DOUBLE_EQ(window->findChild<QDoubleSpinBox*>("diameter")->value(), 42.0);
    auto* material = window->findChild<QComboBox*>("calculatorMaterial");
    const auto& steel = *spark3d::materials::Find("Aluminum 6061-T6");
    material->setCurrentIndex(material->findText(QString::fromStdString(steel.name)));
    emit material->activated(material->currentIndex());
    EXPECT_DOUBLE_EQ(window->findChild<QDoubleSpinBox*>("yield")->value(), *steel.yieldStrength);
    EXPECT_DOUBLE_EQ(window->findChild<QDoubleSpinBox*>("elasticity")->value(), *steel.youngsModulus);
}

TEST_F(DesktopCalculatorTest, VehicleTakesTheMassOfTheModel) {
    ClickAndAccept("shaftButton", {{"count", 1}, {"diameter1", 100}, {"length1", 100}});
    const auto commands = workspace.Commands();
    EXPECT_TRUE(std::any_of(commands.begin(), commands.end(), [](const auto& c) { return c.name == "vehicleButton"; })) << "the search and the tablet find it";
    Click("vehicleButton");
    auto* window = workspace.findChild<QDialog*>("calculatorWindow");
    ASSERT_NE(window, nullptr);
    EXPECT_EQ(window->findChild<QListWidget*>("calculatorList")->currentItem()->text(), "Ground Vehicle");
    const double mass = window->findChild<QDoubleSpinBox*>("mass")->value();
    EXPECT_GT(mass, 0.5);
    EXPECT_NE(mass, 1.0);
    EXPECT_DOUBLE_EQ(window->findChild<QDoubleSpinBox*>("slope")->value(), 20.0) << "the other values stay";
    EXPECT_TRUE(window->findChild<QWidget*>("driven")->isVisibleTo(window));
    window->findChild<QComboBox*>("drive")->setCurrentIndex(2);
    EXPECT_FALSE(window->findChild<QWidget*>("driven")->isVisibleTo(window));
    EXPECT_GE(RowOf(window, "Running time, uphill"), 0);

    window->findChild<QListWidget*>("calculatorList")->setCurrentRow(0);
    Click("vehicleButton"); // Comes back to it in the same window, with its values
    EXPECT_EQ(window->findChild<QListWidget*>("calculatorList")->currentItem()->text(), "Ground Vehicle");
    EXPECT_EQ(window->findChild<QComboBox*>("drive")->currentIndex(), 2);
}

TEST_F(DesktopCalculatorTest, SaysWhatIsWrongAndShowsOnlyWhatCounts) {
    auto* window = Open("Press Fit");
    window->findChild<QDoubleSpinBox*>("outer")->setValue(10);
    EXPECT_TRUE(window->findChild<QLabel*>("calculatorNotes")->text().contains("larger than the shaft"));
    EXPECT_FALSE(window->findChild<QPushButton*>("copyReport")->isEnabled());
    window = Open("Key and Spline"); // The same window
    auto* spline = window->findChild<QComboBox*>("spline");
    EXPECT_FALSE(spline->isVisibleTo(window));
    window->findChild<QComboBox*>("kind")->setCurrentIndex(1);
    EXPECT_TRUE(spline->isVisibleTo(window));
    EXPECT_EQ(workspace.findChildren<QDialog*>("calculatorWindow").size(), 1);
}

TEST_F(DesktopCalculatorTest, FieldsStayInsideWithATabletsLargeText) {
    auto* window = Open("Beam");
    auto* list = window->findChild<QListWidget*>("calculatorList");
    auto* area = window->findChild<QScrollArea*>("calculatorFields");
    ASSERT_NE(area, nullptr);
    window->setStyleSheet("* { font-size: 20px; }");
    window->resize(980, 680);
    window->show();
    QTest::qWait(20);
    EXPECT_LE(list->sizeHintForColumn(0), list->viewport()->width()) << "the longest name of a calculator";
    for (int row = 0; row < list->count(); ++row) {
        list->setCurrentRow(row);
        QTest::qWait(20);
        EXPECT_LE(area->widget()->width(), area->viewport()->width()) << list->item(row)->text().toStdString();
    }
}

TEST_F(DesktopCalculatorTest, ResultsStayInSightAboveLongFormulas) {
    auto* window = Open("Ground Vehicle");
    window->setStyleSheet("* { font-size: 20px; }");
    window->resize(980, 600);
    window->show();
    QTest::qWait(20);
    window->findChild<QDoubleSpinBox*>("mass")->setValue(3.0); // Lists the results again, now in the large text
    QTest::qWait(20);
    auto* results = window->findChild<QTableWidget*>("calculatorResults");
    ASSERT_GT(results->rowCount(), 5);
    EXPECT_GE(results->viewport()->height(), 5 * results->rowHeight(0));
    EXPECT_FALSE(window->findChild<QTextEdit*>("calculatorFormulas")->toPlainText().isEmpty());
}

TEST_F(DesktopCalculatorTest, AFingerScrollsTheFieldsAndMarksNoFormulas) {
    workspace.UseByTouch(true);
    auto* window = Open("Ground Vehicle");
    window->resize(980, 560);
    window->show();
    QTest::qWait(20);
    const auto swipe = [](QWidget* on, const QPoint& from) {
        QTest::mousePress(on, Qt::LeftButton, {}, from);
        for (int step = 1; step <= 10; ++step) {
            QTest::qWait(15);
            QTest::mouseMove(on, from - QPoint(0, 8 * step));
        }
        QTest::mouseRelease(on, Qt::LeftButton, {}, from - QPoint(0, 80));
        QTest::qWait(300);
    };
    auto* fields = window->findChild<QScrollArea*>("calculatorFields");
    ASSERT_GT(fields->verticalScrollBar()->maximum(), 60);
    const double mass = window->findChild<QDoubleSpinBox*>("mass")->value();
    swipe(fields->viewport(), QPoint(12, fields->viewport()->height() - 15));
    EXPECT_GT(fields->verticalScrollBar()->value(), 30);
    EXPECT_DOUBLE_EQ(window->findChild<QDoubleSpinBox*>("mass")->value(), mass);
    auto* formulas = window->findChild<QTextEdit*>("calculatorFormulas");
    const int height = formulas->viewport()->height();
    const int way = formulas->verticalScrollBar()->maximum();
    swipe(formulas->viewport(), QPoint(20, height - 5));
    EXPECT_TRUE(formulas->textCursor().selectedText().isEmpty())
        << formulas->textCursor().selectedText().size() << " letters are marked, height " << height << ", to scroll " << way;
    formulas->setPlainText(QStringLiteral("All of it is in sight.\n").repeated(4));
    formulas->setMinimumHeight(140);
    QTest::qWait(20);
    ASSERT_EQ(formulas->verticalScrollBar()->maximum(), 0);
    swipe(formulas->viewport(), QPoint(40, 95));
    EXPECT_TRUE(formulas->textCursor().selectedText().isEmpty()) << "where there is nothing to scroll";
}

} // namespace
