#include "choice_search.hpp"
#include "spark3d/ui/desktop/touch_dialogs.hpp"

#include <gtest/gtest.h>

#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QCompleter>
#include <QDialog>
#include <QInputMethodEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QPointingDevice>
#include <QScrollBar>
#include <QTest>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>

namespace {

class ChoiceSearchTest : public ::testing::Test {
protected:
    ChoiceSearchTest() {
        window.resize(300, 200);
        auto* layout = new QVBoxLayout(&window);
        choice = new QComboBox(&window);
        choice->setObjectName(QStringLiteral("material"));
        choice->addItems({QStringLiteral("Generic"), QStringLiteral("Steel"), QStringLiteral("Aluminum"), QStringLiteral("Stainless Steel")});
        layout->addWidget(choice);
        layout->addStretch();
        spark3d::ui::desktop::SearchWhileTyping(*choice, true);
        window.show();
        choice->lineEdit()->setFocus();
        choice->lineEdit()->selectAll();
    }

    /// As Android's keyboard hands over a text
    void Type(const char* text) {
        QInputMethodEvent event;
        event.setCommitString(QString::fromLatin1(text));
        QApplication::sendEvent(choice->lineEdit(), &event);
    }

    QListWidget* List() { return window.findChild<QListWidget*>(QStringLiteral("materialFound")); }
    static int OpenWindows() {
        const auto all = QApplication::topLevelWidgets();
        return static_cast<int>(std::count_if(all.begin(), all.end(), [](const QWidget* each) { return each->isVisible(); }));
    }

    QDialog window;
    QComboBox* choice = nullptr;
};

TEST_F(ChoiceSearchTest, TheListIsPartOfTheWindow) {
    const int before = OpenWindows();
    Type("ste");
    ASSERT_NE(List(), nullptr);
    EXPECT_TRUE(List()->isVisible());
    EXPECT_EQ(OpenWindows(), before) << "Android ends the program when a window opens now";
    EXPECT_EQ(choice->completer(), nullptr);
    ASSERT_EQ(List()->count(), 2);
    EXPECT_TRUE(window.rect().contains(List()->geometry()));

    int activated = -1;
    QObject::connect(choice, &QComboBox::activated, choice, [&](int index) { activated = index; });
    QTest::mouseClick(List()->viewport(), Qt::LeftButton, {}, List()->visualItemRect(List()->item(1)).center());
    EXPECT_EQ(activated, 3);
    EXPECT_EQ(choice->currentIndex(), 3);
    EXPECT_EQ(choice->currentText(), QStringLiteral("Stainless Steel"));
    EXPECT_FALSE(List()->isVisible());
}

TEST_F(ChoiceSearchTest, ItFollowsTheTextAndTheKeys) {
    Type("ste");
    QTest::keyClick(choice->lineEdit(), Qt::Key_Down);
    QTest::keyClick(choice->lineEdit(), Qt::Key_Escape);
    EXPECT_FALSE(List()->isVisible());
    EXPECT_TRUE(window.isVisible()) << "Escape closes the list first";
    QTest::keyClick(choice->lineEdit(), Qt::Key_Backspace);
    EXPECT_TRUE(List()->isVisible());
    Type("x");
    EXPECT_FALSE(List()->isVisible()) << "nothing has this text";
    QTest::keyClick(choice->lineEdit(), Qt::Key_Backspace);
    QTest::keyClick(choice->lineEdit(), Qt::Key_Down);
    QTest::keyClick(choice->lineEdit(), Qt::Key_Return);
    EXPECT_EQ(choice->currentIndex(), 1);
    EXPECT_TRUE(window.isVisible());
    // The same entry again
    choice->lineEdit()->selectAll();
    Type("steel");
    QTest::mouseClick(List()->viewport(), Qt::LeftButton, {}, List()->visualItemRect(List()->item(0)).center());
    EXPECT_EQ(choice->currentText(), QStringLiteral("Steel"));
}

TEST_F(ChoiceSearchTest, TheListGoesAboveWhereThereIsMoreRoom) {
    choice->parentWidget()->layout()->removeWidget(choice);
    choice->setGeometry(10, 160, 200, 30);
    Type("e");
    EXPECT_LE(List()->geometry().bottom(), choice->geometry().top());
    EXPECT_TRUE(window.rect().contains(List()->geometry()));
}

TEST_F(ChoiceSearchTest, TheArrowOpensAllEntriesInTheWindow) {
    const int before = OpenWindows();
    choice->setCurrentIndex(1);
    const QPoint arrow(choice->width() - 6, choice->height() / 2);
    Type("st"); // The tap on the arrow makes Android's keyboard hand over its word first.
    QTest::mouseClick(choice, Qt::LeftButton, {}, arrow);
    ASSERT_NE(List(), nullptr);
    EXPECT_TRUE(List()->isVisible());
    EXPECT_EQ(List()->count(), 4);
    EXPECT_EQ(List()->currentRow(), 1);
    EXPECT_EQ(OpenWindows(), before) << "Android ends the program when a window opens now";
    QTest::mouseClick(List()->viewport(), Qt::LeftButton, {}, List()->visualItemRect(List()->item(2)).center());
    EXPECT_EQ(choice->currentText(), QStringLiteral("Aluminum"));
    EXPECT_FALSE(List()->isVisible());

    QTest::mouseClick(choice, Qt::LeftButton, {}, arrow);
    EXPECT_TRUE(List()->isVisible());
    QTest::mouseClick(choice, Qt::LeftButton, {}, arrow);
    EXPECT_FALSE(List()->isVisible()) << "a second click closes it";
    QTest::keyClick(choice, Qt::Key_F4);
    EXPECT_TRUE(List()->isVisible());
    QTest::keyClick(choice, Qt::Key_Escape); // The choice gets the keys, not its input.
    EXPECT_FALSE(List()->isVisible());
    EXPECT_TRUE(window.isVisible());
    QTest::keyClick(choice, Qt::Key_Down, Qt::AltModifier);
    EXPECT_TRUE(List()->isVisible());
    QTest::mouseClick(&window, Qt::LeftButton, {}, QPoint(5, window.height() - 5));
    EXPECT_FALSE(List()->isVisible());
    EXPECT_EQ(OpenWindows(), before);
}

// On a tablet these see each touch before the choice does.
TEST_F(ChoiceSearchTest, ATapOnATabletOpensTheListInTheWindow) {
    const spark3d::ui::desktop::TouchDialogs touch(*qApp);
    const int before = OpenWindows();
    const QPoint arrow(choice->width() - 6, choice->height() / 2);
    Type("ste");
    QTest::mouseClick(choice, Qt::LeftButton, {}, arrow);
    ASSERT_TRUE(QTest::qWaitFor([this]() { return List()->count() == 4; }));
    QTest::qWait(50);
    EXPECT_TRUE(List()->isVisible());
    EXPECT_FALSE(choice->view()->isVisible());
    EXPECT_EQ(OpenWindows(), before) << "Android ends the program when a window opens now";
    QTest::mouseClick(choice, Qt::LeftButton, {}, arrow);
    EXPECT_TRUE(QTest::qWaitFor([this]() { return !List()->isVisible(); })) << "a second tap closes it";
    EXPECT_EQ(OpenWindows(), before);
}

TEST_F(ChoiceSearchTest, AnUnderlinedWordSearchesToo) {
    choice->lineEdit()->clear();
    window.activateWindow();
    ASSERT_TRUE(QTest::qWaitForWindowActive(&window));
    ASSERT_EQ(QApplication::focusWidget(), choice) << "the choice gets the letters, not its input";
    const auto underline = [&](const char* text, int before) { // As Android's keyboard does it with the letters before the cursor
        QInputMethodEvent event(QString::fromLatin1(text), {});
        event.setCommitString({}, -before, before);
        QApplication::sendEvent(QApplication::focusWidget(), &event);
        QTest::qWait(1);
    };
    underline("ste", 0);
    ASSERT_NE(List(), nullptr);
    EXPECT_TRUE(List()->isVisible());
    EXPECT_EQ(List()->count(), 2);
    QTest::mouseClick(List()->viewport(), Qt::LeftButton, {}, List()->visualItemRect(List()->item(1)).center());
    EXPECT_EQ(choice->currentText(), QStringLiteral("Stainless Steel"));

    underline("Steel", 5); // It takes back the last word of the entry.
    EXPECT_FALSE(List()->isVisible()) << "nothing new was typed";
    Type("Steel");
    QTest::qWait(1);
    EXPECT_FALSE(List()->isVisible());
    EXPECT_EQ(choice->currentText(), QStringLiteral("Stainless Steel"));
    QTest::keyClick(choice->lineEdit(), Qt::Key_Backspace);
    EXPECT_TRUE(List()->isVisible());
}

TEST_F(ChoiceSearchTest, AFingerScrollsALongList) {
    const spark3d::ui::desktop::TouchDialogs touch(*qApp);
    for (int i = 0; i < 60; ++i) {
        choice->addItem(QStringLiteral("Alloy %1").arg(i));
    }
    window.resize(300, 260);
    ASSERT_TRUE(QTest::qWaitForWindowExposed(&window));
    ASSERT_TRUE(spark3d::ui::desktop::OpenInPanel(*choice));
    auto* view = List()->viewport();
    const std::unique_ptr<QPointingDevice> screen(QTest::createTouchDevice());
    QPoint at(40, view->height() - 10);
    QTest::touchEvent(&window, screen.get()).press(0, at, view);
    for (int i = 0; i < 12; ++i) {
        QTest::qWait(16);
        at.ry() -= 8;
        QTest::touchEvent(&window, screen.get()).move(0, at, view);
    }
    QTest::touchEvent(&window, screen.get()).release(0, at, view);
    QTest::qWait(50);
    EXPECT_TRUE(List()->isVisible());
    EXPECT_EQ(choice->currentIndex(), 0);
    EXPECT_GT(List()->verticalScrollBar()->value(), 40);
    EXPECT_GE(List()->visualItemRect(List()->item(30)).height(), 40) << "high enough for a finger";

    QTest::qWait(1500); // The list comes to rest.
    at = {40, 15};
    const int row = List()->row(List()->itemAt(at));
    QTest::touchEvent(&window, screen.get()).press(0, at, view);
    QTest::qWait(30);
    QTest::touchEvent(&window, screen.get()).release(0, at, view);
    EXPECT_TRUE(QTest::qWaitFor([this]() { return !List()->isVisible(); }));
    EXPECT_EQ(choice->currentIndex(), row);
}

// A list also scrolls by itself, against the finger, while a pressed mouse is near its border.
TEST_F(ChoiceSearchTest, ASlowFingerNearTheBorderDoesNotTurnTheListAround) {
    for (int i = 0; i < 60; ++i) {
        choice->addItem(QStringLiteral("Alloy %1").arg(i));
    }
    window.resize(300, 260);
    ASSERT_TRUE(QTest::qWaitForWindowExposed(&window));
    ASSERT_TRUE(spark3d::ui::desktop::OpenInPanel(*choice));
    auto* bar = List()->verticalScrollBar();
    bar->setValue(1000);
    auto* view = List()->viewport();
    const std::unique_ptr<QPointingDevice> screen(QTest::createTouchDevice());
    QPoint at(40, 14);
    QTest::touchEvent(&window, screen.get()).press(0, at, view);
    QTest::qWait(400); // Now the list has the press too.
    int least = bar->value();
    for (int i = 0; i < 4; ++i) {
        at.ry() -= 2;
        QTest::touchEvent(&window, screen.get()).move(0, at, view);
        QTest::qWait(200);
        least = std::min(least, bar->value());
    }
    QTest::touchEvent(&window, screen.get()).release(0, at, view);
    EXPECT_GE(least, 1000);
}

TEST_F(ChoiceSearchTest, AnInputWithoutAChoiceFindsEntriesToo) {
    QLineEdit input(&window);
    input.setObjectName(QStringLiteral("find"));
    input.setGeometry(10, 60, 200, 30);
    int taken = -1;
    spark3d::ui::desktop::SearchWhileTyping(
        input, {QStringLiteral("Hex bolt"), QStringLiteral("Hex nut"), QStringLiteral("Washer")},
        [&](int index) {
            taken = index;
            input.clear(); // As the Content Center does
        },
        true);
    input.show();
    input.setFocus();
    const int before = OpenWindows();
    QInputMethodEvent event;
    event.setCommitString(QStringLiteral("hex"));
    QApplication::sendEvent(&input, &event);
    auto* list = window.findChild<QListWidget*>(QStringLiteral("findFound"));
    ASSERT_NE(list, nullptr);
    EXPECT_TRUE(list->isVisible());
    EXPECT_EQ(list->count(), 2);
    EXPECT_EQ(OpenWindows(), before);
    EXPECT_EQ(input.completer(), nullptr);
    QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, list->visualItemRect(list->item(1)).center());
    EXPECT_EQ(taken, 1);
    EXPECT_TRUE(input.text().isEmpty());
    EXPECT_FALSE(list->isVisible());

    taken = -1;
    QTest::keyClicks(&input, QStringLiteral("rivet"));
    ASSERT_EQ(list->count(), 1);
    EXPECT_TRUE(list->isVisible());
    EXPECT_EQ(list->item(0)->text(), QStringLiteral("Nothing found for \"rivet\""));
    QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, list->visualItemRect(list->item(0)).center());
    QTest::keyClick(&input, Qt::Key_Return);
    EXPECT_EQ(taken, -1) << "it is no entry";
}

} // namespace
